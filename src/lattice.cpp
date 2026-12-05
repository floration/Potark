#include "lattice.h"
#include <string.h>
#include <stdlib.h>

Lattice LAT;

// Nearest image: round in lattice coordinates, then step across any room face the point is still
// outside of. Each step strictly shortens the vector, so this ends in the Voronoi cell.
static v3 reduce(v3 p) {
    v3 u = lat_u(p);
    v3 r = p - lat_p(v3(floorf(u.x + 0.5f), floorf(u.y + 0.5f), floorf(u.z + 0.5f)));
    if (len2(r) <= LAT.inradius * LAT.inradius) return r;
    for (int pass = 0; pass < 6; pass++) {
        bool moved = false;
        for (int i = 0; i < LAT.faces; i++) {
            float k = dot(r, LAT.facet[i]);
            if (k > LAT.facetD[i] * 1.0001f) { r -= LAT.facet[i]; moved = true; }
        }
        if (!moved) break;
    }
    return r;
}

v3 wrap(v3 p) { return reduce(p); }
v3 nearest_delta(v3 from, v3 to) { return reduce(to - from); }

static bool solve3(v3 n0, float d0, v3 n1, float d1, v3 n2, float d2, v3 &x) {
    v3 c12 = cross(n1, n2);
    float det = dot(n0, c12);
    if (fabsf(det) < 1e-6f) return false;
    x = (c12 * d0 + cross(n2, n0) * d1 + cross(n0, n1) * d2) / det;
    return true;
}

void lat_set(v3 b0, v3 b1, v3 b2) {
    memset(&LAT, 0, sizeof(LAT));
    LAT.b[0] = b0; LAT.b[1] = b1; LAT.b[2] = b2;
    float det = dot(b0, cross(b1, b2));
    LAT.inv[0] = cross(b1, b2) / det;
    LAT.inv[1] = cross(b2, b0) / det;
    LAT.inv[2] = cross(b0, b1) / det;
    LAT.scale = cbrtf(fabsf(det));

    // Voronoi cell: half-spaces n.x <= |n|^2/2 for lattice vectors n near the origin
    v3 n[124];
    float d[124];
    int np = 0;
    for (int z = -2; z <= 2; z++)
        for (int y = -2; y <= 2; y++)
            for (int x = -2; x <= 2; x++) {
                if (!x && !y && !z) continue;
                n[np] = lat_p(v3((float)x, (float)y, (float)z));
                d[np] = len2(n[np]) * 0.5f;
                np++;
            }
    const float eps = 1e-3f * LAT.scale;
    v3 vert[256];
    uint64_t act[256][2];  // which planes touch each vertex (bitset over 124 planes)
    int nv = 0;
    // candidate planes for vertices: the 26 nearest lattice directions are enough for these bases
    int cand[26], nc = 0;
    for (int i = 0; i < np && nc < 26; i++) {
        v3 k = lat_u(n[i]);
        if (fabsf(k.x) < 1.5f && fabsf(k.y) < 1.5f && fabsf(k.z) < 1.5f) cand[nc++] = i;
    }
    for (int a = 0; a < nc; a++)
        for (int b = a + 1; b < nc; b++)
            for (int c = b + 1; c < nc; c++) {
                v3 p;
                if (!solve3(n[cand[a]], d[cand[a]], n[cand[b]], d[cand[b]], n[cand[c]], d[cand[c]], p)) continue;
                bool ok = true;
                for (int i = 0; i < np && ok; i++)
                    if (dot(n[i], p) > d[i] + eps * len(n[i])) ok = false;
                if (!ok) continue;
                int found = -1;
                for (int v = 0; v < nv; v++)
                    if (len2(vert[v] - p) < eps * eps) { found = v; break; }
                if (found < 0 && nv < 256) {
                    found = nv++;
                    vert[found] = p;
                    act[found][0] = act[found][1] = 0;
                    for (int i = 0; i < np; i++)
                        if (fabsf(dot(n[i], p) - d[i]) < eps * len(n[i])) act[found][i >> 6] |= 1ull << (i & 63);
                }
            }
    // faces: planes touching 3+ vertices; edges: vertex pairs sharing two faces
    uint64_t facetMask[2] = {0, 0};
    for (int i = 0; i < np; i++) {
        int cnt = 0;
        for (int v = 0; v < nv; v++) cnt += (act[v][i >> 6] >> (i & 63)) & 1;
        if (cnt >= 3 && LAT.faces < 16) {
            facetMask[i >> 6] |= 1ull << (i & 63);
            LAT.facet[LAT.faces] = n[i];
            LAT.facetD[LAT.faces] = d[i];
            LAT.faces++;
        }
    }
    for (int i = 0; i < nv; i++)
        for (int j = i + 1; j < nv; j++) {
            int shared = __builtin_popcountll(act[i][0] & act[j][0] & facetMask[0]) +
                         __builtin_popcountll(act[i][1] & act[j][1] & facetMask[1]);
            if (shared >= 2 && LAT.nEdges < MAXEDGE) {
                LAT.ea[LAT.nEdges] = vert[i];
                LAT.eb[LAT.nEdges] = vert[j];
                LAT.nEdges++;
            }
        }
    LAT.inradius = 1e9f;
    for (int i = 0; i < LAT.faces; i++) LAT.inradius = minf(LAT.inradius, sqrtf(LAT.facetD[i] * 2.0f) * 0.5f);
}

// Room edges are shared by neighbouring copies (a cube edge by four cubes). Keep one edge of each
// class under lattice translation, so the raster pass draws every physical beam once.
static void unique_edges() {
    LAT.nUEdge = 0;
    for (int e = 0; e < LAT.nEdges; e++) {
        v3 m = (LAT.ea[e] + LAT.eb[e]) * 0.5f, d = norm(LAT.eb[e] - LAT.ea[e]);
        bool dup = false;
        for (int k = 0; k < LAT.nUEdge && !dup; k++) {
            v3 mk = (LAT.ua[k] + LAT.ub[k]) * 0.5f, dk = norm(LAT.ub[k] - LAT.ua[k]);
            if (fabsf(dot(d, dk)) < 0.999f) continue;
            v3 du = lat_u(m - mk);
            v3 fr(du.x - roundf(du.x), du.y - roundf(du.y), du.z - roundf(du.z));
            if (len2(lat_p(fr)) < 1e-3f) dup = true;
        }
        if (!dup) { LAT.ua[LAT.nUEdge] = LAT.ea[e]; LAT.ub[LAT.nUEdge] = LAT.eb[e]; LAT.nUEdge++; }
    }
}

void lat_build_images(float range) {
    unique_edges();
    LAT.roomR = 0;
    for (int e = 0; e < LAT.nEdges; e++) LAT.roomR = maxf(LAT.roomR, maxf(len(LAT.ea[e]), len(LAT.eb[e])));
    float rr = range + LAT.roomR;
    int lim[3];
    for (int i = 0; i < 3; i++) lim[i] = (int)ceilf(rr * len(LAT.inv[i])) + 1;
    LAT.nImg = 0;
    for (int z = -lim[2]; z <= lim[2]; z++)
        for (int y = -lim[1]; y <= lim[1]; y++)
            for (int x = -lim[0]; x <= lim[0]; x++) {
                v3 o = lat_p(v3((float)x, (float)y, (float)z));
                if (len(o) <= rr && LAT.nImg < MAXIMG) LAT.img[LAT.nImg++] = o;
            }
    qsort(LAT.img, LAT.nImg, sizeof(v3), [](const void *a, const void *b) {
        float la = len2(*(const v3 *)a), lb = len2(*(const v3 *)b);
        return la < lb ? -1 : (la > lb ? 1 : 0);
    });
}
