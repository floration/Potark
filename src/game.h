// Potark gameplay: one periodic cube, 6DoF players, instagib rails, bots.
#pragma once
#include "pmath.h"
#include "gpu_scene.h"
#include "platform.h"

static const float CELL = 64.0f;          // edge of the play cube
static const float VIEW_TILES = 10.0f;    // visual tiling radius in cubes
static const float MAX_DIST = CELL * VIEW_TILES;  // render distance and rail range
static const float LATTICE_R = 0.7f;      // radius of the beams on the cube edges
static const float PLAYER_R = 1.3f;
static const float RAIL_COOLDOWN = 1.1f;
static const int MAXP = 12;
static const int FRAG_LIMIT = 15;

struct SphereObj {
    v3 c;
    float r;
    v3 col;
    int mat;
    v3 vel;   // for moving spheres (used when pushing players)
};
struct BoxObj {
    v3 c, h;
    v3 col;
    int mat;
};

struct Player {
    bool active, alive, bot;
    char name[16];
    v3 col;
    v3 pos, vel;
    quat rot;
    float reload;       // seconds until the rail can fire
    float boostCd;
    float respawn;      // seconds until respawn while dead
    float spawnGlow;
    int frags, deaths;
    // bot brain
    int target;
    float think, react, strafeT;
    v3 strafe, aimErr;
    v3 imageOff;   // which lattice image of the target the bot is aiming at
    bool los;
    float skill;
};

struct Trail {
    v3 origin, dir;
    float length;
    float age;
    v3 col;
    int shooter;
};
struct Flash {
    v3 pos;
    float r, age, life;
    v3 col;
};
struct KillMsg {
    char text[64];
    float age;
};

// Result of a wrapped ray cast. dist is the unwrapped travelled distance.
struct RayHit {
    bool hit;
    float dist;
    int player;     // -1 if geometry / nothing
    v3 pos;         // hit point in cell coordinates
    v3 n;
    int crossings;
};

struct Game {
    float time;
    SphereObj statics[24];
    int nStatic;
    SphereObj movers[32];
    int nMovers;
    BoxObj boxes[MAXB];
    int nBoxes;
    Player pl[MAXP];
    int nPl;
    int me;
    Trail trails[MAXT];
    Flash flashes[MAXF];
    KillMsg kills[6];
    float hitMarker;
    float matchOver;    // > 0: showing the winner
    char winner[32];
    Rng rng;
    bool trailsOn;
};

extern Game G;

void game_init(int bots, float skill);
void game_update(float dt, const Input &in, float sens, bool controlMe);
RayHit game_raycast(v3 o, v3 d, float maxDist, int ignorePlayer, bool hitPlayers);
v3 wrap(v3 p);
v3 nearest_delta(v3 from, v3 to);   // minimal-image vector from -> to

// audio events (audio.cpp)
enum Sfx { SFX_RAIL, SFX_KILL, SFX_DIE, SFX_BOOST, SFX_SPAWN, SFX_HIT_GEOM };
void audio_init();
void audio_shutdown();
void audio_play(Sfx s, float vol, float pan);
