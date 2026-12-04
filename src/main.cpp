// Potark: instagib in a wrapping cube. Entry point, main loop, camera, HUD.
#include "platform.h"
#include "vkr.h"
#include "game.h"
#include "font.h"
#include "client.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GpuScene S;
static int s_cols, s_rows;

static void hud_clear() { memset(S.text, ' ', sizeof(S.text)); }
static void hud_put(int col, int row, const char *t, bool alt = false) {
    if (row < 0 || row >= s_rows) return;
    for (int i = 0; t[i]; i++) {
        int c = col + i;
        if (c < 0 || c >= s_cols) continue;
        unsigned char ch = (unsigned char)t[i];
        if (ch >= 128) ch = '?';
        S.text[row * s_cols + c] = ch | (alt ? 0x80 : 0);
    }
}
static void hud_center(int row, const char *t, bool alt = false) { hud_put((s_cols - (int)strlen(t)) / 2, row, t, alt); }
static void hud_right(int row, const char *t, bool alt = false) { hud_put(s_cols - (int)strlen(t) - 1, row, t, alt); }

static void pack_font() {
    for (int g = 0; g < 64; g++) {
        uint32_t w0 = 0, w1 = 0;
        for (int r = 0; r < 4; r++) w0 |= (uint32_t)(FONT5X7[g][r] & 31) << (r * 5);
        for (int r = 4; r < 7; r++) w1 |= (uint32_t)(FONT5X7[g][r] & 31) << ((r - 4) * 5);
        int i0 = g * 2, i1 = g * 2 + 1;
        S.font[i0 >> 2][i0 & 3] = w0;
        S.font[i1 >> 2][i1 & 3] = w1;
    }
}

static void set4(float *d, v3 v, float w) { d[0] = v.x; d[1] = v.y; d[2] = v.z; d[3] = w; }

// Sub-cell occupancy masks for the shader's wrapped grid walk.
static void grid_insert(v3 lo, v3 hi, int word, uint32_t bit) {
    const float cs = CELL / GN;
    int a0[3], a1[3];
    for (int a = 0; a < 3; a++) {
        a0[a] = (int)floorf(lo[a] / cs);
        a1[a] = (int)floorf(hi[a] / cs);
        if (a1[a] - a0[a] >= GN) a1[a] = a0[a] + GN - 1;
    }
    for (int z = a0[2]; z <= a1[2]; z++)
        for (int y = a0[1]; y <= a1[1]; y++)
            for (int x = a0[0]; x <= a1[0]; x++) {
                int idx = (((z & (GN - 1)) * GN) + (y & (GN - 1))) * GN + (x & (GN - 1));
                S.grid[idx][word] |= bit;
            }
}

static void build_grid(int ns) {
    memset(S.grid, 0, sizeof(S.grid));
    for (int i = 0; i < ns; i++) {
        v3 c(S.spheres[i][0], S.spheres[i][1], S.spheres[i][2]);
        float r = S.spheres[i][3] + 0.01f;
        grid_insert(c - v3(r), c + v3(r), i >> 5, 1u << (i & 31));
    }
    for (int i = 0; i < S.counts[1]; i++) {
        v3 c(S.boxes[i * 2][0], S.boxes[i * 2][1], S.boxes[i * 2][2]);
        v3 h(S.boxes[i * 2 + 1][0] + 0.01f, S.boxes[i * 2 + 1][1] + 0.01f, S.boxes[i * 2 + 1][2] + 0.01f);
        grid_insert(c - h, c + h, 2, 1u << i);
    }
    // lattice beams lie on the cube edges: the sub-cells at index 0 or GN-1 on both other axes
    for (int z = 0; z < GN; z++)
        for (int y = 0; y < GN; y++)
            for (int x = 0; x < GN; x++) {
                int e[3] = {x == 0 || x == GN - 1, y == 0 || y == GN - 1, z == 0 || z == GN - 1};
                uint32_t bits = 0;
                for (int ax = 0; ax < 3; ax++)
                    if (e[(ax + 1) % 3] && e[(ax + 2) % 3]) bits |= 1u << ax;
                S.grid[(z * GN + y) * GN + x][3] = bits;
            }
}

struct View {
    v3 pos;
    quat rot;
    float fovX;   // horizontal field of view, radians
};

static void build_scene(const View &view, int rw, int rh, int ow, int oh, int quality, float zoom) {
    const v3 sun = norm(v3(0.45f, 0.75f, 0.35f));
    float tx = tanf(view.fovX * 0.5f);
    float ty = tx * (float)oh / (float)ow;
    set4(S.cam_pos, view.pos, CELL);
    set4(S.cam_right, qright(view.rot), tx);
    set4(S.cam_up, qup(view.rot), ty);
    set4(S.cam_fwd, qfwd(view.rot), (float)fmod(G.time, 3600.0));
    set4(S.sun, sun, MAX_DIST);
    S.res[0] = (float)rw; S.res[1] = (float)rh; S.res[2] = (float)ow; S.res[3] = (float)oh;
    S.misc[0] = LATTICE_R;
    S.misc[1] = 1.0f / MAX_DIST;
    S.misc[2] = quality >= 1 ? 1.0f : 0.0f;
    S.misc[3] = zoom;

    int ns = 0;
    S.hud[3] = -1;
    auto addS = [&](v3 c, float r, v3 col, int mat, v3 ext, float extw) {
        if (ns >= MAXS) return;
        set4(S.spheres[ns], c, r);
        set4(S.smat[ns], col, (float)mat);
        set4(S.sext[ns], ext, extw);
        ns++;
    };
    for (int i = 0; i < G.nStatic; i++) {
        const SphereObj &s = G.statics[i];
        addS(s.c, s.r, s.col, s.mat, v3(), s.r);
    }
    for (int i = 0; i < G.nMovers; i++) {
        const SphereObj &s = G.movers[i];
        addS(s.c, s.r, s.col, s.mat, v3(), s.r);
    }
    for (int i = 0; i < G.nPl; i++) {
        const Player &p = G.pl[i];
        if (!p.active || !p.alive) continue;
        if (i == G.me) S.hud[3] = ns;
        // ships: bounding radius for the grid, orientation quaternion in ext, spawn glow in the
        // fractional part of the material id
        if (ns >= MAXS) break;
        set4(S.spheres[ns], p.pos, PLAYER_R + 0.15f);
        set4(S.smat[ns], p.col, (float)MAT_PLAYER + 0.49f * clampf(p.spawnGlow, 0, 1));
        S.sext[ns][0] = p.rot.x; S.sext[ns][1] = p.rot.y; S.sext[ns][2] = p.rot.z; S.sext[ns][3] = p.rot.w;
        ns++;
    }
    S.counts[0] = ns;
    for (int i = 0; i < G.nBoxes; i++) {
        const BoxObj &b = G.boxes[i];
        set4(S.boxes[i * 2], b.c, 0);
        set4(S.boxes[i * 2 + 1], b.h, 0);
        set4(S.bmat[i], b.col, (float)b.mat);
    }
    S.counts[1] = G.nBoxes;
    int nt = 0;
    if (G.trailsOn)
        for (int i = 0; i < MAXT; i++) {
            const Trail &t = G.trails[i];
            if (t.length <= 0 || t.age >= 0.75f) continue;
            float a = 1.0f - t.age / 0.75f;
            v3 st = nearest_delta(view.pos, t.origin);
            set4(S.trails[nt * 2], st, a * a * 1.2f);
            set4(S.trails[nt * 2 + 1], st + t.dir * t.length, 0.22f + t.age * 0.5f);
            set4(S.tcol[nt], t.col, 0);
            nt++;
        }
    S.counts[2] = nt;
    int nf = 0;
    for (int i = 0; i < MAXF; i++) {
        const Flash &f = G.flashes[i];
        if (f.life <= 0) continue;
        float k = f.age / f.life;
        set4(S.flashes[nf], f.pos, f.r * (0.6f + 1.6f * k));
        set4(S.fcol[nf], f.col, (1 - k) * (1 - k) * 2.5f);
        nf++;
    }
    S.counts[3] = nf;
    build_grid(ns);
}

static void usage() {
    printf("Potark options:\n"
           "  -bots N        number of bots (default 5)\n"
           "  -skill S       bot skill 0..1 (default 0.5)\n"
           "  -fov DEG       horizontal FOV (default 120)\n"
           "  -sens S        mouse sensitivity, radians per count (default 0.0011)\n"
           "  -scale S       render scale 0.25..1 (default 1)\n"
           "  -vsync         wait for vblank\n"
           "  -validate      Vulkan validation layer\n"
           "  -w W -h H      window size\n"
           "  -connect HOST[:PORT]  join a server (default port 27600)\n"
           "  -name NAME     your name online\n"
           "  -smoke SEC     run SEC seconds with bots only, print fps, exit\n"
           "  -shot F.bmp    render offscreen and save a screenshot (with -frames N -pos x y z -look x y z)\n");
}

int main(int argc, char **argv) {
    int bots = 5, winW = 1600, winH = 900, frames = 90;
    float skill = 0.5f, fovDeg = 120, sens = 0.0011f, scale = 1.0f, smoke = 0;
    bool vsync = false, validate = false;
    const char *shot = NULL;
    const char *connectTo = NULL;
    const char *playerName = "Player";
    bool netbot = false;
    int follow = -1;      // screenshot helper: chase camera on player N  // test: a scripted client that flies and fires
    bool havePos = false, haveLook = false;
    v3 shotPos, shotLook;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        bool more = i + 1 < argc;
        if (!strcmp(a, "-bots") && more) bots = atoi(argv[++i]);
        else if (!strcmp(a, "-skill") && more) skill = (float)atof(argv[++i]);
        else if (!strcmp(a, "-fov") && more) fovDeg = (float)atof(argv[++i]);
        else if (!strcmp(a, "-sens") && more) sens = (float)atof(argv[++i]);
        else if (!strcmp(a, "-scale") && more) scale = clampf((float)atof(argv[++i]), 0.25f, 2.0f);
        else if (!strcmp(a, "-vsync")) vsync = true;
        else if (!strcmp(a, "-validate")) validate = true;
        else if (!strcmp(a, "-w") && more) winW = atoi(argv[++i]);
        else if (!strcmp(a, "-h") && more) winH = atoi(argv[++i]);
        else if (!strcmp(a, "-smoke") && more) smoke = (float)atof(argv[++i]);
        else if (!strcmp(a, "-shot") && more) shot = argv[++i];
        else if (!strcmp(a, "-frames") && more) frames = atoi(argv[++i]);
        else if (!strcmp(a, "-connect") && more) connectTo = argv[++i];
        else if (!strcmp(a, "-name") && more) playerName = argv[++i];
        else if (!strcmp(a, "-netbot")) netbot = true;
        else if (!strcmp(a, "-follow") && more) follow = atoi(argv[++i]);
        else if (!strcmp(a, "-pos") && i + 3 < argc) {
            shotPos = v3((float)atof(argv[i + 1]), (float)atof(argv[i + 2]), (float)atof(argv[i + 3]));
            havePos = true; i += 3;
        } else if (!strcmp(a, "-look") && i + 3 < argc) {
            shotLook = v3((float)atof(argv[i + 1]), (float)atof(argv[i + 2]), (float)atof(argv[i + 3]));
            haveLook = true; i += 3;
        } else { usage(); if (strcmp(a, "-help") && strcmp(a, "--help")) printf("unknown option %s\n", a); return 0; }
    }
    bool offscreen = shot != NULL || smoke > 0;
    if (!plat_init("Potark", winW, winH, offscreen)) { fprintf(stderr, "platform init failed\n"); return 1; }
    if (!vkr_init(validate, vsync)) { fprintf(stderr, "vulkan init failed\n"); return 1; }
    if (!offscreen) audio_init();
    printf("Potark on %s\n", vkr_device_name());
    pack_font();
    if (connectTo) {
        game_init(0, skill, false);
        G.isClient = true;
        if (!client_start(connectTo, playerName)) { fprintf(stderr, "cannot connect to %s\n", connectTo); return 1; }
    } else game_init(bots, skill, !offscreen);
    uint32_t localSeq = 0;

    int quality = 2;
    const float qscale[4] = {0.5f, 0.75f, 1.0f, 1.5f};
    if (scale != 1.0f) quality = scale <= 0.5f ? 0 : (scale < 1.0f ? 1 : 3);
    bool showFps = true, showHelp = true;
    float helpT = 12.0f, zoom = 0, toast = 0;
    char toastText[64] = "";
    double last = plat_time(), fpsT = 0, startT = last;
    int fpsFrames = 0, totalFrames = 0;
    float fps = 0;
    View specView;
    specView.pos = havePos ? shotPos : v3(6, 40, 6);
    specView.rot = qlook((haveLook ? shotLook : v3(32, 32, 32)) - specView.pos, v3(0, 1, 0));
    specView.fovX = fovDeg * PI / 180;

    while (!g_plat.quit) {
        plat_pump();
        Input &in = g_plat.in;
        double now = plat_time();
        float dt = (float)(now - last);
        last = now;
        if (shot) dt = 1.0f / 60.0f;
        dt = clampf(dt, 0.0f, 0.05f);

        if (in.pressed[K_ESC]) plat_capture(false);
        if (in.pressed[K_F11]) plat_toggle_fullscreen();
        if (in.pressed[K_F1]) showFps = !showFps;
        if (in.pressed[K_F2]) {
            quality = (quality + 1) % 4;
            snprintf(toastText, sizeof(toastText), "Quality: %s", quality == 0 ? "low (50%)" : quality == 1 ? "medium (75%)" : quality == 2 ? "high (100%)" : "ultra (150% supersampled)");
            toast = 2.0f;
        }
        if (in.pressed[K_F3]) {
            G.trailsOn = !G.trailsOn;
            snprintf(toastText, sizeof(toastText), "Rail trails %s", G.trailsOn ? "on" : "off");
            toast = 2.0f;
        }
        bool spectate = G.me < 0;
        bool controlMe = g_plat.captured && !spectate;
        game_update(dt);
        if (connectTo) {
            PlayerCmd c;
            bool have = (controlMe || netbot) && client_state() == CL_PLAYING && G.me >= 0;
            if (have && netbot) {
                Input fake = {};
                fake.mdx = 300.0f * dt;
                fake.mdy = 90.0f * sinf((float)G.time) * dt;
                fake.down[K_W] = fake.down[K_MOUSE1] = true;
                c = make_cmd(fake, G.pl[G.me].rot, dt, 0.0011f, client_next_seq());
            } else if (have) c = make_cmd(in, G.pl[G.me].rot, dt, sens, client_next_seq());
            client_frame(have ? &c : NULL);
            spectate = G.me < 0;
        } else if (controlMe) {
            PlayerCmd c = make_cmd(in, G.pl[G.me].rot, dt, sens, ++localSeq);
            player_cmd(G.me, c);
        }
        helpT -= dt;
        toast -= dt;
        if (helpT < 0) showHelp = false;

        static Player nobody;
        const Player &me = G.me >= 0 ? G.pl[G.me] : nobody;
        float zt = (in.down[K_MOUSE2] && controlMe) ? 1.0f : 0.0f;
        zoom += (zt - zoom) * (1.0f - expf(-dt * 14.0f));
        View view;
        if (spectate && follow >= 0 && follow < G.nPl && G.pl[follow].active) {
            const Player &f = G.pl[follow];
            view.pos = wrap(f.pos - qfwd(f.rot) * 3.2f + qup(f.rot) * 1.1f + qright(f.rot) * 1.6f);
            view.rot = qlook(nearest_delta(view.pos, f.pos), qup(f.rot));
            view.fovX = 75 * PI / 180;
        } else if (spectate) view = specView;
        else {
            view.pos = connectTo && me.alive ? wrap(me.pos + me.vel * client_pending_dt()) : me.pos;
            view.rot = me.rot;
            float base = fovDeg * PI / 180, zoomed = 50.0f * PI / 180;
            view.fovX = lerpf(base, zoomed, zoom);
        }

        int ow = g_plat.width, oh = g_plat.height;
        int rw, rh;
        float sc = shot ? scale : qscale[quality];
        vkr_render_size(sc, &rw, &rh);
        build_scene(view, rw, rh, ow > 0 ? ow : 1, oh > 0 ? oh : 1, quality, zoom);

        // ---- HUD ----
        int gs = oh >= 1400 ? 4 : (oh >= 900 ? 3 : 2);
        s_cols = ow / (6 * gs);
        s_rows = oh / (9 * gs);
        if (s_cols * s_rows > TEXT_CHARS) s_rows = TEXT_CHARS / s_cols;
        S.hud[0] = s_cols; S.hud[1] = s_rows; S.hud[2] = gs;
        hud_clear();
        S.hudcol[0] = spectate ? 1.0f : clampf(1.0f - me.reload / RAIL_COOLDOWN, 0, 1);
        S.hudcol[1] = 0;
        S.hudcol[2] = G.hitMarker;
        S.hudcol[3] = (!spectate && !me.alive) ? 1.0f : 0.0f;
        char buf[128];
        if (!spectate) {
            int leader = -1;
            for (int i = 0; i < G.nPl; i++)
                if (i != G.me && G.pl[i].active && (leader < 0 || G.pl[i].frags > G.pl[leader].frags)) leader = i;
            snprintf(buf, sizeof(buf), "FRAGS %d", me.frags);
            hud_right(1, buf, true);
            if (leader >= 0) {
                snprintf(buf, sizeof(buf), "BEST BOT %s %d", G.pl[leader].name, G.pl[leader].frags);
                hud_right(2, buf);
            }
            snprintf(buf, sizeof(buf), "LIMIT %d", FRAG_LIMIT);
            hud_right(3, buf);
            snprintf(buf, sizeof(buf), "BOOST %s", me.boostCd <= 0 ? "READY" : "...");
            hud_put(1, s_rows - 2, buf, me.boostCd <= 0);
            if (!me.alive) {
                hud_center(s_rows / 2 - 4, "YOU WERE RAILED", true);
                hud_center(s_rows / 2 + 4, me.respawn > 0 ? "RESPAWNING..." : "CLICK TO RESPAWN");
            }
            if (!g_plat.captured) hud_center(s_rows / 2 + 6, "CLICK TO PLAY   (ESC RELEASES THE MOUSE)", true);
        }
        int row = 1;
        if (showFps) {
            snprintf(buf, sizeof(buf), "POTARK  %3.0f FPS  %dx%d", fps, rw, rh);
            hud_put(1, row++, buf);
        }
        for (int i = 0; i < 6; i++)
            if (G.kills[i].text[0] && G.kills[i].age < 5.0f) hud_put(1, row++ + 1, G.kills[i].text);
        if (G.matchOver > 0) {
            snprintf(buf, sizeof(buf), "%s WINS THE MATCH", G.winner);
            hud_center(s_rows / 2 - 6, buf, true);
        }
        if (toast > 0) hud_center(s_rows - 4, toastText, true);
        if (connectTo) {
            ClientState cs = client_state();
            if (cs == CL_CONNECTING) hud_center(s_rows / 2 - 2, "CONNECTING...", true);
            if (cs == CL_FULL) hud_center(s_rows / 2 - 2, "SERVER IS FULL", true);
            if (cs == CL_LOST) hud_center(s_rows / 2 - 2, "CONNECTION LOST", true);
        }
        if ((in.down[K_TAB] || G.matchOver > 0) && !spectate) {
            int order[MAXP], n = 0;
            for (int i = 0; i < G.nPl; i++) if (G.pl[i].active) order[n++] = i;
            for (int a = 0; a < n; a++)
                for (int b = a + 1; b < n; b++)
                    if (G.pl[order[b]].frags > G.pl[order[a]].frags) { int t = order[a]; order[a] = order[b]; order[b] = t; }
            int r0 = s_rows / 2 - n / 2 - 1;
            hud_center(r0 - 1, "NAME          FRAGS  DEATHS", true);
            for (int k = 0; k < n; k++) {
                const Player &p = G.pl[order[k]];
                snprintf(buf, sizeof(buf), "%-12s  %5d  %6d", p.name, p.frags, p.deaths);
                hud_center(r0 + k + 1, buf, order[k] == G.me);
            }
        }
        if (showHelp && !spectate) {
            const char *help[] = {"WASD MOVE   SPACE/CTRL UP/DOWN   Q/E ROLL   SHIFT BOOST",
                                  "LMB FIRE   RMB ZOOM   TAB SCORES   F2 QUALITY   F3 TRAILS   F11 FULLSCREEN",
                                  "THE CUBE WRAPS: SHOOT THE COPIES, THE RAIL FOLLOWS THROUGH THE WALLS"};
            for (int i = 0; i < 3; i++) hud_center(s_rows - 9 + i, help[i], i == 2);
        }

        bool doShot = shot && totalFrames >= frames;
        vkr_frame(&S, sizeof(S), sc, doShot ? shot : NULL);
        totalFrames++;
        if (doShot) { printf("saved %s\n", shot); break; }

        fpsFrames++;
        fpsT += dt;
        if (now - fpsT > 0) {}
        static double fpsLast = 0;
        if (now - fpsLast >= 0.5) {
            fps = (float)(fpsFrames / (now - fpsLast));
            fpsFrames = 0;
            fpsLast = now;
        }
        if (smoke > 0 && now - startT >= smoke) {
            printf("smoke: %d frames in %.1fs = %.1f fps avg; frags:", totalFrames, now - startT, totalFrames / (now - startT));
            for (int i = 0; i < G.nPl; i++) if (G.pl[i].active) printf(" %s=%d/%d", G.pl[i].name, G.pl[i].frags, G.pl[i].deaths);
            printf("\n");
            break;
        }
    }
    if (connectTo) client_stop();
    audio_shutdown();
    vkr_shutdown();
    plat_shutdown();
    return 0;
}
