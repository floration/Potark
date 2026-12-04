// Shared by the visibility raster pass (vis.vert / vis.frag) and the shading pass (scene.frag).
#define MAXS 64
#define MAXB 24
#define MAXT 16
#define MAXF 16
#define TEXTU4 600
#define MAXSEG 160
#define GN 8
#define MAXIMG 6144
#define MAXEDGE 64

layout(std140, binding = 0) uniform Scene {
    vec4 cam_pos;    // xyz camera (inside the room), w = room scale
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
    ivec4 vis;         // visible lattice images, spheres, boxes, beams
} S;
layout(std430, binding = 1) readonly buffer SceneB {
    vec4 cam_pos;    // xyz camera (inside the room), w = room scale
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
    ivec4 vis;
    vec4 segs[MAXSEG * 2]; // room-edge beams: a, b
    uvec4 grid[GN * GN * GN * 2];  // per sub-cell: (sph lo, sph hi, boxes, beams 0) (beams 1..4)
    vec4 imgs[MAXIMG];     // lattice offsets of the room copies in view, nearest first
    vec4 edges[MAXEDGE * 2];  // room edges, one per class modulo the lattice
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


layout(push_constant) uniform PC { int kind; int count; int pad0, pad1; } pc;  // raster pass: object kind and count

vec3 toU(vec3 p) { return vec3(dot(S.latinv[0].xyz, p), dot(S.latinv[1].xyz, p), dot(S.latinv[2].xyz, p)); }
vec3 fromU(vec3 u) { return S.lat[0].xyz * u.x + S.lat[1].xyz * u.y + S.lat[2].xyz * u.z; }
vec3 imageOff(vec3 usc, vec3 c) { return fromU(round(usc - toU(c))); }
float depthFar() { return S.sun.w * 1.5 + 1.0; }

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

// pixel -> view ray (same mapping in every pass)
vec3 pixelRay(vec2 uv) {
    vec2 ndc = uv * 2.0 - 1.0;
    return normalize(S.cam_fwd.xyz + S.cam_right.xyz * ndc.x * S.cam_right.w - S.cam_up.xyz * ndc.y * S.cam_up.w);
}
