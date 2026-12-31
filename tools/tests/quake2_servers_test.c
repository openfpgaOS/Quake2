/* servers_of.c: the master's list, one question per server at a gentle pace,
 * and which answers end up in the join menu in which order. */
#include <assert.h>
#include <arpa/inet.h>
#include <stdarg.h>
#include "../../src/quake2/openfpga/servers_of.c"

static int now_ms = 5000, sent, resolves, resolve_ok = 1;
static netadr_t last_to;
static char last_data[64];

int Sys_Milliseconds(void) { return now_ms; }
void Com_sprintf(char *d, int n, const char *f, ...) { va_list a; va_start(a, f); vsnprintf(d, n, f, a); va_end(a); }
char *va(const char *f, ...) { static char s[256]; va_list a; va_start(a, f); vsnprintf(s, sizeof(s), f, a); va_end(a); return s; }
int Q_strlcpy(char *d, const char *s, int n) { return snprintf(d, n, "%s", s); }
short BigShort(short v) { return (short)htons((unsigned short)v); }
cvar_t *Cvar_Get(const char *n, const char *v, int f) { static cvar_t c; c.string = (char *)v; return &c; }
int FS_LoadFile(const char *path, void **buf) { assert(!buf); return !strncmp(path, "maps/q2dm", 9) || !strcmp(path, "maps/base1.bsp") ? 1000 : -1; }
qboolean NET_CompareAdr(netadr_t a, netadr_t b) { return a.type == b.type && !memcmp(a.ip, b.ip, 4) && a.port == b.port; }
qboolean NET_StringToAdr(const char *s, netadr_t *a) { resolves++; memset(a, 0, sizeof(*a)); a->type = NA_IP; a->ip[0] = 78; a->ip[3] = 68; return resolve_ok; }
void NET_SendPacket(netsrc_t s, int len, void *data, netadr_t to) { sent++; last_to = to; memcpy(last_data, data, len); }
void Netchan_OutOfBandPrint(int s, netadr_t to, char *f, ...) { sent++; last_to = to; va_list a; va_start(a, f); vsnprintf(last_data, sizeof(last_data), f, a); va_end(a); }

static netadr_t
Adr(int a, int b, int c, int d, int port)
{
	netadr_t r;
	memset(&r, 0, sizeof(r));
	r.type = NA_IP; r.ip[0] = a; r.ip[1] = b; r.ip[2] = c; r.ip[3] = d; r.port = htons(port);
	return r;
}

static void
Run(int ms) { for (int end = now_ms + ms; now_ms < end; now_ms += 10) OF_Servers_Frame(); }

int
main(void)
{
	of_server_t s;
	char line[64];
	byte pkt[12 + 6 * 400] = "\xff\xff\xff\xffservers ";

	/* As real servers send it. */
	assert(OF_Servers_Parse("         Seattle FFA   poodm4  1/10\n", &s) && !strcmp(s.name, "Seattle FFA") && !strcmp(s.map, "poodm4") && s.players == 1 && s.max == 10);
	assert(OF_Servers_Parse("Q2DB.eu | TDM | OpenTDM    q2dm1  3/20\n", &s) && !strcmp(s.name, "Q2DB.eu | TDM | OpenTDM") && !strcmp(s.map, "q2dm1") && s.players == 3);
	assert(OF_Servers_Parse("_DOA_   1964ab  0/ 4\n", &s) && !strcmp(s.map, "1964ab") && s.max == 4);
	assert(OF_Servers_Parse("x q2dm1 12/255", &s) && s.players == 12 && s.max == 255);
	assert(!OF_Servers_Parse("a https://arenacamper.ddns.net q2ht1pro", &s));
	assert(!OF_Servers_Parse("", &s) && !OF_Servers_Parse("/", &s) && !OF_Servers_Parse("3/4", &s) && !OF_Servers_Parse(" 3/4", &s));
	assert(!OF_Servers_Parse("n 0123456789012345678901234567890123456789 1/2", &s));
	assert(OF_Servers_Parse("0123456789012345678901234567890123456789012345 q2dm1 1/2", &s) && strlen(s.name) == sizeof(s.name) - 1);

	/* Nothing happens before a search. */
	OF_Servers_Clear(); Run(5000); OF_Servers_Status(line, 64); assert(!sent && !line[0]);

	/* A silent master is asked three times, an unknown name looked up twice. */
	OF_Servers_Search(); Run(20000); assert(sent == MASTER_TRIES && !strcmp(last_data, "query\n") && ntohs(last_to.port) == 27900);
	OF_Servers_Status(line, 64); assert(strstr(line, "silent"));
	resolve_ok = 0; resolves = sent = 0; OF_Servers_Search(); Run(20000); assert(resolves == 2 && !sent);
	OF_Servers_Status(line, 64); assert(strstr(line, "not found")); resolve_ok = 1;

	/* 120 servers, one twice, some impossible addresses. */
	int n = 12;
	for (int i = 0; i < 120; i++) { byte e[6] = { 10, 0, 0, i + 1, 0x6d, 0x06 }; memcpy(pkt + n, e, 6); n += 6; }
	memcpy(pkt + n, pkt + 12, 6); n += 6;
	memcpy(pkt + n, "\0\1\1\1\x6d\6" "\xff\1\1\1\x6d\6" "\5\1\1\1\0\0" "\1\2", 20); n += 20;
	OF_Servers_Search(); Run(10); sent = 0;
	assert(!OF_Servers_Packet(master, (const byte *)"\xff\xff\xff\xffinfo\nabcdef", 16) && !OF_Servers_Packet(master, pkt, 11));
	assert(OF_Servers_Packet(Adr(6, 6, 6, 6, 27900), pkt, n) && !num_asked);
	assert(OF_Servers_Packet(master, pkt, n) && num_asked == 120);
	Run(1000); assert(sent > 25 && sent <= 41 && !strcmp(last_data, "info 34"));
	Run(2600); assert(sent == 120);

	/* Players first, then the nearest; without the map or twice, not at all. */
	now_ms = asked[4].sent + 50; assert(OF_Servers_Info(Adr(10, 0, 0, 5, 27910), "far q2dm1 0/8\n") == 0 && list[0].ping == 50);
	now_ms = asked[5].sent + 20; assert(OF_Servers_Info(Adr(10, 0, 0, 6, 27910), "near q2dm2 0/8\n") == 0);
	now_ms = asked[6].sent + 90; assert(OF_Servers_Info(Adr(10, 0, 0, 7, 27910), "busy base1 3/8\n") == 0);
	assert(OF_Servers_Info(Adr(10, 0, 0, 8, 27910), "other urban 9/9\n") == -1);
	assert(OF_Servers_Info(Adr(10, 0, 0, 7, 27910), "busy base1 3/8\n") == -1);
	/* The home network is on top, whatever the map. */
	assert(OF_Servers_Info(Adr(192, 168, 1, 2, 27910), "home urban 0/4\n") == 0 && list[0].local && OF_Servers_Local() == 1);
	assert(OF_Servers_Info(Adr(192, 168, 1, 2, 27910), "home urban 0/4\n") == -1);
	assert(!strcmp(list[1].name, "busy") && !strcmp(list[2].name, "near") && !strcmp(list[3].name, "far") && OF_Servers_Count() == 4);
	OF_Servers_Status(line, 64); assert(!strcmp(line, "4 on the internet, 3 with your maps"));

	/* The silent ones once more, then never again. */
	sent = 0; now_ms += 10000; Run(60000); assert(sent == 116);

	/* More than fit: the best stay. */
	for (int i = 8; i < 120; i++) { now_ms = asked[i].sent + i; OF_Servers_Info(Adr(10, 0, 0, i + 1, 27910), va("s%i q2dm1 %i/200\n", i, i)); }
	assert(OF_Servers_Count() == OF_MAX_SERVERS && list[0].local && list[1].players == 119 && list[OF_MAX_SERVERS - 1].players == 57);
	assert(!OF_Servers_Get(-1) && !OF_Servers_Get(OF_MAX_SERVERS));

	/* An endless list does not overflow. */
	for (int i = 0; i < 400; i++) { byte e[6] = { 11, 0, i >> 8, i, 0x6d, 0x06 }; memcpy(pkt + 12 + i * 6, e, 6); }
	OF_Servers_Search(); Run(10); assert(OF_Servers_Packet(master, pkt, sizeof(pkt)) && num_asked == MAX_ASKED);
	puts("PASS: server list: master, pace, maps, order, limits");
	return 0;
}
