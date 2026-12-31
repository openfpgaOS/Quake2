/*
 * The list of servers in the join menu: those on the home network and in the
 * address book, and the ones on the internet that this console can join.
 *
 * A master server knows the addresses of all public servers. It gets "query"
 * and answers with "servers " and six bytes per address. Every one of them is
 * then asked for its name, map and players, which also measures the distance.
 * Nothing can be downloaded here, so only servers on a map that is in the pak
 * files are shown.
 */

#include "../src/client/header/client.h"

#include <ctype.h>

#include "of_servers.h"

#define MASTER "master.quakeservers.net"
#define PORT_MASTER_LIST 27900
#define MAX_ASKED 300
#define ASK_EVERY 25            /* ms, so that the answers fit through the link */
#define MASTER_EVERY 2000
#define MASTER_TRIES 3
#define NO_ANSWER_AFTER 2500

typedef struct
{
	byte ip[4];
	unsigned short port;        /* as in netadr_t */
	byte tries, answered;
	int sent;
} asked_t;

static asked_t asked[MAX_ASKED];
static int num_asked, next_asked, num_answered;
static of_server_t list[OF_MAX_SERVERS];
static int num_list, num_local;

static netadr_t master;
static qboolean master_known, master_answered, running;
static int master_tries, master_sent, last_ask;

int
OF_Servers_Count(void)
{
	return num_list;
}

int
OF_Servers_Local(void)
{
	return num_local;
}

const of_server_t *
OF_Servers_Get(int i)
{
	return i >= 0 && i < num_list ? &list[i] : NULL;
}

/* One line for the menu about the servers on the internet. */
void
OF_Servers_Status(char *line, int size)
{
	if (!running)
	{
		line[0] = 0;
	}
	else if (master_answered)
	{
		Com_sprintf(line, size, "%i on the internet, %i with your maps",
				num_answered, num_list - num_local);
	}
	else if (master_tries >= MASTER_TRIES &&
			Sys_Milliseconds() - master_sent > MASTER_EVERY)
	{
		Com_sprintf(line, size, "internet: %s", master_known ?
				"the server list is silent" : "server list not found");
	}
	else
	{
		Com_sprintf(line, size, "internet: asking for the server list");
	}
}

void
OF_Servers_Clear(void)
{
	num_asked = next_asked = num_answered = num_list = num_local = 0;
	master_known = master_answered = running = false;
	master_tries = 0;
}

/* After NET_Config(true). The name may take some seconds to look up. */
void
OF_Servers_Search(void)
{
	OF_Servers_Clear();
	running = true;
	master_sent = last_ask = Sys_Milliseconds() - MASTER_EVERY;
}

static void
AskMaster(void)
{
	const cvar_t *name = Cvar_Get("cl_master", MASTER, 0);

	master_tries++;
	if (!master_known)
	{
		if (!NET_StringToAdr(name->string, &master) || master.type != NA_IP)
		{
			master_tries++;     /* a look-up can take five seconds */
			master_sent = Sys_Milliseconds();
			return;
		}
		if (!master.port)
		{
			master.port = BigShort((short)PORT_MASTER_LIST);
		}
		master_known = true;
	}
	/* Not "out of band": this one has no 0xffffffff in front. */
	NET_SendPacket(NS_CLIENT, 7, "query\n", master);
	master_sent = Sys_Milliseconds();
}

/* Every frame while the menu is open. */
void
OF_Servers_Frame(void)
{
	int now = Sys_Milliseconds();
	int i;

	if (!running)
	{
		return;
	}
	if (!master_answered)
	{
		if (master_tries < MASTER_TRIES && now - master_sent >= MASTER_EVERY)
		{
			AskMaster();
		}
		return;
	}
	if (now - last_ask < ASK_EVERY)
	{
		return;
	}

	/* Everyone once, then the silent ones again. */
	for (i = 0; i < num_asked; i++)
	{
		asked_t *a = &asked[next_asked];
		netadr_t adr;

		next_asked = (next_asked + 1) % num_asked;
		if (a->answered || a->tries >= 2 ||
			(a->tries && now - a->sent < NO_ANSWER_AFTER))
		{
			continue;
		}
		memset(&adr, 0, sizeof(adr));
		adr.type = NA_IP;
		memcpy(adr.ip, a->ip, 4);
		adr.port = a->port;
		a->tries++;
		a->sent = last_ask = now;
		Netchan_OutOfBandPrint(NS_CLIENT, adr, "info %i", PROTOCOL_VERSION);
		return;
	}
}

/* The master's answer. True if the packet was one, wanted or not. */
qboolean
OF_Servers_Packet(netadr_t from, const byte *data, int size)
{
	static const char head[] = "\xff\xff\xff\xffservers ";
	int i, k;

	if (size < 12 || memcmp(data, head, 12))
	{
		return false;
	}
	if (!running || !master_known || !NET_CompareAdr(from, master))
	{
		return true;
	}
	master_answered = true;
	for (i = 12; i + 6 <= size && num_asked < MAX_ASKED; i += 6)
	{
		const byte *p = data + i;

		if (!p[0] || p[0] == 127 || p[0] >= 224 || (!p[4] && !p[5]))
		{
			continue;
		}
		for (k = 0; k < num_asked; k++)
		{
			if (!memcmp(asked[k].ip, p, 4) && !memcmp(&asked[k].port, p + 4, 2))
			{
				break;
			}
		}
		if (k == num_asked)
		{
			memset(&asked[k], 0, sizeof(asked[k]));
			memcpy(asked[k].ip, p, 4);
			memcpy(&asked[k].port, p + 4, 2);
			num_asked++;
		}
	}
	return true;
}

/* "  some name   q2dm1  3/16": the end has a fixed form, the name has not. */
qboolean
OF_Servers_Parse(const char *info, of_server_t *s)
{
	const char *slash = strrchr(info, '/');
	const char *p, *end;
	int n;

	if (!slash || slash == info)
	{
		return false;
	}
	for (p = slash + 1; *p == ' '; p++)
	{
	}
	if (!isdigit((unsigned char)*p))
	{
		return false;
	}
	s->max = atoi(p);

	for (p = slash; p > info && isdigit((unsigned char)p[-1]); p--)
	{
	}
	if (p == slash || p == info || p[-1] != ' ')
	{
		return false;
	}
	s->players = atoi(p);

	while (p > info && p[-1] == ' ')
	{
		p--;
	}
	for (end = p; p > info && p[-1] != ' '; p--)
	{
	}
	n = (int)(end - p);
	if (!n || n >= (int)sizeof(s->map))
	{
		return false;
	}
	memcpy(s->map, p, n);
	s->map[n] = 0;

	while (*info == ' ')
	{
		info++;
	}
	while (p > info && p[-1] == ' ')
	{
		p--;
	}
	n = p > info ? (int)(p - info) : 0;
	n = Q_min(n, (int)sizeof(s->name) - 1);
	memcpy(s->name, info, n);
	s->name[n] = 0;
	return true;
}

static qboolean
Before(const of_server_t *a, const of_server_t *b)
{
	if (a->local != b->local)
	{
		return a->local;
	}
	if (a->players != b->players)
	{
		return a->players > b->players;
	}
	return a->ping < b->ping;
}

/* A server has answered. Returns its place in the list, or -1 if it is not
 * shown. Those behind it have moved on by one. */
int
OF_Servers_Info(netadr_t from, const char *info)
{
	of_server_t s;
	asked_t *a = NULL;
	int i;

	memset(&s, 0, sizeof(s));
	s.adr = from;
	s.local = true;
	for (i = 0; i < num_asked; i++)
	{
		if (!memcmp(asked[i].ip, from.ip, 4) && asked[i].port == from.port)
		{
			a = &asked[i];
			break;
		}
	}
	if (a && a->tries)
	{
		if (a->answered)
		{
			return -1;
		}
		a->answered = 1;
		num_answered++;
		s.local = false;
		s.ping = Q_min(Sys_Milliseconds() - a->sent, 999);
	}
	for (i = 0; i < num_list; i++)
	{
		if (NET_CompareAdr(list[i].adr, from))
		{
			return -1;          /* on the home network or in the address book too */
		}
	}
	if (!OF_Servers_Parse(info, &s))
	{
		if (!s.local)
		{
			return -1;
		}
		Q_strlcpy(s.name, info, sizeof(s.name));
	}
	if (!s.local && FS_LoadFile(va("maps/%s.bsp", s.map), NULL) <= 0)
	{
		return -1;
	}

	for (i = num_list; i > 0 && Before(&s, &list[i - 1]); i--)
	{
	}
	if (i >= OF_MAX_SERVERS)
	{
		return -1;
	}
	if (num_list == OF_MAX_SERVERS)
	{
		num_local -= list[--num_list].local;
	}
	memmove(&list[i + 1], &list[i], (num_list - i) * sizeof(list[0]));
	list[i] = s;
	num_list++;
	num_local += s.local;
	return i;
}
