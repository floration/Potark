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

v3 wrap(v3 p) {
    for (int a = 0; a < 3; a++) {
        p[a] = fmodf(p[a], CELL);
        if (p[a] < 0) p[a] += CELL;
        if (p[a] >= CELL) p[a] -= CELL;
    }
    return p;
}

v3 nearest_delta(v3 from, v3 to) {
    v3 d = to - from;
    for (int a = 0; a < 3; a++) d[a] -= CELL * floorf(d[a] / CELL + 0.5f);
    return d;
}

// ---------------- world ----------------
static void add_static(v3 c, float r, v3 col, int mat) {
    SphereObj &s = G.statics[G.nStatic++];
    s.c = c; s.r = r; s.col = col; s.mat = mat; s.vel = v3();
}
static void add_box(v3 c, v3 h, v3 col, int mat) {
    BoxObj &b = G.boxes[G.nBoxes++];
    b.c = c; b.h = h; b.col = col; b.mat = mat;
}

static void build_map() {
    G.nStatic = G.nBoxes = 0;
    // central checker deck with marble pillars crowned by chrome balls
    add_box({32, 32, 32}, {10, 1.2f, 10}, {0.10f, 0.28f, 0.75f}, MAT_CHECKER);
    const float px[4] = {24.5f, 39.5f, 24.5f, 39.5f}, pz[4] = {24.5f, 24.5f, 39.5f, 39.5f};
    for (int i = 0; i < 4; i++) {
        add_box({px[i], 38.0f, pz[i]}, {1.2f, 4.8f, 1.2f}, {0.92f, 0.88f, 0.80f}, MAT_MARBLE);
        add_static({px[i], 45.0f, pz[i]}, 2.2f, {0.95f, 0.95f, 1.0f}, MAT_CHROME);
    }
    add_static({32, 24, 32}, 5.0f, {1.0f, 0.78f, 0.36f}, MAT_GOLD);
    // floating terrain rocks
    add_static({12, 50, 48}, 8.0f, {1, 1, 1}, MAT_ROCK);
    add_static({52, 12, 14}, 8.0f, {1, 1, 1}, MAT_ROCK);
    add_static({12, 59.2f, 48}, 1.1f, {1.0f, 0.55f, 0.2f}, MAT_EMISSIVE);
    // big mirror ball
    add_static({50, 50, 54}, 6.0f, {0.92f, 0.95f, 1.0f}, MAT_CHROME);
    add_static({14, 14, 14}, 3.5f, {0.85f, 0.15f, 0.2f}, MAT_GLOSSY);
    // marble cover walls
    add_box({8, 20, 22}, {0.8f, 7.0f, 10.0f}, {0.75f, 0.42f, 0.35f}, MAT_MARBLE);
    add_box({54, 44, 34}, {10.0f, 7.0f, 0.8f}, {0.40f, 0.62f, 0.55f}, MAT_MARBLE);
    add_box({44, 8, 50}, {6.0f, 0.8f, 6.0f}, {0.85f, 0.70f, 0.20f}, MAT_CHECKER);
}

// Moving spheres: spirals and orbits. Every image in the lattice moves with them.
static void update_movers(float t) {
    int n = 0;
    // helix A: rides up the Y axis around the deck and wraps from the top face to the bottom face
    for (int i = 0; i < 8; i++) {
        float y = fmodf(i * CELL / 8 + t * 5.0f, CELL);
        float a = 2 * PI * y / CELL + t * 0.25f;
        SphereObj &s = G.movers[n++];
        v3 np(32 + 17 * cosf(a), y, 32 + 17 * sinf(a));
        s.vel = v3();
        s.c = np; s.r = 2.2f; s.col = {1.0f, 0.55f, 0.12f}; s.mat = MAT_GLOSSY;
    }
    // helix B: a tight double spiral of chrome beads along -X
    for (int i = 0; i < 8; i++) {
        float x = fmodf(i * CELL / 8 - t * 8.0f + 1000 * CELL, CELL);
        float a = 2 * PI * 2 * x / CELL - t * 0.5f + (i & 1) * PI;
        SphereObj &s = G.movers[n++];
        v3 np(x, 14 + 6 * cosf(a), 52 + 6 * sinf(a));
        s.c = np; s.r = 1.7f; s.col = {0.9f, 0.92f, 1.0f}; s.mat = MAT_CHROME; s.vel = v3();
    }
    // ring C: glossy beads orbiting in the XY plane
    for (int i = 0; i < 5; i++) {
        float a = t * 0.6f + i * 2 * PI / 5;
        SphereObj &s = G.movers[n++];
        s.c = {50 + 9 * cosf(a), 26 + 9 * sinf(a), 18}; s.r = 2.4f; s.col = {0.2f, 0.75f, 0.45f}; s.mat = MAT_GLOSSY;
        s.vel = v3();
    }
    // a drifter that crosses the cube along a diagonal and wraps through the corners
    {
        float s0 = t * 6.0f;
        SphereObj &s = G.movers[n++];
        s.c = wrap(v3(4 + s0, 58 + s0 * 0.5f, 30 - s0)); s.r = 3.0f; s.col = {0.8f, 0.2f, 0.9f}; s.mat = MAT_GLOSSY;
        s.vel = v3();
    }
    G.nMovers = n;
}

// ---------------- ray casting (mirror of the shader) ----------------
static bool sphere_t(v3 ro, v3 rd, v3 c, float r, float &t) {
    v3 oc = ro - c;
    float b = dot(oc, rd), cc = dot(oc, oc) - r * r, h = b * b - cc;
    if (h < 0) return false;
    t = -b - sqrtf(h);
    return true;
}

static void test_sphere(v3 ro, v3 rd, v3 c, float r, float tmin, float &best, v3 &n, bool &found, int id, int &who) {
    v3 alt(c.x < r ? CELL : (c.x > CELL - r ? -CELL : 0), c.y < r ? CELL : (c.y > CELL - r ? -CELL : 0),
           c.z < r ? CELL : (c.z > CELL - r ? -CELL : 0));
    int mask = (alt.x != 0) | ((alt.y != 0) << 1) | ((alt.z != 0) << 2);
    for (int k = 0; k < 8; k++) {
        if (k & ~mask) continue;
        v3 cc = c + v3((k & 1) ? alt.x : 0, (k & 2) ? alt.y : 0, (k & 4) ? alt.z : 0);
        float t;
        if (sphere_t(ro, rd, cc, r, t) && t > tmin && t < best) {
            best = t;
            n = norm(ro + rd * t - cc);
            found = true;
            who = id;
        }
    }
}

static bool trace_cell(v3 ro, v3 rd, float tmax, int ignore, bool players, float &tOut, v3 &nOut, int &who) {
    float best = tmax;
    bool found = false;
    who = -1;
    const float tmin = 1e-4f;
    for (int i = 0; i < G.nStatic; i++) test_sphere(ro, rd, G.statics[i].c, G.statics[i].r, tmin, best, nOut, found, -1, who);
    for (int i = 0; i < G.nMovers; i++) test_sphere(ro, rd, G.movers[i].c, G.movers[i].r, tmin, best, nOut, found, -1, who);
    if (players)
        for (int i = 0; i < G.nPl; i++) {
            const Player &p = G.pl[i];
            if (!p.active || !p.alive || i == ignore) continue;
            test_sphere(ro, rd, p.pos, PLAYER_R, tmin, best, nOut, found, i, who);
        }
    for (int i = 0; i < G.nBoxes; i++) {
        const BoxObj &b = G.boxes[i];
        v3 t1, t2;
        for (int a = 0; a < 3; a++) {
            float inv = fabsf(rd[a]) > 1e-9f ? 1.0f / rd[a] : 1e9f;
            float o = ro[a] - b.c[a];
            float k = fabsf(inv) * b.h[a];
            t1[a] = -inv * o - k;
            t2[a] = -inv * o + k;
        }
        float tn = maxf(maxf(t1.x, t1.y), t1.z), tf = minf(minf(t2.x, t2.y), t2.z);
        if (tn <= tf && tf > 0 && tn > tmin && tn < best) {
            best = tn;
            found = true;
            who = -1;
            int ax = (t1.x >= t1.y && t1.x >= t1.z) ? 0 : (t1.y >= t1.z ? 1 : 2);
            nOut = v3();
            nOut[ax] = rd[ax] > 0 ? -1.0f : 1.0f;
        }
    }
    for (int ax = 0; ax < 3; ax++) {
        int a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
        for (int k = 0; k < 4; k++) {
            float cu = (k & 1) ? CELL : 0, cv = (k & 2) ? CELL : 0;
            float ou = ro[a1] - cu, ov = ro[a2] - cv, du = rd[a1], dv = rd[a2];
            float A = du * du + dv * dv;
            if (A < 1e-12f) continue;
            float B = ou * du + ov * dv, C = ou * ou + ov * ov - LATTICE_R * LATTICE_R;
            float h = B * B - A * C;
            if (h < 0) continue;
            float t = (-B - sqrtf(h)) / A;
            if (t > tmin && t < best) {
                best = t;
                found = true;
                who = -1;
                nOut = v3();
                nOut[a1] = ou + du * t;
                nOut[a2] = ov + dv * t;
                nOut = norm(nOut);
            }
        }
    }
    tOut = best;
    return found;
}

// Rail rule: when the ray reaches a face of the cube it is re-cast from the matching point on the
// opposite face with the same direction, all within this call. It stops on a player, on solid
// geometry, or once it has travelled the visible tiling range (a guaranteed miss: nothing beyond it
// is drawn, so nothing there could have been aimed at).
RayHit game_raycast(v3 o, v3 d, float maxDist, int ignore, bool players) {
    RayHit r = {};
    r.player = -1;
    d = norm(d);
    o = wrap(o);
    float total = 0;
    for (int i = 0; i < 256; i++) {
        float te = 1e9f;
        for (int a = 0; a < 3; a++) {
            if (d[a] > 1e-7f) te = minf(te, (CELL - o[a]) / d[a]);
            else if (d[a] < -1e-7f) te = minf(te, -o[a] / d[a]);
        }
        te = maxf(te, 0.0f);
        float tl = minf(te, maxDist - total);
        float t;
        v3 n;
        int who;
        if (trace_cell(o, d, tl, ignore, players, t, n, who)) {
            r.hit = true;
            r.dist = total + t;
            r.pos = o + d * t;
            r.n = n;
            r.player = who;
            r.crossings = i;
            return r;
        }
        total += te;
        if (total >= maxDist) break;
        o = wrap(o + d * te);
        for (int a = 0; a < 3; a++) {
            if (d[a] > 0 && o[a] > CELL - 1e-3f) o[a] = 0;
            if (d[a] < 0 && o[a] < 1e-3f) o[a] = CELL;
        }
        r.crossings = i + 1;
    }
    r.hit = false;
    r.dist = maxDist;
    r.pos = o;
    return r;
}

// ---------------- collision ----------------
// Pushes a sphere at p out of all solid geometry. Returns accumulated push normal (zero if no contact).
static v3 resolve(v3 &p, float R, v3 &vel) {
    v3 pushTotal;
    for (int iter = 0; iter < 3; iter++) {
        bool any = false;
        auto push = [&](v3 n, float depth, v3 objVel) {
            p += n * depth;
            float vn = dot(vel - objVel, n);
            if (vn < 0) vel -= n * (vn * 1.3f);
            pushTotal += n;
            any = true;
        };
        for (int i = 0; i < G.nStatic + G.nMovers; i++) {
            const SphereObj &s = i < G.nStatic ? G.statics[i] : G.movers[i - G.nStatic];
            v3 d = nearest_delta(s.c, p);
            float l = len(d), m = s.r + R;
            if (l < m) push(l > 1e-5f ? d / l : v3(0, 1, 0), m - l, s.vel);
        }
        for (int i = 0; i < G.nBoxes; i++) {
            const BoxObj &b = G.boxes[i];
            v3 d = nearest_delta(b.c, p);
            v3 q(clampf(d.x, -b.h.x, b.h.x), clampf(d.y, -b.h.y, b.h.y), clampf(d.z, -b.h.z, b.h.z));
            v3 diff = d - q;
            float l = len(diff);
            if (l > 1e-5f) {
                if (l < R) push(diff / l, R - l, v3());
            } else {
                // centre inside the box: leave through the nearest face
                int ax = 0;
                float best = 1e9f;
                for (int a = 0; a < 3; a++) {
                    float pen = b.h[a] - fabsf(d[a]);
                    if (pen < best) { best = pen; ax = a; }
                }
                v3 n;
                n[ax] = d[ax] >= 0 ? 1.0f : -1.0f;
                push(n, best + R, v3());
            }
        }
        for (int ax = 0; ax < 3; ax++) {
            int a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
            float du = p[a1] - CELL * floorf(p[a1] / CELL + 0.5f);
            float dv = p[a2] - CELL * floorf(p[a2] / CELL + 0.5f);
            float l = sqrtf(du * du + dv * dv), m = R + LATTICE_R;
            if (l < m) {
                v3 n;
                n[a1] = du; n[a2] = dv;
                push(l > 1e-5f ? n / l : v3(1, 0, 0), m - l, v3());
            }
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
    for (int ax = 0; ax < 3; ax++) {
        int a1 = (ax + 1) % 3, a2 = (ax + 2) % 3;
        float du = p[a1] - CELL * floorf(p[a1] / CELL + 0.5f), dv = p[a2] - CELL * floorf(p[a2] / CELL + 0.5f);
        best = minf(best, sqrtf(du * du + dv * dv) - LATTICE_R);
    }
    return best;
}

// ---------------- players ----------------
static void spawn(int i) {
    Player &p = G.pl[i];
    v3 bestPos(32, 50, 32);
    float bestScore = -1e9f;
    for (int tries = 0; tries < 60; tries++) {
        v3 c(G.rng.range(0, CELL), G.rng.range(0, CELL), G.rng.range(0, CELL));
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
    if (i == G.me) audio_play(SFX_SPAWN, 0.6f, 0);
}

void game_init(int bots, float skill) {
    memset(&G, 0, sizeof(G));
    G.rng = Rng(0x5eed1234u);
    G.trailsOn = true;
    build_map();
    update_movers(0);
    if (bots > MAXP - 1) bots = MAXP - 1;
    G.nPl = bots + 1;
    G.me = 0;
    for (int i = 0; i < G.nPl; i++) {
        Player &p = G.pl[i];
        p.active = true;
        p.bot = i != 0;
        snprintf(p.name, sizeof(p.name), "%s", i == 0 ? "You" : BOT_NAMES[(i - 1) % 11]);
        p.col = PCOLS[i % 12];
        p.skill = clampf(skill + G.rng.range(-0.15f, 0.15f), 0.05f, 1.0f);
        spawn(i);
    }
}

static void add_kill_msg(const char *t) {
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
    const Player &me = G.pl[G.me];
    v3 d = nearest_delta(me.pos, where);
    float dist = len(d);
    float pan = dist > 0.1f ? dot(d / dist, qright(me.rot)) : 0;
    audio_play(s, vol / (1.0f + dist * 0.04f), pan);
}

static void fire(int i) {
    Player &p = G.pl[i];
    p.reload = RAIL_COOLDOWN;
    v3 d = qfwd(p.rot);
    RayHit h = game_raycast(p.pos, d, MAX_DIST, i, true);
    // trail
    int slot = 0;
    float oldest = -1;
    for (int k = 0; k < MAXT; k++) {
        if (G.trails[k].age >= TRAIL_LIFE || G.trails[k].length <= 0) { slot = k; oldest = 1e9f; break; }
        if (G.trails[k].age > oldest) { oldest = G.trails[k].age; slot = k; }
    }
    Trail &t = G.trails[slot];
    t.origin = p.pos + d * (PLAYER_R + 0.2f);
    t.dir = d;
    t.length = maxf(h.dist - PLAYER_R - 0.2f, 0.0f);
    t.age = 0;
    t.col = p.col;
    t.shooter = i;
    sound_at(SFX_RAIL, p.pos, i == G.me ? 0.9f : 0.8f);
    if (h.hit && h.player < 0) add_flash(h.pos, 0.9f, p.col, 0.35f);
    if (h.hit && h.player >= 0) {
        Player &v = G.pl[h.player];
        v.alive = false;
        v.respawn = RESPAWN_T;
        v.deaths++;
        p.frags++;
        add_flash(v.pos, 3.0f, v.col, 0.9f);
        char buf[64];
        if (h.crossings > 0) snprintf(buf, sizeof(buf), "%s railed %s  (x%d wrap)", p.name, v.name, h.crossings);
        else snprintf(buf, sizeof(buf), "%s railed %s", p.name, v.name);
        add_kill_msg(buf);
        if (i == G.me) { G.hitMarker = 1.0f; audio_play(SFX_KILL, 0.8f, 0); }
        if (h.player == G.me) audio_play(SFX_DIE, 0.9f, 0);
        else sound_at(SFX_HIT_GEOM, v.pos, 0.7f);
        if (p.frags >= FRAG_LIMIT && G.matchOver <= 0) {
            G.matchOver = 6.0f;
            snprintf(G.winner, sizeof(G.winner), "%s", p.name);
        }
    }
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
                v3 k(x * CELL, y * CELL, z * CELL);
                v3 d = nd + k;
                float l = len(d);
                if (l > MAX_DIST * 0.35f || l >= best) continue;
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

void game_update(float dt, const Input &in, float sens, bool controlMe) {
    G.time += dt;
    update_movers(G.time);
    for (int i = 0; i < MAXF; i++)
        if (G.flashes[i].life > 0) {
            G.flashes[i].age += dt;
            if (G.flashes[i].age >= G.flashes[i].life) G.flashes[i].life = 0;
        }
    for (int i = 0; i < MAXT; i++) G.trails[i].age += dt;
    for (int i = 0; i < 6; i++) G.kills[i].age += dt;
    G.hitMarker = maxf(0, G.hitMarker - dt * 2.5f);

    if (G.matchOver > 0) {
        G.matchOver -= dt;
        if (G.matchOver <= 0) {
            for (int i = 0; i < G.nPl; i++) { G.pl[i].frags = G.pl[i].deaths = 0; spawn(i); }
            add_kill_msg("New match!");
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
            if (p.respawn <= 0 && (p.bot || in.down[K_MOUSE1] || in.down[K_SPACE] || p.respawn < -3 || !controlMe)) spawn(i);
            continue;
        }
        if (p.bot) { bot_think(i, dt); continue; }
        if (!controlMe) continue;
        // 6DoF mouse look in the body frame
        quat q = p.rot;
        q = q * qaxis(v3(0, 1, 0), -in.mdx * sens);
        q = q * qaxis(v3(1, 0, 0), -in.mdy * sens);
        float roll = (in.down[K_E] ? 1.0f : 0) - (in.down[K_Q] ? 1.0f : 0);
        q = q * qaxis(v3(0, 0, 1), -roll * ROLL_RATE * dt);
        p.rot = qnorm(q);
        v3 wish = qright(p.rot) * ((in.down[K_D] ? 1.0f : 0) - (in.down[K_A] ? 1.0f : 0)) +
                  qup(p.rot) * ((in.down[K_SPACE] ? 1.0f : 0) - (in.down[K_CTRL] || in.down[K_C] ? 1.0f : 0)) +
                  qfwd(p.rot) * ((in.down[K_W] ? 1.0f : 0) - (in.down[K_S] ? 1.0f : 0));
        move_player(p, wish, dt, in.pressed[K_SHIFT]);
        if (in.down[K_MOUSE1] && p.reload <= 0 && G.matchOver <= 0) fire(i);
    }
    // player-player separation
    for (int i = 0; i < G.nPl; i++)
        for (int j = i + 1; j < G.nPl; j++) {
            Player &a = G.pl[i], &b = G.pl[j];
            if (!a.alive || !b.alive) continue;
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
