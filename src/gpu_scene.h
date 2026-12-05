// CPU mirror of the std140 uniform block in shaders/scene.frag. Keep the two in sync.
#pragma once
#include <stdint.h>
#include "lattice.h"

enum { MAXS = 64, MAXB = 24, MAXT = 16, MAXF = 16, TEXTU4 = 600, TEXT_CHARS = TEXTU4 * 16 };

enum Mat { MAT_CHROME = 0, MAT_GLOSSY, MAT_CHECKER, MAT_ROCK, MAT_EMISSIVE, MAT_MARBLE, MAT_PLAYER, MAT_GOLD, MAT_LATTICE };

struct GpuScene {
    float cam_pos[4];
    float cam_right[4];
    float cam_up[4];
    float cam_fwd[4];
    float sun[4];
    float res[4];
    int32_t counts[4];
    int32_t hud[4];
    float hudcol[4];
    float misc[4];
    float spheres[MAXS][4];
    float smat[MAXS][4];
    float sext[MAXS][4];
    float boxes[MAXB * 2][4];
    float bmat[MAXB][4];
    float trails[MAXT * 2][4];
    float tcol[MAXT][4];
    float flashes[MAXF][4];
    float fcol[MAXF][4];
    uint32_t font[32][4];
    uint8_t text[TEXT_CHARS];
    float lat[3][4];      // basis vectors; w of lat[0] = room scale
    float latinv[3][4];   // rows of the inverse basis
    int32_t vis[4];       // visible room copies, spheres, boxes, beams
    int32_t style[4];     // x: 1 = PSX mode
    float segs[MAXSEG * 2][4];        // room-edge beams: a.xyz radius, b.xyz
    uint32_t grid[GN * GN * GN * 2][4];  // per sub-cell: (sph lo, sph hi, boxes, beams0) (beams1..4)
    float imgs[MAXIMG][4];   // offsets of the room copies in view, nearest first
    float edges[MAXEDGE * 2][4];  // room edges distinct modulo the lattice (raster beams)
};
