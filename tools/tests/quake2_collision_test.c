/*
 * The collision queries (src/common/collision.c) against the plain algorithm
 * of the original engine: moves, boxes at one place, points, leaf lists and
 * visibility below a node have to give the same result to the last bit.
 *
 * The maps are random: trees of whole, fractional and slanted planes, brushes
 * with and without their six axial sides, inline models, one of them a single
 * leaf. They go through CM_LoadMap() like a map from disk. Maps can also be
 * given on the command line (.bsp files); then those are used.
 */
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "src/common/collision.c"

/* ------------------------------------------------------- the engine around it */

static byte *image;
static int image_size;
static cvar_t off = { .name = "off", .string = "0" };
cvar_t *sv_entfile = &off;

void
Com_Error(int code, const char *fmt, ...)
{
	va_list ap;

	(void)code;
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	abort();
}

void Com_Printf(const char *fmt, ...) { (void)fmt; }
void Com_DPrintf(const char *fmt, ...) { (void)fmt; }
void Com_VPrintf(int level, const char *fmt, va_list ap) { (void)level; (void)fmt; (void)ap; }
cvar_t *Cvar_Get(const char *name, const char *value, int flags) { (void)name; (void)value; (void)flags; return &off; }
float Cvar_VariableValue(const char *name) { (void)name; return 1; }
unsigned Com_BlockChecksum(const void *buffer, int length) { (void)buffer; return length; }
unsigned short CRC_Block(const byte *start, int count) { (void)start; return count; }
void FS_FreeFile(void *buffer) { (void)buffer; }
int FS_Read(void *buffer, int size, fileHandle_t f) { (void)buffer; (void)f; return size; }

int
FS_LoadFile(const char *path, void **buffer)
{
	if (strstr(path, ".ent"))
	{
		if (buffer)
		{
			*buffer = NULL;
		}

		return -1;
	}

	*buffer = image;

	return image_size;
}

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

/* a coordinate as they come in the game: whole, in eighths, or anything */
static float
coordinate(float lo, float hi)
{
	float v = range(lo, hi);

	switch (rnd(4))
	{
		case 0:
			return floorf(v);
		case 1:
			return floorf(v * 8) * 0.125f;
		case 2:
			return floorf(v) + (rnd(2) ? DIST_EPSILON : -DIST_EPSILON);
		default:
			return v;
	}
}

/* ---------------------------------------------------------------- random maps */

#define REGION 2048
#define WORLD_BRUSHES 900
#define MODELS 12
#define RARE_BRUSH 77 /* the only one of its kind */

static dplane_t planes[MAX_MAP_PLANES];
static dnode_t nodes[MAX_MAP_NODES];
static dleaf_t leafs[MAX_MAP_LEAFS];
static dbrush_t brushes[MAX_MAP_BRUSHES];
static dbrushside_t sides[MAX_MAP_BRUSHSIDES];
static unsigned short leafbrushes[MAX_MAP_LEAFBRUSHES];
static dmodel_t models[MODELS + 1];
static int n_planes, n_nodes, n_leafs, n_brushes, n_sides, n_leafbrushes, n_models;
static float brush_lo[MAX_MAP_BRUSHES][3], brush_hi[MAX_MAP_BRUSHES][3];

static int
new_plane(const float *normal, float dist)
{
	dplane_t *p = &planes[n_planes];
	int i, big = 0;

	assert(n_planes < MAX_MAP_PLANES);

	for (i = 0; i < 3; i++)
	{
		p->normal[i] = normal[i];

		if (fabsf(normal[i]) > fabsf(normal[big]))
		{
			big = i;
		}
	}

	p->dist = dist;
	p->type = (fabsf(normal[big]) == 1.0f) ? big : 3 + big;

	return n_planes++;
}

static void
slanted(float *normal)
{
	float length;
	int i;

	if (!rnd(4))
	{
		/* one with which a distance can be exactly zero */
		for (i = 0; i < 3; i++)
		{
			normal[i] = ((int)rnd(5) - 2) * 0.25f;
		}

		normal[rnd(3)] = rnd(2) ? 0.5f : -0.5f;
		return;
	}

	do
	{
		for (i = 0; i < 3; i++)
		{
			/* often two equal parts or a missing one, as real maps have */
			normal[i] = rnd(3) ? (int)rnd(5) - 2 : range(-1, 1);
		}

		length = sqrtf(DotProduct(normal, normal));
	}
	while (length < 0.5f);

	for (i = 0; i < 3; i++)
	{
		normal[i] /= length;
	}

	/* an axial one is not slanted */
	for (i = 0; i < 3; i++)
	{
		if (fabsf(normal[i]) == 1.0f)
		{
			slanted(normal);
			return;
		}
	}
}

static int
new_leaf(void)
{
	dleaf_t *l = &leafs[n_leafs];

	assert(n_leafs < MAX_MAP_LEAFS);
	memset(l, 0, sizeof(*l));
	l->cluster = rnd(5) ? n_leafs % 1000 : -1;

	return -1 - n_leafs++;
}

static int
new_tree(const float *lo, const float *hi, int depth, int size)
{
	float normal[3] = { 0 }, dist, a[3], b[3];
	int num, axis = rnd(3), i;

	if (!depth || (hi[0] - lo[0] < size && hi[1] - lo[1] < size && hi[2] - lo[2] < size))
	{
		return new_leaf();
	}

	for (i = 0; i < 2; i++)
	{
		if (hi[axis] - lo[axis] < size)
		{
			axis = (axis + 1) % 3;
		}
	}

	assert(n_nodes < MAX_MAP_NODES);
	num = n_nodes++;
	memcpy(a, hi, sizeof(a)); /* the upper end behind the plane */
	memcpy(b, lo, sizeof(b)); /* the lower end in front of it */

	if (rnd(100) < 76)
	{
		dist = range(lo[axis], hi[axis]);
		i = rnd(10);
		dist = (i < 6) ? floorf(dist / 8) * 8 : (i < 9) ? floorf(dist) : dist;
		normal[axis] = 1;
		a[axis] = b[axis] = dist;
	}
	else
	{
		slanted(normal);
		dist = 0;

		for (i = 0; i < 3; i++)
		{
			dist += normal[i] * range(lo[i], hi[i]);
		}

		if (rnd(3))
		{
			dist = rnd(2) ? floorf(dist) : floorf(dist * 8) * 0.125f;
		}
	}

	nodes[num].planenum = new_plane(normal, dist);
	i = new_tree(b, hi, depth - 1, size);
	nodes[num].children[0] = i;
	i = new_tree(lo, a, depth - 1, size);
	nodes[num].children[1] = i;

	return num;
}

static void
new_side(const float *normal, float dist)
{
	dbrushside_t *s = &sides[n_sides++];

	assert(n_sides <= MAX_MAP_BRUSHSIDES);
	s->planenum = new_plane(normal, dist);
	s->texinfo = (int)rnd(8) - 1;
}

static int
new_brush(const float *lo, const float *hi, int size)
{
	static const int contents[] = { CONTENTS_SOLID, CONTENTS_SOLID, CONTENTS_SOLID,
		CONTENTS_WINDOW, CONTENTS_WATER, CONTENTS_PLAYERCLIP, CONTENTS_MONSTERCLIP,
		CONTENTS_SOLID | CONTENTS_DETAIL, CONTENTS_LAVA, 0 };
	dbrush_t *b = &brushes[n_brushes];
	int i, j, bevels = rnd(12), whole = rnd(5);

	assert(n_brushes < MAX_MAP_BRUSHES);
	b->firstside = n_sides;
	b->contents = (n_brushes == RARE_BRUSH) ? CONTENTS_SLIME : contents[rnd(10)];

	for (i = 0; i < 3; i++)
	{
		float middle = range(lo[i], hi[i]), half = range(2, size);

		brush_lo[n_brushes][i] = whole ? floorf(middle - half) : middle - half;
		brush_hi[n_brushes][i] = whole ? ceilf(middle + half) : middle + half;
	}

	for (i = 0; i < 6 && b->contents != CONTENTS_LAVA + 1; i++)
	{
		float normal[3] = { 0 };

		if (!bevels && (i == 3 || !rnd(3)))
		{
			continue; /* without a box */
		}

		normal[i >> 1] = (i & 1) ? -1 : 1;
		new_side(normal, (i & 1) ? -brush_lo[n_brushes][i >> 1] : brush_hi[n_brushes][i >> 1]);
	}

	for (j = rnd(3) ? 0 : 1 + rnd(4); j > 0; j--)
	{
		float normal[3], middle = 0, reach = 0;

		slanted(normal);

		for (i = 0; i < 3; i++)
		{
			middle += normal[i] * (brush_lo[n_brushes][i] + brush_hi[n_brushes][i]) * 0.5f;
			reach += fabsf(normal[i]) * (brush_hi[n_brushes][i] - brush_lo[n_brushes][i]) * 0.5f;
		}

		new_side(normal, middle + reach * range(0.2f, 1.1f));
	}

	if (!rnd(6) && (n_sides > b->firstside))
	{
		/* two sides that a move enters at the same time */
		const dplane_t *p = &planes[sides[b->firstside + rnd(n_sides - b->firstside)].planenum];

		new_side(p->normal, p->dist);
	}

	if (!rnd(200) && (n_brushes != RARE_BRUSH))
	{
		n_sides = b->firstside; /* one without any side */
	}

	b->numsides = n_sides - b->firstside;

	return n_brushes++;
}

/* the leafs which a box reaches get the brush */
static unsigned char (*marks)[MAX_MAP_LEAFS / 8];

static void
mark(int num, int brush, const float *lo, const float *hi)
{
	while (num >= 0)
	{
		const dplane_t *p = &planes[nodes[num].planenum];
		float near_dist = -p->dist, far_dist = -p->dist;
		int i;

		for (i = 0; i < 3; i++)
		{
			float a = p->normal[i] * (lo[i] - 1), b = p->normal[i] * (hi[i] + 1);

			near_dist += fminf(a, b);
			far_dist += fmaxf(a, b);
		}

		if (near_dist > 0)
		{
			num = nodes[num].children[0];
		}
		else if (far_dist < 0)
		{
			num = nodes[num].children[1];
		}
		else
		{
			mark(nodes[num].children[0], brush, lo, hi);
			num = nodes[num].children[1];
		}
	}

	num = -1 - num;
	marks[brush][num >> 3] |= 1 << (num & 7);
}

static void
put(int lump, const void *data, size_t size)
{
	dheader_t *h = (dheader_t *)image;

	h->lumps[lump].fileofs = image_size;
	h->lumps[lump].filelen = size;
	memcpy(image + image_size, data, size);
	image_size += (size + 3) & ~(size_t)3;
}

static void
random_map(int depth, int size)
{
	static texinfo_t texinfo[8];
	static const float lo[3] = { -REGION, -REGION, -REGION }, hi[3] = { REGION, REGION, REGION };
	darea_t areas[2] = { { 0 } };
	int i, j, m, first;

	n_planes = n_nodes = n_leafs = n_brushes = n_sides = n_leafbrushes = 0;
	memset(models, 0, sizeof(models));
	memset(marks, 0, MAX_MAP_BRUSHES * sizeof(marks[0]));
	new_leaf(); /* the solid one */
	new_leaf(); /* and an empty one */

	/* the world */
	first = new_tree(lo, hi, depth, size);
	assert(first == 0);

	for (i = 0; i < WORLD_BRUSHES; i++)
	{
		new_brush(lo, hi, 20 << rnd(5));
		mark(0, i, brush_lo[i], brush_hi[i]);
	}

	/* models: around their origin, the last one is a single leaf */
	n_models = MODELS + 1;

	for (m = 1; m < n_models; m++)
	{
		const float a[3] = { -200, -200, -200 }, b[3] = { 200, 200, 200 };
		int n = 1 + rnd(4);

		models[m].headnode = new_tree(a, b, (m == MODELS) ? 0 : 1 + rnd(6), 16);

		for (i = 0; i < 3; i++)
		{
			models[m].mins[i] = 1e6f;
			models[m].maxs[i] = -1e6f;
		}

		while (n--)
		{
			int k = new_brush(a, b, 60);

			mark(models[m].headnode, k, brush_lo[k], brush_hi[k]);

			for (i = 0; i < 3; i++)
			{
				models[m].mins[i] = fminf(models[m].mins[i], brush_lo[k][i]);
				models[m].maxs[i] = fmaxf(models[m].maxs[i], brush_hi[k][i]);
			}
		}
	}

	for (i = 0; i < n_leafs; i++)
	{
		leafs[i].firstleafbrush = n_leafbrushes;

		for (j = 0; j < n_brushes; j++)
		{
			if (marks[j][i >> 3] & (1 << (i & 7)))
			{
				assert(n_leafbrushes < MAX_MAP_LEAFBRUSHES);
				leafbrushes[n_leafbrushes++] = j;
				leafs[i].contents |= brushes[j].contents;
			}
		}

		leafs[i].numleafbrushes = n_leafbrushes - leafs[i].firstleafbrush;

		/* their order is that of the tree builder, not the numbers' */
		for (j = leafs[i].numleafbrushes - 1; j > 0; j--)
		{
			unsigned short *l = &leafbrushes[leafs[i].firstleafbrush], t = l[j];
			int k = rnd(j + 1);

			l[j] = l[k];
			l[k] = t;
		}

		if (!rnd(40))
		{
			leafs[i].contents = rnd(2) ? 0 : CONTENTS_WATER;
		}
	}

	leafs[0].contents = CONTENTS_SOLID;
	leafs[1].contents = 0;

	image = realloc(image, 64u << 20);
	memset(image, 0, sizeof(dheader_t));
	((dheader_t *)image)->ident = IDBSPHEADER;
	((dheader_t *)image)->version = BSPVERSION;
	image_size = sizeof(dheader_t);

	for (i = 0; i < 8; i++)
	{
		texinfo[i].value = i;
		texinfo[i].flags = 1 << i;
		snprintf(texinfo[i].texture, sizeof(texinfo[i].texture), "texture%i", i);
	}

	put(LUMP_ENTITIES, "{}", 3);
	put(LUMP_PLANES, planes, n_planes * sizeof(planes[0]));
	put(LUMP_NODES, nodes, n_nodes * sizeof(nodes[0]));
	put(LUMP_LEAFS, leafs, n_leafs * sizeof(leafs[0]));
	put(LUMP_LEAFBRUSHES, leafbrushes, n_leafbrushes * sizeof(leafbrushes[0]));
	put(LUMP_BRUSHES, brushes, n_brushes * sizeof(brushes[0]));
	put(LUMP_BRUSHSIDES, sides, n_sides * sizeof(sides[0]));
	put(LUMP_MODELS, models, n_models * sizeof(models[0]));
	put(LUMP_TEXINFO, texinfo, sizeof(texinfo));
	put(LUMP_AREAS, areas, sizeof(areas));
}

/* --------------------------------------------------------- the plain algorithm */

static struct
{
	int brush[MAX_MAP_BRUSHES], check;
	int *list, count, max, top;
	const float *mins, *maxs;
	vec3_t start, end, bmins, bmaxs, extents;
	qboolean point;
	int contents;
	trace_t trace;
} ref;

static int
ref_point(const vec3_t p, int num)
{
	while (num >= 0)
	{
		const cnode_t *node = &map_nodes[num];
		const cplane_t *plane = node->plane;
		float d;

		if (plane->type < 3)
		{
			d = p[plane->type] - plane->dist;
		}
		else
		{
			d = DotProduct(plane->normal, p) - plane->dist;
		}

		num = node->children[d < 0];
	}

	return -1 - num;
}

static void
ref_box_r(int num)
{
	int s;

	if (num < 0)
	{
		if (ref.count < ref.max)
		{
			ref.list[ref.count++] = -1 - num;
		}

		return;
	}

	s = BOX_ON_PLANE_SIDE(ref.mins, ref.maxs, map_nodes[num].plane);

	if (s == 1)
	{
		ref_box_r(map_nodes[num].children[0]);
	}
	else if (s == 2)
	{
		ref_box_r(map_nodes[num].children[1]);
	}
	else
	{
		if (ref.top == -1)
		{
			ref.top = num;
		}

		ref_box_r(map_nodes[num].children[0]);
		ref_box_r(map_nodes[num].children[1]);
	}
}

static int
ref_box(const vec3_t mins, const vec3_t maxs, int *list, int max, int headnode)
{
	ref.list = list;
	ref.count = 0;
	ref.max = max;
	ref.mins = mins;
	ref.maxs = maxs;
	ref.top = -1;
	ref_box_r(headnode);

	return ref.count;
}

static float
ref_distance(const cplane_t *plane, qboolean point)
{
	vec3_t ofs;
	int j;

	if (point)
	{
		return plane->dist;
	}

	for (j = 0; j < 3; j++)
	{
		ofs[j] = (plane->normal[j] < 0) ? ref.bmaxs[j] : ref.bmins[j];
	}

	return plane->dist - DotProduct(ofs, plane->normal);
}

static void
ref_clip(const cbrush_t *brush)
{
	float enterfrac = -1, leavefrac = 1;
	const cbrushside_t *lead = NULL;
	qboolean getout = false, startout = false;
	unsigned i;

	for (i = 0; i < brush->numsides; i++)
	{
		const cbrushside_t *side = &map_brushsides[brush->firstbrushside + i];
		float dist = ref_distance(side->plane, ref.point);
		float d1 = DotProduct(ref.start, side->plane->normal) - dist;
		float d2 = DotProduct(ref.end, side->plane->normal) - dist;
		float f;

		if (d2 > 0)
		{
			getout = true;
		}

		if (d1 > 0)
		{
			startout = true;
		}

		if ((d1 > 0) && (d2 >= d1))
		{
			return;
		}

		if ((d1 <= 0) && (d2 <= 0))
		{
			continue;
		}

		if (d1 > d2)
		{
			f = (d1 - DIST_EPSILON) / (d1 - d2);

			if (f > enterfrac)
			{
				enterfrac = f;
				lead = side;
			}
		}
		else
		{
			f = (d1 + DIST_EPSILON) / (d1 - d2);

			if (f < leavefrac)
			{
				leavefrac = f;
			}
		}
	}

	if (!brush->numsides)
	{
		return;
	}

	if (!startout)
	{
		ref.trace.startsolid = true;

		if (!getout)
		{
			ref.trace.allsolid = true;
		}

		return;
	}

	if ((enterfrac < leavefrac) && (enterfrac > -1) && (enterfrac < ref.trace.fraction))
	{
		ref.trace.fraction = (enterfrac < 0) ? 0 : enterfrac;
		ref.trace.plane = *lead->plane;
		ref.trace.surface = &(lead->surface->c);
		ref.trace.contents = brush->contents;
	}
}

static void
ref_test(const cbrush_t *brush)
{
	unsigned i;

	for (i = 0; i < brush->numsides; i++)
	{
		const cplane_t *plane = map_brushsides[brush->firstbrushside + i].plane;

		if (DotProduct(ref.start, plane->normal) - ref_distance(plane, false) > 0)
		{
			return;
		}
	}

	if (!brush->numsides)
	{
		return;
	}

	ref.trace.startsolid = ref.trace.allsolid = true;
	ref.trace.fraction = 0;
	ref.trace.contents = brush->contents;
}

static void
ref_leaf(int num, qboolean test)
{
	const cleaf_t *leaf = &map_leafs[num];
	int k;

	if (!(leaf->contents & ref.contents))
	{
		return;
	}

	for (k = 0; k < leaf->numleafbrushes; k++)
	{
		int n = map_leafbrushes[leaf->firstleafbrush + k];

		if (ref.brush[n] == ref.check)
		{
			continue;
		}

		ref.brush[n] = ref.check;

		if (!(map_brushes[n].contents & ref.contents))
		{
			continue;
		}

		if (test)
		{
			ref_test(&map_brushes[n]);
		}
		else
		{
			ref_clip(&map_brushes[n]);
		}

		if (!ref.trace.fraction)
		{
			return;
		}
	}
}

static void
ref_hull(int num, float p1f, float p2f, const vec3_t p1, const vec3_t p2)
{
	const cplane_t *plane;
	float t1, t2, offset, frac, frac2, idist, midf;
	vec3_t mid;
	int side, i;

	if (ref.trace.fraction <= p1f)
	{
		return;
	}

	if (num < 0)
	{
		ref_leaf(-1 - num, false);
		return;
	}

	plane = map_nodes[num].plane;

	if (plane->type < 3)
	{
		t1 = p1[plane->type] - plane->dist;
		t2 = p2[plane->type] - plane->dist;
		offset = ref.extents[plane->type];
	}
	else
	{
		t1 = DotProduct(plane->normal, p1) - plane->dist;
		t2 = DotProduct(plane->normal, p2) - plane->dist;
		offset = ref.point ? 0 : (float)fabs(ref.extents[0] * plane->normal[0]) +
			(float)fabs(ref.extents[1] * plane->normal[1]) +
			(float)fabs(ref.extents[2] * plane->normal[2]);
	}

	if ((t1 >= offset) && (t2 >= offset))
	{
		ref_hull(map_nodes[num].children[0], p1f, p2f, p1, p2);
		return;
	}

	if ((t1 < -offset) && (t2 < -offset))
	{
		ref_hull(map_nodes[num].children[1], p1f, p2f, p1, p2);
		return;
	}

	if (t1 < t2)
	{
		idist = 1.0f / (t1 - t2);
		side = 1;
		frac2 = (t1 + offset + DIST_EPSILON) * idist;
		frac = (t1 - offset + DIST_EPSILON) * idist;
	}
	else if (t1 > t2)
	{
		idist = 1.0f / (t1 - t2);
		side = 0;
		frac2 = (t1 - offset - DIST_EPSILON) * idist;
		frac = (t1 + offset + DIST_EPSILON) * idist;
	}
	else
	{
		side = 0;
		frac = 1;
		frac2 = 0;
	}

	frac = (frac < 0) ? 0 : frac;
	frac = (frac > 1) ? 1 : frac;
	midf = p1f + (p2f - p1f) * frac;

	for (i = 0; i < 3; i++)
	{
		mid[i] = p1[i] + frac * (p2[i] - p1[i]);
	}

	ref_hull(map_nodes[num].children[side], p1f, midf, p1, mid);

	frac2 = (frac2 < 0) ? 0 : frac2;
	frac2 = (frac2 > 1) ? 1 : frac2;
	midf = p1f + (p2f - p1f) * frac2;

	for (i = 0; i < 3; i++)
	{
		mid[i] = p1[i] + frac2 * (p2[i] - p1[i]);
	}

	ref_hull(map_nodes[num].children[side ^ 1], midf, p2f, mid, p2);
}

static trace_t
ref_boxtrace(const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs,
		int headnode, int contents)
{
	int i;

	ref.check++;
	memset(&ref.trace, 0, sizeof(ref.trace));
	ref.trace.fraction = 1;
	ref.trace.surface = &(nullsurface.c);
	ref.contents = contents;
	VectorCopy(start, ref.start);
	VectorCopy(end, ref.end);
	VectorCopy(mins, ref.bmins);
	VectorCopy(maxs, ref.bmaxs);

	if ((start[0] == end[0]) && (start[1] == end[1]) && (start[2] == end[2]))
	{
		static int list[1024];
		vec3_t c1, c2;
		int n;

		for (i = 0; i < 3; i++)
		{
			c1[i] = start[i] + mins[i];
			c2[i] = start[i] + maxs[i];
			c1[i] -= 1;
			c2[i] += 1;
		}

		n = ref_box(c1, c2, list, 1024, headnode);

		for (i = 0; i < n; i++)
		{
			ref_leaf(list[i], true);

			if (ref.trace.allsolid)
			{
				break;
			}
		}

		VectorCopy(start, ref.trace.endpos);

		return ref.trace;
	}

	ref.point = !mins[0] && !mins[1] && !mins[2] && !maxs[0] && !maxs[1] && !maxs[2];

	for (i = 0; i < 3; i++)
	{
		ref.extents[i] = ref.point ? 0 : (-mins[i] > maxs[i]) ? -mins[i] : maxs[i];
	}

	ref_hull(headnode, 0, 1, start, end);

	for (i = 0; i < 3; i++)
	{
		ref.trace.endpos[i] = (ref.trace.fraction == 1) ? end[i] :
			start[i] + ref.trace.fraction * (end[i] - start[i]);
	}

	return ref.trace;
}

static int
ref_visible(int num, const byte *bits)
{
	int cluster;

	if (num >= 0)
	{
		return ref_visible(map_nodes[num].children[0], bits) ||
			ref_visible(map_nodes[num].children[1], bits);
	}

	cluster = map_leafs[-1 - num].cluster;

	return (cluster != -1) && (bits[cluster >> 3] & (1 << (cluster & 7)));
}

/* ---------------------------------------------------------------- comparison */

static long n_moves, n_hits, n_starts, n_places, n_solid, n_points, n_lists, n_leaflist, n_long;

static void
show(const char *name, const trace_t *t)
{
	fprintf(stderr, "%s all %d start %d fraction %.9g end %.9g %.9g %.9g plane %.9g %.9g %.9g / %.9g contents %x surface %p\n",
			name, t->allsolid, t->startsolid, t->fraction, t->endpos[0], t->endpos[1], t->endpos[2],
			t->plane.normal[0], t->plane.normal[1], t->plane.normal[2], t->plane.dist, t->contents, (void *)t->surface);
}

static void
move_test(const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs,
		int headnode, int contents)
{
	trace_t want = ref_boxtrace(start, end, mins, maxs, headnode, contents);
	trace_t got;

	memset(&got, 0x55, sizeof(got));

	if (rnd(2))
	{
		CM_BoxTraceTo(&got, start, end, mins, maxs, headnode, contents);
	}
	else
	{
		got = CM_BoxTrace(start, end, mins, maxs, headnode, contents);
	}

	if ((want.allsolid != got.allsolid) || (want.startsolid != got.startsolid) ||
		memcmp(&want.fraction, &got.fraction, sizeof(float)) ||
		memcmp(want.endpos, got.endpos, sizeof(vec3_t)) ||
		memcmp(&want.plane, &got.plane, sizeof(cplane_t)) ||
		(want.surface != got.surface) || (want.contents != got.contents) ||
		(want.ent != got.ent))
	{
		show("plain:", &want);
		show("new:  ", &got);
		fprintf(stderr, "move %.9g %.9g %.9g to %.9g %.9g %.9g box %.9g %.9g %.9g / %.9g %.9g %.9g node %d contents %x\n",
				start[0], start[1], start[2], end[0], end[1], end[2],
				mins[0], mins[1], mins[2], maxs[0], maxs[1], maxs[2], headnode, contents);
		abort();
	}

	if ((start[0] == end[0]) && (start[1] == end[1]) && (start[2] == end[2]))
	{
		n_places++;
		n_solid += want.allsolid;
	}
	else
	{
		n_moves++;
		n_hits += want.fraction < 1;
		n_starts += want.startsolid;
	}
}

static void
random_box(float *mins, float *maxs)
{
	static const float sizes[][6] = {
		{ 0, 0, 0, 0, 0, 0 }, { -16, -16, -24, 16, 16, 32 }, { -16, -16, -24, 16, 16, 4 },
		{ -32, -32, -24, 32, 32, 40 }, { -15, -15, -15, 15, 15, 15 }, { -8, -8, 0, 8, 8, 8 },
		{ -4, -4, 0, 4, 4, 2 }, { -64, -64, -8, 64, 64, 140 }, { 0, 0, 0, 0, 0, 24 },
	};
	const float *s = sizes[rnd(9)];
	int i, kind = rnd(400);

	for (i = 0; i < 3; i++)
	{
		mins[i] = s[i];
		maxs[i] = s[3 + i];

		if (kind < 20) /* anything */
		{
			mins[i] = -range(0, 70);
			maxs[i] = range(0, 70);
		}
		else if (kind < 40) /* not around the origin */
		{
			mins[i] = floorf(range(-60, 60));
			maxs[i] = mins[i] + floorf(range(0, 60));
		}
		else if (kind == 40) /* inside out */
		{
			mins[i] = range(-20, 20);
			maxs[i] = range(-20, 20);
		}
		else if (kind < 43) /* larger than a room */
		{
			mins[i] = -range(100, 3000);
			maxs[i] = range(100, 3000);
		}
	}
}

static const int masks[] = { MASK_ALL, MASK_SOLID, MASK_PLAYERSOLID, MASK_MONSTERSOLID, MASK_WATER,
	MASK_OPAQUE, MASK_SHOT, CONTENTS_WINDOW };

static vec3_t last_moves[4][4];

/* right after a map was loaded: the places of the one before */
static void
same_moves(void)
{
	int i;

	for (i = 0; i < 4; i++)
	{
		move_test(last_moves[i][0], last_moves[i][1], last_moves[i][2], last_moves[i][3], 0, MASK_ALL);
	}
}

/* boxes with more leafs than the list for one place takes: a brush that shows
   up only behind the end of the list is not found */
static void
large_places(int count)
{
	while (count--)
	{
		vec3_t start, mins, maxs;
		int i;

		for (i = 0; i < 3; i++)
		{
			start[i] = coordinate(-REGION, REGION);
			mins[i] = -range(500, 3000);
			maxs[i] = range(500, 3000);
		}

		move_test(start, start, mins, maxs, 0, CONTENTS_SLIME);
	}
}

static void
queries(int count)
{
	static int list[2][8192];
	static byte bits[MAX_MAP_LEAFS / 8];
	vec3_t place = { 0 };

	while (count--)
	{
		vec3_t start, end, mins, maxs, b1, b2;
		int i, n[2], top, headnode = 0, contents = masks[rnd(8)];
		float reach = REGION + 200;

		/* the next few at the same place, like the steps of a monster */
		if (!rnd(12))
		{
			for (i = 0; i < 3; i++)
			{
				place[i] = coordinate(-reach, reach);
			}

			if (!rnd(100))
			{
				/* far outside */
				place[rnd(3)] *= rnd(2) ? 30 : 1e6f;
			}
		}

		random_box(mins, maxs);

		for (i = 0; i < 3; i++)
		{
			static const float width[] = { 1, 4, 20, 60, 300, 2000, 6000 };
			float w = width[rnd(5)];

			start[i] = place[i] + coordinate(-w, w);
			w = width[rnd(7)];
			end[i] = rnd(4) ? start[i] + coordinate(-w, w) : start[i];
		}

		/* sometimes exactly on a plane, a side or a corner against a plane */
		if (!rnd(4))
		{
			const cplane_t *p = rnd(2) ? &map_planes[rnd(numplanes)] : map_nodes[rnd(numnodes)].plane;
			int corner = rnd(3), axis = p->type % 3;
			float rest = p->dist, offset[3];

			for (i = 0; i < 3; i++)
			{
				offset[i] = !corner ? 0 : ((corner == 1) == (p->normal[i] > 0)) ? maxs[i] : mins[i];

				if (i != axis)
				{
					if (p->type >= 3)
					{
						start[i] = floorf(start[i] * 8) * 0.125f;
					}

					rest -= p->normal[i] * (start[i] + offset[i]);
				}
			}

			start[axis] = rest / p->normal[axis] - offset[axis];

			if (rnd(3))
			{
				start[axis] += ((int)rnd(3) - 1) * DIST_EPSILON;
			}
		}

		move_test(start, end, mins, maxs, 0, contents);
		move_test(start, start, mins, maxs, 0, contents);
		VectorCopy(start, last_moves[count & 3][0]);
		VectorCopy(end, last_moves[count & 3][1]);
		VectorCopy(mins, last_moves[count & 3][2]);
		VectorCopy(maxs, last_moves[count & 3][3]);

		for (i = 0; i < 3; i++)
		{
			b1[i] = start[i] + mins[i];
			b2[i] = start[i] + maxs[i];
		}

		/* leafs of a box, in their order, also when they do not fit */
		i = rnd(10) ? 8192 : 1 + rnd(20);
		n[0] = ref_box(b1, b2, list[0], i, 0);
		top = 12345;
		n[1] = CM_BoxLeafnums(b1, b2, list[1], i, rnd(8) ? &top : NULL);
		assert(n[0] == n[1]);
		assert(!memcmp(list[0], list[1], n[0] * sizeof(int)));
		assert(top == 12345 || top == ref.top);
		n_lists++;
		n_leaflist += n[0];
		n_long += n[0] > 1024;

		/* points */
		i = ref_point(start, 0);
		assert(i == CM_PointLeafnum(start));
		assert(map_leafs[i].contents == CM_PointContents(start, 0));
		n_points++;

		/* an inline model */
		if (numcmodels > 1)
		{
			headnode = map_cmodels[1 + rnd(numcmodels - 1)].headnode;

			for (i = 0; i < 3; i++)
			{
				start[i] = coordinate(-260, 260);
				end[i] = rnd(4) ? coordinate(-260, 260) : start[i];
			}

			move_test(start, end, mins, maxs, headnode, contents);
			move_test(start, start, mins, maxs, headnode, contents);
			i = map_leafs[ref_point(end, headnode)].contents;
			assert(i == CM_PointContents(end, headnode));
		}

		/* the box of another object */
		{
			vec3_t m1, m2;

			random_box(m1, m2);
			headnode = CM_HeadnodeForBox(m1, m2);
			assert(headnode == box_headnode);

			for (i = 0; i < 6; i++)
			{
				float want = (i & 1) ? m1[i >> 1] : m2[i >> 1];

				assert(box_planes[2 * i].dist == want);
				assert(box_planes[2 * i + 1].dist == -want);
			}

			for (i = 0; i < 3; i++)
			{
				start[i] = coordinate(-100, 100);
				end[i] = rnd(4) ? coordinate(-100, 100) : start[i];
			}

			move_test(start, end, mins, maxs, headnode, rnd(4) ? CONTENTS_MONSTER : contents);
			move_test(start, start, mins, maxs, headnode, CONTENTS_MONSTER);
			i = map_leafs[ref_point(end, headnode)].contents;
			assert(i == CM_PointContents(end, headnode));
		}

		if (!rnd(50))
		{
			unsigned k;

			memset(bits, 0, sizeof(bits));

			for (k = rnd(6); k > 0; k--)
			{
				i = rnd(1000);
				bits[i >> 3] |= 1 << (i & 7);
			}

			i = rnd(numnodes);
			assert(!ref_visible(i, bits) == !CM_HeadnodeVisible(i, bits));
		}
	}
}

int
main(int argc, char **argv)
{
	unsigned checksum;
	int m;

	off.value = 0;

	if (getenv("QUAKE2_TEST_SEED"))
	{
		seed += strtoull(getenv("QUAKE2_TEST_SEED"), NULL, 0) * 0x9e3779b97f4a7c15ull;
	}

	/* nothing loaded yet */
	{
		vec3_t p = { 1, 2, 3 }, q = { 4, 5, 6 }, box = { 0 };
		trace_t t = CM_BoxTrace(p, q, box, box, 0, MASK_ALL);
		int list[4];

		assert(CM_PointLeafnum(p) == 0 && CM_PointContents(p, 0) == 0);
		assert(t.fraction == 1 && !t.startsolid && t.surface == &(nullsurface.c));
		assert(CM_BoxLeafnums(p, q, list, 4, NULL) == 0 && CM_HeadnodeForBox(p, q) == 0);
	}

	if (argc > 1)
	{
		for (m = 1; m < argc; m++)
		{
			FILE *f = fopen(argv[m], "rb");

			assert(f);
			fseek(f, 0, SEEK_END);
			image_size = ftell(f);
			rewind(f);
			image = realloc(image, image_size);
			assert(fread(image, 1, image_size, f) == (size_t)image_size);
			fclose(f);
			CM_LoadMap(argv[m], false, &checksum);
			memset(ref.brush, 0, sizeof(ref.brush));
			ref.check = 0;
			same_moves();
			queries(60000);
			printf("%s: %d nodes, %d leafs, %d brushes\n", argv[m], numnodes, numleafs, numbrushes);
		}
	}
	else
	{
		marks = malloc(MAX_MAP_BRUSHES * sizeof(marks[0]));

		for (m = 0; m < 6; m++)
		{
			char name[32];

			snprintf(name, sizeof(name), "map%d", m);
			random_map(m < 4 ? 12 : 6, m < 2 ? 100 : 200);
			CM_LoadMap(name, false, &checksum);
			assert(numnodes == n_nodes && numbrushes == n_brushes);
			memset(ref.brush, 0, sizeof(ref.brush));
			ref.check = 0;
			same_moves();
			queries(12000);
			large_places(1500);
		}
	}

	/* without a map again */
	CM_LoadMap("", false, &checksum);
	assert(tree_nodes == NULL && CM_PointLeafnum(vec3_origin) == 0);

	printf("collision: %ld moves (%ld hit, %ld start inside), %ld boxes at a place (%ld solid), "
			"%ld points, %ld leaf lists with %ld leafs (%ld with more than 1,024), %d deep\n",
			n_moves, n_hits, n_starts, n_places, n_solid, n_points, n_lists, n_leaflist, n_long, CM_DEPTH);
	fflush(stdout);
	assert(n_hits > n_moves / 20 && n_hits < n_moves && n_solid && n_starts && n_long);

	return 0;
}
