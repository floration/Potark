// Potark: instagib in a wrapping cube. Entry point, main loop, camera, HUD.
#include "platform.h"
#include "vkr.h"
#include "game.h"
#include "font.h"
#include "client.h"
#include "menu.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static GpuScene S;
static int g_dbg;  // shader profiling flags (-dbg N)
static int g_nearImgs;
static int s_cols, s_rows;

static void hud_clear() { memset(S.text, ' ', sizeof(S.text)); }
void hud_put(int col, int row, const char *t, bool alt) {
    if (row < 0 || row >= s_rows) return;
    for (int i = 0; t[i]; i++) {
        int c = col + i;
        if (c < 0 || c >= s_cols) continue;
        unsigned char ch = (unsigned char)t[i];
        if (ch >= 128) ch = '?';
        S.text[row * s_cols + c] = ch | (alt ? 0x80 : 0);
    }
}
void hud_center(int row, const char *t, bool alt) { hud_put((s_cols - (int)strlen(t)) / 2, row, t, alt); }
int hud_cols() { return s_cols; }
int hud_rows() { return s_rows; }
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

struct View {
    v3 pos;
    quat rot;
    float fovX;   // horizontal field of view, radians
};

static void build_scene(const View &view, int rw, int rh, int ow, int oh, int quality, float zoom) {
    const v3 sun = norm(v3(0.45f, 0.75f, 0.35f));
    float tx = tanf(view.fovX * 0.5f);
    float ty = tx * (float)oh / (float)ow;
    set4(S.cam_pos, view.pos, LAT.scale);
    set4(S.cam_right, qright(view.rot), tx);
    set4(S.cam_up, qup(view.rot), ty);
    set4(S.cam_fwd, qfwd(view.rot), (float)fmod(G.time, 3600.0));
    set4(S.sun, sun, G.maxDist);
    S.res[0] = (float)rw; S.res[1] = (float)rh; S.res[2] = (float)ow; S.res[3] = (float)oh;
    S.misc[0] = LATTICE_R;
    S.misc[1] = 1.0f / G.maxDist;
    S.misc[2] = quality >= 1 ? 1.0f : 0.0f;
    S.misc[3] = zoom;

    // spheres and the occupancy grid come from the game's spatial index (same order, same masks)
    game_build_spatial();
    int ns = G.nsph;
    S.hud[3] = g_dbg;
    for (int i = 0; i < ns; i++) {
        const SphRef &s = G.sph[i];
        set4(S.spheres[i], s.c, s.r);
        if (s.player >= 0) {
            // ships: orientation quaternion in ext, spawn glow in the fractional part of the material id
            const Player &p = G.pl[s.player];
            set4(S.smat[i], p.col, (float)MAT_PLAYER + 0.49f * clampf(p.spawnGlow, 0, 1));
            S.sext[i][0] = p.rot.x; S.sext[i][1] = p.rot.y; S.sext[i][2] = p.rot.z; S.sext[i][3] = p.rot.w;
        } else {
            set4(S.smat[i], s.col, (float)s.mat);
            set4(S.sext[i], v3(), s.r);
        }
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
    for (int i = 0; i < 3; i++) {
        set4(S.lat[i], LAT.b[i], i == 0 ? LAT.scale : 0.0f);
        set4(S.latinv[i], LAT.inv[i], 0);
    }
    for (int i = 0; i < G.nseg; i++) {
        set4(S.segs[i * 2], G.segA[i], LATTICE_R);
        set4(S.segs[i * 2 + 1], G.segB[i], 0);
    }
    for (int i = 0; i < GN * GN * GN; i++) {
        memcpy(S.grid[i * 2], G.grid[i], 16);
        memcpy(S.grid[i * 2 + 1], G.grid[i] + 4, 16);
    }
    // room copies in view (frustum test on each copy's bounding sphere), nearest first
    int ni = 0;
    v3 F = qfwd(view.rot), Rt = qright(view.rot), Up = qup(view.rot);
    float R = LAT.roomR, kx = sqrtf(1 + tx * tx), ky = sqrtf(1 + ty * ty);
    for (int i = 0; i < LAT.nImg; i++) {
        v3 v = LAT.img[i] - view.pos;
        float z = dot(v, F);
        if (z < -R) continue;
        if (fabsf(dot(v, Rt)) > z * tx + R * kx) continue;
        if (fabsf(dot(v, Up)) > z * ty + R * ky) continue;
        if (len(v) > G.maxDist + R) continue;
        set4(S.imgs[ni++], LAT.img[i], 0);
    }
    // copies whose room reaches the camera go first: they are drawn with clipped geometry
    g_nearImgs = 0;
    for (int i = 0; i < ni; i++) {
        v3 o(S.imgs[i][0], S.imgs[i][1], S.imgs[i][2]);
        if (len(o - view.pos) < LAT.roomR + 2.0f) {
            float t[4];
            memcpy(t, S.imgs[i], 16);
            memcpy(S.imgs[i], S.imgs[g_nearImgs], 16);
            memcpy(S.imgs[g_nearImgs], t, 16);
            g_nearImgs++;
        }
    }
    S.vis[0] = ni;
    S.vis[1] = G.nsph;
    S.vis[2] = G.nBoxes;
    S.vis[3] = LAT.nUEdge;
    for (int i = 0; i < LAT.nUEdge; i++) {
        set4(S.edges[i * 2], LAT.ua[i], 0);
        set4(S.edges[i * 2 + 1], LAT.ub[i], 0);
    }
}

static void usage() {
    printf("Potark options (the in-game Settings menu covers most of these):\n"
           "  -bots N        number of bots for a local match\n"
           "  -skill S       bot skill 0..1\n"
           "  -fov DEG       horizontal FOV\n"
           "  -sens S        mouse sensitivity, radians per count\n"
           "  -scale S       render scale 0.25..2 (above 1 supersamples)\n"
           "  -vsync         wait for vblank\n"
           "  -validate      Vulkan validation layer\n"
           "  -w W -h H      window size\n"
           "  -local         skip the menu and start a local match\n"
           "  -connect HOST[:PORT]  skip the menu and join a server (default port 27600)\n"
           "  -name NAME     your name online\n"
           "  -smoke SEC     run SEC seconds with bots only, print fps, exit\n"
           "  -shot F.bmp    render offscreen and save a screenshot (with -frames N -pos x y z -look x y z,\n"
           "                 -follow N for a chase camera, -menu to include the main menu)\n");
}

enum Mode { MODE_ATTRACT, MODE_LOCAL, MODE_ONLINE };

int main(int argc, char **argv) {
    settings_load();
    int winW = 1600, winH = 900, frames = 90;
    float scale = 0, smoke = 0;
    bool vsync = false, validate = false, startLocal = false, shotMenu = false, bench = false;
    const char *shot = NULL;
    const char *connectTo = NULL;
    bool netbot = false;  // test: a scripted client that flies and fires
    int testVote = -1;    // test: vote for this map once joined
    int follow = -1;      // screenshot helper: chase camera on player N
    bool eyeView = false;
    bool havePos = false, haveLook = false;
    v3 shotPos, shotLook;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i];
        bool more = i + 1 < argc;
        if (!strcmp(a, "-bots") && more) g_set.bots = atoi(argv[++i]);
        else if (!strcmp(a, "-skill") && more) g_set.skill = (float)atof(argv[++i]);
        else if (!strcmp(a, "-fov") && more) g_set.fov = (float)atof(argv[++i]);
        else if (!strcmp(a, "-sens") && more) g_set.sens = (float)atof(argv[++i]);
        else if (!strcmp(a, "-scale") && more) scale = clampf((float)atof(argv[++i]), 0.25f, 2.0f);
        else if (!strcmp(a, "-vsync")) vsync = true;
        else if (!strcmp(a, "-validate")) validate = true;
        else if (!strcmp(a, "-w") && more) winW = atoi(argv[++i]);
        else if (!strcmp(a, "-h") && more) winH = atoi(argv[++i]);
        else if (!strcmp(a, "-smoke") && more) smoke = (float)atof(argv[++i]);
        else if (!strcmp(a, "-shot") && more) shot = argv[++i];
        else if (!strcmp(a, "-frames") && more) frames = atoi(argv[++i]);
        else if (!strcmp(a, "-local")) startLocal = true;
        else if (!strcmp(a, "-bench")) bench = true;
        else if (!strcmp(a, "-psx")) g_set.style = 1;
        else if (!strcmp(a, "-eye")) eyeView = true;
        else if (!strcmp(a, "-bryce")) g_set.style = 0;
        else if (!strcmp(a, "-dbg") && more) g_dbg = atoi(argv[++i]);
        else if (!strcmp(a, "-map") && more) g_set.map = atoi(argv[++i]) % map_count();
        else if (!strcmp(a, "-menu")) shotMenu = true;
        else if (!strcmp(a, "-connect") && more) connectTo = argv[++i];
        else if (!strcmp(a, "-name") && more) snprintf(g_set.name, sizeof(g_set.name), "%s", argv[++i]);
        else if (!strcmp(a, "-netbot")) netbot = true;
        else if (!strcmp(a, "-vote") && more) testVote = atoi(argv[++i]);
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
    if (!offscreen) {
        audio_init();
        if (g_set.fullscreen) plat_toggle_fullscreen();
    }
    printf("Potark on %s\n", vkr_device_name());
    pack_font();
    const float qscale[4] = {0.5f, 0.75f, 1.0f, 1.5f};

    Mode mode = MODE_ATTRACT;
    bool connected = false;
    uint32_t localSeq = 0;
    float helpT = 0, zoom = 0, toast = 0, attractT = 0;
    char toastText[64] = "";
    int attractFollow = 1;
    bool showFps = true;

    auto start_attract = [&]() {
        if (connected) { client_stop(); connected = false; }
        game_init(6, 0.6f, false, g_set.map);
        mode = MODE_ATTRACT;
        menu_show(SCR_MAIN);
        plat_capture(false);
    };
    auto start_local = [&]() {
        if (connected) { client_stop(); connected = false; }
        game_init(g_set.bots, g_set.skill, true, g_set.map);
        mode = MODE_LOCAL;
        menu_show(SCR_NONE);
        menu_set_status("");
        helpT = 12;
        if (!offscreen) plat_capture(true);
    };
    auto start_online = [&](const char *host) -> bool {
        if (connected) { client_stop(); connected = false; }
        game_init(0, 0.5f, false);
        G.isClient = true;
        if (!client_start(host, g_set.name)) {
            char b[64];
            snprintf(b, sizeof(b), "CANNOT RESOLVE %s", host);
            menu_set_status(b);
            start_attract();
            menu_show(SCR_ONLINE);
            return false;
        }
        connected = true;
        mode = MODE_ONLINE;
        menu_show(SCR_NONE);
        menu_set_status("");
        helpT = 12;
        if (!offscreen) plat_capture(true);
        return true;
    };

    if (connectTo) start_online(connectTo);
    else if (startLocal) start_local();
    else if (smoke > 0 || (shot && !shotMenu)) { game_init(g_set.bots, g_set.skill, false, g_set.map); mode = MODE_ATTRACT; }
    else start_attract();

    double last = plat_time(), startT = last, fpsLast = last;
    int fpsFrames = 0, totalFrames = 0;
    float fps = 0;
    View specView;
    specView.pos = havePos ? shotPos : v3(6, 40, 6);
    specView.rot = qlook((haveLook ? shotLook : v3(32, 32, 32)) - specView.pos, v3(0, 1, 0));
    specView.fovX = g_set.fov * PI / 180;

    while (!g_plat.quit) {
        plat_pump();
        Input &in = g_plat.in;
        double now = plat_time();
        float dt = (float)(now - last);
        last = now;
        if (shot || bench) dt = 1.0f / 60.0f;  // deterministic runs
        dt = clampf(dt, 0.0f, 0.05f);

        // ---- HUD grid geometry (menus need it for mouse hit tests) ----
        int ow = g_plat.width, oh = g_plat.height;
        int gs = oh >= 1400 ? 4 : (oh >= 900 ? 3 : 2);
        // PSX style: render exactly 640x360 and show it at the largest whole-number scale, centred
        int psxK = 0, ox = 0, oy = 0;
        if (g_set.style == 1) {
            psxK = ow / 640 < oh / 360 ? ow / 640 : oh / 360;
            if (psxK < 1) psxK = 1;
            ox = (ow - 640 * psxK) / 2;
            oy = (oh - 360 * psxK) / 2;
            ow = 640 * psxK;
            oh = 360 * psxK;
            gs = psxK;
        }
        vkr_set_pixel_mode(psxK, 640, 360);
        s_cols = (ow > 0 ? ow : 1) / (6 * gs);
        s_rows = (oh > 0 ? oh : 1) / (9 * gs);
        if (s_cols * s_rows > TEXT_CHARS) s_rows = TEXT_CHARS / s_cols;
        hud_clear();

        // ---- menus ----
        bool menuOpen = menu_screen() != SCR_NONE;
        if (menuOpen) {
            Input mi = in;
            mi.mx -= ox;
            mi.my -= oy;
            MenuAction a = menu_frame(mi, gs, mode == MODE_ONLINE);
            if (a == MA_QUIT) break;
            if (a == MA_PLAY_LOCAL) start_local();
            if (a == MA_CONNECT) start_online(g_set.server);
            if (a == MA_MAIN_MENU) start_attract();
            if (a == MA_MAP_CHANGED && mode == MODE_ATTRACT) game_set_map(g_set.map);
            if (a == MA_RESUME) { menu_show(SCR_NONE); plat_capture(true); }
            if (a == MA_SET_MAP) {
                // solo: switch now, fresh scores
                g_set.map = menu_picked_map();
                settings_save();
                game_set_map(g_set.map);
                for (int i = 0; i < G.nPl; i++) G.pl[i].frags = G.pl[i].deaths = 0;
                char msg[64];
                snprintf(msg, sizeof(msg), "Map changed to %s", map_name(G.map));
                game_message(msg);
                menu_show(SCR_NONE);
                plat_capture(true);
            }
            if (a == MA_VOTE_MAP) {
                client_vote_map(menu_picked_map());
                menu_show(SCR_NONE);
                plat_capture(true);
            }
        } else if (mode != MODE_ATTRACT && in.pressed[K_ESC]) {
            menu_show(SCR_PAUSE);
            plat_capture(false);
        } else if (mode != MODE_ATTRACT && !g_plat.captured && in.pressed[K_MOUSE1] && g_plat.focused) {
            plat_capture(true);
            in.down[K_MOUSE1] = false;  // the click that grabs the mouse doesn't fire
        }
        menuOpen = menu_screen() != SCR_NONE;
        G.trailsOn = g_set.trails;
        audio_set_volume(g_set.volume);
        if (in.pressed[K_F11]) { g_set.fullscreen = !g_set.fullscreen; plat_toggle_fullscreen(); settings_save(); }
        if (in.pressed[K_F1]) showFps = !showFps;
        if (!menuOpen && in.pressed[K_F2]) {
            g_set.quality = (g_set.quality + 1) % 4;
            snprintf(toastText, sizeof(toastText), "Quality: %s", g_set.quality == 0 ? "low (50%)" : g_set.quality == 1 ? "medium (75%)" : g_set.quality == 2 ? "high (100%)" : "ultra (150% supersampled)");
            toast = 2.0f;
            settings_save();
        }
        if (!menuOpen && in.pressed[K_F3]) {
            g_set.trails = !g_set.trails;
            snprintf(toastText, sizeof(toastText), "Rail trails %s", g_set.trails ? "on" : "off");
            toast = 2.0f;
            settings_save();
        }

        // ---- simulation ----
        bool spectate = G.me < 0;
        bool controlMe = g_plat.captured && !spectate && !menuOpen;
        bool paused = mode == MODE_LOCAL && menuOpen;
        if (!paused) game_update(dt);
        if (mode == MODE_ONLINE) {
            PlayerCmd c;
            bool have = (controlMe || netbot) && client_state() == CL_PLAYING && G.me >= 0;
            if (have && netbot) {
                Input fake = {};
                fake.mdx = 300.0f * dt;
                fake.mdy = 90.0f * sinf((float)G.time) * dt;
                fake.down[K_W] = fake.down[K_MOUSE1] = true;
                c = make_cmd(fake, G.pl[G.me].rot, dt, 0.0011f, client_next_seq());
            } else if (have) c = make_cmd(in, G.pl[G.me].rot, dt, g_set.sens, client_next_seq());
            client_frame(have ? &c : NULL);
            if (testVote >= 0 && client_state() == CL_PLAYING && now - startT > 2) { client_vote_map(testVote); testVote = -1; }
            spectate = G.me < 0;
        } else if (mode == MODE_LOCAL && controlMe) {
            PlayerCmd c = make_cmd(in, G.pl[G.me].rot, dt, g_set.sens, ++localSeq);
            player_cmd(G.me, c);
        }
        helpT -= dt;
        toast -= dt;

        // ---- camera ----
        static Player nobody;
        const Player &me = G.me >= 0 ? G.pl[G.me] : nobody;
        float zt = (in.down[K_MOUSE2] && controlMe) ? 1.0f : 0.0f;
        zoom += (zt - zoom) * (1.0f - expf(-dt * 14.0f));
        View view;
        int chase = follow;
        if (mode == MODE_ATTRACT && follow < 0 && !havePos && G.nPl > 0) {
            // behind the menu: a chase camera that hops between bots
            attractT += dt;
            if (attractT > 9.0f || !G.pl[attractFollow].active) {
                attractT = 0;
                attractFollow = (attractFollow + 1) % G.nPl;
            }
            chase = attractFollow;
        }
        if (spectate && chase >= 0 && chase < G.nPl && G.pl[chase].active) {
            const Player &f = G.pl[chase];
            float back = follow >= 0 ? 9.0f : 3.2f;
            view.pos = wrap(f.pos - qfwd(f.rot) * back + qup(f.rot) * (back * 0.35f) + qright(f.rot) * 1.6f);
            view.rot = qlook(nearest_delta(view.pos, f.pos), qup(f.rot));
            view.fovX = (follow >= 0 ? 100 : 80) * PI / 180;
            if (eyeView) {  // screenshot helper: face the player
                view.pos = wrap(f.pos + qfwd(f.rot) * 4.5f + qright(f.rot) * 1.2f);
                view.rot = qlook(nearest_delta(view.pos, f.pos), qup(f.rot));
                view.fovX = 70 * PI / 180;
            }
        } else if (spectate) view = specView;
        else {
            view.pos = mode == MODE_ONLINE && me.alive ? wrap(me.pos + me.vel * client_pending_dt()) : me.pos;
            view.rot = me.rot;
            float base = g_set.fov * PI / 180, zoomed = 50.0f * PI / 180;
            view.fovX = lerpf(base, zoomed, zoom);
        }

        int rw, rh;
        float sc = scale > 0 ? scale : qscale[g_set.quality];
        vkr_render_size(sc, &rw, &rh);
        if (psxK) { rw = 640; rh = 360; }
        S.style[0] = psxK ? 1 : 0;
        build_scene(view, rw, rh, ow > 0 ? ow : 1, oh > 0 ? oh : 1, g_set.quality, menuOpen ? 1.0f : 0.0f);

        // ---- HUD ----
        S.hud[0] = s_cols; S.hud[1] = s_rows; S.hud[2] = gs;
        bool hudOn = !spectate && !menuOpen;
        S.hudcol[0] = hudOn ? clampf(1.0f - me.reload / RAIL_COOLDOWN, 0, 1) : -1.0f;
        S.hudcol[1] = 0;
        S.hudcol[2] = hudOn ? G.hitMarker : 0.0f;
        S.hudcol[3] = (!spectate && !me.alive) ? 1.0f : 0.0f;
        char buf[128];
        if (hudOn) {
            int leader = -1;
            for (int i = 0; i < G.nPl; i++)
                if (i != G.me && G.pl[i].active && (leader < 0 || G.pl[i].frags > G.pl[leader].frags)) leader = i;
            snprintf(buf, sizeof(buf), "FRAGS %d", me.frags);
            hud_right(1, buf, true);
            if (leader >= 0) {
                snprintf(buf, sizeof(buf), "BEST %s %d", G.pl[leader].name, G.pl[leader].frags);
                hud_right(2, buf);
            }
            snprintf(buf, sizeof(buf), "LIMIT %d", FRAG_LIMIT);
            hud_right(3, buf);
            snprintf(buf, sizeof(buf), "BOOST %s", me.boostCd <= 0 ? "READY" : "...");
            hud_put(1, s_rows - 2, buf, me.boostCd <= 0);
            if (!me.alive && mode != MODE_ATTRACT) {
                hud_center(s_rows / 2 - 4, "YOU WERE RAILED", true);
                hud_center(s_rows / 2 + 4, me.respawn > 0 ? "RESPAWNING..." : "CLICK TO RESPAWN");
            }
            if (!g_plat.captured) hud_center(s_rows / 2 + 6, "CLICK TO PLAY   (ESC FOR THE MENU)", true);
        }
        int row = 1;
        if (showFps) {
            snprintf(buf, sizeof(buf), "%3.0f FPS  %dx%d", fps, rw, rh);
            hud_put(1, row++, buf);
        }
        if (!menuOpen) {
            for (int i = 0; i < 6; i++)
                if (G.kills[i].text[0] && G.kills[i].age < 5.0f) hud_put(1, row++ + 1, G.kills[i].text);
            if (G.matchOver > 0) {
                snprintf(buf, sizeof(buf), "%s WINS THE MATCH", G.winner);
                hud_center(s_rows / 2 - 6, buf, true);
            }
            if (toast > 0) hud_center(s_rows - 4, toastText, true);
        }
        if (mode == MODE_ONLINE && !menuOpen) {
            ClientState cs = client_state();
            if (cs == CL_CONNECTING) hud_center(s_rows / 2 - 2, "CONNECTING...", true);
            if (cs == CL_FULL) hud_center(s_rows / 2 - 2, "SERVER IS FULL (ESC FOR THE MENU)", true);
            if (cs == CL_LOST) hud_center(s_rows / 2 - 2, "CONNECTION LOST (ESC FOR THE MENU)", true);
        }
        if (!menuOpen && !spectate && (in.down[K_TAB] || G.matchOver > 0)) {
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
        if (!menuOpen && (spectate || helpT > 6)) {
            snprintf(buf, sizeof(buf), "%s  -  %s", map_name(G.map), map_shape(G.map));
            hud_center(1, buf, true);
        }
        if (helpT > 0 && hudOn) {
            const char *help[] = {"WASD MOVE   SPACE/CTRL UP/DOWN   Q/E ROLL   SHIFT BOOST",
                                  "LMB FIRE   RMB ZOOM   TAB SCORES   ESC MENU   F2 QUALITY   F3 TRAILS",
                                  "THE ROOM WRAPS: SHOOT THE COPIES, THE RAIL FOLLOWS THROUGH THE WALLS"};
            for (int i = 0; i < 3; i++) hud_center(s_rows - 9 + i, help[i], i == 2);
        }

        bool doShot = shot && totalFrames >= frames;
        int draw[5] = {S.vis[0], S.vis[1], S.vis[2], S.vis[3], g_nearImgs};
        vkr_frame(&S, sizeof(S), sc, draw, doShot ? shot : NULL);
        // don't hog the GPU while in the background
        if (!offscreen && !g_plat.focused) plat_sleep_ms(25);
        totalFrames++;
        if (doShot) { printf("saved %s\n", shot); break; }

        fpsFrames++;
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
    if (connected) client_stop();
    if (!offscreen) settings_save();  // test runs never touch the player's settings
    audio_shutdown();
    vkr_shutdown();
    plat_shutdown();
    return 0;
}
