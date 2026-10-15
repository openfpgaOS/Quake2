/*
 * Loopback-only network backend for single-player openfpgaOS.
 */

#include "../src/common/header/common.h"

#include <string.h>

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
}

void
NET_Config(qboolean multiplayer)
{
	(void)multiplayer;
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
			a.ip[0], a.ip[1], a.ip[2], a.ip[3], a.port);
	}

	return s;
}

qboolean
NET_StringToAdr(const char *s, netadr_t *a)
{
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
	return false;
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

qboolean
NET_GetPacket(netsrc_t sock, netadr_t *net_from, sizebuf_t *net_message)
{
	return NET_GetLoopPacket(sock, net_from, net_message);
}

void
NET_SendPacket(netsrc_t sock, int length, void *data, netadr_t to)
{
	loopback_t *loop;
	int i;

	if (to.type != NA_LOOPBACK || length <= 0)
	{
		return;
	}
	if (length > MAX_MSGLEN)
	{
		Com_Printf("NET_SendPacket: oversize loopback packet\n");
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
