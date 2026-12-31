/* The list of servers in the join menu, see servers_of.c. */
#ifndef OF_SERVERS_H
#define OF_SERVERS_H

#define OF_MAX_SERVERS 64

typedef struct
{
	netadr_t adr;
	char name[40], map[32];
	int players, max;
	int ping;                   /* ms, 0 if not measured */
	qboolean local;             /* home network or address book */
} of_server_t;

void OF_Servers_Clear(void);
void OF_Servers_Search(void);
void OF_Servers_Frame(void);
qboolean OF_Servers_Packet(netadr_t from, const byte *data, int size);
qboolean OF_Servers_Parse(const char *info, of_server_t *s);
int OF_Servers_Info(netadr_t from, const char *info);
int OF_Servers_Count(void);
int OF_Servers_Local(void);
const of_server_t *OF_Servers_Get(int i);
void OF_Servers_Status(char *line, int size);

#endif
