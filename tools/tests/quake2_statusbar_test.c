/* The status bar's list of pictures (cl_screen.c) against its program, run in
 * every picture as upstream does: the same pictures and texts at the same
 * places in the same order, and the same dirty area. */
#include <assert.h>
#include <stdio.h>
#include "../../src/quake2/src/client/cl_screen.c"

client_state_t cl;
client_static_t cls;
unsigned cl_strings_changed;
viddef_t viddef = {320, 240};

typedef struct
{
	int kind, x, y;
	float scale;
	char text[80];
} drawn_t;

static drawn_t draws[2][128];
static int num_draws[2], side;

static void
draw(int kind, int x, int y, const char *text, float scale)
{
	drawn_t *d = &draws[side][num_draws[side]++];

	assert(num_draws[side] <= 128 && strlen(text) < sizeof(d->text));
	memset(d, 0, sizeof(*d));
	d->kind = kind;
	d->x = x;
	d->y = y;
	d->scale = scale;
	strcpy(d->text, text);
}

void Draw_PicScaled(int x, int y, const char *pic, float factor) { draw('p', x, y, pic, factor); }
void DrawStringScaled(int x, int y, const char *s, float factor) { draw('s', x, y, s, factor); }
void DrawAltStringScaled(int x, int y, const char *s, float factor) { draw('a', x, y, s, factor); }
void Draw_CharScaled(int x, int y, int num, float s)
{
	char c[2] = {(char)num, 0};
	draw('c', x, y, c, s);
}
void Draw_GetPicSize(int *w, int *h, const char *name)
{
	*w = 8 + (name[0] & 31);
	*h = 8 + (name[0] >> 2 & 15);
}
void Com_DPrintf(const char *format, ...) { (void)format; }
void Com_Printf(const char *format, ...) { (void)format; }

/* The programs of the game itself (g_spawn.c), and two others. */
static const char *const programs[] = {
	"yb	-24 xv	0 hnum xv	50 pic 0 "
	"if 2 	xv	100 	anum 	xv	150 	pic 2 endif "
	"if 4 	xv	200 	rnum 	xv	250 	pic 4 endif "
	"if 6 	xv	296 	pic 6 endif yb	-50 "
	"if 7 	xv	0 	pic 7 	xv	26 	yb	-42 	stat_string 8 	yb	-50 endif "
	"if 9 	xv	262 	num	2	10 	xv	296 	pic	9 endif "
	"if 11 	xv	148 	pic	11 endif ",
	"yb	-24 xv	0 hnum xv	50 pic 0 "
	"if 2 	xv	100 	anum 	xv	150 	pic 2 endif "
	"xr	-50 yt 2 num 3 14 "
	"if 17 xv 0 yb -58 string2 \"SPECTATOR MODE\" endif "
	"if 16 xv 0 yb -68 string \"Chasing\" xv 64 stat_string 16 endif ",
	"xv 32 yv 8 picn help client 10 20 0 7 30 4 ctf 0 40 1 5 1200 cstring \"one\ntwo\" cstring2 \"three\" xl 8 yt 9 num 3 14",
	"",
	/* with three digits more pictures than the list takes */
	"xl 0 yt 0 num 5 1 num 5 1 num 5 1 num 5 1 num 5 1 num 5 1 num 5 1 num 5 1 "
	"num 5 1 num 5 1 num 5 1 num 5 1 num 5 1 num 5 1",
};

static unsigned
rnd(void)
{
	static unsigned x = 2463534242u;
	x ^= x << 13;
	x ^= x >> 17;
	x ^= x << 5;
	return x;
}

static void
set_string(int number, const char *text)
{
	strcpy(cl.configstrings[number], text);
	cl_strings_changed++;
}

int
main(void)
{
	static cvar_t hudscale;
	int listed = 0, ran = 0, kept[5] = {0}, total = 0;

	hudscale.value = 1;
	r_hudscale = &hudscale;
	scr_initialized = true;
	cls.state = ca_active;
	cl.refresh_prepped = true;
	strcpy(cl.configstrings[CS_STATUSBAR], programs[0]);

	int program = 0;

	for (int round = 0; round < 400000; round++)
	{
		short *stats = cl.frame.playerstate.stats;
		dirty_t start, area[2];

		if (!(rnd() % 3))
		{
			for (int n = rnd() % 3; n >= 0; n--)
			{
				const int which = rnd() % 18;
				const unsigned kind = rnd() % 4;

				stats[which] = !kind ? 0 : kind == 1 ? (int)(rnd() % 120) - 10 : (int)(rnd() % 32);
				if (which == 8 || which == 16)
				{
					stats[which] = CS_ITEMS + rnd() % 8;
				}
			}
		}
		if (!(rnd() % 6)) cl.frame.serverframe++;
		if (!(rnd() % 40))
		{
			char text[32];
			const int number = rnd() & 1 ? (int)(CS_IMAGES + rnd() % 64) : (int)(CS_ITEMS + rnd() % 8);

			snprintf(text, sizeof(text), "s%u", rnd() % 1000);
			set_string(number, rnd() % 4 ? text : "");
		}
		if (!(rnd() % 400))
		{
			program = rnd() % 5;
			set_string(CS_STATUSBAR, programs[program]);
		}
		if (!(rnd() % 300)) hudscale.value = (int)(rnd() % 4) - 1;
		if (!(rnd() % 300)) viddef.width = rnd() & 1 ? 320 : 400;
		if (!(rnd() % 300)) viddef.height = rnd() & 1 ? 240 : 300;
		if (!(rnd() % 100)) cl.refresh_prepped = rnd() % 4 != 0;
		if (!(rnd() % 100)) cls.state = rnd() % 4 ? ca_active : ca_connected;
		if (!(rnd() % 2000))
		{
			/* a new level: CL_ClearState */
			memset(&cl, 0, sizeof(cl));
			cl_strings_changed++;
			cl.refresh_prepped = true;
			program = rnd() % 5;
			strcpy(cl.configstrings[CS_STATUSBAR], programs[program]);
			for (int i = 0; i < 64; i++)
			{
				snprintf(cl.configstrings[CS_IMAGES + i], MAX_QPATH, "i%u", i);
			}
		}

		start.x1 = start.y1 = 9999;
		start.x2 = start.y2 = -9999;
		if (rnd() & 1)
		{
			start.x1 = rnd() % 300;
			start.y1 = rnd() % 200;
			start.x2 = start.x1 + rnd() % 50;
			start.y2 = start.y1 + rnd() % 50;
		}

		side = 0;
		num_draws[0] = 0;
		scr_dirty = start;
		const int was_good = scr_bar.good;
		SCR_DrawStats();
		area[0] = scr_dirty;

		side = 1;
		num_draws[1] = 0;
		scr_dirty = start;
		assert(!scr_bar.listing);
		SCR_ExecuteLayoutString(cl.configstrings[CS_STATUSBAR]);
		area[1] = scr_dirty;

		if (num_draws[0] != num_draws[1] ||
			memcmp(draws[0], draws[1], num_draws[0] * sizeof(draws[0][0])) ||
			memcmp(&area[0], &area[1], sizeof(area[0])))
		{
			printf("round %d, program %d: %d and %d draws, area %d %d %d %d and %d %d %d %d\n",
				round, program, num_draws[0], num_draws[1], area[0].x1, area[0].y1, area[0].x2,
				area[0].y2, area[1].x1, area[1].y1, area[1].x2, area[1].y2);
			fflush(stdout);
			assert(!"the list differs from the program");
		}
		if (cls.state == ca_active && cl.refresh_prepped)
		{
			listed += was_good;
			ran += !scr_bar.good;
			kept[program] += scr_bar.good;
		}
		total += num_draws[0];
	}
	printf("status bar: 400000 pictures, %d draws, list valid before %d, not kept %d (%d %d %d %d %d)\n",
		total, listed, ran, kept[0], kept[1], kept[2], kept[3], kept[4]);
	fflush(stdout);
	/* the game's own bars are kept, those with other players' scores never */
	assert(kept[0] > 20000 && kept[1] > 300 && !kept[2] && kept[4] > 100);
	return 0;
}
