/*
 * The client's lists of explosions, beams, lasers, sustained effects and
 * lights (cl_tempentities.c, cl_lights.c): their walks end behind the last slot
 * in use. Every message and every frame is done twice from the same state, with
 * the marks as they are and with all marks at the end of the arrays, which is
 * what the original loops do. Both have to leave the same slots behind and to
 * make the same calls.
 */
#include <assert.h>
#include <setjmp.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/client/cl_tempentities.c"
#include "src/client/cl_lights.c"

client_state_t cl;
client_static_t cls;
sizebuf_t net_message;
int num_power_sounds;
static cvar_t cvars[3];
cvar_t *cl_laseralpha = &cvars[0], *cl_limitsparksounds = &cvars[1], *hand = &cvars[2];

/* ------------------------------------------- random numbers, the same for both */

static uint32_t state = 88172645u;

static uint32_t
rnd(uint32_t n)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;

	return (state >> 3) % n;
}

int randk(void) { return rnd(1 << 29); }
float frandk(void) { return rnd(1 << 24) / 16777216.0f; }

/* ------------------------------------------------------------- the calls made */

static uint64_t calls;
static long n_calls, n_entities, n_lights;

static void
note(const void *data, size_t size)
{
	const byte *b = data;

	while (size--)
	{
		calls = (calls ^ *b++) * 1099511628211ull;
	}
}

static void
call(const char *name, const float *a, const float *b, int c, int d, int e)
{
	int numbers[3] = { c, d, e };

	note(name, strlen(name));
	note(numbers, sizeof(numbers));

	if (a)
	{
		note(a, 3 * sizeof(float));
	}

	if (b)
	{
		note(b, 3 * sizeof(float));
	}

	n_calls++;
}

void
V_AddEntity(entity_t *ent)
{
	call(__func__, ent->origin, ent->oldorigin, ent->frame, ent->flags, ent->skinnum);
	call(__func__, ent->angles, NULL, ent->oldframe, (int)(ent->alpha * 1000), (int)(ent->backlerp * 1000));
	note(&ent->model, sizeof(ent->model));
	n_entities++;
}

void
V_AddLight(vec3_t org, float intensity, float r, float g, float b)
{
	float v[3] = { r, g, b };

	call(__func__, org, v, (int)(intensity * 1000), 0, 0);
	n_lights++;
}

void V_AddLightStyle(int style, float r, float g, float b) { float v[3] = { r, g, b }; call(__func__, v, NULL, style, 0, 0); }

void
S_StartSound(vec3_t origin, int entnum, int entchannel, struct sfx_s *sfx, float fvol, float attenuation, float timeofs)
{
	(void)fvol;
	(void)attenuation;
	(void)timeofs;
	call(__func__, origin, NULL, entnum, entchannel, (int)(intptr_t)sfx);
}

static intptr_t names;
struct sfx_s *S_RegisterSound(const char *name) { (void)name; return (struct sfx_s *)++names; }
struct model_s *R_RegisterModel(const char *name) { (void)name; return (struct model_s *)++names; }
struct image_s *Draw_FindPic(const char *name) { (void)name; return NULL; }

void CL_ParticleEffect(vec3_t o, vec3_t d, int c, int n) { call(__func__, o, d, c, n, 0); }
void CL_ParticleEffect2(vec3_t o, vec3_t d, int c, int n) { call(__func__, o, d, c, n, 0); }
void CL_ParticleEffect3(vec3_t o, vec3_t d, int c, int n) { call(__func__, o, d, c, n, 0); }
void CL_ParticleSmokeEffect(vec3_t o, vec3_t d, int c, int n, int m) { call(__func__, o, d, c, n, m); }
void CL_ParticleSteamEffect(vec3_t o, vec3_t d, int c, int n, int m) { call(__func__, o, d, c, n, m); }
void CL_BigTeleportParticles(vec3_t o) { call(__func__, o, NULL, 0, 0, 0); }
void CL_TeleportParticles(vec3_t o) { call(__func__, o, NULL, 0, 0, 0); }
void CL_BlasterParticles(vec3_t o, vec3_t d) { call(__func__, o, d, 0, 0, 0); }
void CL_BlasterParticles2(vec3_t o, vec3_t d, unsigned int c) { call(__func__, o, d, c, 0, 0); }
void CL_BlueBlasterParticles(vec3_t o, vec3_t d) { call(__func__, o, d, 0, 0, 0); }
void CL_BFGExplosionParticles(vec3_t o) { call(__func__, o, NULL, 0, 0, 0); }
void CL_ExplosionParticles(vec3_t o) { call(__func__, o, NULL, 0, 0, 0); }
void CL_ColorExplosionParticles(vec3_t o, int c, int r) { call(__func__, o, NULL, c, r, 0); }
void CL_BubbleTrail(vec3_t s, vec3_t e) { call(__func__, s, e, 0, 0, 0); }
void CL_BubbleTrail2(vec3_t s, vec3_t e, int d) { call(__func__, s, e, d, 0, 0); }
void CL_RailTrail(vec3_t s, vec3_t e) { call(__func__, s, e, 0, 0, 0); }
void CL_DebugTrail(vec3_t s, vec3_t e) { call(__func__, s, e, 0, 0, 0); }
void CL_ForceWall(vec3_t s, vec3_t e, int c) { call(__func__, s, e, c, 0, 0); }
void CL_Heatbeam(vec3_t s, vec3_t f) { call(__func__, s, f, 0, 0, 0); }
void CL_MonsterPlasma_Shell(vec3_t o) { call(__func__, o, NULL, 0, 0, 0); }
void CL_WidowSplash(vec3_t o) { call(__func__, o, NULL, 0, 0, 0); }

/* lights with a key, as the effects use them */
void CL_Flashlight(int ent, vec3_t p) { call(__func__, p, NULL, ent, 0, 0); CL_NewDlight(ent, p[0], p[1], p[2], 400, 100); }
void CL_ColorFlash(vec3_t p, int ent, float i, float r, float g, float b) { (void)r; (void)g; (void)b; call(__func__, p, NULL, ent, 0, 0); CL_NewDlight(ent, p[0], p[1], p[2], i, 100); }

static void
sustained(const char *name, cl_sustain_t *s)
{
	call(name, s->org, s->dir, s->id, s->color, s->count);
	s->nextthink += s->thinkinterval;
}

void CL_ParticleSteamEffect2(cl_sustain_t *s) { sustained(__func__, s); }
void CL_Widowbeamout(cl_sustain_t *s) { sustained(__func__, s); }
void CL_Nukeblast(cl_sustain_t *s) { sustained(__func__, s); }

void Com_Printf(const char *fmt, ...) { call(fmt, NULL, NULL, 0, 0, 0); }
/* for the few kinds which the client does not know */
static jmp_buf bad_type;
void Com_Error(int code, const char *fmt, ...) { call(fmt, NULL, NULL, code, 0, 0); longjmp(bad_type, 1); }

/* ------------------------------------------------------------------- messages */

static int first_byte;

int
MSG_ReadByte(sizebuf_t *sb)
{
	int b = first_byte;

	(void)sb;
	first_byte = -1;

	return (b >= 0) ? b : (int)rnd(256);
}

int MSG_ReadShort(sizebuf_t *sb) { (void)sb; return rnd(12) ? (int)rnd(80) : (int)rnd(2000); }
int MSG_ReadLong(sizebuf_t *sb) { (void)sb; return rnd(3000); }

void
MSG_ReadPos(sizebuf_t *sb, vec3_t pos)
{
	(void)sb;
	pos[0] = (float)rnd(256) - 128;
	pos[1] = (float)rnd(256) - 128;
	pos[2] = (float)rnd(256) - 128;
}

void
MSG_ReadDir(sizebuf_t *sb, vec3_t dir)
{
	(void)sb;
	VectorClear(dir);
	dir[rnd(3)] = rnd(2) ? 1 : -1;
}

/* ----------------------------------------------------------------- comparison */

typedef struct
{
	explosion_t explosions[MAX_EXPLOSIONS];
	beam_t beams[MAX_BEAMS], heatbeams[MAX_BEAMS];
	laser_t lasers[MAX_LASERS];
	cl_sustain_t sustains[MAX_SUSTAINS];
	cdlight_t lights[MAX_DLIGHTS];
} slots_t;

static void
save(slots_t *s)
{
	memcpy(s->explosions, cl_explosions, sizeof(cl_explosions));
	memcpy(s->beams, cl_beams, sizeof(cl_beams));
	memcpy(s->heatbeams, cl_heatbeams, sizeof(cl_heatbeams));
	memcpy(s->lasers, cl_lasers, sizeof(cl_lasers));
	memcpy(s->sustains, cl_sustains, sizeof(cl_sustains));
	memcpy(s->lights, cl_dlights, sizeof(cl_dlights));
}

static void
load(const slots_t *s)
{
	memcpy(cl_explosions, s->explosions, sizeof(cl_explosions));
	memcpy(cl_beams, s->beams, sizeof(cl_beams));
	memcpy(cl_heatbeams, s->heatbeams, sizeof(cl_heatbeams));
	memcpy(cl_lasers, s->lasers, sizeof(cl_lasers));
	memcpy(cl_sustains, s->sustains, sizeof(cl_sustains));
	memcpy(cl_dlights, s->lights, sizeof(cl_dlights));
}

static void
operation(int what, int type)
{
	first_byte = type;

	if (what == 0)
	{
		if (!setjmp(bad_type))
		{
			CL_ParseTEnt();
		}
	}
	else if (what == 1)
	{
		CL_AddTEnts();
		CL_RunDLights();
		CL_AddDLights();
	}
	else if (what == 2)
	{
		cdlight_t *dl = CL_AllocDlight(rnd(40));

		dl->origin[0] = rnd(100);
		dl->radius = rnd(300);
		dl->die = cl.time + rnd(400);
		dl->decay = rnd(3) ? 0 : rnd(900);
		call("light", NULL, NULL, dl - cl_dlights, 0, 0);
	}
	else if (what == 3)
	{
		CL_ClearTEntModels();
		CL_RegisterTEntModels();
	}
	else
	{
		CL_ClearTEnts();
		CL_ClearDlights();
		CL_RegisterTEntModels();
		CL_RegisterTEntSounds();
	}
}

int
main(void)
{
	static slots_t before, after[2];
	long messages[TE_FLECHETTE + 1] = { 0 }, step, most[6] = { 0 }, shorter = 0;
	int busy = 0, often = 0;

	cl.playernum = 0;
	cls.rframetime = 0.016f;

	for (step = 0; step < 300000; step++)
	{
		int marks[6] = { cl_explosions_end, cl_beams_end, cl_heatbeams_end,
			cl_lasers_end, cl_sustains_end, cl_dlights_end };
		int what, type = rnd(TE_FLECHETTE + 1), i;
		intptr_t names_before = names;
		uint32_t start;
		uint64_t made[2];

		if (!rnd(3000))
		{
			busy = rnd(4); /* quiet places and fights */
		}

		if (!rnd(400))
		{
			static const int lists[] = { TE_BFG_LASER, TE_PARASITE_ATTACK, TE_LIGHTNING,
				TE_HEATBEAM, TE_FLASHLIGHT, TE_STEAM, TE_ROCKET_EXPLOSION, TE_NUKEBLAST };

			often = lists[rnd(8)]; /* many of one kind */
		}

		type = rnd(2) ? often : type;

		what = rnd(100);
		what = (what < 20 + 20 * busy) ? 0 : (what < 98) ? 1 : 2;

		if (!rnd(4000))
		{
			what = 3;
		}

		if (!rnd(6000) || !step)
		{
			what = 4;
			cl.time = rnd(3) ? rnd(50) : 0; /* a new map */
		}
		else if (!rnd(3))
		{
			cl.time += rnd(1 + 100 / (1 + 6 * busy * busy));
		}

		cl.frame.servertime = cl.time - cl.time % 100;
		cl.lerpfrac = rnd(100) * 0.01f;
		cvars[0].value = rnd(12) * 0.1f - 0.05f;
		cvars[1].value = rnd(2);
		num_power_sounds = 0;
		messages[type] += what == 0;
		start = state;
		save(&before);

		/* as the original: to the end of the arrays */
		cl_explosions_end = MAX_EXPLOSIONS;
		cl_beams_end = cl_heatbeams_end = MAX_BEAMS;
		cl_lasers_end = MAX_LASERS;
		cl_sustains_end = MAX_SUSTAINS;
		cl_dlights_end = MAX_DLIGHTS;
		calls = 0;
		operation(what, type);
		made[0] = calls;
		save(&after[0]);

		/* and with the marks */
		load(&before);
		cl_explosions_end = marks[0];
		cl_beams_end = marks[1];
		cl_heatbeams_end = marks[2];
		cl_lasers_end = marks[3];
		cl_sustains_end = marks[4];
		cl_dlights_end = marks[5];
		names = names_before;
		num_power_sounds = 0;
		state = start;
		calls = 0;
		operation(what, type);
		made[1] = calls;
		save(&after[1]);

		assert(made[0] == made[1]);
		assert(!memcmp(&after[0], &after[1], sizeof(after[0])));

		marks[0] = cl_explosions_end;
		marks[1] = cl_beams_end;
		marks[2] = cl_heatbeams_end;
		marks[3] = cl_lasers_end;
		marks[4] = cl_sustains_end;
		marks[5] = cl_dlights_end;

		for (i = 0; i < 6; i++)
		{
			most[i] = (marks[i] > most[i]) ? marks[i] : most[i];
			shorter += !marks[i];
		}
	}

	/* the light styles: only what is new goes to the renderer */
	for (step = 0; step < 20000; step++)
	{
		float sent[MAX_LIGHTSTYLES];
		int i = rnd(MAX_LIGHTSTYLES), k, n = rnd(6);

		if (!rnd(10))
		{
			for (k = 0; k < n; k++)
			{
				cl.configstrings[i + CS_LIGHTS][k] = 'a' + rnd(26);
			}

			cl.configstrings[i + CS_LIGHTS][n] = 0;
			CL_SetLightstyle(i);
		}

		if (!rnd(500))
		{
			CL_ClearLightStyles();
		}

		cl.time += rnd(60);

		if (rnd(8))
		{
			CL_RunLightStyles();
		}

		memcpy(sent, cl_stylesent, sizeof(sent));
		n_calls = 0;
		CL_AddLightStyles();
		assert(!memcmp(cl_stylesent, cl_stylevalue, sizeof(cl_stylesent)));

		for (i = k = 0; i < MAX_LIGHTSTYLES; i++)
		{
			k += sent[i] != cl_stylevalue[i];
		}

		assert(k == n_calls);
	}

	printf("clientlists: at most %ld explosions, %ld beams, %ld heat beams, %ld lasers, %ld sustained, %ld lights; "
			"%ld entities and %ld lights drawn, %ld empty lists\n",
			most[0], most[1], most[2], most[3], most[4], most[5], n_entities, n_lights, shorter);
	fflush(stdout);
	assert(most[0] == MAX_EXPLOSIONS && most[1] == MAX_BEAMS && most[3] == MAX_LASERS &&
			most[4] == MAX_SUSTAINS && most[5] == MAX_DLIGHTS && most[2] > 20 && shorter);

	for (step = 0; step <= TE_FLECHETTE; step++)
	{
		assert(messages[step] > 1000);
	}

	return 0;
}
