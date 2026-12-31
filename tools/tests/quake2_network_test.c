/* network_of.c against a pretend OS whose network is a queue: a local 10 Hz
 * server must not sleep on the client's render thread, single player leaves the
 * network alone, and packets keep their bytes and addresses. The OS's driver
 * has its own test (openfpgaCore, src/firmware/os/test/chislink). */
#include <assert.h>
#include <stdarg.h>
#include <arpa/inet.h>
#include "of_services.h"
#undef OF_SVC                   /* OF_PC has none */
#define OF_SVC (pretend_os)
static const struct of_services_table *pretend_os;
#include "../../src/quake2/openfpga/network_of.c"

cvar_t *dedicated;
static int now_ms, calls, state = OF_WIFI_ON, losses, join_at;
static char said[256];
static struct { int sock; uint32_t ip; uint16_t port; uint8_t data[1400]; uint32_t len; } q[8];
static unsigned q_in, q_out;
static int open_ports[3];

void Com_Printf(const char *f, ...) { va_list a; va_start(a, f); vsnprintf(said, sizeof(said), f, a); va_end(a); }
void Com_sprintf(char *d, int n, const char *f, ...) { va_list a; va_start(a, f); vsnprintf(d, n, f, a); va_end(a); }
char *va(const char *f, ...) { static char s[64]; va_list a; va_start(a, f); vsnprintf(s, sizeof(s), f, a); va_end(a); return s; }
short BigShort(short v) { return (short)htons((unsigned short)v); }
int Q_strlcpy(char *d, const char *s, int n) { return snprintf(d, n, "%s", s); }
int Sys_Milliseconds(void) { return now_ms; }
cvar_t *Cvar_Get(const char *name, const char *value, int flags) { static cvar_t v; v.value = atof(value); return &v; }

static int
os_wifi(int want, struct of_wifi_info *out)
{
	int st = state == OF_WIFI_JOINING && now_ms >= join_at ? OF_WIFI_ON : state;
	calls++;
	if (out) *out = (of_wifi_info_t){ st, st == OF_WIFI_ON ? 0xC0A80105 : 0, 0, 7, losses, 0, 0, 0, 0 };
	return st;
}
static int os_open(uint16_t port) { int i = open_ports[1] ? 2 : 1; calls++; open_ports[i] = port ? port : -1; return i; }
static void os_close(int s) { calls++; assert(open_ports[s]); open_ports[s] = 0; }
static int
os_send(int s, uint32_t ip, uint16_t port, const void *d, uint32_t len)
{
	calls++; assert(open_ports[s]);
	q[q_in % 8].sock = s; q[q_in % 8].ip = ip; q[q_in % 8].port = port; q[q_in % 8].len = len;
	memcpy(q[q_in++ % 8].data, d, len);
	return len;
}
static int
os_recv(int s, uint32_t *ip, uint16_t *port, void *d, uint32_t size)
{
	calls++; assert(open_ports[s]);
	if (q_in == q_out || q[q_out % 8].sock != s) return 0;
	*ip = q[q_out % 8].ip; *port = q[q_out % 8].port;
	memcpy(d, q[q_out % 8].data, Q_min(size, q[q_out % 8].len));
	return q[q_out++ % 8].len;
}
static int os_resolve(const char *n, uint32_t *ip) { calls++; *ip = 0x0A000001; return strcmp(n, "host.example") ? -1 : 0; }

static struct of_services_table os;

static void
network(void)
{
	static byte data[MAX_MSGLEN], big[MAX_MSGLEN];
	sizebuf_t msg = { .data = data, .maxsize = sizeof(data) };
	netadr_t a, from;

	for (int i = 0; i < MAX_MSGLEN; i++) big[i] = (byte)(i * 7);
	NET_Init();
	/* An old OS. */
	NET_Config(true);
	assert(strstr(said, "no link port") && !sockets[0] && !NET_StringToAdr("host.example", &a));
	os = (struct of_services_table){ .magic = OF_SVC_MAGIC, .count = (sizeof(os) - 12) / sizeof(void *),
		.wifi = os_wifi, .udp_open = os_open, .udp_close = os_close, .udp_send = os_send,
		.udp_recv = os_recv, .resolve = os_resolve };
	pretend_os = &os;
	/* Single player. */
	NET_Config(false);
	NET_SendPacket(NS_CLIENT, 5, "hello", net_local_adr);
	assert(NET_GetPacket(NS_SERVER, &from, &msg) && msg.cursize == 5 && NET_IsLocalAddress(from));
	assert(!NET_GetPacket(NS_SERVER, &from, &msg) && !calls);
	/* No ChisLink, no Wi-Fi. */
	state = OF_WIFI_NO_ADAPTER; NET_Config(true); assert(strstr(said, "No ChisLink") && now_ms < 21000 && net_problem[0] && !sockets[0]);
	state = OF_WIFI_JOINING; join_at = 1 << 30; NET_Config(true); assert(strstr(said, "error 7") && now_ms < 82000);
	join_at = now_ms + 9000; NET_Config(true); assert(strstr(said, "192.168.1.5") && !net_problem[0]);
	assert(open_ports[1] == -1 && open_ports[2] == PORT_SERVER);
	int c = open_ports[1]; q_in = q_out = 0; NET_Config(true); assert(open_ports[1] == c);
	/* Addresses. */
	assert(NET_StringToAdr("10.0.0.1:27911", &a) && !strcmp(NET_AdrToString(a), "10.0.0.1:27911"));
	assert(NET_StringToAdr("host.example:27911", &from) && NET_CompareAdr(a, from));
	c = calls; assert(NET_StringToAdr("host.example", &from) && calls == c && from.port == 0);
	assert(!NET_StringToAdr("1.2.3.256", &from) && !NET_StringToAdr("1.2.3.4x", &from) && !NET_StringToAdr(":5", &from));
	/* Packets. */
	for (int n = 1; n <= MAX_MSGLEN; n = n == MAX_MSGLEN ? n + 1 : Q_min(n * 3, MAX_MSGLEN))
	{
		NET_SendPacket(NS_CLIENT, n, big, a);
		assert(!NET_GetPacket(NS_SERVER, &from, &msg));
		assert(NET_GetPacket(NS_CLIENT, &from, &msg) && msg.cursize == n && !memcmp(data, big, n) && NET_CompareAdr(a, from));
	}
	a.type = NA_BROADCAST; NET_SendPacket(NS_SERVER, 4, "info", a);
	assert(q[(q_in - 1) % 8].ip == 0xffffffffu && q[(q_in - 1) % 8].port == 27911); q_out = q_in;
	a.type = NA_IPX; c = calls; NET_SendPacket(NS_CLIENT, 4, "info", a); assert(calls == c);
	/* What the join menu shows. */
	char lines[3][64]; NET_Status(lines);
	assert(NET_Ready() && !strncmp(lines[0], "192.168.1.5 sent ", 17) && !strncmp(lines[1], "pad off 0/0", 11) && !strcmp(lines[2], "lost 0 0 slips 0 0"));
	state = OF_WIFI_NO_ADAPTER; NET_Status(lines); assert(!NET_Ready() && !strcmp(lines[0], "Wi-Fi no ChisLink, error 7")); state = OF_WIFI_ON;
	/* After a loss, connecting again opens new sockets. */
	c = calls; NET_Config(true); assert(calls == c + 2);
	losses++; NET_Config(true); assert(calls > c + 5 && sockets[0] && sockets[1]);
	NET_Shutdown(); assert(!open_ports[1] && !open_ports[2]);
}

static int sleep_calls;
static int last_sleep_ns;

void
Sys_Nanosleep(int nanosec)
{
	sleep_calls++;
	last_sleep_ns = nanosec;
	now_ms += nanosec / 1000000;
}

int
main(void)
{
	cvar_t mode = {0};

	network();
	sleep_calls = 0;
	/* Initialization and ordinary local gameplay never wait for a tick. */
	NET_Sleep(100);
	assert(sleep_calls == 0);
	dedicated = &mode;
	for (int msec = -1; msec <= 100; msec++)
	{
		NET_Sleep(msec);
	}
	assert(sleep_calls == 0);

	/* Dedicated-server throttling retains its existing millisecond scale. */
	mode.value = 1;
	NET_Sleep(-1);
	NET_Sleep(0);
	assert(sleep_calls == 0);
	NET_Sleep(1);
	assert(sleep_calls == 1 && last_sleep_ns == 1000000);
	NET_Sleep(37);
	assert(sleep_calls == 2 && last_sleep_ns == 37000000);
	NET_Sleep(100);
	assert(sleep_calls == 3 && last_sleep_ns == 100000000);

	/* Turning dedicated mode off must take effect without cached state. */
	mode.value = 0;
	NET_Sleep(100);
	assert(sleep_calls == 3);
	puts("PASS: packets, addresses, missing ChisLink or Wi-Fi, new sockets after a loss");
	puts("PASS: local server never stalls rendering; dedicated pacing retained");
	return 0;
}
