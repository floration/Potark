// UDP sockets and wall-clock helpers (Winsock on Windows, BSD sockets elsewhere). No platform window code,
// so the dedicated server links this without Vulkan or a display.
#pragma once
#include <stdint.h>
#include <string.h>

struct NetAddr {
    uint32_t ip;    // network byte order
    uint16_t port;  // network byte order
    bool operator==(const NetAddr &o) const { return ip == o.ip && port == o.port; }
};

bool net_init();
intptr_t net_open(uint16_t port, bool loopbackOnly = false);  // non-blocking UDP socket (port 0 = any); -1 on failure
void net_close(intptr_t s);
bool net_resolve(const char *host, uint16_t port, NetAddr *out);
bool net_send(intptr_t s, const NetAddr &to, const void *data, int len);
int net_recv(intptr_t s, NetAddr *from, void *buf, int cap);  // bytes, or 0 when nothing is waiting
const char *net_addr_str(const NetAddr &a);
double net_time();
void net_sleep_ms(int ms);

// Little helpers to build and parse packets.
struct PacketW {
    uint8_t buf[1400];
    int n = 0;
    template <class T> void put(const T &v) {
        if (n + (int)sizeof(T) <= (int)sizeof(buf)) { memcpy(buf + n, &v, sizeof(T)); n += sizeof(T); }
    }
    void bytes(const void *p, int len) {
        if (n + len <= (int)sizeof(buf)) { memcpy(buf + n, p, len); n += len; }
    }
};
struct PacketR {
    const uint8_t *p;
    int n, at = 0;
    bool bad = false;
    PacketR(const void *d, int len) : p((const uint8_t *)d), n(len) {}
    template <class T> T get() {
        T v{};
        if (at + (int)sizeof(T) <= n) { memcpy(&v, p + at, sizeof(T)); at += sizeof(T); }
        else bad = true;
        return v;
    }
    void bytes(void *d, int len) {
        if (at + len <= n) { memcpy(d, p + at, len); at += len; }
        else { bad = true; memset(d, 0, len); }
    }
};
