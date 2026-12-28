/* Packets of a model's triangles for the geometry worker: every triangle once
 * and with its corners in the same turn, in the order of the file unless they
 * may be grouped, at most 32 corners, lists on cache lines, and for every
 * position the packets that contain it. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define OFQ2_WIDE_BATCH_TRIANGLES 64u
#include "../../src/quake2/openfpga/of_alias_packets.h"

static uint32_t random_state = 2463534242u;
static uint32_t random_value(void)
{
	random_state ^= random_state << 13; random_state ^= random_state >> 17;
	random_state ^= random_state << 5; return random_state;
}

typedef struct { int a, b, c; } corners_t;
static int by_value(const void *x, const void *y) { return memcmp(x, y, sizeof(corners_t)); }
/* The same triangle can begin with any of its corners. */
static corners_t turn(int a, int b, int c)
{
	if (b < a && b < c) return (corners_t){b, c, a};
	if (c < a && c < b) return (corners_t){c, a, b};
	return (corners_t){a, b, c};
}

/* Several corners of the mesh share a position; not every position has one. */
static ofgl_alias_vertex_t vertices[33000];
static int positions;
static void place(int numverts, int count)
{
	positions = count;
	for (int i = 0; i < numverts; i++) vertices[i].xyz = random_value() % count;
}

/* Corners sent; checks everything else. */
static unsigned check(const uint16_t *indices, int count, int numverts, int grouped)
{
	ofgl_alias_set_t *set = ofgl_alias_make_set(vertices, indices, count, numverts, grouped);
	uint32_t *owners = calloc(positions, sizeof(*owners));
	int last = 0;
	corners_t *want = malloc((count + 3) * sizeof(*want)), *got = malloc((count + 3) * sizeof(*got));
	int nwant = 0, ngot = 0;
	unsigned out = 0, list = 0;
	for (int i = 0; i + 3 <= count; i += 3)
		if (indices[i] != indices[i + 1] && indices[i + 1] != indices[i + 2] && indices[i] != indices[i + 2])
			want[nwant++] = turn(indices[i], indices[i + 1], indices[i + 2]);
	if (!nwant)
	{
		assert(!set);
		free(want); free(got); free(owners);
		return 0;
	}
	assert(set && set->nout && !set->size);
	for (unsigned p = 0; p < set->npackets; p++)
	{
		const ofgl_alias_packet_t *k = &set->packets[p];
		uint8_t seen[32] = {0};
		assert(k->nverts >= 3 && k->nverts <= 32 && k->ntris && k->ntris <= OFQ2_WIDE_BATCH_TRIANGLES);
		assert(k->list == list && !(list & 15));
		for (unsigned t = 0; t < k->ntris; t++)
		{
			int v[3];
			assert(!(set->tris[ngot] >> 15));
			for (int c = 0; c < 3; c++)
			{
				unsigned slot = set->tris[ngot] >> (5 * c) & 31;
				assert(slot < k->nverts);
				seen[slot] = 1;
				v[c] = set->vert[out + slot];
			}
			got[ngot++] = turn(v[0], v[1], v[2]);
		}
		for (unsigned i = 0; i < k->nverts; i++)
		{
			assert(seen[i]);	/* nothing is sent in vain */
			for (unsigned j = 0; j < i; j++) assert(set->vert[out + i] != set->vert[out + j]);
			owners[vertices[set->vert[out + i]].xyz] |= 1u << (p % 32);
		}
		out += k->nverts;
		list = (list + 2 * k->ntris + 15) & ~15u;
	}
	assert(out == set->nout && list == set->list_words && ngot == nwant);
	/* The table ends with the last position that a corner of the mesh has. */
	for (int i = 0; i < numverts; i++) if (vertices[i].xyz > last) last = vertices[i].xyz;
	assert((void *)set->out == (void *)(set->owners + last + 1));
	assert(!memcmp(owners, set->owners, (last + 1) * sizeof(*owners)));
	if (!grouped) assert(!memcmp(want, got, nwant * sizeof(*want)));
	qsort(want, nwant, sizeof(*want), by_value); qsort(got, ngot, sizeof(*got), by_value);
	assert(!memcmp(want, got, nwant * sizeof(*want)));
	free(want); free(got); free(owners); free(set);
	return out;
}

int main(void)
{
	static uint16_t indices[3 * 21000 + 3], name[33000];
	long plain = 0, grouped = 0;
	unsigned meshes = 0;

	place(10, 10);
	assert(!ofgl_alias_make_set(vertices, indices, 2, 10, 1));
	/* closed or open sheets, their vertices and triangles in random order */
	for (int iteration = 0; iteration < 3000; iteration++, meshes++)
	{
		int w = 2 + random_value() % 24, h = 2 + random_value() % 24, wrap = iteration & 1, count = 0;
		int columns = wrap && w > 2 ? w : w - 1;
		for (int i = 0; i < w * h; i++) name[i] = i;
		for (int i = w * h - 1; i > 0; i--) { int j = random_value() % (i + 1); uint16_t s = name[i]; name[i] = name[j]; name[j] = s; }
		for (int y = 0; y + 1 < h; y++) for (int x = 0; x < columns; x++)
		{
			int a = y * w + x, b = y * w + (x + 1) % w, c = a + w, d = b + w;
			const uint16_t two[6] = {name[a], name[b], name[c], name[c], name[b], name[d]};
			memcpy(indices + count, two, sizeof(two)); count += 6;
		}
		for (int i = count / 3 - 1; i > 0 && iteration % 3; i--)
		{
			int j = random_value() % (i + 1); uint16_t s[3];
			memcpy(s, indices + 3 * i, 6); memcpy(indices + 3 * i, indices + 3 * j, 6); memcpy(indices + 3 * j, s, 6);
		}
		place(w * h, 1 + random_value() % (w * h));
		plain += check(indices, count, w * h, 0);
		grouped += check(indices, count, w * h, 1);
	}
	assert(grouped < plain * 3 / 4);
	/* any triangles, some without area */
	for (int iteration = 0; iteration < 3000; iteration++, meshes++)
	{
		int nv = 3 + random_value() % 200, count = 3 * (1 + random_value() % 300);
		for (int i = 0; i < count; i++) indices[i] = random_value() % nv;
		place(nv, 1 + random_value() % 1024);
		check(indices, count, nv, 0); check(indices, count, nv, 1);
	}
	/* the limits */
	for (int i = 0; i < 3 * 21000; i++) indices[i] = random_value() & 32767;
	place(32769, 1024);
	assert(check(indices, 3 * 300, 32768, 1));
	assert(check(indices, 3 * 2000, 32768, 0));
	assert(!ofgl_alias_make_set(vertices, indices, 3 * 21000, 32768, 0));	/* more packets than slot[] can name */
	assert(!ofgl_alias_make_set(vertices, indices, 3 * 21001, 32768, 0));
	assert(!ofgl_alias_make_set(vertices, indices, 30, 32769, 0));
	printf("PASS: packets of %u meshes hold every triangle once and every position knows its packets; "
		"sheets need %ld corners instead of %ld\n", meshes, grouped, plain);
	return 0;
}
