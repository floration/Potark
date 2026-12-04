#include "net.h"
#include <stdio.h>

#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
typedef int socklen_t;

#include <mmsystem.h>
bool net_init() {
    timeBeginPeriod(1);
    WSADATA w;
    return WSAStartup(MAKEWORD(2, 2), &w) == 0;
}
void net_close(intptr_t s) { closesocket((SOCKET)s); }
static bool set_nonblock(intptr_t s) {
    u_long on = 1;
    return ioctlsocket((SOCKET)s, FIONBIO, &on) == 0;
}
double net_time() {
    static LARGE_INTEGER f, t0;
    if (!f.QuadPart) { QueryPerformanceFrequency(&f); QueryPerformanceCounter(&t0); }
    LARGE_INTEGER t;
    QueryPerformanceCounter(&t);
    return (double)(t.QuadPart - t0.QuadPart) / (double)f.QuadPart;
}
void net_sleep_ms(int ms) { Sleep(ms); }
#else
#include <sys/socket.h>
#include <netinet/in.h>
#include <arpa/inet.h>
#include <netdb.h>
#include <fcntl.h>
#include <unistd.h>
#include <time.h>

bool net_init() { return true; }
void net_close(intptr_t s) { close((int)s); }
static bool set_nonblock(intptr_t s) { return fcntl((int)s, F_SETFL, fcntl((int)s, F_GETFL, 0) | O_NONBLOCK) == 0; }
double net_time() {
    static struct timespec t0;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    if (!t0.tv_sec && !t0.tv_nsec) t0 = t;
    return (double)(t.tv_sec - t0.tv_sec) + (double)(t.tv_nsec - t0.tv_nsec) * 1e-9;
}
void net_sleep_ms(int ms) { usleep(ms * 1000); }
#endif

intptr_t net_open(uint16_t port, bool loopbackOnly) {
    intptr_t s = (intptr_t)socket(AF_INET, SOCK_DGRAM, IPPROTO_UDP);
    if (s < 0) return -1;
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_port = htons(port);
    a.sin_addr.s_addr = htonl(loopbackOnly ? INADDR_LOOPBACK : INADDR_ANY);
    if (bind(s, (sockaddr *)&a, sizeof(a)) != 0 || !set_nonblock(s)) {
        net_close(s);
        return -1;
    }
    return s;
}

bool net_resolve(const char *host, uint16_t port, NetAddr *out) {
    addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_DGRAM;
    if (getaddrinfo(host, NULL, &hints, &res) != 0 || !res) return false;
    out->ip = ((sockaddr_in *)res->ai_addr)->sin_addr.s_addr;
    out->port = htons(port);
    freeaddrinfo(res);
    return true;
}

bool net_send(intptr_t s, const NetAddr &to, const void *data, int len) {
    sockaddr_in a;
    memset(&a, 0, sizeof(a));
    a.sin_family = AF_INET;
    a.sin_addr.s_addr = to.ip;
    a.sin_port = to.port;
    return sendto(s, (const char *)data, len, 0, (sockaddr *)&a, sizeof(a)) == len;
}

int net_recv(intptr_t s, NetAddr *from, void *buf, int cap) {
    sockaddr_in a;
    socklen_t al = sizeof(a);
    int r = (int)recvfrom(s, (char *)buf, cap, 0, (sockaddr *)&a, &al);
    if (r <= 0) return 0;
    from->ip = a.sin_addr.s_addr;
    from->port = a.sin_port;
    return r;
}

const char *net_addr_str(const NetAddr &a) {
    static char b[32];
    const uint8_t *ip = (const uint8_t *)&a.ip;
    snprintf(b, sizeof(b), "%u.%u.%u.%u:%u", ip[0], ip[1], ip[2], ip[3], (unsigned)ntohs(a.port));
    return b;
}
