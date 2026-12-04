// Potark gameplay: one periodic cube, 6DoF players, instagib rails, bots.
#pragma once
#include "pmath.h"
#include "gpu_scene.h"
#include "input.h"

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
    // networking
    bool remote;          // controlled by a network client (server side)
    uint8_t spawnCount;   // increments on every spawn so clients can snap to it
    uint32_t lastSeq;     // last command sequence applied
    uint32_t viewTick;    // server tick the client was looking at (lag compensation)
    float skill;
};

// One frame of a human player's controls. Mouse look happens on the client, so the command carries the
// resulting orientation.
enum { BTN_FWD = 1, BTN_BACK = 2, BTN_LEFT = 4, BTN_RIGHT = 8, BTN_UP = 16, BTN_DOWN = 32, BTN_FIRE = 64, BTN_BOOST = 128 };
struct PlayerCmd {
    uint32_t seq;
    float dt;
    quat rot;
    uint8_t buttons;
};

// A rail shot, replicated to clients as an event.
struct ShotEvent {
    uint32_t id;
    int8_t shooter, victim;
    uint8_t crossings;
    v3 origin, dir;
    float length;
};
enum { MAXEV = 32, HIST = 64 };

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
    double time;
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
    // networking
    bool isServer, isClient;
    uint32_t tick;                 // server simulation tick (60 Hz)
    v3 histPos[HIST][MAXP];        // positions per tick, for lag-compensated rails
    bool histAlive[HIST][MAXP];
    ShotEvent events[MAXEV];
    uint32_t nextEvent;
    int defaultBots;
};

extern Game G;

void game_init(int bots, float skill, bool withLocalPlayer);
void game_update(float dt);
void player_cmd(int i, const PlayerCmd &c);           // apply one human command (move, boost, fire)
PlayerCmd make_cmd(const Input &in, quat &rot, float dt, float sens, uint32_t seq);  // local mouse/keys -> cmd
void game_spawn(int i);
void game_record_history();
void game_shot_visual(const ShotEvent &e, bool trail);  // trail, flash, kill feed, sounds
int game_take_slot(const char *name);                  // server: give a bot slot to a joining human
void game_release_slot(int i);                         // server: hand the slot back to a bot
RayHit game_raycast(v3 o, v3 d, float maxDist, int ignorePlayer, bool hitPlayers);
v3 wrap(v3 p);
v3 nearest_delta(v3 from, v3 to);   // minimal-image vector from -> to

// audio events (audio.cpp)
enum Sfx { SFX_RAIL, SFX_KILL, SFX_DIE, SFX_BOOST, SFX_SPAWN, SFX_HIT_GEOM };
void audio_init();
void audio_shutdown();
void audio_play(Sfx s, float vol, float pan);
void audio_set_volume(float v);
