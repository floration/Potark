// The play space is R^3 modulo a lattice L = { B k : k integer }. The room is the Voronoi cell of the
// origin (every point closer to 0 than to any other lattice point), so its shape follows from the
// lattice: cubic -> cube, orthorhombic -> box, hexagonal -> hex prism, FCC -> rhombic dodecahedron,
// stretched FCC -> elongated dodecahedron, BCC -> truncated octahedron.
#pragma once
#include "pmath.h"

enum { MAXEDGE = 64, MAXSEG = 160, GN = 8 };

struct Lattice {
    v3 b[3];        // basis vectors (columns of B)
    v3 inv[3];      // rows of B^-1
    float scale;    // cube root of the room volume
    int faces;
    v3 facet[16];   // lattice vectors whose bisector planes are the room's faces
    float facetD[16];
    float inradius;
    int nEdges;
    v3 ea[MAXEDGE], eb[MAXEDGE];  // room edges (Voronoi cell)
};
extern Lattice LAT;

void lat_set(v3 b0, v3 b1, v3 b2);
inline v3 lat_u(v3 p) { return v3(dot(LAT.inv[0], p), dot(LAT.inv[1], p), dot(LAT.inv[2], p)); }
inline v3 lat_p(v3 u) { return LAT.b[0] * u.x + LAT.b[1] * u.y + LAT.b[2] * u.z; }
v3 wrap(v3 p);                     // the image of p inside the room
v3 nearest_delta(v3 from, v3 to);  // shortest vector from -> any image of to
