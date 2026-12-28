/*
 * The server's area lists (src/server/sv_world.c) against the linked lists of
 * the original engine: the same edicts in the same order for every query, also
 * when the list is too short for them, after edicts have moved, changed their
 * kind or gone, and in the next map.
 */
#include <assert.h>
#include <stdarg.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/server/sv_world.c"

server_t sv;
server_static_t svs;
static game_export_t game;
game_export_t *ge = &game;

static edict_t edicts[MAX_EDICTS];
static cmodel_t world;
static int full[2]; /* messages about a list that is too short */

/* ------------------------------------------------------- the engine around it */

void Com_DPrintf(const char *fmt, ...) { (void)fmt; }

void
Com_Printf(const char *fmt, ...)
{
	assert(!strcmp(fmt, "SV_AreaEdicts: MAXCOUNT\n"));
	full[0]++;
}

int
CM_BoxLeafnums(vec3_t mins, vec3_t maxs, int *list, int listsize, int *topnode)
{
	(void)mins;
	(void)maxs;
	(void)listsize;
	list[0] = 1;
	*topnode = 0;

	return 1;
}

int CM_LeafCluster(int leafnum) { return leafnum; }
int CM_LeafArea(int leafnum) { return leafnum; }

/* ------------------------------------------------------------ random numbers */

static uint64_t seed = 88172645463325252ull;

static unsigned
rnd(unsigned n)
{
	seed ^= seed << 13;
	seed ^= seed >> 7;
	seed ^= seed << 17;

	return (unsigned)((seed >> 11) % n);
}

static float
range(float lo, float hi)
{
	return lo + (hi - lo) * rnd(1 << 20) * (1.0f / (1 << 20));
}

/* whole, in eighths, or anything */
static float
coordinate(float lo, float hi)
{
	float v = range(lo, hi);

	switch (rnd(3))
	{
		case 0:
			return floorf(v);
		case 1:
			return floorf(v * 8) * 0.125f;
		default:
			return v;
	}
}

/* ---------------------------------------------------------- the original lists */

typedef struct ref_node_s
{
	int axis;
	float dist;
	struct ref_node_s *children[2];
	link_t trigger_edicts, solid_edicts;
} ref_node_t;

static ref_node_t ref_nodes[AREA_NODES];
static int ref_numnodes;
static link_t ref_links[MAX_EDICTS];
static const float *ref_mins, *ref_maxs;
static edict_t **ref_list;
static int ref_count, ref_max, ref_type;

static void
ref_clear_link(link_t *l)
{
	l->prev = l->next = l;
}

static void
ref_insert(link_t *l, link_t *before)
{
	l->next = before;
	l->prev = before->prev;
	l->prev->next = l;
	l->next->prev = l;
}

static ref_node_t *
ref_create(int depth, const float *mins, const float *maxs)
{
	ref_node_t *node = &ref_nodes[ref_numnodes++];
	vec3_t mins1, maxs1, mins2, maxs2;

	ref_clear_link(&node->trigger_edicts);
	ref_clear_link(&node->solid_edicts);

	if (depth == AREA_DEPTH)
	{
		node->axis = -1;
		node->children[0] = node->children[1] = NULL;

		return node;
	}

	node->axis = !(maxs[0] - mins[0] > maxs[1] - mins[1]);
	node->dist = 0.5f * (maxs[node->axis] + mins[node->axis]);
	VectorCopy(mins, mins1);
	VectorCopy(mins, mins2);
	VectorCopy(maxs, maxs1);
	VectorCopy(maxs, maxs2);
	maxs1[node->axis] = mins2[node->axis] = node->dist;
	node->children[0] = ref_create(depth + 1, mins2, maxs2);
	node->children[1] = ref_create(depth + 1, mins1, maxs1);

	return node;
}

static void
ref_unlink(int num)
{
	link_t *l = &ref_links[num];

	if (l->prev)
	{
		l->next->prev = l->prev;
		l->prev->next = l->next;
		l->prev = l->next = NULL;
	}
}

/* after SV_LinkEdict, which has set absmin and absmax */
static void
ref_link(int num)
{
	const edict_t *ent = &edicts[num];
	ref_node_t *node = ref_nodes;

	ref_unlink(num);

	if (!num || !ent->inuse || (ent->solid == SOLID_NOT))
	{
		return;
	}

	while (node->axis != -1)
	{
		if (ent->absmin[node->axis] > node->dist)
		{
			node = node->children[0];
		}
		else if (ent->absmax[node->axis] < node->dist)
		{
			node = node->children[1];
		}
		else
		{
			break;
		}
	}

	ref_insert(&ref_links[num], (ent->solid == SOLID_TRIGGER) ?
			&node->trigger_edicts : &node->solid_edicts);
}

static void
ref_edicts_r(ref_node_t *node)
{
	link_t *l, *start = (ref_type == AREA_SOLID) ? &node->solid_edicts : &node->trigger_edicts;

	for (l = start->next; l != start; l = l->next)
	{
		edict_t *check = &edicts[l - ref_links];

		if (check->solid == SOLID_NOT)
		{
			continue;
		}

		if ((check->absmin[0] > ref_maxs[0]) || (check->absmin[1] > ref_maxs[1]) ||
			(check->absmin[2] > ref_maxs[2]) || (check->absmax[0] < ref_mins[0]) ||
			(check->absmax[1] < ref_mins[1]) || (check->absmax[2] < ref_mins[2]))
		{
			continue;
		}

		if (ref_count == ref_max)
		{
			full[1]++;
			return;
		}

		ref_list[ref_count++] = check;
	}

	if (node->axis == -1)
	{
		return;
	}

	if (ref_maxs[node->axis] > node->dist)
	{
		ref_edicts_r(node->children[0]);
	}

	if (ref_mins[node->axis] < node->dist)
	{
		ref_edicts_r(node->children[1]);
	}
}

/* ---------------------------------------------------------------- comparison */

static long n_queries, n_found, n_short;

static void
query(const vec3_t mins, const vec3_t maxs, int max, int type)
{
	static edict_t *list[2][MAX_EDICTS + 1];
	int n;

	list[0][max] = list[1][max] = NULL;
	ref_mins = mins;
	ref_maxs = maxs;
	ref_list = list[1];
	ref_max = max;
	ref_type = type;
	ref_count = 0;
	full[0] = full[1] = 0;
	ref_edicts_r(ref_nodes);
	n = SV_AreaEdicts(mins, maxs, list[0], max, type);
	assert(n == ref_count);
	assert(!memcmp(list[0], list[1], n * sizeof(list[0][0])));
	assert(!list[0][max]); /* nothing behind the end */
	assert(full[0] == full[1]);
	n_queries++;
	n_found += n;
	n_short += full[0] > 0;
}

static void
queries(void)
{
	static const float width[] = { 0, 4, 40, 300, 3000 };
	vec3_t mins, maxs;
	int i, k;

	for (k = 0; k < 4; k++)
	{
		const edict_t *ent = &edicts[rnd(MAX_EDICTS)];
		float w = width[rnd(5)];

		for (i = 0; i < 3; i++)
		{
			float middle = rnd(4) ? ent->s.origin[i] + coordinate(-50, 50) : coordinate(-4300, 4300);

			mins[i] = middle - w * range(0, 1);
			maxs[i] = middle + w * range(0, 1);

			/* the sides against each other */
			if (!rnd(6))
			{
				maxs[i] = ent->absmin[i];
				mins[i] = fminf(mins[i], maxs[i]);
			}
			else if (!rnd(6))
			{
				mins[i] = ent->absmax[i];
				maxs[i] = fmaxf(mins[i], maxs[i]);
			}
			else if (!rnd(300))
			{
				maxs[i] = rnd(2) ? 40000 : 1e10f;
			}
			else if (!rnd(300))
			{
				mins[i] = rnd(2) ? -40000 : -1e10f;
			}
		}

		if (!rnd(50))
		{
			/* and against the planes of the tree */
			const ref_node_t *node = &ref_nodes[rnd(ref_numnodes)];

			if (node->axis >= 0)
			{
				maxs[node->axis] = node->dist;
				mins[node->axis] = fminf(mins[node->axis], node->dist);
			}
		}

		query(mins, maxs, rnd(8) ? MAX_EDICTS : 1 + rnd(6), rnd(3) ? AREA_SOLID : AREA_TRIGGERS);
	}
}

static void
new_box(edict_t *ent)
{
	static const solid_t kinds[] = { SOLID_NOT, SOLID_TRIGGER, SOLID_BBOX, SOLID_BSP };
	int i, large = !rnd(20);

	ent->solid = kinds[rnd(4)];
	ent->svflags = rnd(6) ? 0 : SVF_DEADMONSTER;

	for (i = 0; i < 3; i++)
	{
		float half = range(0, large ? 700 : 40);

		ent->mins[i] = rnd(2) ? floorf(-half) : -half;
		ent->maxs[i] = rnd(2) ? ceilf(half) : half;
		ent->s.origin[i] = coordinate(-4200, 4200);
		ent->s.angles[i] = rnd(5) ? 0 : range(0, 360);

		if (!rnd(2000))
		{
			ent->s.origin[i] *= rnd(2) ? 10 : 1e6f;
		}
	}
}

int
main(void)
{
	long n_links = 0;
	int map, step, i;

	if (getenv("QUAKE2_TEST_SEED"))
	{
		seed += strtoull(getenv("QUAKE2_TEST_SEED"), NULL, 0) * 0x9e3779b97f4a7c15ull;
	}

	game.edicts = edicts;
	game.edict_size = sizeof(edict_t);
	game.max_edicts = game.num_edicts = MAX_EDICTS;

	for (map = 0; map < 12; map++)
	{
		int used = (map & 1) ? MAX_EDICTS : 150;

		for (i = 0; i < 3; i++)
		{
			world.mins[i] = -coordinate(500, 4096);
			world.maxs[i] = coordinate(500, 4096);
		}

		sv.models[1] = &world;
		SV_ClearWorld();
		ref_numnodes = 0;
		memset(ref_links, 0, sizeof(ref_links));
		ref_create(0, world.mins, world.maxs);

		/* a new map starts with new edicts, or with those of a savegame, whose
		   links are cleared; one that still says it is linked does no harm */
		if (map % 3)
		{
			memset(edicts, 0, sizeof(edicts));
		}

		for (step = 0; step < 40000; step++)
		{
			int num = rnd(used);
			edict_t *ent = &edicts[num];
			int what = rnd(8);

			switch (what)
			{
				case 0:
				case 1:
					ent->inuse = true;
					new_box(ent);
					SV_LinkEdict(ent);
					ref_link(num);
					n_links++;
					break;
				case 2:
				case 3:
					/* a small step */
					for (i = 0; i < 3; i++)
					{
						ent->s.origin[i] += coordinate(-20, 20);
					}

					SV_LinkEdict(ent);
					ref_link(num);
					break;
				case 4:
					SV_UnlinkEdict(ent);
					ref_unlink(num);

					if (rnd(2))
					{
						memset(ent, 0, sizeof(*ent)); /* G_FreeEdict */
					}

					break;
				case 5:
					/* without a new link */
					ent->solid = rnd(2) ? SOLID_NOT : SOLID_BBOX;
					break;
				default:
					break;
			}

			assert((what > 4) || (!ent->area.prev == !ref_links[num].prev));
			queries();
		}
	}

	printf("areas: %ld edicts linked, %ld queries, %ld edicts found, %ld times too many\n",
			n_links, n_queries, n_found, n_short);
	fflush(stdout);
	assert(n_short > 1000 && n_found > n_queries / 4);

	return 0;
}
