/*
 * Network backend for openfpgaOS: loopback for games on this console, and UDP
 * over Wi-Fi for all others. The OS does that through a ChisLink on the link
 * port (of_udp.h).
 */

#include "../src/common/header/common.h"

#include <stdlib.h>
#include <string.h>

#include "of_udp.h"

#define MAX_LOOPBACK 4

typedef struct
{
	byte data[MAX_MSGLEN];
	int datalen;
} loopmsg_t;

typedef struct
{
	loopmsg_t msgs[MAX_LOOPBACK];
	int get;
	int send;
} loopback_t;

static loopback_t loopbacks[2];
netadr_t net_local_adr;

static int sockets[2];                  /* by netsrc_t; 0 is closed */
static unsigned opened_after;           /* losses of the ChisLink when they were opened */

static unsigned
Losses(void)
{
	of_wifi_info_t wifi;

	of_wifi(0, &wifi);
	return wifi.losses;
}

static int
OpenSocket(int port)
{
	int s = of_udp_open((uint16_t)port);

	return s > 0 ? s : 0;
}

static unsigned packets_out, packets_in;

/* Would the network work now? Never waits. */
qboolean
NET_Ready(void)
{
	return of_wifi(1, NULL) == OF_WIFI_ON;
}

/* What the player chose, for the messages. */
static const struct { const char *name, *missing, *failed; } links[3] = {
	{ "Wi-Fi", "No ChisLink on the link port", "No Wi-Fi (error %u)" },
	{ "Link cable", "No link cable found", "The other Pocket is silent (%u)" },
	{ "Wireless", "No wireless adapter found", "Wireless does not connect (%u)" },
};
int link_kind;

static void NET_CloseSockets(void);

/* 0 ChisLink, 1 link cable, 2 wireless adapter */
void
NET_Choose(int kind)
{
	if (kind != link_kind)
	{
		NET_CloseSockets();     /* the other network has other addresses */
	}
	link_kind = kind;
	of_wifi(OF_NET_CHISLINK + kind, NULL);
}

/* Three lines for the join menu, to see on the Pocket what works and what not. */
void
NET_Status(char lines[3][64])
{
	static const char *const states[4] = { "searching", "off", "joining", "on" };
	of_wifi_info_t w;

	of_wifi(0, &w);
	lines[0][0] = lines[1][0] = lines[2][0] = 0;
	if (w.state < 0)
	{
		return;
	}
	if (w.state == OF_WIFI_ON)
	{
		Com_sprintf(lines[0], 64, "%u.%u.%u.%u sent %u heard %u",
			(unsigned)(w.ip >> 24), (unsigned)(w.ip >> 16) & 255,
			(unsigned)(w.ip >> 8) & 255, (unsigned)w.ip & 255,
			packets_out, packets_in);
	}
	else
	{
		Com_sprintf(lines[0], 64, "%s %s, error %u", links[link_kind].name,
			states[w.state & 3], (unsigned)w.error);
	}
	if (link_kind)
	{
		return;         /* the rest is about the ChisLink */
	}
	Com_sprintf(lines[1], 64, "pad %s %u/%u",
		w.pad & 1 ? "on" : "off", (unsigned)(w.pad >> 1) & 0x7fff,
		(unsigned)(w.pad >> 16));
	Com_sprintf(lines[2], 64, "lost %u %x slips %u %x", (unsigned)w.losses,
		(unsigned)w.lost, (unsigned)w.slips, (unsigned)w.odd);
}

/* Why there is no network, for the menu. Empty if there is one. */
char net_problem[96];

static qboolean
Problem(const char *text, unsigned number)
{
	Com_sprintf(net_problem, sizeof(net_problem), text, number);
	Com_Printf("Network: %s\n", net_problem);
	return false;
}

/* Waits for the Wi-Fi, 20 s for a ChisLink that may have just been switched on
 * and a minute for the rest: the OS may have to let go of a controller first. */
static qboolean
StartWifi(void)
{
	of_wifi_info_t wifi;
	int start = Sys_Milliseconds();
	int seen = start;       /* the ChisLink; it may be silent while it joins */

	for (;;)
	{
		int now = Sys_Milliseconds();
		int waited = now - start;

		switch (of_wifi(1, &wifi))
		{
			case OF_WIFI_ON:
				net_problem[0] = 0;
				Com_Printf("Network on, address %u.%u.%u.%u\n",
					(unsigned)(wifi.ip >> 24), (unsigned)(wifi.ip >> 16) & 255,
					(unsigned)(wifi.ip >> 8) & 255, (unsigned)wifi.ip & 255);
				return true;
			case OF_WIFI_UNSUPPORTED:
				return Problem("This core or OS cannot do that", 0);
			case OF_WIFI_NO_ADAPTER:
				if (now - seen > 20000)
				{
					return Problem(links[link_kind].missing, 0);
				}
				break;
			default:
				seen = now;
				if (waited > 60000)
				{
					return Problem(links[link_kind].failed, (unsigned)wifi.error);
				}
		}
		Sys_Nanosleep(5000000);
	}
}

static void
NET_CloseSockets(void)
{
	int i;

	for (i = 0; i < 2; i++)
	{
		if (sockets[i])
		{
			of_udp_close(sockets[i]);
		}
		sockets[i] = 0;
	}
}

void
NET_Init(void)
{
	memset(loopbacks, 0, sizeof(loopbacks));
	memset(&net_local_adr, 0, sizeof(net_local_adr));
	net_local_adr.type = NA_LOOPBACK;
	net_local_adr.ip[0] = 127;
	net_local_adr.ip[3] = 1;
}

void
NET_Shutdown(void)
{
	NET_CloseSockets();
}

static void
OpenSockets(void)
{
	int port = (int)Cvar_Get("port", va("%i", PORT_SERVER), CVAR_NOSET)->value;

	NET_CloseSockets();
	opened_after = Losses();
	sockets[NS_CLIENT] = OpenSocket(0);
	sockets[NS_SERVER] = OpenSocket(port);
	if (!sockets[NS_CLIENT])
	{
		Com_Printf("Network: no socket for the client\n");
	}
	if (!sockets[NS_SERVER])
	{
		Com_Printf("Network: port %i is not free, others cannot join here\n", port);
	}
}

void
NET_Config(qboolean multiplayer)
{
	if (!multiplayer)
	{
		NET_CloseSockets();
		return;
	}
	if (sockets[NS_CLIENT] && Losses() == opened_after &&
		of_wifi(0, NULL) == OF_WIFI_ON)
	{
		return;
	}

	/* The ChisLink may have restarted, and then its sockets are gone. */
	NET_CloseSockets();
	if (!StartWifi())
	{
		return;
	}

	OpenSockets();
}

qboolean
NET_CompareAdr(netadr_t a, netadr_t b)
{
	if (a.type != b.type)
	{
		return false;
	}
	if (a.type == NA_LOOPBACK)
	{
		return true;
	}
	return !memcmp(a.ip, b.ip, sizeof(a.ip)) && a.port == b.port;
}

qboolean
NET_CompareBaseAdr(netadr_t a, netadr_t b)
{
	if (a.type != b.type)
	{
		return false;
	}
	if (a.type == NA_LOOPBACK)
	{
		return true;
	}
	return !memcmp(a.ip, b.ip, sizeof(a.ip));
}

qboolean
NET_IsLocalAddress(netadr_t adr)
{
	return adr.type == NA_LOOPBACK;
}

char *
NET_AdrToString(netadr_t a)
{
	static char s[64];

	if (a.type == NA_LOOPBACK)
	{
		Com_sprintf(s, sizeof(s), "loopback");
	}
	else
	{
		Com_sprintf(s, sizeof(s), "%u.%u.%u.%u:%u",
			a.ip[0], a.ip[1], a.ip[2], a.ip[3],
			(unsigned)(unsigned short)BigShort(a.port));
	}

	return s;
}

/* Numbers work without a network, names need one. */
static qboolean
Resolve(const char *host, unsigned *ip)
{
	unsigned a, b, c, d;
	uint32_t found;
	char rest;

	if (sscanf(host, "%u.%u.%u.%u%c", &a, &b, &c, &d, &rest) == 4 && (a | b | c | d) < 256)
	{
		*ip = a << 24 | b << 16 | c << 8 | d;
		return true;
	}
	if (of_resolve(host, &found) < 0)
	{
		return false;
	}
	*ip = found;
	return true;
}

/* "192.168.1.10", "host.example" or either with ":port". */
qboolean
NET_StringToAdr(const char *s, netadr_t *a)
{
	/* The client asks again for every connection attempt. */
	static char known[128];
	static unsigned known_ip;
	char host[128];
	char *colon;
	unsigned ip;

	if (!s || !a)
	{
		return false;
	}
	memset(a, 0, sizeof(*a));
	if (!strcmp(s, "localhost") || !strcmp(s, "loopback"))
	{
		a->type = NA_LOOPBACK;
		return true;
	}

	Q_strlcpy(host, s, sizeof(host));
	colon = strchr(host, ':');
	if (colon)
	{
		*colon = 0;
		a->port = BigShort((short)atoi(colon + 1));
	}
	if (!host[0])
	{
		return false;
	}
	if (known_ip && !strcmp(host, known))
	{
		ip = known_ip;
	}
	else
	{
		if (!Resolve(host, &ip))
		{
			return false;
		}
		Q_strlcpy(known, host, sizeof(known));
		known_ip = ip;
	}

	a->type = NA_IP;
	a->ip[0] = ip >> 24;
	a->ip[1] = ip >> 16;
	a->ip[2] = ip >> 8;
	a->ip[3] = ip;
	return true;
}

static qboolean
NET_GetLoopPacket(netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
	loopback_t *loop = &loopbacks[sock];
	int i;

	if (loop->send - loop->get > MAX_LOOPBACK)
	{
		loop->get = loop->send - MAX_LOOPBACK;
	}
	if (loop->get >= loop->send)
	{
		return false;
	}

	i = loop->get & (MAX_LOOPBACK - 1);
	loop->get++;

	memcpy(net_message->data, loop->msgs[i].data, loop->msgs[i].datalen);
	net_message->cursize = loop->msgs[i].datalen;
	*net_from = net_local_adr;
	return true;
}

/* A ChisLink that was unplugged for a while has forgotten its sockets. The game
 * goes on with new ones: a player is known by the address and qport. */
static void
KeepSockets(void)
{
	static int tried;
	int now = Sys_Milliseconds();

	if (link_kind || (!sockets[NS_CLIENT] && !sockets[NS_SERVER]) ||
		Losses() == opened_after || of_wifi(0, NULL) != OF_WIFI_ON ||
		(unsigned)(now - tried) < 5000)
	{
		return;
	}
	tried = now;
	OpenSockets();
}

qboolean
NET_GetPacket(netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
	uint32_t ip;
	uint16_t port;
	int n;

	if (NET_GetLoopPacket(sock, net_from, net_message))
	{
		return true;
	}
	KeepSockets();
	if (!sockets[sock])
	{
		return false;
	}
	n = of_udp_recv(sockets[sock], &ip, &port, net_message->data,
			net_message->maxsize);
	if (n <= 0)
	{
		return false;
	}

	packets_in++;
	net_message->cursize = n;
	memset(net_from, 0, sizeof(*net_from));
	net_from->type = NA_IP;
	net_from->ip[0] = ip >> 24;
	net_from->ip[1] = ip >> 16;
	net_from->ip[2] = ip >> 8;
	net_from->ip[3] = ip;
	net_from->port = BigShort((short)port);
	return true;
}

void
NET_SendPacket(netsrc_t sock, int length, void *data, netadr_t to)
{
	loopback_t *loop;
	int i;

	if (length <= 0)
	{
		return;
	}
	if (length > MAX_MSGLEN)
	{
		Com_Printf("NET_SendPacket: oversize packet\n");
		return;
	}
	if (to.type == NA_IP || to.type == NA_BROADCAST)
	{
		if (sockets[sock])
		{
			uint32_t ip = to.type == NA_BROADCAST ? 0xffffffffu :
				(uint32_t)to.ip[0] << 24 | to.ip[1] << 16 | to.ip[2] << 8 | to.ip[3];

			if (of_udp_send(sockets[sock], ip,
				(uint16_t)BigShort(to.port), data, length) > 0)
			{
				packets_out++;
			}
		}
		return;
	}
	if (to.type != NA_LOOPBACK)
	{
		return;
	}

	loop = &loopbacks[sock ^ 1];
	i = loop->send & (MAX_LOOPBACK - 1);
	loop->send++;

	memcpy(loop->msgs[i].data, data, (size_t)length);
	loop->msgs[i].datalen = length;
}

void
NET_Sleep(int msec)
{
	/* Local games and demos share this thread with the renderer. Waiting
	 * for the next 10 Hz server tick would stall input and rendering too. */
	if (!dedicated || !dedicated->value)
	{
		return;
	}

	if (msec > 0)
	{
		Sys_Nanosleep(msec * 1000000);
	}
}
