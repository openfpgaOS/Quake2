/* The OS's network services (of_udp.h, services 109..114), with QSIM_NET=1 in
 * the environment. The UDP sockets are real sockets of this computer, so a game
 * in qsim can join a real server. QSIM_NET=none is an OS without a ChisLink on
 * the link port. Without QSIM_NET the services are missing, as in an old OS.
 * This shows that the app is right; the OS's driver has its own test. */
#ifndef QSIM_NET_H
#define QSIM_NET_H
#include <stdint.h>

#define NET_SVC_FIRST 109
#define NET_SVC_LAST  114
#define NET_INSN_PER_US 40      /* about 2.4 cycles each at 95 MHz: time passes for the peer too */

int  net_active(void);
int  net_wifi(uint32_t info[9]);
int  net_open(uint16_t port);
void net_close(int sock);
int  net_send(int sock, uint32_t ip, uint16_t port, const void *data, uint32_t len);
int  net_recv(int sock, uint32_t *ip, uint16_t *port, void *data, uint32_t size, uint64_t vt_us);
int  net_resolve(const char *name, uint32_t *ip);
#endif
