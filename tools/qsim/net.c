/* See net.h. */
#include "net.h"

#include <arpa/inet.h>
#include <fcntl.h>
#include <netdb.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>

static int mode = -1;                   /* 0 no services, 1 no ChisLink, 2 network */
static int fds[3];                      /* 1 and 2 */
static unsigned long sent, received, empty;

static void report(void)
{
    fprintf(stderr, "net: %lu packets sent, %lu received, %lu empty looks\n", sent, received, empty);
}

int net_active(void)
{
    if (mode < 0) {
        const char *s = getenv("QSIM_NET");
        mode = !s ? 0 : !strcmp(s, "none") ? 1 : 2;
        if (mode == 2) atexit(report);
    }
    return mode;
}

int net_wifi(uint32_t info[9])
{
    memset(info, 0, 36);
    if (net_active() < 2) return 0;     /* OF_WIFI_NO_ADAPTER */
    info[0] = 3;                        /* OF_WIFI_ON */
    info[1] = info[2] = INADDR_LOOPBACK;
    return 3;
}

int net_open(uint16_t port)
{
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(port) };
    int s = !fds[1] ? 1 : 2, one = 1;

    if (mode < 2 || fds[s]) return -1;
    fds[s] = socket(AF_INET, SOCK_DGRAM, 0);
    fcntl(fds[s], F_SETFL, O_NONBLOCK);
    setsockopt(fds[s], SOL_SOCKET, SO_BROADCAST, &one, sizeof one);
    if (!bind(fds[s], (void *)&sa, sizeof sa)) return s;
    close(fds[s]);
    fds[s] = 0;
    return -1;
}

static int is_open(int s) { return s > 0 && s < 3 && fds[s]; }

void net_close(int s)
{
    if (!is_open(s)) return;
    close(fds[s]);
    fds[s] = 0;
}

int net_send(int s, uint32_t ip, uint16_t port, const void *data, uint32_t len)
{
    struct sockaddr_in sa = { .sin_family = AF_INET, .sin_port = htons(port) };

    if (!is_open(s) || len > 1400) return -1;
    sa.sin_addr.s_addr = htonl(ip == 0xffffffffu ? INADDR_LOOPBACK : ip);
    sent++;
    return sendto(fds[s], data, len, 0, (void *)&sa, sizeof sa) < 0 ? 0 : (int)len;
}

/* The simulated time does not run ahead of the peer's. */
static void wait_for_peer(uint64_t vt)
{
    static uint64_t vt0, wall0;
    struct timespec t;
    clock_gettime(CLOCK_MONOTONIC, &t);
    uint64_t w = (uint64_t)t.tv_sec * 1000000u + (uint64_t)t.tv_nsec / 1000u;
    if (!wall0) { wall0 = w; vt0 = vt; }
    if (vt - vt0 > w - wall0) usleep((useconds_t)(vt - vt0 - (w - wall0)));
}

int net_recv(int s, uint32_t *ip, uint16_t *port, void *data, uint32_t size, uint64_t vt)
{
    struct sockaddr_in sa;
    socklen_t sl = sizeof sa;

    if (!is_open(s)) return -1;
    wait_for_peer(vt);
    ssize_t n = recvfrom(fds[s], data, size, 0, (void *)&sa, &sl);
    if (n <= 0) { empty++; return 0; }
    received++;
    *ip = ntohl(sa.sin_addr.s_addr);
    *port = ntohs(sa.sin_port);
    return (int)n;
}

int net_resolve(const char *name, uint32_t *ip)
{
    struct hostent *e = mode == 2 ? gethostbyname(name) : NULL;
    if (!e || e->h_addrtype != AF_INET) return -1;
    memcpy(ip, e->h_addr_list[0], 4);
    *ip = ntohl(*ip);
    return 0;
}
