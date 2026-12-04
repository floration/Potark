// Potark dedicated server: headless, no Vulkan, no window. Build with build_server.sh (Linux) or
// build.bat (Windows, PotarkServer.exe).
#include "game.h"
#include "net.h"
#include "proto.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <signal.h>

void audio_play(Sfx, float, float) {}  // the server is silent

struct Client {
    bool used;
    int vote;   // map this player voted for, or -1
    NetAddr addr;
    int slot;
    double lastHeard;
};
static Client s_cl[MAXP];
static intptr_t s_sock;
static volatile bool s_quit;
static char s_name[32] = "Potark server";

static void on_signal(int) { s_quit = true; }

static void header(PacketW &w, MsgType t) {
    w.put(PROTO_MAGIC);
    w.put((uint8_t)t);
}

static void send_info(const NetAddr &to) {
    PacketW w;
    header(w, MSG_INFO);
    uint8_t n = 0;
    for (int i = 0; i < G.nPl; i++) if (G.pl[i].active) n++;
    w.put(n);
    for (int i = 0; i < G.nPl; i++) {
        const Player &p = G.pl[i];
        if (!p.active) continue;
        w.put((uint8_t)i);
        w.put((uint8_t)(p.bot ? 1 : 0));
        char name[16] = {};
        snprintf(name, sizeof(name), "%s", p.name);
        w.bytes(name, 16);
        w.put(p.col.x); w.put(p.col.y); w.put(p.col.z);
    }
    net_send(s_sock, to, w.buf, w.n);
}

static void send_snapshot(const Client &c) {
    PacketW w;
    header(w, MSG_SNAP);
    w.put(G.tick);
    w.put((uint8_t)G.map);
    w.put(G.pl[c.slot].lastSeq);
    w.put(G.matchOver);
    char win[16] = {};
    snprintf(win, sizeof(win), "%s", G.winner);
    w.bytes(win, 16);
    uint8_t n = 0;
    for (int i = 0; i < G.nPl; i++) if (G.pl[i].active) n++;
    w.put(n);
    for (int i = 0; i < G.nPl; i++) {
        const Player &p = G.pl[i];
        if (!p.active) continue;
        w.put((uint8_t)i);
        w.put((uint8_t)(PF_ACTIVE | (p.alive ? PF_ALIVE : 0) | (p.bot ? PF_BOT : 0)));
        w.put(p.spawnCount);
        w.put((int16_t)p.frags);
        w.put((int16_t)p.deaths);
        w.put(p.pos.x); w.put(p.pos.y); w.put(p.pos.z);
        w.put(p.vel.x); w.put(p.vel.y); w.put(p.vel.z);
        w.put(p.rot.x); w.put(p.rot.y); w.put(p.rot.z); w.put(p.rot.w);
        w.put(p.respawn);
        w.put(p.spawnGlow);
    }
    // the last 8 rail shots; clients skip the ids they already applied
    uint32_t first = G.nextEvent > 8 ? G.nextEvent - 7 : 1;
    uint8_t m = G.nextEvent >= first ? (uint8_t)(G.nextEvent - first + 1) : 0;
    if (G.nextEvent == 0) m = 0;
    w.put(m);
    for (uint32_t id = first; m && id <= G.nextEvent; id++) {
        const ShotEvent &e = G.events[id % MAXEV];
        w.put(e.id);
        w.put(e.shooter);
        w.put(e.victim);
        w.put(e.crossings);
        w.put(e.origin.x); w.put(e.origin.y); w.put(e.origin.z);
        w.put(e.dir.x); w.put(e.dir.y); w.put(e.dir.z);
        w.put(e.length);
    }
    net_send(s_sock, c.addr, w.buf, w.n);
}

static int find_client(const NetAddr &a) {
    for (int i = 0; i < MAXP; i++) if (s_cl[i].used && s_cl[i].addr == a) return i;
    return -1;
}

static void broadcast_text(const char *text) {
    PacketW w;
    header(w, MSG_TEXT);
    char t[64] = {};
    snprintf(t, sizeof(t), "%s", text);
    w.bytes(t, 64);
    for (int i = 0; i < MAXP; i++) if (s_cl[i].used) net_send(s_sock, s_cl[i].addr, w.buf, w.n);
    printf("[%u] %s\n", G.tick, text);
}

// Counts map votes; a strict majority of the connected humans switches the map at once.
static void tally_votes(int ci) {
    int humans = 0, count = 0;
    int want = ci >= 0 ? s_cl[ci].vote : -1;
    for (int i = 0; i < MAXP; i++)
        if (s_cl[i].used) { humans++; if (want >= 0 && s_cl[i].vote == want) count++; }
    if (want < 0 || humans == 0) return;
    int need = humans / 2 + 1;
    char b[96];
    snprintf(b, sizeof(b), "%s votes for %s (%d/%d)", G.pl[s_cl[ci].slot].name, map_name(want), count, need);
    broadcast_text(b);
    if (count >= need) {
        game_set_map(want);
        for (int i = 0; i < G.nPl; i++) G.pl[i].frags = G.pl[i].deaths = 0;
        G.matchOver = 0;
        for (int i = 0; i < MAXP; i++) s_cl[i].vote = -1;
        snprintf(b, sizeof(b), "Vote passed: now playing %s", map_name(G.map));
        broadcast_text(b);
    }
}

static void drop_client(int ci, const char *why) {
    Client &c = s_cl[ci];
    printf("[%u] %s (%s) left: %s\n", G.tick, G.pl[c.slot].name, net_addr_str(c.addr), why);
    game_release_slot(c.slot);
    c.used = false;
    for (int i = 0; i < MAXP; i++) if (s_cl[i].used) send_info(s_cl[i].addr);
}

static void handle(const NetAddr &from, const uint8_t *data, int len, double now) {
    PacketR r(data, len);
    if (r.get<uint32_t>() != PROTO_MAGIC) return;
    uint8_t type = r.get<uint8_t>();
    int ci = find_client(from);
    if (type == MSG_HELLO) {
        char name[17] = {};
        r.bytes(name, 16);
        for (int i = 0; name[i]; i++) if ((unsigned char)name[i] < 32 || (unsigned char)name[i] > 126) name[i] = '?';
        if (ci < 0) {
            for (int i = 0; i < MAXP; i++) if (!s_cl[i].used) { ci = i; break; }
            int slot = ci >= 0 ? game_take_slot(name) : -1;
            if (slot < 0) {
                PacketW w;
                header(w, MSG_FULL);
                net_send(s_sock, from, w.buf, w.n);
                return;
            }
            s_cl[ci] = {true, -1, from, slot, now};
            printf("[%u] %s joined from %s as slot %d\n", G.tick, G.pl[slot].name, net_addr_str(from), slot);
            for (int i = 0; i < MAXP; i++) if (s_cl[i].used && i != ci) send_info(s_cl[i].addr);
        }
        s_cl[ci].lastHeard = now;
        PacketW w;
        header(w, MSG_WELCOME);
        w.put((uint8_t)s_cl[ci].slot);
        w.put(G.tick);
        w.put((uint8_t)G.map);
        net_send(s_sock, from, w.buf, w.n);
        send_info(from);
        return;
    }
    if (ci < 0) return;
    Client &c = s_cl[ci];
    c.lastHeard = now;
    if (type == MSG_BYE) { drop_client(ci, "disconnected"); return; }
    if (type == MSG_VOTE) {
        uint8_t m = r.get<uint8_t>();
        if (r.bad || m >= map_count()) return;
        c.vote = m;
        tally_votes(ci);
        return;
    }
    if (type == MSG_CMDS) {
        Player &p = G.pl[c.slot];
        uint32_t viewTick = r.get<uint32_t>();
        uint8_t n = r.get<uint8_t>();
        for (int k = 0; k < n && !r.bad; k++) {
            PlayerCmd cmd;
            cmd.seq = r.get<uint32_t>();
            cmd.dt = r.get<float>();
            cmd.rot.x = r.get<float>(); cmd.rot.y = r.get<float>(); cmd.rot.z = r.get<float>(); cmd.rot.w = r.get<float>();
            cmd.buttons = r.get<uint8_t>();
            if (r.bad || cmd.seq <= p.lastSeq) continue;
            if (!(cmd.dt >= 0 && cmd.dt < 0.1f)) cmd.dt = 0;   // also rejects NaN
            float ql = cmd.rot.x * cmd.rot.x + cmd.rot.y * cmd.rot.y + cmd.rot.z * cmd.rot.z + cmd.rot.w * cmd.rot.w;
            if (!(ql > 0.5f && ql < 1.5f)) cmd.rot = p.rot;
            p.lastSeq = cmd.seq;
            p.viewTick = viewTick;
            player_cmd(c.slot, cmd);
        }
    }
}

static void usage() {
    printf("PotarkServer options:\n"
           "  -port N      UDP port (default %u)\n"
           "  -bots N      bots that fill empty slots (default 5)\n"
           "  -skill S     bot skill 0..1 (default 0.5)\n"
           "  -name NAME   server name for the log\n", DEFAULT_PORT);
}

int main(int argc, char **argv) {
    int port = DEFAULT_PORT, bots = 5;
    float skill = 0.5f;
    bool local = false;
    int map = 0;
    bool rotate = true;
    for (int i = 1; i < argc; i++) {
        bool more = i + 1 < argc;
        if (!strcmp(argv[i], "-port") && more) port = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-bots") && more) bots = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-skill") && more) skill = (float)atof(argv[++i]);
        else if (!strcmp(argv[i], "-local")) local = true;
        else if (!strcmp(argv[i], "-map") && more) map = atoi(argv[++i]);
        else if (!strcmp(argv[i], "-norotate")) rotate = false;
        else if (!strcmp(argv[i], "-name") && more) snprintf(s_name, sizeof(s_name), "%s", argv[++i]);
        else { usage(); return 0; }
    }
    setvbuf(stdout, NULL, _IONBF, 0);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    if (!net_init()) { fprintf(stderr, "network init failed\n"); return 1; }
    s_sock = net_open((uint16_t)port, local);
    if (s_sock < 0) { fprintf(stderr, "cannot bind UDP port %d\n", port); return 1; }
    game_init(bots, skill, false, map);
    G.isServer = true;
    G.rotateMaps = rotate;
    printf("%s listening on UDP %d with %d bots, map %s%s\n", s_name, port, bots, map_name(G.map), rotate ? " (rotating)" : "");

    const double step = 1.0 / TICK_HZ;
    double last = net_time(), acc = 0, lastStatus = last;
    uint8_t buf[2048];
    while (!s_quit) {
        double now = net_time();
        NetAddr from;
        int len;
        while ((len = net_recv(s_sock, &from, buf, sizeof(buf))) > 0) handle(from, buf, len, now);
        acc += now - last;
        last = now;
        if (acc > 0.25) acc = 0.25;
        while (acc >= step) {
            acc -= step;
            game_update((float)step);
            G.tick++;
            game_record_history();
            if (G.tick % SNAP_EVERY == 0)
                for (int i = 0; i < MAXP; i++) if (s_cl[i].used) send_snapshot(s_cl[i]);
            if (G.tick % TICK_HZ == 0)
                for (int i = 0; i < MAXP; i++) if (s_cl[i].used) send_info(s_cl[i].addr);
        }
        for (int i = 0; i < MAXP; i++)
            if (s_cl[i].used && now - s_cl[i].lastHeard > 8.0) drop_client(i, "timed out");
        if (now - lastStatus > 60) {
            lastStatus = now;
            int humans = 0;
            for (int i = 0; i < MAXP; i++) humans += s_cl[i].used;
            printf("[%u] %d player(s) connected\n", G.tick, humans);
        }
        net_sleep_ms(1);
    }
    printf("shutting down\n");
    net_close(s_sock);
    return 0;
}
