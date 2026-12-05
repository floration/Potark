// Network client: predicts the local player, interpolates everyone else, replays the server's rails.
#include "client.h"
#include "game.h"
#include "net.h"
#include "proto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static intptr_t s_sock = -1;
static NetAddr s_server;
static char s_name[16];
static ClientState s_state = CL_OFF;
static double s_lastHello, s_lastHeard, s_lastSend;
static uint32_t s_seq;
static uint32_t s_lastEvent;
static bool s_haveClock;
static double s_clockOff;   // server tick = now * TICK_HZ + s_clockOff
static double s_renderTick;
static uint8_t s_mySpawn;
static bool s_first;

enum { CMDQ = 64, PRED = 512, SNAPS = 32 };
static PlayerCmd s_cmds[CMDQ];    // unacknowledged commands, oldest first
static int s_ncmd;
static uint32_t s_acked;
static PlayerCmd s_pending;
static bool s_havePending;
static int s_corrSmall, s_corrBig, s_snapsRx;
static float s_corrMax;

struct PredEntry { uint32_t seq; v3 pos; };
static PredEntry s_pred[PRED];

struct Snap {
    uint32_t tick;
    bool active[MAXP], alive[MAXP];
    v3 pos[MAXP];
    quat rot[MAXP];
};
static Snap s_snaps[SNAPS];
static int s_nsnap;

bool client_start(const char *host, const char *name) {
    char h[256];
    snprintf(h, sizeof(h), "%s", host);
    uint16_t port = DEFAULT_PORT;
    char *colon = strrchr(h, ':');
    if (colon) { *colon = 0; port = (uint16_t)atoi(colon + 1); }
    if (!net_init()) return false;
    if (!net_resolve(h, port, &s_server)) { printf("cannot resolve %s\n", h); return false; }
    const uint8_t *ip = (const uint8_t *)&s_server.ip;
    s_sock = net_open(0, ip[0] == 127);
    if (s_sock < 0) return false;
    snprintf(s_name, sizeof(s_name), "%s", name);
    s_state = CL_CONNECTING;
    s_lastHello = -10;
    s_lastHeard = net_time();
    printf("connecting to %s\n", net_addr_str(s_server));
    return true;
}

ClientState client_state() { return s_state; }

static void header(PacketW &w, MsgType t) {
    w.put(PROTO_MAGIC);
    w.put((uint8_t)t);
}

void client_stop() {
    if (s_sock < 0) return;
    printf("net: %d snapshots, prediction corrections %d small / %d over 0.5u (max %.2f)\n", s_snapsRx, s_corrSmall, s_corrBig, s_corrMax);
    PacketW w;
    header(w, MSG_BYE);
    for (int i = 0; i < 3; i++) net_send(s_sock, s_server, w.buf, w.n);
    net_close(s_sock);
    s_sock = -1;
    s_state = CL_OFF;
}

static void read_snapshot(PacketR &r) {
    s_snapsRx++;
    uint32_t tick = r.get<uint32_t>();
    uint8_t map = r.get<uint8_t>();
    uint32_t ack = r.get<uint32_t>();
    float matchOver = r.get<float>();
    if (!r.bad && map != G.map) game_set_map(map);
    char win[17] = {};
    r.bytes(win, 16);
    uint8_t n = r.get<uint8_t>();
    if (r.bad) return;
    // clock: estimate the server's current tick
    double now = net_time();
    double sample = tick - now * TICK_HZ;
    if (!s_haveClock || sample > s_clockOff + 30 || sample < s_clockOff - 30) { s_clockOff = sample; s_haveClock = true; }
    else s_clockOff += (sample - s_clockOff) * (sample > s_clockOff ? 0.2 : 0.02);

    // keep snapshots in tick order for interpolation
    if (s_nsnap > 0 && tick <= s_snaps[s_nsnap - 1].tick) return;
    if (s_nsnap == SNAPS) { memmove(s_snaps, s_snaps + 1, sizeof(Snap) * (SNAPS - 1)); s_nsnap--; }
    Snap &sn = s_snaps[s_nsnap++];
    memset(&sn, 0, sizeof(sn));
    sn.tick = tick;

    G.matchOver = matchOver;
    snprintf(G.winner, sizeof(G.winner), "%s", win);
    bool seen[MAXP] = {};
    for (int k = 0; k < n; k++) {
        uint8_t id = r.get<uint8_t>();
        uint8_t fl = r.get<uint8_t>();
        uint8_t spawnCount = r.get<uint8_t>();
        int16_t frags = r.get<int16_t>(), deaths = r.get<int16_t>();
        v3 pos, vel;
        quat rot;
        pos.x = r.get<float>(); pos.y = r.get<float>(); pos.z = r.get<float>();
        vel.x = r.get<float>(); vel.y = r.get<float>(); vel.z = r.get<float>();
        rot.x = r.get<float>(); rot.y = r.get<float>(); rot.z = r.get<float>(); rot.w = r.get<float>();
        float respawn = r.get<float>(), glow = r.get<float>();
        if (r.bad || id >= MAXP) return;
        seen[id] = true;
        if (id >= G.nPl) G.nPl = id + 1;
        Player &p = G.pl[id];
        p.active = (fl & PF_ACTIVE) != 0;
        p.bot = (fl & PF_BOT) != 0;
        p.frags = frags;
        p.deaths = deaths;
        p.respawn = respawn;
        sn.active[id] = p.active;
        sn.alive[id] = (fl & PF_ALIVE) != 0;
        sn.pos[id] = pos;
        sn.rot[id] = rot;
        if (id == G.me) {
            bool alive = (fl & PF_ALIVE) != 0;
            if (spawnCount != s_mySpawn || s_first) {
                // fresh spawn: take the server's position and facing
                s_mySpawn = spawnCount;
                s_first = false;
                p.pos = pos;
                p.vel = vel;
                p.rot = rot;
                p.spawnGlow = glow;
                for (int i = 0; i < PRED; i++) s_pred[i].seq = 0;
                if (alive) audio_play(SFX_SPAWN, 0.6f, 0);
            } else if (alive && p.alive) {
                // reconcile: compare with what we predicted for the acknowledged command
                PredEntry &pe = s_pred[ack % PRED];
                if (pe.seq == ack && ack != 0) {
                    v3 err = nearest_delta(pe.pos, pos);
                    if (len2(err) > 0.0004f) {
                        float el = len(err);
                        if (el > 0.5f) s_corrBig++; else s_corrSmall++;
                        s_corrMax = maxf(s_corrMax, el);
                        if (len(err) > 6) { p.pos = pos; p.vel = vel; }
                        else p.pos = wrap(p.pos + err);
                        for (int i = 0; i < PRED; i++)
                            if (s_pred[i].seq > ack) s_pred[i].pos = wrap(s_pred[i].pos + err);
                        pe.pos = pos;
                    }
                }
            }
            p.alive = alive;
        } else {
            p.spawnGlow = glow;
        }
    }
    for (int i = 0; i < MAXP; i++) if (!seen[i]) { G.pl[i].active = false; sn.active[i] = false; }
    // acknowledged commands leave the resend queue
    s_acked = ack;
    int keep = 0;
    for (int i = 0; i < s_ncmd; i++) if (s_cmds[i].seq > ack) s_cmds[keep++] = s_cmds[i];
    s_ncmd = keep;
    // rail events
    uint8_t m = r.get<uint8_t>();
    for (int k = 0; k < m; k++) {
        ShotEvent e;
        e.id = r.get<uint32_t>();
        e.shooter = r.get<int8_t>();
        e.victim = r.get<int8_t>();
        e.crossings = r.get<uint8_t>();
        e.origin.x = r.get<float>(); e.origin.y = r.get<float>(); e.origin.z = r.get<float>();
        e.dir.x = r.get<float>(); e.dir.y = r.get<float>(); e.dir.z = r.get<float>();
        e.length = r.get<float>();
        if (r.bad) return;
        if (e.id <= s_lastEvent || e.shooter < 0 || e.shooter >= MAXP || e.victim >= MAXP) continue;
        s_lastEvent = e.id;
        // our own trail was already drawn when we pulled the trigger
        game_shot_visual(e, e.shooter != G.me);
    }
}

static void read_info(PacketR &r) {
    uint8_t n = r.get<uint8_t>();
    for (int k = 0; k < n; k++) {
        uint8_t id = r.get<uint8_t>();
        uint8_t bot = r.get<uint8_t>();
        char name[17] = {};
        r.bytes(name, 16);
        v3 col;
        col.x = r.get<float>(); col.y = r.get<float>(); col.z = r.get<float>();
        if (r.bad || id >= MAXP) return;
        Player &p = G.pl[id];
        snprintf(p.name, sizeof(p.name), "%s", id == G.me ? "You" : name);
        p.bot = bot != 0;
        p.col = col;
    }
}

static void receive() {
    uint8_t buf[2048];
    NetAddr from;
    int len;
    while ((len = net_recv(s_sock, &from, buf, sizeof(buf))) > 0) {
        if (!(from == s_server)) continue;
        PacketR r(buf, len);
        if (r.get<uint32_t>() != PROTO_MAGIC) continue;
        uint8_t type = r.get<uint8_t>();
        s_lastHeard = net_time();
        if (type == MSG_WELCOME) {
            uint8_t slot = r.get<uint8_t>();
            uint32_t tick = r.get<uint32_t>();
            uint8_t map = r.get<uint8_t>();
            if (r.bad || slot >= MAXP) continue;
            if (map != G.map) game_set_map(map);
            if (s_state != CL_PLAYING) {
                G.me = slot;
                G.isClient = true;
                s_state = CL_PLAYING;
                s_first = true;
                s_clockOff = tick - net_time() * TICK_HZ;
                s_haveClock = true;
                printf("joined as slot %d\n", slot);
            }
        } else if (type == MSG_FULL) {
            s_state = CL_FULL;
        } else if (type == MSG_SNAP && s_state == CL_PLAYING) {
            read_snapshot(r);
        } else if (type == MSG_TEXT) {
            char t[65] = {};
            r.bytes(t, 64);
            if (!r.bad) game_message(t);
        } else if (type == MSG_INFO) {
            read_info(r);
        }
    }
}

// Places remote players along the snapshot timeline, INTERP_TICKS behind the newest data.
static void interpolate() {
    if (s_nsnap == 0) return;
    double rt = s_renderTick;
    int a = -1;
    for (int i = s_nsnap - 1; i >= 0; i--) if (s_snaps[i].tick <= rt) { a = i; break; }
    if (a < 0) a = 0;
    int b = a + 1 < s_nsnap ? a + 1 : a;
    const Snap &A = s_snaps[a], &B = s_snaps[b];
    float t = (b != a && B.tick > A.tick) ? clampf((float)((rt - A.tick) / (B.tick - A.tick)), 0, 1) : 0;
    for (int i = 0; i < MAXP; i++) {
        if (i == G.me) continue;
        Player &p = G.pl[i];
        if (!B.active[i]) continue;
        bool alive = t < 1 ? A.alive[i] : B.alive[i];
        if (A.alive[i] && B.alive[i] && len(nearest_delta(A.pos[i], B.pos[i])) < 12) {
            p.pos = wrap(A.pos[i] + nearest_delta(A.pos[i], B.pos[i]) * t);
            p.rot = qslerp(A.rot[i], B.rot[i], t);
        } else {
            p.pos = t < 0.5f ? A.pos[i] : B.pos[i];
            p.rot = t < 0.5f ? A.rot[i] : B.rot[i];
        }
        p.alive = alive;
    }
}

void client_frame(const PlayerCmd *cmd) {
    if (s_sock < 0) return;
    double now = net_time();
    receive();
    if (s_state == CL_CONNECTING && now - s_lastHello > 0.5) {
        s_lastHello = now;
        PacketW w;
        header(w, MSG_HELLO);
        char name[16] = {};
        snprintf(name, sizeof(name), "%s", s_name);
        w.bytes(name, 16);
        net_send(s_sock, s_server, w.buf, w.n);
    }
    if (now - s_lastHeard > 8.0 && s_state != CL_OFF) s_state = CL_LOST;
    if (s_state != CL_PLAYING) return;

    s_renderTick = now * TICK_HZ + s_clockOff - INTERP_TICKS;
    G.time = (now * TICK_HZ + s_clockOff) / TICK_HZ;
    interpolate();

    if (cmd && G.me >= 0) {
        // predict locally, remember the result, queue the command for sending
        // Frames are merged into commands of at least 1/120 s so very high frame rates don't flood the
        // link. Prediction runs per merged command, exactly as the server will run it, so the two agree;
        // the camera extrapolates through the still-open command.
        if (!s_havePending) { s_pending = *cmd; s_havePending = true; }
        else {
            s_pending.seq = cmd->seq;
            s_pending.dt += cmd->dt;
            s_pending.rot = cmd->rot;
            s_pending.buttons |= cmd->buttons;
        }
        if (s_pending.dt >= 1.0f / 120.0f) {
            player_cmd(G.me, s_pending);
            s_pred[s_pending.seq % PRED] = {s_pending.seq, G.pl[G.me].pos};
            if (s_ncmd == CMDQ) { memmove(s_cmds, s_cmds + 1, sizeof(PlayerCmd) * (CMDQ - 1)); s_ncmd--; }
            s_cmds[s_ncmd++] = s_pending;
            s_havePending = false;
        }
    }
    if (now - s_lastSend >= 1.0 / TICK_HZ && s_ncmd > 0) {
        s_lastSend = now;
        PacketW w;
        header(w, MSG_CMDS);
        w.put((uint32_t)(s_renderTick > 0 ? s_renderTick : 0));
        int first = s_ncmd > 48 ? s_ncmd - 48 : 0;
        w.put((uint8_t)(s_ncmd - first));
        for (int i = first; i < s_ncmd; i++) {
            const PlayerCmd &c = s_cmds[i];
            w.put(c.seq);
            w.put(c.dt);
            w.put(c.rot.x); w.put(c.rot.y); w.put(c.rot.z); w.put(c.rot.w);
            w.put(c.buttons);
        }
        net_send(s_sock, s_server, w.buf, w.n);
    }
}

uint32_t client_next_seq() { return ++s_seq; }
float client_pending_dt() { return s_havePending ? s_pending.dt : 0.0f; }

void client_vote_map(int map) {
    if (s_sock < 0 || s_state != CL_PLAYING) return;
    PacketW w;
    header(w, MSG_VOTE);
    w.put((uint8_t)map);
    net_send(s_sock, s_server, w.buf, w.n);
}
