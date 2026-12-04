// Potark gameplay.
#include "game.h"
#include <string.h>
#include <stdio.h>

Game G;

static const float ACCEL = 95.0f;
static const float DRAG = 3.2f;        // terminal speed ~ ACCEL/DRAG
static const float BOOST = 34.0f;
static const float BOOST_CD = 1.6f;
static const float ROLL_RATE = 2.2f;
static const float RESPAWN_T = 2.0f;
static const float TRAIL_LIFE = 0.75f;

static const char *BOT_NAMES[] = {"Vesper", "Quill", "Marrow", "Tallis", "Ember", "Jinx", "Corvid", "Halcyon", "Rook", "Sable", "Wren"};
static const v3 PCOLS[] = {{0.20f, 0.85f, 1.00f}, {1.00f, 0.35f, 0.25f}, {0.45f, 1.00f, 0.35f}, {1.00f, 0.80f, 0.20f},
                           {0.85f, 0.40f, 1.00f}, {1.00f, 0.50f, 0.80f}, {0.30f, 1.00f, 0.85f}, {1.00f, 0.60f, 0.20f},
                           {0.60f, 0.70f, 1.00f}, {0.90f, 1.00f, 0.50f}, {1.00f, 1.00f, 1.00f}, {0.60f, 0.30f, 0.20f}};

// ---------------- spatial grid ----------------
// The fundamental cell of the lattice, in lattice coordinates u in [0,1)^3, is split into GN^3 sub-cells.
// Each sub-cell lists (as bitmasks) the spheres, boxes and room-edge beams that overlap it, with their
// lattice images already folded in. Rays walk this grid with a DDA in lattice coordinates; the sub-cell
// index is taken modulo GN, so the walk wraps through the room's faces by itself. The renderer uses
// the very same grid (main.cpp uploads it).
// Marks the sub-cells overlapping an object. The lattice-space bounding box is only a candidate range:
// each candidate sub-cell is kept only if its centre lies within reach (object distance + the sub-cell's
// circumradius), which matters a lot for skewed lattices where those boxes get fat.
// dist(p) = distance from point p (world, unwrapped) to the object at its image near c.
template <class Dist>
static void grid_insert(v3 c, v3 half, int word, uint32_t bit, Dist dist) {
    static float subR = -1;
    static v3 lastB0;
    if (subR < 0 || len2(lastB0 - LAT.b[0]) > 1e-6f) {
        subR = 0;
        for (int k = 0; k < 4; k++)
            subR = maxf(subR, len(lat_p(v3(k & 1 ? 0.5f : -0.5f, k & 2 ? 0.5f : -0.5f, 0.5f) / (float)GN)));
        lastB0 = LAT.b[0];
    }
    v3 uc = lat_u(c);
    int a0[3], a1[3];
    for (int i = 0; i < 3; i++) {
        float e = fabsf(LAT.inv[i].x) * half.x + fabsf(LAT.inv[i].y) * half.y + fabsf(LAT.inv[i].z) * half.z;
        a0[i] = (int)floorf((uc[i] - e) * GN);
        a1[i] = (int)floorf((uc[i] + e) * GN);
        if (a1[i] - a0[i] >= GN) a1[i] = a0[i] + GN - 1;
    }
    for (int z = a0[2]; z <= a1[2]; z++)
        for (int y = a0[1]; y <= a1[1]; y++)
            for (int x = a0[0]; x <= a1[0]; x++) {
                v3 sc = lat_p(v3((x + 0.5f) / GN, (y + 0.5f) / GN, (z + 0.5f) / GN));
                if (dist(sc) > subR) continue;
                G.grid[((z & (GN - 1)) * GN + (y & (GN - 1))) * GN + (x & (GN - 1))][word] |= bit;
            }
}

void game_build_spatial() {
    int n = 0;
    auto add = [&](v3 c, float r, float hitR, v3 col, int mat, int player) {
        if (n >= MAXS) return;
        SphRef &s = G.sph[n++];
        s.c = c; s.r = r; s.hitR = hitR; s.col = col; s.mat = mat; s.player = player;
    };
    for (int i = 0; i < G.nStatic; i++) add(G.statics[i].c, G.statics[i].r, G.statics[i].r, G.statics[i].col, G.statics[i].mat, -1);
    for (int i = 0; i < G.nMovers; i++) add(G.movers[i].c, G.movers[i].r, G.movers[i].r, G.movers[i].col, G.movers[i].mat, -1);
    for (int i = 0; i < G.nPl; i++) {
        const Player &p = G.pl[i];
        if (p.active && p.alive) add(p.pos, PLAYER_R + 0.15f, PLAYER_R, p.col, MAT_PLAYER, i);
    }
    G.nsph = n;
    memset(G.grid, 0, sizeof(G.grid));
    for (int i = 0; i < n; i++) {
        // players get slack so the grid stays valid while they move between rebuilds
        float r = G.sph[i].r + (G.sph[i].player >= 0 ? 1.0f : 0.01f);
        v3 sc = G.sph[i].c;
        grid_insert(sc, v3(r), i >> 5, 1u << (i & 31), [&](v3 p) { return len(p - sc) - r; });
    }
    for (int i = 0; i < G.nBoxes; i++) {
        const BoxObj &b = G.boxes[i];
        grid_insert(b.c, b.h + v3(0.01f), 2, 1u << i, [&](v3 p) {
            v3 d = p - b.c;
            v3 q(maxf(fabsf(d.x) - b.h.x, 0), maxf(fabsf(d.y) - b.h.y, 0), maxf(fabsf(d.z) - b.h.z, 0));
            return len(q) - 0.01f;
        });
    }
    for (int i = 0; i < G.nseg; i++) {
        v3 a = G.segA[i], b = G.segB[i];
        v3 mid = (a + b) * 0.5f, h = v3(fabsf(b.x - a.x), fabsf(b.y - a.y), fabsf(b.z - a.z)) * 0.5f + v3(LATTICE_R + 0.01f);
// beams are voxelised along their length: only the sub-cells the tube actually passes through
        (void)mid; (void)h;
        int n = (int)ceilf(len(b - a) / 0.4f) + 1;
        const float r = LATTICE_R + 0.3f;
        for (int k = 0; k <= n; k++) {
            v3 u = lat_u(lerp(a, b, (float)k / n));
            int lo[3], hi[3];
            for (int ax = 0; ax < 3; ax++) {
                float e = (fabsf(LAT.inv[ax].x) + fabsf(LAT.inv[ax].y) + fabsf(LAT.inv[ax].z)) * r;
                lo[ax] = (int)floorf((u[ax] - e) * GN);
                hi[ax] = (int)floorf((u[ax] + e) * GN);
            }
            for (int z = lo[2]; z <= hi[2]; z++)
                for (int y = lo[1]; y <= hi[1]; y++)
                    for (int x = lo[0]; x <= hi[0]; x++)
                        G.grid[((z & (GN - 1)) * GN + (y & (GN - 1))) * GN + (x & (GN - 1))][3 + (i >> 5)] |= 1u << (i & 31);
        }
    }
}

// ---------------- ray casting (mirror of the shader) ----------------
static float ray_sphere(v3 ro, v3 rd, v3 c, float r) {
    v3 oc = ro - c;
    float b = dot(oc, rd), cc = dot(oc, oc) - r * r, h = b * b - cc;
    if (h < 0) return -1;
    return -b - sqrtf(h);
}
static float ray_box(v3 ro, v3 rd, v3 c, v3 hs, v3 &n) {
    v3 t1, t2;
    for (int a = 0; a < 3; a++) {
        float inv = fabsf(rd[a]) > 1e-9f ? 1.0f / rd[a] : 1e9f;
        float o = ro[a] - c[a];
        float k = fabsf(inv) * hs[a];
        t1[a] = -inv * o - k;
        t2[a] = -inv * o + k;
    }
    float tn = maxf(maxf(t1.x, t1.y), t1.z), tf = minf(minf(t2.x, t2.y), t2.z);
    if (tn > tf || tf < 0) return -1;
    int ax = (t1.x >= t1.y && t1.x >= t1.z) ? 0 : (t1.y >= t1.z ? 1 : 2);
    n = v3();
    n[ax] = rd[ax] > 0 ? -1.0f : 1.0f;
    return tn;
}
static float ray_capsule(v3 ro, v3 rd, v3 pa, v3 pb, float r, v3 &n) {
    v3 ba = pb - pa, oa = ro - pa;
    float baba = dot(ba, ba), bard = dot(ba, rd), baoa = dot(ba, oa), rdoa = dot(rd, oa), oaoa = dot(oa, oa);
    float a = baba - bard * bard, b = baba * rdoa - baoa * bard, c = baba * oaoa - baoa * baoa - r * r * baba;
    float h = b * b - a * c;
    if (h < 0) return -1;
    float t = (-b - sqrtf(h)) / a;
    float y = baoa + t * bard;
    if (y > 0 && y < baba) { n = (oa + rd * t - ba * (y / baba)) / r; return t; }
    v3 oc = y <= 0 ? oa : ro - pb;
    b = dot(rd, oc);
    c = dot(oc, oc) - r * r;
    h = b * b - c;
    if (h > 0) { t = -b - sqrtf(h); n = (oc + rd * t) / r; return t; }
    return -1;
}

static inline v3 image_off(v3 usc, v3 objc) {
    v3 k = usc - lat_u(objc);
    return lat_p(v3(floorf(k.x + 0.5f), floorf(k.y + 0.5f), floorf(k.z + 0.5f)));
}

// Rail rule: the ray continues through the room's faces into the neighbouring copies (re-entering
// through the opposite face with the same direction), all within this call. It stops on a player, on
// solid geometry, or once it has travelled the visible tiling range: nothing beyond it is drawn, so
// nothing there could have been aimed at. crossings = how many rooms away the hit copy was.
RayHit game_raycast(v3 o, v3 d, float maxDist, int ignore, bool players) {
    RayHit r = {};
    r.player = -1;
    d = norm(d);
    o = wrap(o);
    v3 uo = lat_u(o), ud = lat_u(d);
    int cell[3], stp[3];
    float tMax[3], tDelta[3];
    for (int a = 0; a < 3; a++) {
        cell[a] = (int)floorf(uo[a] * GN);
        stp[a] = ud[a] > 0 ? 1 : (ud[a] < 0 ? -1 : 0);
        if (stp[a] == 0) { tMax[a] = tDelta[a] = 1e30f; continue; }
        float bnd = (float)(cell[a] + (stp[a] > 0 ? 1 : 0)) / GN;
        tMax[a] = (bnd - uo[a]) / ud[a];
        tDelta[a] = fabsf(1.0f / (GN * ud[a]));
    }
    float best = 1e30f;
    v3 bestN, bestOff;
    int who = -1;
    for (int it = 0; it < 2000; it++) {
        float tExit = minf(minf(tMax[0], tMax[1]), tMax[2]);
        float tLim = minf(tExit, maxDist);
        const uint32_t *m = G.grid[((cell[2] & (GN - 1)) * GN + (cell[1] & (GN - 1))) * GN + (cell[0] & (GN - 1))];
        v3 usc((cell[0] + 0.5f) / GN, (cell[1] + 0.5f) / GN, (cell[2] + 0.5f) / GN);
        for (int w = 0; w < 2; w++)
            for (uint32_t bits = m[w]; bits; bits &= bits - 1) {
                int i = w * 32 + __builtin_ctz(bits);
                const SphRef &s = G.sph[i];
                if (s.player >= 0 && (!players || s.player == ignore)) continue;
                v3 off = image_off(usc, s.c);
                float t = ray_sphere(o, d, s.c + off, s.hitR);
                if (t > 1e-4f && t < best && t <= tLim + 1e-3f) {
                    best = t; who = s.player; bestOff = off;
                    bestN = norm(o + d * t - s.c - off);
                }
            }
        for (uint32_t bits = m[2]; bits; bits &= bits - 1) {
            int i = __builtin_ctz(bits);
            v3 off = image_off(usc, G.boxes[i].c), n;
            float t = ray_box(o, d, G.boxes[i].c + off, G.boxes[i].h, n);
            if (t > 1e-4f && t < best && t <= tLim + 1e-3f) { best = t; who = -1; bestN = n; bestOff = off; }
        }
        for (int w = 0; w < 5; w++)
            for (uint32_t bits = m[3 + w]; bits; bits &= bits - 1) {
                int i = w * 32 + __builtin_ctz(bits);
                v3 mid = (G.segA[i] + G.segB[i]) * 0.5f;
                v3 off = image_off(usc, mid), n;
                float t = ray_capsule(o, d, G.segA[i] + off, G.segB[i] + off, LATTICE_R, n);
                if (t > 1e-4f && t < best && t <= tLim + 1e-3f) { best = t; who = -1; bestN = n; bestOff = off; }
            }
        if (best < 1e29f) break;
        if (tExit >= maxDist) break;
        int ax = (tMax[0] < tMax[1] && tMax[0] < tMax[2]) ? 0 : (tMax[1] < tMax[2] ? 1 : 2);
        cell[ax] += stp[ax];
        tMax[ax] += tDelta[ax];
    }
    if (best < 1e29f) {
        r.hit = true;
        r.dist = best;
        r.pos = wrap(o + d * best);
        r.n = bestN;
        r.player = who;
        v3 k = lat_u(bestOff);
        r.crossings = (int)(fabsf(roundf(k.x)) + fabsf(roundf(k.y)) + fabsf(roundf(k.z)));
        return r;
    }
    r.dist = maxDist;
    r.pos = wrap(o + d * maxDist);
    return r;
}

// ---------------- collision ----------------
static v3 seg_closest(v3 a, v3 b, v3 p) {
    v3 ab = b - a;
    float t = clampf(dot(p - a, ab) / maxf(dot(ab, ab), 1e-9f), 0, 1);
    return a + ab * t;
}

// Pushes a sphere at p out of all solid geometry (every image of it).
static v3 resolve(v3 &p, float R, v3 &vel) {
    v3 pushTotal;
    for (int iter = 0; iter < 3; iter++) {
        bool any = false;
        auto push = [&](v3 n, float depth) {
            p += n * depth;
            float vn = dot(vel, n);
            if (vn < 0) vel -= n * (vn * 1.3f);
            pushTotal += n;
            any = true;
        };
        for (int i = 0; i < G.nStatic + G.nMovers; i++) {
            const SphereObj &s = i < G.nStatic ? G.statics[i] : G.movers[i - G.nStatic];
            v3 d = nearest_delta(s.c, p);
            float l = len(d), m = s.r + R;
            if (l < m) push(l > 1e-5f ? d / l : v3(0, 1, 0), m - l);
        }
        for (int i = 0; i < G.nBoxes; i++) {
            const BoxObj &b = G.boxes[i];
            v3 d = nearest_delta(b.c, p);
            v3 q(clampf(d.x, -b.h.x, b.h.x), clampf(d.y, -b.h.y, b.h.y), clampf(d.z, -b.h.z, b.h.z));
            v3 diff = d - q;
            float l = len(diff);
            if (l > 1e-5f) {
                if (l < R) push(diff / l, R - l);
            } else {
                int ax = 0;
                float bestPen = 1e9f;
                for (int a = 0; a < 3; a++) {
                    float pen = b.h[a] - fabsf(d[a]);
                    if (pen < bestPen) { bestPen = pen; ax = a; }
                }
                v3 n;
                n[ax] = d[ax] >= 0 ? 1.0f : -1.0f;
                push(n, bestPen + R);
            }
        }
        for (int i = 0; i < G.nseg; i++) {
            v3 mid = (G.segA[i] + G.segB[i]) * 0.5f;
            v3 d = nearest_delta(mid, p);
            v3 c = seg_closest(G.segA[i] - mid, G.segB[i] - mid, d);
            v3 diff = d - c;
            float l = len(diff), m = R + LATTICE_R;
            if (l < m) push(l > 1e-5f ? diff / l : v3(1, 0, 0), m - l);
        }
        p = wrap(p);
        if (!any) break;
    }
    return pushTotal;
}

static float clearance(v3 p) {
    float best = 1e9f;
    for (int i = 0; i < G.nStatic + G.nMovers; i++) {
        const SphereObj &s = i < G.nStatic ? G.statics[i] : G.movers[i - G.nStatic];
        best = minf(best, len(nearest_delta(s.c, p)) - s.r);
    }
    for (int i = 0; i < G.nBoxes; i++) {
        const BoxObj &b = G.boxes[i];
        v3 d = nearest_delta(b.c, p);
        v3 q(maxf(fabsf(d.x) - b.h.x, 0), maxf(fabsf(d.y) - b.h.y, 0), maxf(fabsf(d.z) - b.h.z, 0));
        best = minf(best, len(q));
    }
    for (int i = 0; i < G.nseg; i++) {
        v3 mid = (G.segA[i] + G.segB[i]) * 0.5f;
        v3 d = nearest_delta(mid, p);
        best = minf(best, len(d - seg_closest(G.segA[i] - mid, G.segB[i] - mid, d)) - LATTICE_R);
    }
    return best;
}

// ---------------- players ----------------
void game_spawn(int i) {
    Player &p = G.pl[i];
    v3 bestPos(32, 50, 32);
    float bestScore = -1e9f;
    for (int tries = 0; tries < 60; tries++) {
        v3 c = wrap(lat_p(v3(G.rng.f(), G.rng.f(), G.rng.f())));
        if (clearance(c) < PLAYER_R + 3.0f) continue;
        float md = 1e9f;
        for (int j = 0; j < G.nPl; j++)
            if (j != i && G.pl[j].active && G.pl[j].alive) md = minf(md, len(nearest_delta(c, G.pl[j].pos)));
        float score = minf(md, 40.0f) + G.rng.f() * 4;
        if (score > bestScore) { bestScore = score; bestPos = c; }
    }
    p.pos = bestPos;
    p.vel = v3();
    p.rot = qlook(nearest_delta(bestPos, v3(32, 32, 32)) + G.rng.unit() * 10.0f, G.rng.unit());
    p.alive = true;
    p.reload = 0.4f;
    p.boostCd = 0;
    p.spawnGlow = 1.0f;
    p.target = -1;
    p.react = 0.6f;
    p.spawnCount++;
    if (i == G.me) audio_play(SFX_SPAWN, 0.6f, 0);
}

static void setup_bot(int i, float skill) {
    Player &p = G.pl[i];
    p.active = true;
    p.bot = true;
    p.remote = false;
    snprintf(p.name, sizeof(p.name), "%s", BOT_NAMES[(i + 10) % 11]);
    p.skill = clampf(skill + G.rng.range(-0.15f, 0.15f), 0.05f, 1.0f);
}

void game_init(int bots, float skill, bool withLocalPlayer, int map) {
    memset(&G, 0, sizeof(G));
    G.rng = Rng(0x5eed1234u);
    G.trailsOn = true;
    G.defaultBots = bots;
    map_build(map);
    map_update_movers(0);
    int humans = withLocalPlayer ? 1 : 0;
    if (bots > MAXP - humans) bots = MAXP - humans;
    G.nPl = bots + humans;
    G.me = withLocalPlayer ? 0 : -1;
    for (int i = 0; i < G.nPl; i++) {
        Player &p = G.pl[i];
        p.col = PCOLS[i % 12];
        if (i == G.me) {
            p.active = true;
            snprintf(p.name, sizeof(p.name), "You");
        } else setup_bot(i, skill);
        game_spawn(i);
    }
    game_build_spatial();
}

void game_set_map(int map) {
    map_build(map);
    map_update_movers(G.time);
    for (int i = 0; i < MAXT; i++) G.trails[i].length = 0;
    for (int i = 0; i < MAXF; i++) G.flashes[i].life = 0;
    if (!G.isClient)
        for (int i = 0; i < G.nPl; i++)
            if (G.pl[i].active) game_spawn(i);
    game_build_spatial();
}

int game_take_slot(const char *name) {
    int slot = -1;
    for (int i = 0; i < MAXP && slot < 0; i++)
        if (!G.pl[i].active) slot = i;
    for (int i = G.nPl - 1; i >= 0 && slot < 0; i--)
        if (G.pl[i].active && G.pl[i].bot) slot = i;
    if (slot < 0) return -1;
    Player &p = G.pl[slot];
    memset(&p, 0, sizeof(p));
    p.active = true;
    p.remote = true;
    p.col = PCOLS[slot % 12];
    snprintf(p.name, sizeof(p.name), "%s", name[0] ? name : "Player");
    if (slot >= G.nPl) G.nPl = slot + 1;
    game_spawn(slot);
    return slot;
}

void game_release_slot(int i) {
    Player &p = G.pl[i];
    int humans = 0, bots = 0;
    for (int j = 0; j < G.nPl; j++)
        if (j != i && G.pl[j].active) (G.pl[j].bot ? bots : humans)++;
    memset(&p, 0, sizeof(p));
    p.col = PCOLS[i % 12];
    if (bots < G.defaultBots) {
        setup_bot(i, 0.5f);
        game_spawn(i);
    }
}

void game_message(const char *t);
static void add_kill_msg(const char *t) { game_message(t); }
void game_message(const char *t) {
    for (int i = 5; i > 0; i--) G.kills[i] = G.kills[i - 1];
    snprintf(G.kills[0].text, sizeof(G.kills[0].text), "%s", t);
    G.kills[0].age = 0;
}

static void add_flash(v3 p, float r, v3 col, float life) {
    int slot = 0;
    float oldest = -1;
    for (int i = 0; i < MAXF; i++) {
        if (G.flashes[i].life <= 0) { slot = i; break; }
        float a = G.flashes[i].age / G.flashes[i].life;
        if (a > oldest) { oldest = a; slot = i; }
    }
    Flash &f = G.flashes[slot];
    f.pos = p; f.r = r; f.col = col; f.age = 0; f.life = life;
}

static void sound_at(Sfx s, v3 where, float vol) {
    if (G.me < 0) return;
    const Player &me = G.pl[G.me];
    v3 d = nearest_delta(me.pos, where);
    float dist = len(d);
    float pan = dist > 0.1f ? dot(d / dist, qright(me.rot)) : 0;
    audio_play(s, vol / (1.0f + dist * 0.04f), pan);
}

// Cosmetic side of a rail: trail, impact flash, kill feed and sounds. Runs everywhere except the server.
void game_shot_visual(const ShotEvent &e, bool trail) {
    if (G.isServer) return;
    const Player &p = G.pl[e.shooter];
    if (trail) {
        int slot = 0;
        float oldest = -1;
        for (int k = 0; k < MAXT; k++) {
            if (G.trails[k].age >= TRAIL_LIFE || G.trails[k].length <= 0) { slot = k; break; }
            if (G.trails[k].age > oldest) { oldest = G.trails[k].age; slot = k; }
        }
        Trail &t = G.trails[slot];
        t.origin = e.origin;
        t.dir = e.dir;
        t.length = e.length;
        t.age = 0;
        t.col = p.col;
        t.shooter = e.shooter;
        sound_at(SFX_RAIL, e.origin, e.shooter == G.me ? 0.9f : 0.8f);
    }
    v3 end = wrap(e.origin + e.dir * e.length);
    if (e.victim < 0) {
        if (e.length < G.maxDist - 5) add_flash(end, 0.9f, p.col, 0.35f);
        return;
    }
    const Player &v = G.pl[e.victim];
    add_flash(end, 3.0f, v.col, 0.9f);
    char buf[64];
    if (e.crossings > 0) snprintf(buf, sizeof(buf), "%s railed %s  (x%d wrap)", p.name, v.name, e.crossings);
    else snprintf(buf, sizeof(buf), "%s railed %s", p.name, v.name);
    add_kill_msg(buf);
    if (e.shooter == G.me) { G.hitMarker = 1.0f; audio_play(SFX_KILL, 0.8f, 0); }
    if (e.victim == G.me) audio_play(SFX_DIE, 0.9f, 0);
    else sound_at(SFX_HIT_GEOM, end, 0.7f);
}

// Authoritative rail (single player and server). On the server, other players are rewound to the
// tick the shooter was looking at, so what a client hit on screen is what counts.
static void fire(int i) {
    Player &p = G.pl[i];
    p.reload = RAIL_COOLDOWN;
    v3 d = qfwd(p.rot);
    v3 saved[MAXP];
    bool savedAlive[MAXP];
    bool rewind = G.isServer && p.remote && G.tick > 0;
    if (rewind) {
        uint32_t vt = p.viewTick;
        if (vt > G.tick) vt = G.tick;
        if (G.tick - vt > 30) vt = G.tick - 30;
        if (G.tick - vt >= HIST) vt = G.tick - (HIST - 1);
        for (int j = 0; j < G.nPl; j++) {
            saved[j] = G.pl[j].pos;
            savedAlive[j] = G.pl[j].alive;
            if (j == i) continue;
            G.pl[j].pos = G.histPos[vt % HIST][j];
            // a player who died since that tick cannot be hit again; one who spawned since cannot either
            G.pl[j].alive = G.pl[j].alive && G.histAlive[vt % HIST][j];
        }
    }
    game_build_spatial();
    RayHit h = game_raycast(p.pos, d, G.maxDist, i, true);
    if (rewind) {
        for (int j = 0; j < G.nPl; j++) { G.pl[j].pos = saved[j]; G.pl[j].alive = savedAlive[j]; }
        game_build_spatial();
    }

    ShotEvent e;
    e.id = ++G.nextEvent;
    e.shooter = (int8_t)i;
    e.victim = (int8_t)(h.hit ? h.player : -1);
    e.crossings = (uint8_t)(h.crossings > 255 ? 255 : h.crossings);
    e.origin = wrap(p.pos + d * (PLAYER_R + 0.2f));
    e.dir = d;
    e.length = maxf(h.dist - PLAYER_R - 0.2f, 0.0f);
    G.events[e.id % MAXEV] = e;
    if (h.hit && h.player >= 0) {
        Player &v = G.pl[h.player];
        v.alive = false;
        v.respawn = RESPAWN_T;
        v.deaths++;
        p.frags++;
        if (p.frags >= FRAG_LIMIT && G.matchOver <= 0) {
            G.matchOver = 6.0f;
            snprintf(G.winner, sizeof(G.winner), "%s", p.name);
        }
    }
    game_shot_visual(e, true);
}

static void move_player(Player &p, v3 wish, float dt, bool boost) {
    if (len2(wish) > 1) wish = norm(wish);
    p.vel += wish * (ACCEL * dt);
    if (boost && p.boostCd <= 0) {
        v3 bd = len2(wish) > 0.01f ? norm(wish) : qfwd(p.rot);
        p.vel += bd * BOOST;
        p.boostCd = BOOST_CD;
        sound_at(SFX_BOOST, p.pos, 0.5f);
    }
    p.vel *= expf(-DRAG * dt);
    // sub-steps keep fast players from tunnelling through the thin lattice beams
    float sp = len(p.vel) * dt;
    int steps = 1 + (int)(sp / 0.5f);
    for (int s = 0; s < steps; s++) {
        p.pos = wrap(p.pos + p.vel * (dt / steps));
        resolve(p.pos, PLAYER_R, p.vel);
    }
}

// Finds the closest image of player j (through the lattice copies) that bot i can actually see.
static bool find_visible_image(int i, int j, v3 &off) {
    const Player &b = G.pl[i];
    v3 nd = nearest_delta(b.pos, G.pl[j].pos);
    float best = 1e9f;
    bool ok = false;
    for (int z = -1; z <= 1; z++)
        for (int y = -1; y <= 1; y++)
            for (int x = -1; x <= 1; x++) {
                v3 k = lat_p(v3((float)x, (float)y, (float)z));
                v3 d = nd + k;
                float l = len(d);
                if (l > G.maxDist * 0.35f || l >= best) continue;
                RayHit h = game_raycast(b.pos, d, l + 2, i, true);
                if (h.player == j) { best = l; off = k; ok = true; }
            }
    return ok;
}

static void bot_think(int i, float dt) {
    Player &b = G.pl[i];
    b.think -= dt;
    b.strafeT -= dt;
    b.react -= dt;
    if (b.target >= 0 && !G.pl[b.target].alive) b.target = -1;
    if (b.think <= 0) {
        b.think = 0.2f + G.rng.f() * 0.15f;
        int best = -1;
        float bd = 1e9f, cur = 1e9f;
        for (int j = 0; j < G.nPl; j++) {
            if (j == i || !G.pl[j].active || !G.pl[j].alive) continue;
            float l = len(nearest_delta(b.pos, G.pl[j].pos));
            if (j == b.target) { l *= 0.7f; cur = l; }  // stick with the current target
            if (l < bd) { bd = l; best = j; }
        }
        (void)cur;
        if (best != b.target) b.react = lerpf(0.6f, 0.2f, b.skill) + G.rng.f() * 0.15f;
        b.target = best;
        b.los = best >= 0 && find_visible_image(i, best, b.imageOff);
        b.aimErr = G.rng.unit() * (0.05f * (1.2f - b.skill));
    }
    if (b.strafeT <= 0) {
        b.strafeT = 0.8f + G.rng.f() * 1.6f;
        b.strafe = G.rng.unit();
    }
    v3 wish = b.strafe * 0.8f;
    v3 aimDir = qfwd(b.rot);
    if (b.target >= 0) {
        v3 nd = nearest_delta(b.pos, G.pl[b.target].pos);
        float dist = len(nd);
        v3 dn = nd / maxf(dist, 1e-3f);
        if (dist > 26) wish += dn;
        else if (dist < 12) wish -= dn;
        v3 ad = b.los ? nd + b.imageOff : nd;
        aimDir = norm(norm(ad) + b.aimErr);
    }
    // feel ahead and steer off obstacles
    v3 look = len2(b.vel) > 1 ? norm(b.vel) : norm(wish + v3(0.001f, 0, 0));
    RayHit ah = game_raycast(b.pos, look, 9, i, false);
    if (ah.hit) wish += ah.n * 1.6f;
    // turn towards the aim direction with a skill-limited rate
    quat want = qlook(aimDir, qup(b.rot));
    float rate = lerpf(4.0f, 11.0f, b.skill);
    b.rot = qnorm(qslerp(b.rot, want, 1.0f - expf(-rate * dt)));
    bool boost = (G.rng.f() < dt * 0.2f) || (ah.hit && ah.dist < 3);
    move_player(b, wish, dt, boost);
    if (b.target >= 0 && b.los && b.reload <= 0 && b.react <= 0 && G.matchOver <= 0) {
        if (dot(qfwd(b.rot), aimDir) > cosf(0.03f)) fire(i);
    }
}

void game_record_history() {
    for (int j = 0; j < MAXP; j++) {
        G.histPos[G.tick % HIST][j] = G.pl[j].pos;
        G.histAlive[G.tick % HIST][j] = G.pl[j].active && G.pl[j].alive;
    }
}

// Applies one command of a human player: movement, boost and fire.
void player_cmd(int i, const PlayerCmd &c) {
    Player &p = G.pl[i];
    p.rot = qnorm(c.rot);
    if (!p.alive) {
        if (!G.isClient && p.respawn <= 0 && (c.buttons & (BTN_FIRE | BTN_UP))) game_spawn(i);
        return;
    }
    float dt = clampf(c.dt, 0.0f, 0.05f);
    uint8_t b = c.buttons;
    v3 wish = qright(p.rot) * ((b & BTN_RIGHT ? 1.0f : 0) - (b & BTN_LEFT ? 1.0f : 0)) +
              qup(p.rot) * ((b & BTN_UP ? 1.0f : 0) - (b & BTN_DOWN ? 1.0f : 0)) +
              qfwd(p.rot) * ((b & BTN_FWD ? 1.0f : 0) - (b & BTN_BACK ? 1.0f : 0));
    move_player(p, wish, dt, (b & BTN_BOOST) != 0);
    if ((b & BTN_FIRE) && p.reload <= 0 && G.matchOver <= 0) {
        if (G.isClient) {
            // predicted: draw our own trail at once; the server decides what it hit
            p.reload = RAIL_COOLDOWN;
            v3 d = qfwd(p.rot);
            game_build_spatial();
            RayHit h = game_raycast(p.pos, d, G.maxDist, i, false);
            ShotEvent e = {};
            e.shooter = (int8_t)i;
            e.victim = -1;
            e.origin = wrap(p.pos + d * (PLAYER_R + 0.2f));
            e.dir = d;
            e.length = maxf(h.dist - PLAYER_R - 0.2f, 0.0f);
            game_shot_visual(e, true);
        } else fire(i);
    }
}

PlayerCmd make_cmd(const Input &in, quat &rot, float dt, float sens, uint32_t seq) {
    quat q = rot;
    q = q * qaxis(v3(0, 1, 0), -in.mdx * sens);
    q = q * qaxis(v3(1, 0, 0), -in.mdy * sens);
    float roll = (in.down[K_E] ? 1.0f : 0) - (in.down[K_Q] ? 1.0f : 0);
    q = q * qaxis(v3(0, 0, 1), -roll * ROLL_RATE * dt);
    rot = qnorm(q);
    PlayerCmd c;
    c.seq = seq;
    c.dt = dt;
    c.rot = rot;
    uint8_t b = 0;
    if (in.down[K_W]) b |= BTN_FWD;
    if (in.down[K_S]) b |= BTN_BACK;
    if (in.down[K_A]) b |= BTN_LEFT;
    if (in.down[K_D]) b |= BTN_RIGHT;
    if (in.down[K_SPACE]) b |= BTN_UP;
    if (in.down[K_CTRL] || in.down[K_C]) b |= BTN_DOWN;
    if (in.down[K_MOUSE1]) b |= BTN_FIRE;
    if (in.pressed[K_SHIFT]) b |= BTN_BOOST;
    c.buttons = b;
    return c;
}

void game_update(float dt) {
    G.time += dt;
    map_update_movers(G.time);
    game_build_spatial();
    for (int i = 0; i < MAXF; i++)
        if (G.flashes[i].life > 0) {
            G.flashes[i].age += dt;
            if (G.flashes[i].age >= G.flashes[i].life) G.flashes[i].life = 0;
        }
    for (int i = 0; i < MAXT; i++) G.trails[i].age += dt;
    for (int i = 0; i < 6; i++) G.kills[i].age += dt;
    G.hitMarker = maxf(0, G.hitMarker - dt * 2.5f);
    if (G.isClient) {
        // the server owns everybody's state; only our own timers tick locally
        if (G.me >= 0) {
            Player &p = G.pl[G.me];
            p.reload = maxf(0, p.reload - dt);
            p.boostCd = maxf(0, p.boostCd - dt);
            p.spawnGlow = maxf(0, p.spawnGlow - dt * 1.5f);
        }
        return;
    }

    if (G.matchOver > 0) {
        G.matchOver -= dt;
        if (G.matchOver <= 0) {
            if (G.rotateMaps) game_set_map(G.map + 1);
            for (int i = 0; i < G.nPl; i++) {
                G.pl[i].frags = G.pl[i].deaths = 0;
                if (G.pl[i].active) game_spawn(i);
            }
            char nm[64];
            snprintf(nm, sizeof(nm), "New match on %s", map_name(G.map));
            add_kill_msg(nm);
        }
    }

    for (int i = 0; i < G.nPl; i++) {
        Player &p = G.pl[i];
        if (!p.active) continue;
        p.reload = maxf(0, p.reload - dt);
        p.boostCd = maxf(0, p.boostCd - dt);
        p.spawnGlow = maxf(0, p.spawnGlow - dt * 1.5f);
        if (!p.alive) {
            p.respawn -= dt;
            // humans respawn on click; nobody waits more than 3 extra seconds
            if (p.respawn <= 0 && (p.bot || p.respawn < -3)) game_spawn(i);
            continue;
        }
        if (p.bot) bot_think(i, dt);
    }
    // player-player separation
    for (int i = 0; i < G.nPl; i++)
        for (int j = i + 1; j < G.nPl; j++) {
            Player &a = G.pl[i], &b = G.pl[j];
            if (!a.active || !b.active || !a.alive || !b.alive) continue;
            v3 d = nearest_delta(a.pos, b.pos);
            float l = len(d);
            if (l < 2 * PLAYER_R && l > 1e-4f) {
                v3 n = d / l;
                float pen = (2 * PLAYER_R - l) * 0.5f;
                a.pos = wrap(a.pos - n * pen);
                b.pos = wrap(b.pos + n * pen);
            }
        }
}
