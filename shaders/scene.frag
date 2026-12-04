#version 450
// Potark scene renderer: one full-screen ray tracer.
// The play room is periodic (space modulo a lattice): a ray that leaves through a face re-enters through the opposite
// face with the same direction, which draws the endless lattice of cube copies (exactly how shots travel).
// Style target: classic Bryce 3D renders: chrome and glossy spheres, checker floors, procedural
// rock/marble, gradient skies with haze.

layout(location = 0) in vec2 uv;
layout(location = 0) out vec4 outColor;
layout(push_constant) uniform PC { int mode; } pc;   // 0: main pass, 1: far layer
layout(binding = 2) uniform sampler2D farTex;
#define FAR_SPLIT 2.5

#define MAXS 64
#define MAXB 24
#define MAXT 16
#define MAXF 16
#define TEXTU4 600
#define MAXSEG 160
#define GN 8

layout(std140, binding = 0) uniform Scene {
    vec4 cam_pos;    // xyz camera (cell coords), w = L
    vec4 cam_right;  // xyz, w = tan(half fov x)
    vec4 cam_up;     // xyz, w = tan(half fov y)
    vec4 cam_fwd;    // xyz, w = time
    vec4 sun;        // xyz direction to sun, w = max view distance
    vec4 res;        // render w, h, output w, output h
    ivec4 counts;    // spheres, boxes, trails, flashes
    ivec4 hud;       // text cols, rows, glyph pixel scale, own sphere index (-1 none)
    vec4 hudcol;     // reload fraction, red flash, hit marker, dead overlay
    vec4 misc;       // x lattice radius, y fog density, z quality (0 low,1 high), w zoom
    vec4 spheres[MAXS]; // center, radius
    vec4 smat[MAXS];    // rgb, material
    vec4 sext[MAXS];    // facing dir (players), w extra
    vec4 boxes[MAXB * 2];
    vec4 bmat[MAXB];
    vec4 trails[MAXT * 2]; // start (camera relative, unwrapped) + alpha, end + width
    vec4 tcol[MAXT];
    vec4 flashes[MAXF];    // pos (cell), radius
    vec4 fcol[MAXF];       // rgb, intensity
    uvec4 font[32];
    uvec4 text[TEXTU4];
    vec4 lat[3];       // lattice basis vectors; lat[0].w = room scale
    vec4 latinv[3];    // rows of the inverse basis
} S;
layout(std430, binding = 1) readonly buffer SceneB {
    vec4 cam_pos;    // xyz camera (cell coords), w = L
    vec4 cam_right;  // xyz, w = tan(half fov x)
    vec4 cam_up;     // xyz, w = tan(half fov y)
    vec4 cam_fwd;    // xyz, w = time
    vec4 sun;        // xyz direction to sun, w = max view distance
    vec4 res;        // render w, h, output w, output h
    ivec4 counts;    // spheres, boxes, trails, flashes
    ivec4 hud;       // text cols, rows, glyph pixel scale, own sphere index (-1 none)
    vec4 hudcol;     // reload fraction, red flash, hit marker, dead overlay
    vec4 misc;       // x lattice radius, y fog density, z quality (0 low,1 high), w zoom
    vec4 spheres[MAXS]; // center, radius
    vec4 smat[MAXS];    // rgb, material
    vec4 sext[MAXS];    // facing dir (players), w extra
    vec4 boxes[MAXB * 2];
    vec4 bmat[MAXB];
    vec4 trails[MAXT * 2]; // start (camera relative, unwrapped) + alpha, end + width
    vec4 tcol[MAXT];
    vec4 flashes[MAXF];    // pos (cell), radius
    vec4 fcol[MAXF];       // rgb, intensity
    uvec4 font[32];
    uvec4 text[TEXTU4];
    vec4 lat[3];       // lattice basis vectors; lat[0].w = room scale
    vec4 latinv[3];    // rows of the inverse basis
    vec4 segs[MAXSEG * 2]; // room-edge beams: a, b
    uvec4 grid[GN * GN * GN * 2];  // per sub-cell: (sph lo, sph hi, boxes, beams 0) (beams 1..4)
} B;

#define MAT_CHROME 0
#define MAT_GLOSSY 1
#define MAT_CHECKER 2
#define MAT_ROCK 3
#define MAT_EMISSIVE 4
#define MAT_MARBLE 5
#define MAT_PLAYER 6
#define MAT_GOLD 7
#define MAT_LATTICE 8

float L;
float gSteps = 0.0, gTests = 0.0, gSph = 0.0, gSeg = 0.0, gBox = 0.0;   // profiling counters (dbg 32)

struct Hit {
    float t;      // distance within the current cell segment
    vec3 n;
    int mat;
    vec3 col;
    vec4 ext;
    vec3 center;  // object centre (for players / rocks)
};

// ---------------- noise ----------------
float hash13(vec3 p) {
    p = fract(p * 0.1031);
    p += dot(p, p.zyx + 31.32);
    return fract((p.x + p.y) * p.z);
}
float vnoise(vec3 p) {
    vec3 i = floor(p), f = fract(p);
    f = f * f * (3.0 - 2.0 * f);
    float a = hash13(i), b = hash13(i + vec3(1, 0, 0)), c = hash13(i + vec3(0, 1, 0)), d = hash13(i + vec3(1, 1, 0));
    float e = hash13(i + vec3(0, 0, 1)), f1 = hash13(i + vec3(1, 0, 1)), g = hash13(i + vec3(0, 1, 1)), h = hash13(i + vec3(1, 1, 1));
    return mix(mix(mix(a, b, f.x), mix(c, d, f.x), f.y), mix(mix(e, f1, f.x), mix(g, h, f.x), f.y), f.z);
}
float fbm3(vec3 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 3; i++) { s += a * vnoise(p); p = p * 2.03 + 17.1; a *= 0.5; }
    return s * 1.143;
}
float fbm(vec3 p) {
    float s = 0.0, a = 0.5;
    for (int i = 0; i < 5; i++) { s += a * vnoise(p); p = p * 2.03 + 17.1; a *= 0.5; }
    return s;
}

// ---------------- sky (Bryce gradient + sun + soft cumulus) ----------------
vec3 skyColor(vec3 rd, bool withSun) {
    vec3 sd = S.sun.xyz;
    float y = rd.y;
    vec3 zenith = vec3(0.08, 0.18, 0.58);
    vec3 horizon = vec3(0.60, 0.72, 0.90);
    vec3 below = vec3(0.42, 0.40, 0.52);
    vec3 c = y > 0.0 ? mix(horizon, zenith, pow(y, 0.55)) : mix(horizon, below, pow(-y, 0.6));
    float sdot = max(dot(rd, sd), 0.0);
    c += vec3(1.0, 0.78, 0.45) * pow(sdot, 8.0) * 0.35;
    if (withSun && y > 0.02) {  // clouds only where the sky itself is seen (fog colour skips them)
        vec2 q = rd.xz / (y + 0.12) * 1.6;
        float cl = fbm(vec3(q, S.cam_fwd.w * 0.01));
        cl = smoothstep(0.48, 0.75, cl);
        float lit = 0.75 + 0.25 * fbm(vec3(q * 1.7 + sd.xz, 3.0));
        c = mix(c, vec3(1.0, 0.98, 0.95) * lit, cl * smoothstep(0.02, 0.25, y) * 0.85);
    }
    if (withSun) c += vec3(1.0, 0.9, 0.7) * smoothstep(0.9993, 0.9997, sdot) * 4.0;
    return c;
}

// ---------------- primitives ----------------
float iSphere(vec3 ro, vec3 rd, vec3 c, float r) {
    vec3 oc = ro - c;
    float b = dot(oc, rd);
    float cc = dot(oc, oc) - r * r;
    float h = b * b - cc;
    if (h < 0.0) return -1.0;
    return -b - sqrt(h);
}
float iBox(vec3 ro, vec3 rd, vec3 c, vec3 hs, out vec3 n) {
    vec3 m = 1.0 / rd;
    vec3 o = ro - c;
    vec3 k = abs(m) * hs;
    vec3 t1 = -m * o - k, t2 = -m * o + k;
    float tn = max(max(t1.x, t1.y), t1.z), tf = min(min(t2.x, t2.y), t2.z);
    if (tn > tf || tf < 0.0) return -1.0;
    n = -sign(rd) * step(t1.yzx, t1.xyz) * step(t1.zxy, t1.xyz);
    return tn;
}
// infinite cylinder parallel to an axis; o2/d2 are the ray in the perpendicular plane
float iCyl2(vec2 o2, vec2 d2, float r) {
    float a = dot(d2, d2);
    if (a < 1e-9) return -1.0;
    float b = dot(o2, d2), c = dot(o2, o2) - r * r;
    float h = b * b - a * c;
    if (h < 0.0) return -1.0;
    return (-b - sqrt(h)) / a;
}


// ---------------- player ship ----------------
// An original little rail-skiff built from analytic parts in the ship's own frame (+X right, +Y up,
// -Z forward): hull ellipsoid, glass canopy, two chrome engine pods with glowing exhausts, wings, and
// the rail barrel under the nose. Scaled to sit inside the 1.3-unit hitbox sphere.
vec3 qrotv(vec4 q, vec3 v) { return v + 2.0 * cross(q.xyz, cross(q.xyz, v) + q.w * v); }
vec3 qinvv(vec4 q, vec3 v) { return qrotv(vec4(-q.xyz, q.w), v); }

float iEllipsoid(vec3 ro, vec3 rd, vec3 c, vec3 r, out vec3 n) {
    vec3 o = (ro - c) / r, d = rd / r;
    float a = dot(d, d), b = dot(o, d), cc = dot(o, o) - 1.0;
    float h = b * b - a * cc;
    if (h < 0.0) return -1.0;
    float t = (-b - sqrt(h)) / a;
    n = normalize((ro + rd * t - c) / (r * r));
    return t;
}
float iCapsule(vec3 ro, vec3 rd, vec3 pa, vec3 pb, float r, out vec3 n) {
    vec3 ba = pb - pa, oa = ro - pa;
    float baba = dot(ba, ba), bard = dot(ba, rd), baoa = dot(ba, oa), rdoa = dot(rd, oa), oaoa = dot(oa, oa);
    float a = baba - bard * bard, b = baba * rdoa - baoa * bard, c = baba * oaoa - baoa * baoa - r * r * baba;
    float h = b * b - a * c;
    float t = -1.0;
    if (h >= 0.0) {
        t = (-b - sqrt(h)) / a;
        float y = baoa + t * bard;
        if (y > 0.0 && y < baba) { n = (oa + t * rd - ba * y / baba) / r; return t; }
        vec3 oc = y <= 0.0 ? oa : ro - pb;
        b = dot(rd, oc);
        c = dot(oc, oc) - r * r;
        h = b * b - c;
        if (h > 0.0) { t = -b - sqrt(h); n = (oc + t * rd) / r; return t; }
    }
    return -1.0;
}

#define SHIP_SCALE 0.82
// returns local hit distance; part ids: 0 hull, 1 canopy, 2 pod, 3 exhaust, 4 wing, 5 barrel, 6 muzzle
float iShip(vec3 roW, vec3 rdW, vec3 c, vec4 q, out vec3 nW, out float part) {
    vec3 ro = qinvv(q, roW - c) / SHIP_SCALE, rd = qinvv(q, rdW);
    float best = 1e30;
    vec3 bn = vec3(0), n;
    float t;
    part = 0.0;
    t = iEllipsoid(ro, rd, vec3(0), vec3(0.62, 0.45, 1.15), n);
    if (t > 0.0 && t < best) { best = t; bn = n; part = 0.0; }
    t = iSphere(ro, rd, vec3(0, 0.26, -0.42), 0.36);
    if (t > 0.0 && t < best) { best = t; bn = normalize(ro + rd * t - vec3(0, 0.26, -0.42)); part = 1.0; }
    for (int side = -1; side <= 1; side += 2) {
        float x = float(side) * 1.02;
        t = iCapsule(ro, rd, vec3(x, -0.08, 0.62), vec3(x, -0.08, -0.55), 0.27, n);
        if (t > 0.0 && t < best) { best = t; bn = n; part = n.z > 0.55 ? 3.0 : 2.0; }
        vec3 wn;
        t = iBox(ro, rd, vec3(float(side) * 0.62, -0.08, 0.12), vec3(0.4, 0.05, 0.34), wn);
        if (t > 0.0 && t < best) { best = t; bn = wn; part = 4.0; }
        // tail fins
        t = iBox(ro, rd, vec3(float(side) * 1.02, 0.25, 0.42), vec3(0.03, 0.22, 0.16), wn);
        if (t > 0.0 && t < best) { best = t; bn = wn; part = 4.0; }
    }
    t = iCapsule(ro, rd, vec3(0, -0.42, 0.3), vec3(0, -0.42, -1.3), 0.09, n);
    if (t > 0.0 && t < best) { best = t; bn = n; part = n.z < -0.6 ? 6.0 : 5.0; }
    if (best >= 1e29) return -1.0;
    nW = normalize(qrotv(q, bn));
    return best * SHIP_SCALE;
}

// ---------------- periodic grid traversal ----------------
// The play space is R^3 modulo a lattice. Its fundamental cell, in lattice coordinates u = B^-1 x in
// [0,1)^3, is split into GN^3 sub-cells, each with bitmasks of the objects overlapping it (built on the
// CPU every frame, already wrapped). A 3D DDA walks the ray through unwrapped sub-cell coordinates in
// lattice space and looks the masks up modulo GN, so the walk wraps through the room's faces by itself.
// In each sub-cell the image of an object nearest to that sub-cell is tested, so every copy comes free.

vec3 toU(vec3 p) { return vec3(dot(S.latinv[0].xyz, p), dot(S.latinv[1].xyz, p), dot(S.latinv[2].xyz, p)); }
vec3 fromU(vec3 u) { return S.lat[0].xyz * u.x + S.lat[1].xyz * u.y + S.lat[2].xyz * u.z; }
vec3 imageOff(vec3 usc, vec3 c) { return fromU(round(usc - toU(c))); }

bool traceGrid(vec3 ro, vec3 rd, float maxDist, bool anyHit, out Hit h) {
    vec3 uo = toU(ro), ud = toU(rd);
    vec3 inv = 1.0 / ud;
    ivec3 cell = ivec3(floor(uo * float(GN)));
    ivec3 stp = ivec3(sign(ud));
    vec3 tMax = (vec3(cell + max(stp, ivec3(0))) / float(GN) - uo) * inv;
    vec3 tDelta = abs(inv / float(GN));
    for (int a = 0; a < 3; a++) if (stp[a] == 0) { tMax[a] = 1e30; tDelta[a] = 1e30; }
    h.t = 1e30;
    bool found = false;
    float lr = S.misc.x;
    ivec4 mbKey = ivec4(-1);
    vec4 mbT = vec4(0);
    int mbNext = 0;
    for (int it = 0; it < 600; it++) {
        gSteps += 1.0;
        float tExit = min(min(tMax.x, tMax.y), tMax.z);
        float tLim = min(tExit, maxDist);
        ivec3 m = cell & (GN - 1);
        int gi = ((m.z * GN + m.y) * GN + m.x) * 2;
        uvec4 m0 = B.grid[gi], m1 = B.grid[gi + 1];
        if ((m0.x | m0.y | m0.z | m0.w | m1.x | m1.y | m1.z | m1.w) != 0u) {
            vec3 usc = (vec3(cell) + 0.5) / float(GN);
            for (int w = 0; w < 2; w++) {
                uint bits = w == 0 ? m0.x : m0.y;
                while (bits != 0u) {
                    int b = findLSB(bits);
                    bits &= bits - 1u;
                    int i = w * 32 + b;
                    gTests += 1.0; gSph += 1.0;
                    vec4 s = B.spheres[i];
                    vec3 c = s.xyz + imageOff(usc, s.xyz);
                    int mat = int(B.smat[i].w);
                    if (mat == MAT_PLAYER) {
                        // the camera sits inside its own ship: skip that one image, keep all the others
                        if (dot(ro - c, ro - c) < s.w * s.w) continue;
                        if (iSphere(ro, rd, c, s.w) < 0.0) continue;
                        vec3 sn;
                        float part;
                        float t = iShip(ro, rd, c, B.sext[i], sn, part);
                        if (t > 1e-3 && t < h.t && t <= tLim + 1e-3) {
                            h.t = t;
                            h.n = sn;
                            h.mat = MAT_PLAYER;
                            h.col = B.smat[i].rgb;
                            h.ext = vec4(part, fract(B.smat[i].w) * 2.0, 0.0, 0.0);
                            h.center = c;
                            found = true;
                        }
                        continue;
                    }
                    float t = iSphere(ro, rd, c, s.w);
                    if (t > 1e-3 && t < h.t && t <= tLim + 1e-3) {
                        h.t = t;
                        h.n = normalize(ro + rd * t - c);
                        h.mat = mat;
                        h.col = B.smat[i].rgb;
                        h.ext = B.sext[i];
                        h.center = c;
                        found = true;
                    }
                }
            }
            uint bb = m0.z;
            while (bb != 0u) {
                int i = findLSB(bb);
                bb &= bb - 1u;
                gTests += 1.0; gBox += 1.0;
                vec3 bc = B.boxes[i * 2].xyz;
                vec3 c = bc + imageOff(usc, bc);
                vec3 n;
                float t = iBox(ro, rd, c, B.boxes[i * 2 + 1].xyz, n);
                if (t > 1e-3 && t < h.t && t <= tLim + 1e-3) {
                    h.t = t;
                    h.n = n;
                    h.mat = int(B.bmat[i].w);
                    h.col = B.bmat[i].rgb;
                    h.ext = vec4(bc, 0.0);  // canonical centre: checkers line up across the wrap
                    h.center = c;
                    found = true;
                }
            }
            // the room's edges: chrome-gold beams (capsule pieces)
            for (int w = 0; w < 5; w++) {
                uint bits = w == 0 ? m0.w : m1[w - 1];
                while (bits != 0u) {
                    int i = w * 32 + findLSB(bits);
                    bits &= bits - 1u;
                    vec3 a = B.segs[i * 2].xyz, b = B.segs[i * 2 + 1].xyz;
                    vec3 ki = round(usc - toU((a + b) * 0.5));
                    // mailbox: rays that run along a beam meet the same piece in many sub-cells
                    int key = i * 4096 + int(ki.x + 8.0) * 256 + int(ki.y + 8.0) * 16 + int(ki.z + 8.0);
                    float t;
                    int slot = -1;
                    for (int q = 0; q < 4; q++) if (mbKey[q] == key) slot = q;
                    if (slot >= 0) t = mbT[slot];
                    else {
                        gTests += 1.0; gSeg += 1.0;
                        vec3 off = fromU(ki), n;
                        t = iCapsule(ro, rd, a + off, b + off, lr, n);
                        mbKey[mbNext] = key;
                        mbT[mbNext] = t;
                        mbNext = (mbNext + 1) & 3;
                    }
                    if (t > 1e-3 && t < h.t && t <= tLim + 1e-3) {
                        vec3 off = fromU(ki), n;
                        iCapsule(ro, rd, a + off, b + off, lr, n);
                        h.t = t;
                        h.n = normalize(n);
                        h.mat = MAT_LATTICE;
                        h.col = vec3(0.95, 0.78, 0.42);
                        h.ext = vec4(0);
                        h.center = (a + b) * 0.5 + fromU(ki);
                        found = true;
                    }
                }
            }
            if (found && (anyHit || h.t <= tExit + 1e-3)) return true;
        }
        if (tExit >= maxDist) break;
        if (tMax.x < tMax.y && tMax.x < tMax.z) { cell.x += stp.x; tMax.x += tDelta.x; }
        else if (tMax.y < tMax.z) { cell.y += stp.y; tMax.y += tDelta.y; }
        else { cell.z += stp.z; tMax.z += tDelta.z; }
    }
    return found;
}

// glow of a point (explosion), drawn once at its image nearest the camera
vec3 flashGlow(vec3 ro, vec3 rd, float tmax) {
    vec3 g = vec3(0);
    for (int i = 0; i < S.counts.w; i++) {
        vec3 p0 = S.flashes[i].xyz;
        vec3 d = p0 - ro;
        d -= fromU(round(toU(d)));
        float r = S.flashes[i].w;
        float t = clamp(dot(d, rd), 0.0, tmax);
        vec3 q = rd * t - d;
        float d2 = dot(q, q);
        g += S.fcol[i].rgb * S.fcol[i].w * (exp(-d2 / (r * r)) * 1.4 + 0.08 * r * r / (d2 + r * r));
    }
    return g;
}

bool shadowed(vec3 p, vec3 n) {
    Hit h;
    return traceGrid(p + n * 0.03, S.sun.xyz, L * 0.75, true, h);
}

// ---------------- materials ----------------
struct Surf { vec3 albedo; float refl; float spec; float shin; vec3 emit; vec3 n; float diffuse; };

Surf material(Hit h, vec3 pu, vec3 rd) {
    vec3 p = pu - h.center;  // patterns live in the object's own frame, so every copy matches
    Surf s;
    s.n = h.n;
    s.albedo = h.col;
    s.refl = 0.08;
    s.spec = 0.6;
    s.shin = 60.0;
    s.emit = vec3(0);
    s.diffuse = 1.0;
    if (h.mat == MAT_CHROME) {
        s.albedo = h.col; s.refl = 0.92; s.spec = 1.0; s.shin = 200.0; s.diffuse = 0.08;
    } else if (h.mat == MAT_GOLD || h.mat == MAT_LATTICE) {
        s.albedo = h.col; s.refl = 0.75; s.spec = 1.0; s.shin = 120.0; s.diffuse = 0.25;
        if (h.mat == MAT_LATTICE) {
            // brushed bands along the beam
            float band = 0.5 + 0.5 * sin(dot(p, vec3(1.0)) * 1.3);
            s.albedo *= 0.85 + 0.15 * band;
        }
    } else if (h.mat == MAT_GLOSSY) {
        s.refl = 0.12; s.spec = 0.9; s.shin = 90.0;
    } else if (h.mat == MAT_CHECKER) {
        vec3 q = floor((p + h.ext.xyz) / 4.0 + 0.001);
        float c = mod(q.x + q.y + q.z, 2.0);
        s.albedo = mix(vec3(0.95, 0.95, 0.92), h.col, c);
        s.refl = 0.14; s.spec = 0.8; s.shin = 80.0;
    } else if (h.mat == MAT_MARBLE) {
        float v = fbm(p * 0.18);
        float vein = abs(sin(p.x * 0.25 + p.y * 0.15 + v * 9.0));
        vein = pow(vein, 0.25);
        s.albedo = mix(h.col * 0.35, h.col, vein);
        s.refl = 0.07; s.spec = 0.7; s.shin = 70.0;
    } else if (h.mat == MAT_ROCK) {
        // Bryce-style terrain on a rock: bumpy normal, grass on "up" faces, stone on cliffs, snow on peaks
        vec3 q = (pu - h.center) * 0.45;
        float e = 0.25;
        float b0 = fbm3(q);
        vec3 grad = vec3(fbm3(q + vec3(e, 0, 0)) - b0, fbm3(q + vec3(0, e, 0)) - b0, fbm3(q + vec3(0, 0, e)) - b0) / e;
        s.n = normalize(h.n - grad * 0.7);
        float up = dot(s.n, vec3(0, 1, 0));
        vec3 stone = mix(vec3(0.42, 0.36, 0.30), vec3(0.62, 0.55, 0.47), fbm3(q * 3.0));
        vec3 grass = mix(vec3(0.20, 0.38, 0.12), vec3(0.42, 0.52, 0.20), fbm3(q * 2.0 + 5.0));
        vec3 snow = vec3(0.95, 0.96, 1.0);
        s.albedo = mix(stone, grass, smoothstep(0.35, 0.65, up + (b0 - 0.5) * 0.6));
        float hgt = dot(pu - h.center, vec3(0, 1, 0)) / max(h.ext.w, 1.0);
        s.albedo = mix(s.albedo, snow, smoothstep(0.72, 0.9, hgt + (b0 - 0.5) * 0.4) * smoothstep(0.2, 0.6, up));
        s.refl = 0.02; s.spec = 0.15; s.shin = 12.0;
    } else if (h.mat == MAT_EMISSIVE) {
        s.emit = h.col * 2.2; s.diffuse = 0.0; s.refl = 0.0; s.spec = 0.0;
    } else if (h.mat == MAT_PLAYER) {
        int part = int(h.ext.x + 0.5);
        float glow = h.ext.y;
        if (part == 0) {        // hull: glossy enamel in the team colour
            s.albedo = h.col * 0.8;
            s.refl = 0.06; s.spec = 1.0; s.shin = 110.0;
        } else if (part == 1) { // canopy: dark tinted glass
            s.albedo = vec3(0.03, 0.05, 0.08); s.refl = 0.7; s.spec = 1.0; s.shin = 300.0;
            s.emit = h.col * 0.25;
        } else if (part == 2 || part == 5) { // chrome pods and barrel
            s.albedo = vec3(0.85, 0.87, 0.92); s.refl = 0.85; s.spec = 1.0; s.shin = 200.0; s.diffuse = 0.1;
        } else if (part == 3 || part == 6) { // exhausts and muzzle glow in team colour
            s.albedo = h.col; s.emit = h.col * 1.1; s.refl = 0.0; s.spec = 0.0; s.diffuse = 0.2;
        } else {                // wings and fins: pearl white
            s.albedo = vec3(0.9, 0.9, 0.86); s.refl = 0.08; s.spec = 0.9; s.shin = 90.0;
        }
        if (glow > 0.01) s.emit += h.col * 0.9 * glow; // spawn shimmer
    }
    return s;
}

vec3 lightSurf(Surf s, vec3 p, vec3 rd, bool doShadow) {
    vec3 n = s.n;
    vec3 sd = S.sun.xyz;
    float ndl = max(dot(n, sd), 0.0);
    float sh = 1.0;
    if (doShadow && ndl > 0.0) sh = shadowed(p, n) ? 0.0 : 1.0;
    vec3 sunCol = vec3(1.0, 0.94, 0.82) * 1.35;
    vec3 amb = mix(vec3(0.38, 0.36, 0.44), vec3(0.45, 0.58, 0.85), n.y * 0.5 + 0.5) * 0.42;
    vec3 c = s.albedo * (amb + sunCol * ndl * sh) * s.diffuse;
    vec3 hv = reflect(rd, n);
    c += sunCol * s.spec * pow(max(dot(hv, sd), 0.0), s.shin) * sh;
    c += s.emit;
    return c;
}

vec3 fogged(vec3 c, vec3 rd, float t) {
    float k = t * S.misc.y;
    float f = 1.0 - exp(-k * sqrt(k) * 3.5);
    return mix(c, skyColor(rd, false), clamp(f, 0.0, 1.0));
}

// ---------------- rail trails ----------------
// Trails are drawn once, along the shot's true unwrapped path from the nearest image of the shooter,
// instead of being repeated in every tile. They fade fast.
vec3 trailGlow(vec3 rd, float tmax) {
    vec3 g = vec3(0);
    for (int i = 0; i < S.counts.z; i++) {
        vec3 a = S.trails[i * 2].xyz, b = S.trails[i * 2 + 1].xyz;
        float alpha = S.trails[i * 2].w, w = S.trails[i * 2 + 1].w;
        vec3 u = b - a;
        float lu = length(u);
        if (lu < 1e-3) continue;
        u /= lu;
        // closest points between camera ray (origin 0) and the trail segment
        float uv = dot(rd, u);
        float den = 1.0 - uv * uv;
        if (den < 1e-6) continue;
        float tr = (dot(a, rd) - uv * dot(a, u)) / den;
        float ts = (uv * dot(a, rd) - dot(a, u)) / den;
        tr = clamp(tr, 0.0, tmax);
        ts = clamp(ts, 0.0, lu);
        float d = length(rd * tr - (a + u * ts));
        float persp = max(tr, 1.0);
        float core = exp(-(d * d) / (w * w * 0.25));
        float halo = exp(-d / (w * 3.0 + persp * 0.004)) * 0.35;
        // brighter close to the muzzle, fading towards the end
        float along = 1.0 - 0.6 * (ts / lu);
        g += S.tcol[i].rgb * alpha * along * (core * 2.0 + halo);
    }
    return g;
}

// ---------------- HUD ----------------
uint textChar(int col, int row) {
    int idx = row * S.hud.x + col;
    uint w = B.text[idx >> 4][(idx >> 2) & 3];
    return (w >> (8 * (idx & 3))) & 0xFFu;
}
bool glyphBit(uint code, int x, int y) {
    // 5x7 glyph rows packed: rows 0..3 in word 0 (5 bits each), rows 4..6 in word 1
    if (code < 32u || code > 95u) return false;
    int g = int(code) - 32;
    int wi = g * 2 + (y >= 4 ? 1 : 0);
    uint w = B.font[wi >> 2][wi & 3];
    int r = y >= 4 ? y - 4 : y;
    return ((w >> (r * 5 + (4 - x))) & 1u) != 0u;
}
vec4 hudText(vec2 px) {
    int sc = S.hud.z;
    int cw = 6 * sc, ch = 9 * sc;
    vec4 res = vec4(0);
    // shadow pass then glyph pass
    for (int pass = 0; pass < 2; pass++) {
        vec2 q = px - (pass == 0 ? vec2(sc) : vec2(0));
        int col = int(q.x) / cw, row = int(q.y) / ch;
        if (q.x < 0.0 || q.y < 0.0 || col >= S.hud.x || row >= S.hud.y) continue;
        uint c = textChar(col, row);
        bool alt = (c & 0x80u) != 0u;
        c &= 0x7Fu;
        if (c >= 97u && c <= 122u) c -= 32u;
        int gx = (int(q.x) - col * cw) / sc, gy = (int(q.y) - row * ch) / sc - 1;
        bool on = c == 127u ? true : (gx < 5 && gy >= 0 && gy < 7 && glyphBit(c, gx, gy));
        if (on) {
            if (pass == 0) res = vec4(0, 0, 0, 0.75);
            else res = vec4(alt ? vec3(1.0, 0.82, 0.3) : vec3(0.92, 0.96, 1.0), 1.0);
        }
    }
    return res;
}

// Shades what a ray sees between t0 and t1 (distances from the camera). The ray starts at ro + rd * t0,
// so nothing nearer than t0 can block it. Returns false (and leaves col alone) when it hits nothing.
bool shadeRange(vec3 ro, vec3 rd, float t0, float t1, int dbg, out vec3 col, out float dist) {
    Hit h;
    vec3 o = ro + rd * t0;
    col = vec3(0);
    dist = t1;
    if (!traceGrid(o, rd, t1 - t0, false, h)) return false;
    float t = h.t + t0;
    dist = t;
    vec3 p = o + rd * h.t;
    Surf s = material(h, p, rd);
    float lod = smoothstep(L * 1.0, L * 3.0, t);
    s.spec *= 1.0 - lod;
    if (lod > 0.0) {
        // far away: replace mirror detail by an average sky reflection
        vec3 avg = mix(vec3(0.55, 0.62, 0.78), vec3(0.75, 0.82, 0.95), s.n.y * 0.5 + 0.5);
        s.albedo = mix(s.albedo, s.albedo * (s.diffuse + s.refl * 1.2) + avg * s.refl * 0.3, lod * (s.refl > 0.5 ? 1.0 : 0.0));
        s.diffuse = mix(s.diffuse, 1.0, lod * (s.refl > 0.5 ? 1.0 : 0.0));
    }
    col = lightSurf(s, p, rd, t < L * 2.5 && (dbg & 1) == 0);
    float fres = s.refl + (1.0 - s.refl) * pow(clamp(1.0 - dot(-rd, s.n), 0.0, 1.0), 5.0) * (s.refl > 0.05 ? 0.6 : 0.1);
    fres *= 1.0 - lod;
    // Real reflection rays only for mirrors (chrome, gold, chrome ship parts). Glossy paint and the
    // beams reflect a cheap sky/haze estimate instead: it looks the same and halves the frame cost.
    bool mirror = (h.mat == MAT_CHROME || h.mat == MAT_GOLD || (h.mat == MAT_PLAYER && s.refl > 0.8)) && t < L * 2.0;
    if (fres > 0.03 && !mirror) {
        vec3 rr = reflect(rd, s.n);
        vec3 env = fogged(skyColor(rr, false), rr, L * 1.2 + t) * 0.85;
        bool metal = h.mat == MAT_LATTICE;
        col = mix(col, env * (metal ? s.albedo : vec3(1)), clamp(fres, 0.0, 1.0));
    }
    if (fres > 0.03 && mirror && (dbg & 2) == 0) {
        vec3 rr = reflect(rd, s.n);
        Hit h2;
        vec3 rc;
        float rmax = S.misc.z > 0.5 ? L * 1.5 : L * 0.75;
        if (traceGrid(p + s.n * 0.01, rr, rmax, false, h2)) {
            vec3 p2 = p + s.n * 0.01 + rr * h2.t;
            Surf s2 = material(h2, p2, rr);
            rc = lightSurf(s2, p2, rr, false);
            if (s2.refl > 0.5) rc = mix(rc, skyColor(reflect(rr, s2.n), true) * s2.albedo, s2.refl * 0.7);
            rc = fogged(rc, rr, h2.t + t);
            // distant reflected tiles alias into speckle: fade them to the sky
            rc = mix(rc, skyColor(rr, false), smoothstep(rmax * 0.3, rmax, h2.t));
        } else {
            rc = fogged(skyColor(rr, true), rr, rmax + t);
        }
        bool metal = h.mat == MAT_CHROME || h.mat == MAT_GOLD || h.mat == MAT_LATTICE || (h.mat == MAT_PLAYER && s.refl > 0.8);
        col = mix(col, rc * (metal ? s.albedo : vec3(1)), clamp(fres, 0.0, 1.0));
    }
    col = fogged(col, rd, t);
    return true;
}

void main() {
    L = S.lat[0].w;
    vec2 ndc = uv * 2.0 - 1.0;
    vec3 rd = normalize(S.cam_fwd.xyz + S.cam_right.xyz * ndc.x * S.cam_right.w - S.cam_up.xyz * ndc.y * S.cam_up.w);
    vec3 ro = S.cam_pos.xyz;
    float maxDist = S.sun.w;
    int dbg = S.hud.w;
    if ((dbg & 4) != 0) maxDist *= 0.5;
    // Two layers: copies beyond FAR_SPLIT rooms (already in haze) are traced at half resolution by a
    // first pass (pc.mode 1) into farTex; this full-resolution pass traces only the near part and falls
    // back to that layer. The layer contains everything past the split, so it can be filtered freely.
    float split = (dbg & 16) != 0 ? maxDist : min(L * FAR_SPLIT, maxDist);
    if ((dbg & 128) != 0) { Hit hh; bool hit = traceGrid(ro, rd, maxDist, false, hh); outColor = vec4(hit ? hh.n * 0.5 + 0.5 : vec3(0), 1); return; }
    vec3 col;
    float total;
    if (pc.mode == 1) {
        if (!shadeRange(ro, rd, split, maxDist, dbg, col, total)) col = skyColor(rd, true);
        outColor = vec4(col, 1.0);
        if ((dbg & 32) != 0) outColor = vec4(gSteps, gTests, 0, 1);
        return;
    }
    if (!shadeRange(ro, rd, 0.0, split, dbg, col, total)) {
        total = maxDist * 4.0;
        col = split < maxDist ? texture(farTex, uv).rgb : skyColor(rd, true);
    }
    if ((dbg & 8) != 0) { outColor = vec4(col, 1); return; }
    if ((dbg & 64) != 0) { outColor = vec4(gSph / 1024.0, gSeg / 1024.0, gBox / 1024.0, 1); return; }
    if ((dbg & 32) != 0) {
        // work per screen pixel: this pass plus the far layer's share
        vec2 ratio = vec2(textureSize(farTex, 0)) / S.res.xy;
        vec2 far = split < maxDist ? texture(farTex, uv).rg * ratio.x * ratio.y : vec2(0);
        outColor = vec4((gSteps + far.x) / 1024.0, (gTests + far.y) / 2048.0, 0, 1);
        return;
    }
    if (S.counts.w > 0) col += flashGlow(ro, rd, total);
    col += trailGlow(rd, total);


    // tone map + gentle Bryce-like warmth, gamma
    col = col / (1.0 + col * 0.25);
    col = pow(max(col, 0.0), vec3(1.0 / 2.2));

    // vignette
    col *= 1.0 - 0.25 * pow(length(ndc) * 0.7, 2.5);

    // HUD: overlays scale with the output resolution, not the render scale
    vec2 opx = uv * S.res.zw;
    vec2 c = opx - S.res.zw * 0.5;
    float sc = float(S.hud.z);
    float r = length(c);
    // crosshair: dot + reload ring (hudcol.x < 0 hides it, e.g. in menus)
    bool showX = S.hudcol.x >= 0.0;
    float xh = 0.0;
    xh += 1.0 - smoothstep(1.2 * sc, 1.8 * sc, r);
    float ring = abs(r - 9.0 * sc);
    float a = atan(c.x, -c.y) / 6.2831853 + 0.5;
    float reloadOn = step(a, S.hudcol.x);
    vec3 ringCol = S.hudcol.x >= 1.0 ? vec3(0.4, 1.0, 0.6) : vec3(1.0, 0.7, 0.2);
    float ringA = (1.0 - smoothstep(0.5 * sc, 1.1 * sc, ring)) * (0.25 + 0.75 * reloadOn);
    if (showX) {
        col = mix(col, ringCol, ringA * 0.85);
        col = mix(col, vec3(1.0), xh);
    }
    // hit marker
    if (S.hudcol.z > 0.0) {
        vec2 ac = abs(c);
        float diag = abs(ac.x - ac.y);
        float hm = (1.0 - smoothstep(0.6 * sc, 1.4 * sc, diag)) * step(13.0 * sc, ac.x + ac.y) * step(ac.x + ac.y, 24.0 * sc);
        col = mix(col, vec3(1.0, 0.25, 0.2), hm * S.hudcol.z);
    }
    // death / damage tint
    col = mix(col, vec3(0.5, 0.05, 0.05), S.hudcol.y * 0.6);
    col = mix(col, vec3(dot(col, vec3(0.33))) * vec3(0.9, 0.85, 1.0), S.hudcol.w * 0.8);

    col *= 1.0 - 0.5 * S.misc.w;  // menus dim the scene behind them
    vec4 t = hudText(opx);
    col = mix(col, t.rgb, t.a);
    outColor = vec4(col, 1.0);
}
