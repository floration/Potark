// The maps: one per room shape. Coordinates are centred on the room (the lattice point at the origin).
#include "game.h"
#include <string.h>

static const v3 CHROME(0.93f, 0.95f, 1.0f), GOLD(1.0f, 0.78f, 0.36f), WHITE(1, 1, 1);

static void S_(v3 c, float r, v3 col, int mat) {
    SphereObj &s = G.statics[G.nStatic++];
    s.c = c; s.r = r; s.col = col; s.mat = mat; s.vel = v3();
}
static void B_(v3 c, v3 h, v3 col, int mat) {
    BoxObj &b = G.boxes[G.nBoxes++];
    b.c = c; b.h = h; b.col = col; b.mat = mat;
}

// Spheres riding a helix around a line through `c` along unit `axis` (a lattice direction with
// repeat length `period`), so they leave through one face and come back through the opposite one.
static void helix(int &n, double t, v3 c, v3 axis, float period, float radius, int count, float r, float speed,
                  float turns, float spin, v3 col, int mat, bool alternate = false) {
    v3 a = norm(axis);
    v3 p = norm(cross(a, fabsf(a.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0)));
    v3 q = cross(a, p);
    for (int i = 0; i < count && n < 32; i++) {
        float s = (float)fmod(i * (double)period / count + t * speed + 1000.0 * period, (double)period);
        float ang = 2 * PI * turns * s / period + (float)fmod(t * spin, 2 * PI) + (alternate && (i & 1) ? PI : 0);
        SphereObj &o = G.movers[n++];
        o.c = wrap(c + a * (s - period * 0.5f) + (p * cosf(ang) + q * sinf(ang)) * radius);
        o.r = r; o.col = col; o.mat = mat; o.vel = v3();
    }
}
static void orbit(int &n, double t, v3 c, v3 axis, float radius, int count, float r, float angSpeed, v3 col, int mat) {
    v3 a = norm(axis);
    v3 p = norm(cross(a, fabsf(a.y) < 0.9f ? v3(0, 1, 0) : v3(1, 0, 0)));
    v3 q = cross(a, p);
    for (int i = 0; i < count && n < 32; i++) {
        float ang = (float)fmod(t * angSpeed, 2 * PI) + i * 2 * PI / count;
        SphereObj &o = G.movers[n++];
        o.c = wrap(c + (p * cosf(ang) + q * sinf(ang)) * radius);
        o.r = r; o.col = col; o.mat = mat; o.vel = v3();
    }
}

// ---------------- 1. Cube (64) ----------------
static void cube_build() {
    lat_set({64, 0, 0}, {0, 64, 0}, {0, 0, 64});
    // the test cube: a 16-unit checkerboard block (4 squares a side) dead centre
    B_({0, 0, 0}, {8, 8, 8}, {0.04f, 0.04f, 0.05f}, MAT_CHECKER);
    // the deck sits below it, chrome balls on its corners, the gold sphere underneath
    B_({0, -14, 0}, {10, 1.2f, 10}, {0.10f, 0.28f, 0.75f}, MAT_CHECKER);
    for (int i = 0; i < 4; i++) {
        float x = (i & 1) ? 8.5f : -8.5f, z = (i & 2) ? 8.5f : -8.5f;
        S_({x, -10.6f, z}, 2.2f, CHROME, MAT_CHROME);
    }
    S_({0, -23, 0}, 5, GOLD, MAT_GOLD);
    S_({-20, 18, 16}, 8, WHITE, MAT_ROCK);
    S_({20, -20, -18}, 8, WHITE, MAT_ROCK);
    S_({-20, 27.2f, 16}, 1.1f, {1.0f, 0.55f, 0.2f}, MAT_EMISSIVE);
    S_({18, 18, 22}, 6, CHROME, MAT_CHROME);
    S_({-18, -18, -18}, 3.5f, {0.85f, 0.15f, 0.2f}, MAT_GLOSSY);
    B_({-24, -12, -10}, {0.8f, 7, 10}, {0.75f, 0.42f, 0.35f}, MAT_MARBLE);
    B_({22, 12, 2}, {10, 7, 0.8f}, {0.40f, 0.62f, 0.55f}, MAT_MARBLE);
    B_({12, -24, 18}, {6, 0.8f, 6}, {0.85f, 0.70f, 0.20f}, MAT_CHECKER);
}
static void cube_movers(double t, int &n) {
    helix(n, t, {0, 0, 0}, {0, 1, 0}, 64, 17, 8, 2.2f, 5, 1, 0.25f, {1.0f, 0.55f, 0.12f}, MAT_GLOSSY);
    helix(n, t, {0, -18, 20}, {-1, 0, 0}, 64, 6, 8, 1.7f, 8, 2, 0.5f, CHROME, MAT_CHROME, true);
    orbit(n, t, {18, -6, -14}, {0, 0, 1}, 9, 5, 2.4f, 0.6f, {0.2f, 0.75f, 0.45f}, MAT_GLOSSY);
    // a drifter on the (2,1,-2) lattice diagonal, wrapping through edges and corners
    helix(n, t, {-28, 26, -2}, {2, 1, -2}, 192, 0, 1, 3, 9, 0, 0, {0.8f, 0.2f, 0.9f}, MAT_GLOSSY);
}

// ---------------- 2. Big cube (96) ----------------
static void bigcube_build() {
    lat_set({96, 0, 0}, {0, 96, 0}, {0, 0, 96});
    B_({0, -14, 0}, {16, 1.5f, 16}, {0.80f, 0.12f, 0.12f}, MAT_CHECKER);
    S_({0, 0, 0}, 9, GOLD, MAT_GOLD);
    for (int i = 0; i < 4; i++) {
        float x = (i & 1) ? 26.0f : -26.0f, z = (i & 2) ? 26.0f : -26.0f;
        S_({x, 20, z}, 4, CHROME, MAT_CHROME);
    }
    const v3 rocks[4] = {{36, 36, 36}, {-36, 36, -36}, {36, -36, -36}, {-36, -36, -36}};
    for (int i = 0; i < 4; i++) {
        S_(rocks[i], 10, WHITE, MAT_ROCK);
        S_(rocks[i] + v3(0, 11.3f, 0), 1.4f, {1.0f, 0.5f, 0.2f}, MAT_EMISSIVE);
    }
    B_({0, 30, 0}, {20, 1, 3}, {0.90f, 0.88f, 0.84f}, MAT_MARBLE);
    B_({-30, -2, 30}, {1, 10, 10}, {0.45f, 0.55f, 0.75f}, MAT_MARBLE);
    S_({20, -36, 20}, 5, {0.2f, 0.4f, 0.9f}, MAT_GLOSSY);
}
static void bigcube_movers(double t, int &n) {
    helix(n, t, {0, 0, 0}, {0, 1, 0}, 96, 26, 12, 2.5f, 6, 1, 0.2f, {0.2f, 0.85f, 0.9f}, MAT_GLOSSY);
    helix(n, t, {0, -30, 38}, {1, 0, 0}, 96, 8, 10, 1.8f, 9, 2, 0.4f, CHROME, MAT_CHROME, true);
    helix(n, t, {38, 0, 0}, {0, 0, 1}, 96, 8, 10, 1.8f, 7, 2, -0.4f, {1.0f, 0.55f, 0.12f}, MAT_GLOSSY, true);
}

// ---------------- 3. Hall (112 x 48 x 64 box) ----------------
static void hall_build() {
    lat_set({112, 0, 0}, {0, 48, 0}, {0, 0, 64});
    // two floor halves meet across the wrap: an endless checker runway
    B_({-28, -14, 0}, {28, 0.8f, 10}, {0.15f, 0.15f, 0.18f}, MAT_CHECKER);
    B_({28, -14, 0}, {28, 0.8f, 10}, {0.15f, 0.15f, 0.18f}, MAT_CHECKER);
    const float ax[4] = {-42, -14, 14, 42};
    for (int i = 0; i < 4; i++) {
        v3 col = (i & 1) ? v3(0.85f, 0.80f, 0.72f) : v3(0.70f, 0.45f, 0.40f);
        B_({ax[i], 0, -14}, {2, 12, 2}, col, MAT_MARBLE);
        B_({ax[i], 0, 14}, {2, 12, 2}, col, MAT_MARBLE);
        B_({ax[i], 13, 0}, {2, 1.5f, 16}, col, MAT_MARBLE);
        S_({ax[i], 16.5f, 0}, 2, (i & 1) ? GOLD : CHROME, (i & 1) ? MAT_GOLD : MAT_CHROME);
    }
    S_({-28, 10, 24}, 7, WHITE, MAT_ROCK);
    S_({28, -6, -24}, 7, WHITE, MAT_ROCK);
    S_({0, 16, -22}, 5, CHROME, MAT_CHROME);
    S_({0, -4, 24}, 4, {0.85f, 0.2f, 0.3f}, MAT_GLOSSY);
}
static void hall_movers(double t, int &n) {
    // bowling balls on the runway
    for (int lane = 0; lane < 2; lane++)
        helix(n, t, {0, -11.2f, lane ? 5.0f : -5.0f}, {lane ? 1.0f : -1.0f, 0, 0}, 112, 0, 4, 2, 11, 0, 0,
              lane ? CHROME : GOLD, lane ? MAT_CHROME : MAT_GOLD);
    helix(n, t, {0, 0, 0}, {1, 0, 0}, 112, 8, 12, 1.6f, 7, 3, 0.3f, {0.3f, 0.6f, 1.0f}, MAT_GLOSSY);
}

// ---------------- 4. Hive (hexagonal prism) ----------------
static void hive_build() {
    const float a = 72, h = 56;
    lat_set({a, 0, 0}, {a * 0.5f, 0, a * 0.8660254f}, {0, h, 0});
    S_({0, -14, 0}, 5, GOLD, MAT_GOLD);
    S_({0, 14, 0}, 5, CHROME, MAT_CHROME);
    for (int k = 0; k < 6; k++) {
        float ang = k * PI / 3;
        v3 c(24 * cosf(ang), 0, 24 * sinf(ang));
        B_(c, {5, 0.8f, 5}, (k & 1) ? v3(0.85f, 0.65f, 0.1f) : v3(0.1f, 0.3f, 0.7f), MAT_CHECKER);
        S_(c + v3(0, 3, 0), 2.2f, (k & 1) ? CHROME : v3(0.9f, 0.3f, 0.2f), (k & 1) ? MAT_CHROME : MAT_GLOSSY);
    }
    for (int k = 0; k < 3; k++) {
        float ang = PI / 6 + k * 2 * PI / 3;
        S_({30 * cosf(ang), -16, 30 * sinf(ang)}, 6, WHITE, MAT_ROCK);
    }
}
static void hive_movers(double t, int &n) {
    helix(n, t, {0, 0, 0}, {0, 1, 0}, 56, 12, 9, 2, 6, 1, 0.3f, {1.0f, 0.55f, 0.12f}, MAT_GLOSSY);
    orbit(n, t, {0, 18, 0}, {0, 1, 0}, 31, 6, 2.2f, 0.35f, {0.2f, 0.8f, 0.5f}, MAT_GLOSSY);
    orbit(n, t, {0, -24, 0}, {0, 1, 0}, 22, 6, 2.0f, -0.5f, CHROME, MAT_CHROME);
}

// ---------------- 5. Garnet (rhombic dodecahedron: FCC) ----------------
static void garnet_build() {
    const float c = 100;
    lat_set({0, c / 2, c / 2}, {c / 2, 0, c / 2}, {c / 2, c / 2, 0});
    S_({0, 0, 0}, 7, {0.75f, 0.08f, 0.15f}, MAT_GLOSSY);
    const v3 axes[6] = {{30, 0, 0}, {-30, 0, 0}, {0, 30, 0}, {0, -30, 0}, {0, 0, 30}, {0, 0, -30}};
    for (int i = 0; i < 6; i++) S_(axes[i], 3.5f, CHROME, MAT_CHROME);
    const v3 tA[4] = {{16, 16, 16}, {16, -16, -16}, {-16, 16, -16}, {-16, -16, 16}};
    for (int i = 0; i < 4; i++) {
        S_(tA[i], 6, WHITE, MAT_ROCK);
        B_(-tA[i], {4, 4, 4}, {0.70f, 0.10f, 0.15f}, MAT_CHECKER);
    }
}
static void garnet_movers(double t, int &n) {
    orbit(n, t, {0, 0, 0}, {0, 0, 1}, 14, 6, 2, 0.7f, GOLD, MAT_GOLD);
    orbit(n, t, {0, 0, 0}, {1, 0, 0}, 19, 6, 2, -0.5f, CHROME, MAT_CHROME);
    orbit(n, t, {0, 0, 0}, {0, 1, 0}, 24, 8, 2, 0.4f, {0.9f, 0.3f, 0.5f}, MAT_GLOSSY);
}

// ---------------- 6. Spire (elongated dodecahedron: FCC stretched 1.5x along Y) ----------------
static void spire_build() {
    const float c = 88, k = 1.5f;
    lat_set({c / 2, k * c / 2, 0}, {0, k * c / 2, c / 2}, {c / 2, 0, c / 2});
    B_({0, 0, 0}, {2.5f, 14, 2.5f}, {0.92f, 0.90f, 0.85f}, MAT_MARBLE);
    S_({0, 20, 0}, 4, GOLD, MAT_GOLD);
    S_({0, -20, 0}, 4, GOLD, MAT_GOLD);
    const v3 r4[4] = {{22, 0, 0}, {-22, 0, 0}, {0, 0, 22}, {0, 0, -22}};
    for (int i = 0; i < 4; i++) {
        S_(r4[i], 6, WHITE, MAT_ROCK);
        S_(r4[i] + v3(0, 6.9f, 0), 1.0f, {1.0f, 0.5f, 0.2f}, MAT_EMISSIVE);
    }
    B_({15, -12, 15}, {5, 0.8f, 5}, {0.1f, 0.3f, 0.7f}, MAT_CHECKER);
    B_({-15, 12, -15}, {5, 0.8f, 5}, {0.85f, 0.65f, 0.1f}, MAT_CHECKER);
}
static void spire_movers(double t, int &n) {
    helix(n, t, {0, 0, 0}, {0, 1, 0}, 132, 12, 12, 2, 8, 2, 0.2f, {0.2f, 0.8f, 1.0f}, MAT_GLOSSY);
    orbit(n, t, {0, 30, 0}, {0, 1, 0}, 16, 5, 2, 0.5f, CHROME, MAT_CHROME);
    orbit(n, t, {0, -30, 0}, {0, 1, 0}, 16, 5, 2, -0.5f, {1.0f, 0.55f, 0.12f}, MAT_GLOSSY);
}

// ---------------- 7. Kelvin (truncated octahedron: BCC) ----------------
static void kelvin_build() {
    const float c = 80;
    lat_set({-c / 2, c / 2, c / 2}, {c / 2, -c / 2, c / 2}, {c / 2, c / 2, -c / 2});
    S_({0, 0, 0}, 9, CHROME, MAT_CHROME);
    static const v3 rainbow[8] = {{1, 0.2f, 0.2f}, {1, 0.6f, 0.1f}, {1, 0.9f, 0.2f}, {0.3f, 0.9f, 0.3f},
                                  {0.2f, 0.8f, 0.9f}, {0.2f, 0.4f, 1}, {0.6f, 0.3f, 1}, {1, 0.4f, 0.8f}};
    for (int i = 0; i < 8; i++) {
        v3 d((i & 1) ? 15.0f : -15.0f, (i & 2) ? 15.0f : -15.0f, (i & 4) ? 15.0f : -15.0f);
        S_(d, 3.5f, rainbow[i], MAT_GLOSSY);
    }
    v3 slabCol(0.88f, 0.86f, 0.80f);
    B_({28, 0, 0}, {1, 8, 8}, slabCol, MAT_MARBLE);
    B_({-28, 0, 0}, {1, 8, 8}, slabCol, MAT_MARBLE);
    B_({0, 28, 0}, {8, 1, 8}, {0.1f, 0.3f, 0.7f}, MAT_CHECKER);
    B_({0, -28, 0}, {8, 1, 8}, {0.85f, 0.65f, 0.1f}, MAT_CHECKER);
    B_({0, 0, 28}, {8, 8, 1}, slabCol, MAT_MARBLE);
    B_({0, 0, -28}, {8, 8, 1}, slabCol, MAT_MARBLE);
}
static void kelvin_movers(double t, int &n) {
    // three bead chains along the axes, each wrapping through a pair of square faces
    helix(n, t, {0, 0, 18}, {1, 0, 0}, 80, 0, 6, 2.5f, 10, 0, 0, GOLD, MAT_GOLD);
    helix(n, t, {18, 0, 0}, {0, 1, 0}, 80, 0, 6, 2.5f, 10, 0, 0, {0.2f, 0.8f, 0.9f}, MAT_GLOSSY);
    helix(n, t, {0, 18, 0}, {0, 0, 1}, 80, 0, 6, 2.5f, 10, 0, 0, {0.9f, 0.3f, 0.5f}, MAT_GLOSSY);
}

struct MapDef {
    const char *name, *shape;
    void (*build)();
    void (*movers)(double, int &);
};
static const MapDef MAPS[] = {
    {"CUBE", "cube", cube_build, cube_movers},
    {"COLOSSUS", "big cube", bigcube_build, bigcube_movers},
    {"HALL", "box", hall_build, hall_movers},
    {"HIVE", "hexagonal prism", hive_build, hive_movers},
    {"GARNET", "rhombic dodecahedron", garnet_build, garnet_movers},
    {"SPIRE", "elongated dodecahedron", spire_build, spire_movers},
    {"KELVIN", "truncated octahedron", kelvin_build, kelvin_movers},
};

int map_count() { return (int)(sizeof(MAPS) / sizeof(MAPS[0])); }
const char *map_name(int i) { return MAPS[i % map_count()].name; }
const char *map_shape(int i) { return MAPS[i % map_count()].shape; }

void map_build(int i) {
    G.map = i % map_count();
    G.nStatic = G.nBoxes = 0;
    MAPS[G.map].build();
    G.maxDist = LAT.scale * VIEW_TILES;
    lat_build_images(G.maxDist);
    // the room's edges become chrome beams, cut into short pieces for the occupancy grid
    G.nseg = 0;
    float piece = LAT.scale / 6;
    for (int e = 0; e < LAT.nEdges; e++) {
        v3 a = LAT.ea[e], b = LAT.eb[e];
        int k = (int)ceilf(len(b - a) / piece);
        if (k < 1) k = 1;
        for (int j = 0; j < k && G.nseg < MAXSEG; j++) {
            G.segA[G.nseg] = lerp(a, b, (float)j / k);
            G.segB[G.nseg] = lerp(a, b, (float)(j + 1) / k);
            G.nseg++;
        }
    }
}

void map_update_movers(double t) {
    int n = 0;
    MAPS[G.map].movers(t, n);
    G.nMovers = n;
}
