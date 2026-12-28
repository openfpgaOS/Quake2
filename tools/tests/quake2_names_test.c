/*
 * G_Find() for a targetname (src/game/g_utils.c) against the plain search
 * through all objects: the same ones in the same order, while objects get
 * names, lose them, go and are used again. And the search for any other field.
 */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/game/g_utils.c"

edict_t *g_edicts;
game_export_t globals;
game_import_t gi;
level_locals_t level;

static uint32_t state = 88172645u;

static uint32_t
rnd(uint32_t n)
{
	state ^= state << 13;
	state ^= state >> 17;
	state ^= state << 5;

	return (state >> 3) % n;
}

/* the original */
static edict_t *
plain_find(edict_t *from, int fieldofs, const char *match)
{
	if (!match)
	{
		return NULL;
	}

	for (from = from ? from + 1 : g_edicts; from < &g_edicts[globals.num_edicts]; from++)
	{
		const char *s = *(char **)((byte *)from + fieldofs);

		if (from->inuse && s && !Q_stricmp(s, match))
		{
			return from;
		}
	}

	return NULL;
}

static const char *
name(void)
{
	/* some differ only in case, two have the same hash value */
	static const char *const names[] = { "t1", "T1", "t2", "t10", "door", "Door", "DOOR", "door1",
		"", "a", "A", "[", "{", "@", "`", "\xc4nderung", "\xe4nderung", "aZ", "az", "b[", "B[", "target_with_a_long_name_17" };
	static char many[64][8];
	uint32_t k = rnd(90);

	if (k < sizeof(names) / sizeof(names[0]))
	{
		return names[k];
	}

	snprintf(many[k % 64], sizeof(many[0]), "%s%u", (k & 1) ? "t" : "T", k % 64);

	return many[k % 64];
}

int
main(void)
{
	static edict_t objects[MAX_EDICTS];
	long found = 0, searches = 0;
	int step;

	g_edicts = objects;
	assert(G_HashName("aZ") == G_HashName("b[")); /* so the names have to be compared */

	for (step = 0; step < 400000; step++)
	{
		int num = rnd(rnd(4) ? 200 : MAX_EDICTS), k;
		edict_t *ent = &g_edicts[num];

		if (!rnd(20000) || !step)
		{
			globals.num_edicts = 100 + rnd(MAX_EDICTS - 99);
		}

		switch (rnd(8))
		{
			case 0:
			case 1:
				ent->inuse = true;
				ent->targetname = name();
				G_NameChanged(ent);
				ent->target = (char *)name();
				break;
			case 2:
				/* as in the game, without a message */
				if (rnd(2))
				{
					ent->targetname = NULL;
				}
				else
				{
					ent->inuse = false;
				}

				break;
			case 3:
				/* G_FreeEdict, and later G_InitEdict for another one */
				memset(ent, 0, sizeof(*ent));
				ent->inuse = !rnd(3);
				break;
			case 4:
				ent->targetname = NULL;
				G_NameChanged(ent);
				break;
			default:
				break;
		}

		for (k = rnd(3); k > 0; k--)
		{
			int field = rnd(5) ? FOFS(targetname) : FOFS(target);
			const char *match = rnd(50) ? name() : NULL;
			edict_t *a = rnd(4) ? NULL : &g_edicts[rnd(globals.num_edicts)], *b = a;

			do
			{
				a = G_Find(a, field, match);
				b = plain_find(b, field, match);
				assert(a == b);
				searches++;
				found += a != NULL;
			}
			while (a);
		}
	}

	printf("names: %ld searches, %ld objects found\n", searches, found);
	fflush(stdout);
	assert(found > searches / 4);

	return 0;
}
