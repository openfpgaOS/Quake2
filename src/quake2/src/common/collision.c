/*
 * Copyright (C) 1997-2001 Id Software, Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 * 02111-1307, USA.
 *
 * =======================================================================
 *
 * The collision model. Slaps "boxes" through the world and checks if
 * they collide with the world model, entities or other boxes.
 *
 * =======================================================================
 */

#include <limits.h>
#include <stddef.h>
#include <stdint.h>

#include "header/common.h"

typedef struct
{
	cplane_t	*plane;
	int			children[2]; /* negative numbers are leafs */
} cnode_t;

typedef struct
{
	cplane_t	*plane;
	mapsurface_t	*surface;
} cbrushside_t;

typedef struct
{
	int			contents;
	int			cluster;
	int			area;
	unsigned short	firstleafbrush;
	unsigned short	numleafbrushes;
} cleaf_t;

typedef struct
{
	int			contents;
	unsigned int			numsides;
	unsigned int			firstbrushside;
	int			offset;	/* in the tree, see CM_BuildTree */
} cbrush_t;

typedef struct
{
	int		numareaportals;
	int		firstareaportal;
	int		floodnum; /* if two areas have equal floodnums, they are connected */
	int		floodvalid;
} carea_t;

/*
 * openfpga: the collision tree in the form in which it is walked. The arrays
 * above are what the map holds; CM_BuildTree makes the following from them.
 *
 * Most planes of a map are axial and lie at a whole distance. For those a
 * node holds the distance as an integer, and a move is compared to it by the
 * whole numbers around the space that it needs: only planes that come closer
 * than a unit get the exact look. A node has 16 bytes on the device, four to
 * a cache line, and qbsp has put the child in front of a node right behind it.
 *
 * A brush has everything a move needs to know in one piece: contents, box,
 * and its sides.
 */
typedef struct
{
	int dist;          /* of an axial plane at a whole distance, else the
	                      offset of the plane in map_planes */
	int axis;          /* offset in cmaxis_t [4], the last for those others */
	intptr_t child[2]; /* behind the plane, in front of it: the address of a
	                      node, or a leaf (negative, see CM_LEAF) */
} cmnode_t;

typedef struct
{
	int first;      /* planes with a smaller distance lie behind all of it */
	unsigned width; /* this many from there on may cut it */
	float p1, p2;   /* the present part of the move */
	float extent;
} cmaxis_t;

typedef struct
{
	int direction; /* offset in int [6] (x, y, z, -x, -y, -z) of an axial
	                  plane at a whole distance, CM_OTHER else */
	int dist;      /* as in cmnode_t */
} cmside_t;

typedef struct
{
	int contents;
	int checkcount;            /* to avoid repeated testings */
	short box[6];              /* see CM_BrushMissed */
	int numsides;
	const cbrushside_t *sides; /* for the plane and the surface that were hit */
	cmside_t side[1];          /* numsides of them */
} cmbrush_t;

#define CM_OTHER ((int)(6 * sizeof(int)))
#define CM_OTHER_AXIS ((int)(3 * sizeof(cmaxis_t)))
#define CM_AXIS(axes, node) ((const cmaxis_t *)((const byte *)(axes) + (node)->axis))
#define CM_PLANE(offset) ((const cplane_t *)((const byte *)map_planes + (offset)))

/* A leaf as a child: its address, the sign, and 1 if it holds nothing. */
#define CM_LEAF(ref) ((const cleaf_t *)((ref) & (INTPTR_MAX - 1)))
#define CM_NOTHING(ref) (((ref) < 0) && ((ref) & 1))

/* Whole numbers are used up to here: whoever is a unit away from a plane is
   clear of it, whatever the errors of the exact look; those of CM_DEPTH parts
   after one another add up to less than half a unit. */
#define CM_RANGE 32768

/* Parts of a move, or subtrees, that are waiting. With more than this the
   functions call themselves. */
#ifndef CM_DEPTH
#define CM_DEPTH 64
#endif

static byte *cmod_base;
static byte map_visibility[MAX_MAP_VISIBILITY];
// DG: is casted to int32_t* in SV_FatPVS() so align accordingly
static YQ2_ALIGNAS_TYPE(int32_t) byte pvsrow[MAX_MAP_LEAFS / 8];
static byte phsrow[MAX_MAP_LEAFS / 8];
static carea_t	map_areas[MAX_MAP_AREAS];
static cbrush_t map_brushes[MAX_MAP_BRUSHES];
static cbrushside_t map_brushsides[MAX_MAP_BRUSHSIDES];
static char map_name[MAX_QPATH];
static char map_entitystring[MAX_MAP_ENTSTRING];
static cbrush_t *box_brush;
static cleaf_t *box_leaf;
static cleaf_t	map_leafs[MAX_MAP_LEAFS];
static cmodel_t map_cmodels[MAX_MAP_MODELS];
static cmbrush_t **tree_leafbrushes;
static cmnode_t *tree_nodes; /* NULL without a map */
static cnode_t	map_nodes[MAX_MAP_NODES+6]; /* extra for box hull */
static cplane_t *box_planes;
static cplane_t map_planes[MAX_MAP_PLANES+12]; /* extra for box hull */
static cvar_t *map_noareas;
static dareaportal_t map_areaportals[MAX_MAP_AREAPORTALS];
static dvis_t *map_vis = (dvis_t *)map_visibility;
static int box_headnode;
static int checkcount;
static int emptyleaf, solidleaf;
static int floodvalid;
static int numareaportals;
static int numareas = 1;
static int numbrushes;
static int numbrushsides;
static int numclusters = 1;
static int numcmodels;
static int numentitychars;
static int numleafbrushes;
static int numleafs = 1; /* allow leaf funcs to be called without a map */
static int numnodes;
static int numplanes;
int numtexinfo;
static int numvisibility;
mapsurface_t map_surfaces[MAX_MAP_TEXINFO];
static mapsurface_t nullsurface;
static qboolean portalopen[MAX_MAP_AREAPORTALS];
static unsigned short map_leafbrushes[MAX_MAP_LEAFBRUSHES];

/* The present move */
static struct
{
	cmaxis_t axis[4];
	int inside[6];     /* sides from this distance on have all of it behind them */
	int lo[3], hi[3];  /* whole numbers around the space it needs */
	const float *start, *end;
	const float *mins, *maxs;
	int contents;
} move;

#ifndef DEDICATED_ONLY
int		c_pointcontents;
int		c_traces, c_brush_traces;
#endif

/* 1/32 epsilon to keep floating point happy */
#define DIST_EPSILON (0.03125f)

static void
FloodArea_r(carea_t *area, int floodnum)
{
	int i;
	const dareaportal_t *p;

	if (area->floodvalid == floodvalid)
	{
		if (area->floodnum == floodnum)
		{
			return;
		}

		Com_Error(ERR_DROP, "%s: reflooded", __func__);
		return;
	}

	area->floodnum = floodnum;
	area->floodvalid = floodvalid;
	p = &map_areaportals[area->firstareaportal];

	for (i = 0; i < area->numareaportals; i++, p++)
	{
		if (portalopen[LittleLong(p->portalnum)])
		{
			FloodArea_r(&map_areas[LittleLong(p->otherarea)], floodnum);
		}
	}
}

static void
FloodAreaConnections(void)
{
	int i, floodnum;

	/* all current floods are now invalid */
	floodvalid++;
	floodnum = 0;

	/* area 0 is not used */
	for (i = 1; i < numareas; i++)
	{
		carea_t *area;

		area = &map_areas[i];

		if (area->floodvalid == floodvalid)
		{
			continue; /* already flooded into */
		}

		floodnum++;
		FloodArea_r(area, floodnum);
	}
}

void
CM_SetAreaPortalState(int portalnum, qboolean open)
{
	if (portalnum > numareaportals)
	{
		Com_Error(ERR_DROP, "areaportal > numareaportals");
	}

	portalopen[portalnum] = open;
	FloodAreaConnections();
}

qboolean
CM_AreasConnected(int area1, int area2)
{
	if (map_noareas->value)
	{
		return true;
	}

	if ((area1 > numareas) || (area2 > numareas))
	{
		Com_Error(ERR_DROP, "area > numareas");
	}

	if (map_areas[area1].floodnum == map_areas[area2].floodnum)
	{
		return true;
	}

	return false;
}

/*
 * Writes a length byte followed by a bit vector of all the areas
 * that area in the same flood as the area parameter
 *
 * This is used by the client refreshes to cull visibility
 */
int
CM_WriteAreaBits(byte *buffer, int area)
{
	int bytes;

	bytes = (numareas + 7) >> 3;

	if (map_noareas->value)
	{
		/* for debugging, send everything */
		memset(buffer, 255, bytes);
	}

	else
	{
		int floodnum, i;

		memset(buffer, 0, bytes);

		floodnum = map_areas[area].floodnum;

		for (i = 0; i < numareas; i++)
		{
			if ((map_areas[i].floodnum == floodnum) || !area)
			{
				buffer[i >> 3] |= 1 << (i & 7);
			}
		}
	}

	return bytes;
}

/*
 * Writes the portal state to a savegame file
 */
void
CM_WritePortalState(FILE *f)
{
	fwrite(portalopen, sizeof(portalopen), 1, f);
}

/*
 * Reads the portal state from a savegame file
 * and recalculates the area connections
 */
void
CM_ReadPortalState(fileHandle_t f)
{
	FS_Read(portalopen, sizeof(portalopen), f);
	FloodAreaConnections();
}

static inline intptr_t
CM_Ref(int num)
{
	const cleaf_t *leaf;

	if (num >= 0)
	{
		return (intptr_t)&tree_nodes[num];
	}

	leaf = &map_leafs[-1 - num];

	return INTPTR_MIN | (intptr_t)leaf | !leaf->contents;
}

/*
 * Returns true if any leaf under headnode has a cluster that
 * is potentially visible
 */
static qboolean
CM_RefVisible(intptr_t ref, const byte *visbits)
{
	int cluster;

	while (ref >= 0)
	{
		const cmnode_t *node = (const cmnode_t *)ref;

		if (CM_RefVisible(node->child[1], visbits))
		{
			return true;
		}

		ref = node->child[0];
	}

	cluster = CM_LEAF(ref)->cluster;

	return (cluster != -1) && (visbits[cluster >> 3] & (1 << (cluster & 7)));
}

qboolean
CM_HeadnodeVisible(int nodenum, const byte *visbits)
{
	return CM_RefVisible(CM_Ref(nodenum), visbits);
}

/*
 * Set up the planes and nodes so that the six floats of a bounding box
 * can just be stored out and get a proper clipping hull structure.
 */
static void
CM_InitBoxHull(void)
{
	cplane_t *p;
	int i;

	box_headnode = numnodes;
	box_planes = &map_planes[numplanes];

	if ((numnodes + 6 > MAX_MAP_NODES) ||
		(numbrushes + 1 > MAX_MAP_BRUSHES) ||
		(numleafbrushes + 1 > MAX_MAP_LEAFBRUSHES) ||
		(numbrushsides + 6 > MAX_MAP_BRUSHSIDES) ||
		(numplanes + 12 > MAX_MAP_PLANES))
	{
		Com_Error(ERR_DROP, "Not enough room for box tree");
	}

	box_brush = &map_brushes[numbrushes];
	box_brush->numsides = 6;
	box_brush->firstbrushside = numbrushsides;
	box_brush->contents = CONTENTS_MONSTER;

	box_leaf = &map_leafs[numleafs];
	box_leaf->contents = CONTENTS_MONSTER;
	box_leaf->firstleafbrush = numleafbrushes;
	box_leaf->numleafbrushes = 1;

	map_leafbrushes[numleafbrushes] = numbrushes;

	for (i = 0; i < 6; i++)
	{
		cbrushside_t *s;
		cnode_t *c;
		int side;

		side = i & 1;

		/* brush sides */
		s = &map_brushsides[numbrushsides + i];
		s->plane = map_planes + (numplanes + i * 2 + side);
		s->surface = &nullsurface;

		/* nodes */
		c = &map_nodes[box_headnode + i];
		c->plane = map_planes + (numplanes + i * 2);
		c->children[side] = -1 - emptyleaf;

		if (i != 5)
		{
			c->children[side ^ 1] = box_headnode + i + 1;
		}

		else
		{
			c->children[side ^ 1] = -1 - numleafs;
		}

		/* planes */
		p = &box_planes[i * 2];
		p->type = i >> 1;
		p->signbits = 0;
		VectorClear(p->normal);
		p->normal[i >> 1] = 1;

		p = &box_planes[i * 2 + 1];
		p->type = 3 + (i >> 1);
		p->signbits = 0;
		VectorClear(p->normal);
		p->normal[i >> 1] = -1;
	}
}

/*
 * openfpga: an inline model is "tight" when every collision brush its tree
 * reaches has the six axial planes (qbsp's bevels) and those lie inside the
 * model's mins/maxs. A box swept clear of such bounds along one axis can
 * neither hit nor start in any of its brushes: the brush's axial plane on
 * that side keeps both ends of the move in front of it, so CM_ClipBoxToBrush
 * and CM_TestBoxInBrush leave the trace untouched. Callers may then skip the
 * trace; its result (fraction 1, not solid) would have been ignored.
 */
static byte map_cmodel_tight[MAX_MAP_MODELS];

/* The box of the brush's axial planes (it holds the brush); false if the
   brush lacks one of the six. */
static qboolean
CM_BrushAxialBox(const cbrush_t *brush, float *lo, float *hi)
{
	unsigned i, have = 0;
	int j;

	for (i = 0; i < brush->numsides; i++)
	{
		const cplane_t *p = map_brushsides[brush->firstbrushside + i].plane;

		for (j = 0; j < 3; j++)
		{
			if ((p->normal[(j + 1) % 3] != 0) || (p->normal[(j + 2) % 3] != 0))
			{
				continue;
			}

			if (p->normal[j] == 1)
			{
				if (!(have & (1u << j)) || (p->dist < hi[j]))
				{
					hi[j] = p->dist;
				}

				have |= 1u << j;
			}
			else if (p->normal[j] == -1)
			{
				if (!(have & (8u << j)) || (-p->dist > lo[j]))
				{
					lo[j] = -p->dist;
				}

				have |= 8u << j;
			}
		}
	}

	return have == 63;
}

static qboolean
CM_BrushInBounds(const cbrush_t *brush, const float *mins, const float *maxs)
{
	float lo[3], hi[3];
	int j;

	if (!brush->numsides)
	{
		return true; /* never clipped */
	}

	if (!CM_BrushAxialBox(brush, lo, hi))
	{
		return false;
	}

	for (j = 0; j < 3; j++)
	{
		if (!(hi[j] <= maxs[j]) || !(lo[j] >= mins[j]))
		{
			return false;
		}
	}

	return true;
}

/*
 * openfpga: brush boxes. For every map brush the box of its axial planes,
 * rounded outwards to whole units (-32768..32767 when unknown). A move whose
 * swept box stays a unit clear of it along one axis has both ends in front of
 * that axial side by more than DIST_EPSILON, so CM_ClipBoxToBrush (entering
 * at a fraction >= 1, or not at all) and CM_TestBoxInBrush leave the trace as
 * it is: the clip is skipped.
 */
static void
CM_BrushBox(const cbrush_t *brush, short *box)
{
	float lo[3], hi[3];
	int j;
	qboolean ok = (brush != box_brush) && CM_BrushAxialBox(brush, lo, hi);

	for (j = 0; j < 3 && ok; j++)
	{
		ok = (lo[j] >= -30000.0f) && (hi[j] <= 30000.0f);
	}

	for (j = 0; j < 3; j++)
	{
		box[j] = ok ? (short)floorf(lo[j]) : -32768;
		box[3 + j] = ok ? (short)ceilf(hi[j]) : 32767;
	}
}

static inline qboolean
CM_BrushMissed(const short *box)
{
	return (box[3] < move.lo[0]) || (box[0] > move.hi[0]) ||
		(box[4] < move.lo[1]) || (box[1] > move.hi[1]) ||
		(box[5] < move.lo[2]) || (box[2] > move.hi[2]);
}

static qboolean
CM_SubtreeInBounds(int num, const float *mins, const float *maxs, int depth)
{
	const cleaf_t *leaf;
	int k;

	while (num >= 0)
	{
		if ((num >= numnodes) || (depth > 1024) ||
			!CM_SubtreeInBounds(map_nodes[num].children[0], mins, maxs, depth + 1))
		{
			return false;
		}

		num = map_nodes[num].children[1];
		depth++;
	}

	if (-1 - num >= numleafs)
	{
		return false;
	}

	leaf = &map_leafs[-1 - num];

	for (k = 0; k < leaf->numleafbrushes; k++)
	{
		int brushnum = map_leafbrushes[leaf->firstleafbrush + k];

		if ((brushnum >= numbrushes) ||
			!CM_BrushInBounds(&map_brushes[brushnum], mins, maxs))
		{
			return false;
		}
	}

	return true;
}

static void
CM_FindTightModels(void)
{
	int i;

	memset(map_cmodel_tight, 0, sizeof(map_cmodel_tight));

	for (i = 1; i < numcmodels; i++)
	{
		const cmodel_t *m = &map_cmodels[i];

		map_cmodel_tight[i] = CM_SubtreeInBounds(m->headnode, m->mins, m->maxs, 0);
	}
}

qboolean
CM_ModelIsTight(const cmodel_t *model)
{
	long i = (long)(model - map_cmodels);

	return (i > 0) && (i < numcmodels) && map_cmodel_tight[i];
}

static inline qboolean
CM_Whole(float dist)
{
	return (fabsf(dist) <= 30000.0f) && ((float)(int)dist == dist);
}

/* The size of a brush in the tree; without one, only its size is found. */
static size_t
CM_BuildBrush(cmbrush_t *out, const cbrush_t *brush)
{
	const cbrushside_t *side = &map_brushsides[brush->firstbrushside];
	unsigned i;

	for (i = 0; out && (i < brush->numsides); i++)
	{
		const cplane_t *p = side[i].plane;
		cmside_t *s = &out->side[i];
		int j;

		s->direction = CM_OTHER;
		s->dist = (const byte *)p - (const byte *)map_planes;

		for (j = 0; j < 3; j++)
		{
			if (((p->normal[j] == 1) || (p->normal[j] == -1)) &&
				(p->normal[(j + 1) % 3] == 0) &&
				(p->normal[(j + 2) % 3] == 0) && CM_Whole(p->dist))
			{
				s->direction = ((p->normal[j] < 0) ? j + 3 : j) * sizeof(int);
				s->dist = (int)p->dist;
			}
		}
	}

	if (out)
	{
		/* without sides it is never clipped */
		out->contents = brush->numsides ? brush->contents : 0;
		out->checkcount = 0;
		out->numsides = brush->numsides;
		out->sides = side;
		CM_BrushBox(brush, out->box);
	}

	/* whole halves of a cache line */
	return (offsetof(cmbrush_t, side) + brush->numsides * sizeof(cmside_t) +
			31) & ~(size_t)31;
}

/*
 * The tree lies in the unused rest of map_planes, which has room for it with
 * every map of the game; if not, in memory of its own.
 */
static void CM_ForgetPlaces(void);

static void
CM_BuildTree(void)
{
	static void *extra;
	size_t need, room;
	byte *mem;
	int i;

	need = 63 + (numnodes + 6) * sizeof(cmnode_t) +
		(numleafbrushes + 1) * sizeof(cmbrush_t *) + 31;

	for (i = 0; i <= numbrushes; i++)
	{
		need += CM_BuildBrush(NULL, &map_brushes[i]);
	}

	free(extra);
	extra = NULL;
	mem = (byte *)&map_planes[numplanes + 12];
	room = (byte *)&map_planes[MAX_MAP_PLANES + 12] - mem;

	if (need > room)
	{
		mem = extra = malloc(need);

		if (!mem)
		{
			Com_Error(ERR_DROP, "%s: out of memory", __func__);
		}
	}

	tree_nodes = (cmnode_t *)(((uintptr_t)mem + 63) & ~(uintptr_t)63);

	for (i = 0; i < numnodes + 6; i++)
	{
		const cnode_t *in = &map_nodes[i];
		cmnode_t *out = &tree_nodes[i];

		if ((in->plane->type < 3) && CM_Whole(in->plane->dist))
		{
			out->dist = (int)in->plane->dist;
			out->axis = in->plane->type * sizeof(cmaxis_t);
		}
		else
		{
			out->dist = (const byte *)in->plane - (const byte *)map_planes;
			out->axis = CM_OTHER_AXIS;
		}

		out->child[0] = CM_Ref(in->children[1]);
		out->child[1] = CM_Ref(in->children[0]);
	}

	tree_leafbrushes = (cmbrush_t **)&tree_nodes[numnodes + 6];
	mem = (byte *)(((uintptr_t)&tree_leafbrushes[numleafbrushes + 1] + 31) &
			~(uintptr_t)31);

	/* first where each brush is, by its number, ... */
	for (i = 0; i <= numbrushes; i++)
	{
		map_brushes[i].offset = mem - (byte *)tree_nodes;
		mem += CM_BuildBrush((cmbrush_t *)mem, &map_brushes[i]);
	}

	/* ... then the lists of the leafs */
	for (i = 0; i <= numleafbrushes; i++)
	{
		tree_leafbrushes[i] = (cmbrush_t *)((byte *)tree_nodes +
				map_brushes[map_leafbrushes[i]].offset);
	}

	/* planes of the last kind always get the exact look */
	move.axis[3].first = INT_MIN;
	move.axis[3].width = UINT_MAX;

	CM_ForgetPlaces();
}

/*
 * Moves, boxes and points come in groups at the same place: the steps of a
 * monster, the player's own move. For the last few places the node is kept
 * down to which everything there takes the same way.
 */
#define CM_PLACES 4
#define CM_PLACE_BORDER 48
#define CM_PLACE_SIZE 512

static struct cmplace_s
{
	int lo[3], hi[3];
	intptr_t ref;
} places[CM_PLACES];

static void
CM_ForgetPlaces(void)
{
	int i;

	for (i = 0; i < CM_PLACES; i++)
	{
		places[i].lo[0] = INT_MAX;
	}
}

static __attribute__((noinline)) intptr_t
CM_NewPlace(const int *first, const int *last)
{
	static int next;
	struct cmplace_s *p;
	intptr_t ref = (intptr_t)tree_nodes;
	int i;

	for (i = 0; i < 3; i++)
	{
		if ((first[i] < -CM_RANGE) || (last[i] > CM_RANGE) ||
			(last[i] - first[i] > CM_PLACE_SIZE))
		{
			return ref; /* large ones do not come far */
		}
	}

	next = (next + 1) % CM_PLACES;
	p = &places[next];

	for (i = 0; i < 3; i++)
	{
		p->lo[i] = first[i] - CM_PLACE_BORDER;
		p->hi[i] = last[i] + CM_PLACE_BORDER;
	}

	while (ref >= 0)
	{
		const cmnode_t *node = (const cmnode_t *)ref;

		if (node->axis != CM_OTHER_AXIS)
		{
			int axis = (unsigned)node->axis / sizeof(cmaxis_t);

			if (node->dist < p->lo[axis])
			{
				ref = node->child[1];
			}
			else if (node->dist >= p->hi[axis])
			{
				ref = node->child[0];
			}
			else
			{
				break;
			}
		}
		else
		{
			const cplane_t *plane = CM_PLANE(node->dist);
			float near_dist = -plane->dist, far_dist = -plane->dist;

			for (i = 0; i < 3; i++)
			{
				float a = plane->normal[i] * (p->lo[i] - 1);
				float b = plane->normal[i] * p->hi[i];

				near_dist += (a < b) ? a : b;
				far_dist += (a < b) ? b : a;
			}

			if (near_dist >= 1)
			{
				ref = node->child[1];
			}
			else if (far_dist <= -1)
			{
				ref = node->child[0];
			}
			else
			{
				break;
			}
		}
	}

	p->ref = ref;

	return ref;
}

/* Where to start in the tree of the world for something that takes planes
   from last on as behind, planes below first as in front. */
static inline intptr_t
CM_Place(int first0, int last0, int first1, int last1, int first2, int last2)
{
	const struct cmplace_s *p;

	for (p = places; p < places + CM_PLACES; p++)
	{
		if ((first0 >= p->lo[0]) && (last0 <= p->hi[0]) &&
			(first1 >= p->lo[1]) && (last1 <= p->hi[1]) &&
			(first2 >= p->lo[2]) && (last2 <= p->hi[2]))
		{
			return p->ref;
		}
	}

	{
		int first[3] = { first0, first1, first2 };
		int last[3] = { last0, last1, last2 };

		return CM_NewPlace(first, last);
	}
}

/*
 * To keep everything totally uniform, bounding boxes are turned into
 * small BSP trees instead of being compared directly.
 */
int
CM_HeadnodeForBox(vec3_t mins, vec3_t maxs)
{
	cplane_t *plane = box_planes;
	cmnode_t *node;
	cmside_t *side;
	int i;

	if (!tree_nodes) /* map not loaded */
	{
		return 0;
	}

	node = &tree_nodes[box_headnode];
	side = tree_leafbrushes[numleafbrushes]->side;

	/* the planes maxs[0], mins[0], maxs[1] and so on, each with its opposite;
	   the sides of the box use them and the opposites by turns */
	for (i = 0; i < 6; i++, plane += 2, node++, side++)
	{
		float dist = (i & 1) ? mins[i >> 1] : maxs[i >> 1];

		plane[0].dist = dist;
		plane[1].dist = -dist;

		if (CM_Whole(dist))
		{
			node->dist = (int)dist;
			node->axis = (i >> 1) * sizeof(cmaxis_t);
			side->dist = (i & 1) ? -(int)dist : (int)dist;
			side->direction = ((i >> 1) + ((i & 1) ? 3 : 0)) * sizeof(int);
		}
		else
		{
			node->dist = (const byte *)&plane[0] - (const byte *)map_planes;
			node->axis = CM_OTHER_AXIS;
			side->dist = (const byte *)&plane[i & 1] - (const byte *)map_planes;
			side->direction = CM_OTHER;
		}
	}

	return box_headnode;
}

/* The leaf in which a point lies */
static inline const cleaf_t *
CM_PointLeaf(const vec3_t p, int num)
{
	cmaxis_t axis[4];
	int x = (int)(Q_FloorToInt(p[0]) + 1u);
	int y = (int)(Q_FloorToInt(p[1]) + 1u);
	int z = (int)(Q_FloorToInt(p[2]) + 1u);
	intptr_t ref = num ? CM_Ref(num) : CM_Place(x, x, y, y, z, z);

	axis[0].first = x;
	axis[1].first = y;
	axis[2].first = z;
	axis[3].first = INT_MIN;
	axis[0].width = axis[1].width = axis[2].width = 0;
	axis[3].width = UINT_MAX;

	while (ref >= 0)
	{
		const cmnode_t *node = (const cmnode_t *)ref;
		const cmaxis_t *a = CM_AXIS(axis, node);
		int dist = node->dist, first = a->first;

		if ((unsigned)dist - (unsigned)first >= a->width)
		{
			ref = node->child[dist < first];
		}
		else
		{
			const cplane_t *plane = CM_PLANE(dist);
			float d;

			if (plane->type < 3)
			{
				d = p[plane->type] - plane->dist;
			}
			else
			{
				d = DotProduct(plane->normal, p) - plane->dist;
			}

			ref = node->child[!(d < 0)];
		}
	}

#ifndef DEDICATED_ONLY
	c_pointcontents++; /* optimize counter */
#endif

	return CM_LEAF(ref);
}

int
CM_PointLeafnum(const vec3_t p)
{
	if (!tree_nodes)
	{
		return 0; /* sound may call this without map loaded */
	}

	return CM_PointLeaf(p, 0) - map_leafs;
}

/*
 * Finds the leafs that a box touches, in the order of the tree
 */
typedef struct
{
	cmaxis_t axis[4];
	const float *mins, *maxs;
	int *list; /* offsets in map_leafs */
	int count, maxcount;
	int skip;  /* 1: leave out leafs that hold nothing */
	int plain; /* mins <= maxs */
	const cmnode_t *top; /* the first node with the box on both sides */
} cmleafs_t;

static void
CM_WalkBox(cmleafs_t *w, intptr_t ref)
{
	intptr_t waiting[CM_DEPTH];
	int depth = 0;

	for ( ; ; )
	{
		while (ref >= 0)
		{
			const cmnode_t *node = (const cmnode_t *)ref;
			const cmaxis_t *a = CM_AXIS(w->axis, node);
			int dist = node->dist, first = a->first;

			if ((unsigned)dist - (unsigned)first >= a->width)
			{
				ref = node->child[dist < first];
				continue;
			}

			if (node->axis == CM_OTHER_AXIS)
			{
				const cplane_t *plane = CM_PLANE(dist);
				int s;

				if (w->plain && (plane->type >= 3))
				{
					/* BoxOnPlaneSide: the corners by the signs of the normal,
					   that is, the larger and the smaller products */
					const float *normal = plane->normal;
					float a0 = normal[0] * w->mins[0], b0 = normal[0] * w->maxs[0];
					float a1 = normal[1] * w->mins[1], b1 = normal[1] * w->maxs[1];
					float a2 = normal[2] * w->mins[2], b2 = normal[2] * w->maxs[2];
					float d = plane->dist;

					s = (fmaxf(a0, b0) + fmaxf(a1, b1) + fmaxf(a2, b2) >= d) |
						(fminf(a0, b0) + fminf(a1, b1) + fminf(a2, b2) < d) << 1;
				}
				else
				{
					s = BoxOnPlaneSide(w->mins, w->maxs, plane);
				}

				if ((s == 1) || (s == 2))
				{
					ref = node->child[s & 1];
					continue;
				}
			}

			/* go down both */
			if (!w->top)
			{
				w->top = node;
			}

			if (depth == CM_DEPTH)
			{
				CM_WalkBox(w, node->child[1]);
				ref = node->child[0];
				continue;
			}

			waiting[depth++] = node->child[0];
			ref = node->child[1];
		}

		if (w->count >= w->maxcount)
		{
			return;
		}

		w->count++;

		if (!(ref & w->skip))
		{
			*w->list++ = (const byte *)CM_LEAF(ref) - (const byte *)map_leafs;
		}

		if (!depth)
		{
			return;
		}

		ref = waiting[--depth];
	}
}

/* Returns the number of leafs in the list. */
static int
CM_BoxLeafs(cmleafs_t *w, const vec3_t mins, const vec3_t maxs,
		int *list, int listsize, int skip, int headnode)
{
	int i, first[3], last[3];

	w->top = NULL;

	if (!tree_nodes) /* map not loaded */
	{
		return 0;
	}

	w->mins = mins;
	w->maxs = maxs;
	w->list = list;
	w->count = 0;
	w->maxcount = listsize;
	w->skip = skip;
	w->plain = 1;

	for (i = 0; i < 3; i++)
	{
		/* BOX_ON_PLANE_SIDE: in front of a plane at dist <= mins, else
		   behind it at dist >= maxs */
		int a = (int)(Q_FloorToInt(mins[i]) + 1u), b = Q_CeilToInt(maxs[i]);

		b = (b > a) ? b : a;
		first[i] = a;
		last[i] = b;
		w->axis[i].first = a;
		w->axis[i].width = (unsigned)b - (unsigned)a;
		w->plain &= mins[i] <= maxs[i];
	}

	w->axis[3].first = INT_MIN;
	w->axis[3].width = UINT_MAX;

	CM_WalkBox(w, (headnode || !w->plain) ? CM_Ref(headnode) :
			CM_Place(first[0], last[0], first[1], last[1], first[2], last[2]));

	return w->list - list;
}

int
CM_BoxLeafnums(vec3_t mins, vec3_t maxs, int *list, int listsize, int *topnode)
{
	cmleafs_t walk;
	int i, count;

	count = CM_BoxLeafs(&walk, mins, maxs, list, listsize, 0,
			map_cmodels[0].headnode);

	for (i = 0; i < count; i++)
	{
		list[i] = (unsigned)list[i] / sizeof(cleaf_t);
	}

	if (topnode)
	{
		*topnode = walk.top ? (int)(walk.top - tree_nodes) : -1;
	}

	return count;
}

int
CM_PointContents(const vec3_t p, int headnode)
{
	if (!tree_nodes) /* map not loaded */
	{
		return 0;
	}

	return CM_PointLeaf(p, headnode)->contents;
}

/*
 * Handles offseting and rotation of the end points for moving and
 * rotating entities
 */
int
CM_TransformedPointContents(const vec3_t p, int headnode,
		vec3_t origin, vec3_t angles)
{
	vec3_t p_l;
	vec3_t temp;
	vec3_t forward, right, up;

	if (!tree_nodes) /* map not loaded */
	{
		return 0;
	}

	/* subtract origin offset */
	VectorSubtract(p, origin, p_l);

	/* rotate start and end into the models frame of reference */
	if ((headnode != box_headnode) &&
		(angles[0] || angles[1] || angles[2]))
	{
		AngleVectors(angles, forward, right, up);

		VectorCopy(p_l, temp);
		p_l[0] = DotProduct(temp, forward);
		p_l[1] = -DotProduct(temp, right);
		p_l[2] = DotProduct(temp, up);
	}

	return CM_PointLeaf(p_l, headnode)->contents;
}

/*
 * The distances of both ends of the move from a side that is not known to
 * have them behind it. The plane is pushed out apropriately for mins/maxs.
 */
static inline void
CM_SideDistances(const cmside_t *side, float *d1, float *d2)
{
	float dist;

	if (side->direction < 3 * (int)sizeof(int))
	{
		int j = side->direction / sizeof(int);

		dist = (float)side->dist - move.mins[j];
		*d1 = move.start[j] - dist;
		*d2 = move.end[j] - dist;
	}
	else if (side->direction < CM_OTHER)
	{
		int j = side->direction / sizeof(int) - 3;

		dist = (float)side->dist + move.maxs[j];
		*d1 = -move.start[j] - dist;
		*d2 = -move.end[j] - dist;
	}
	else
	{
		const cplane_t *plane = CM_PLANE(side->dist);
		vec3_t ofs;
		int j;

		for (j = 0; j < 3; j++)
		{
			ofs[j] = (plane->normal[j] < 0) ? move.maxs[j] : move.mins[j];
		}

		dist = plane->dist - DotProduct(ofs, plane->normal);
		*d1 = DotProduct(move.start, plane->normal) - dist;
		*d2 = DotProduct(move.end, plane->normal) - dist;
	}
}

static inline qboolean
CM_BehindSide(const cmside_t *side)
{
	return (side->direction < CM_OTHER) && (side->dist >=
			*(const int *)((const byte *)move.inside + side->direction));
}

static inline void
CM_ClipBoxToBrush(trace_t *trace, const cmbrush_t *brush)
{
	const cmside_t *side = brush->side, *end = side + brush->numsides;
	const cmside_t *lead = NULL;
	qboolean getout = false, startout = false;
	float enterfrac = -1, leavefrac = 1;

#ifndef DEDICATED_ONLY
	c_brush_traces++;
#endif

	for ( ; side < end; side++)
	{
		float d1, d2, f;

		if (CM_BehindSide(side))
		{
			continue;
		}

		CM_SideDistances(side, &d1, &d2);

		if (d1 > 0)
		{
			/* if completely in front of face, no intersection */
			if (d2 >= d1)
			{
				return;
			}

			startout = true;
		}
		else if (!(d2 > 0))
		{
			continue;
		}

		if (d2 > 0)
		{
			getout = true; /* endpoint is not in solid */
		}

		/* crosses face */
		if (d1 > d2)
		{
			/* enter */
			f = (d1 - DIST_EPSILON) / (d1 - d2);

			if (f > enterfrac)
			{
				enterfrac = f;
				lead = side;
			}
		}
		else
		{
			/* leave */
			f = (d1 + DIST_EPSILON) / (d1 - d2);

			if (f < leavefrac)
			{
				leavefrac = f;
			}
		}
	}

	if (!startout)
	{
		/* original point was inside brush */
		trace->startsolid = true;

		if (!getout)
		{
			trace->allsolid = true;
		}

		return;
	}

	if ((enterfrac < leavefrac) && (enterfrac > -1) &&
		(enterfrac < trace->fraction))
	{
		const cbrushside_t *hit = &brush->sides[lead - brush->side];

		if (enterfrac < 0)
		{
			enterfrac = 0;
		}

		trace->fraction = enterfrac;
		trace->plane = *hit->plane;
		trace->surface = &(hit->surface->c);
		trace->contents = brush->contents;
	}
}

static inline void
CM_TestBoxInBrush(trace_t *trace, const cmbrush_t *brush)
{
	const cmside_t *side = brush->side, *end = side + brush->numsides;

	for ( ; side < end; side++)
	{
		float d1, d2;

		if (CM_BehindSide(side))
		{
			continue;
		}

		CM_SideDistances(side, &d1, &d2);

		/* if completely in front of face, no intersection */
		if (d1 > 0)
		{
			return;
		}
	}

	/* inside this brush */
	trace->startsolid = trace->allsolid = true;
	trace->fraction = 0;
	trace->contents = brush->contents;
}

/* The brushes of a leaf: true if one blocks the move at its start. */
static inline qboolean
CM_BrushesInLeaf(trace_t *trace, const cleaf_t *leaf, qboolean test)
{
	cmbrush_t **b, **end;

	if (!(leaf->contents & move.contents))
	{
		return false;
	}

	b = &tree_leafbrushes[leaf->firstleafbrush];
	end = b + leaf->numleafbrushes;

	for ( ; b < end; b++)
	{
		cmbrush_t *brush = *b;

		if (brush->checkcount == checkcount)
		{
			continue; /* already checked this brush in another leaf */
		}

		brush->checkcount = checkcount;

		if (!(brush->contents & move.contents) || CM_BrushMissed(brush->box))
		{
			continue;
		}

		if (test)
		{
			CM_TestBoxInBrush(trace, brush);
		}
		else
		{
			CM_ClipBoxToBrush(trace, brush);
		}

		if (!trace->fraction)
		{
			return true;
		}
	}

	return false;
}

/*
 * Moves the box through the tree: first what lies on the near side of each
 * plane, then what lies on the far side. The present part of the move, from
 * p1f to p2f, is in move.axis.
 */
static void CM_HullCheckDeep(trace_t *trace, intptr_t ref, float p1f, float p2f);

static inline __attribute__((always_inline)) void
CM_HullCheck(trace_t *trace, intptr_t ref, float p1f, float p2f)
{
	struct
	{
		intptr_t ref;
		float p1f, p2f;
		vec3_t p1, p2;
	} waiting[CM_DEPTH + 1], *top = waiting;
	cmaxis_t *const a = move.axis;
	int i;

	for ( ; ; )
	{
		while (ref >= 0)
		{
			const cmnode_t *node = (const cmnode_t *)ref;
			const cmaxis_t *axis = CM_AXIS(a, node);
			int whole = node->dist, first = axis->first;
			float t1, t2, offset, frac, frac2;
			intptr_t near_ref, far_ref;

			if (__builtin_expect((unsigned)whole - (unsigned)first >= axis->width, 1))
			{
				ref = node->child[whole < first];
				continue;
			}

			/* find the point distances to the seperating plane
			   and the offset for the size of the box */
			if (node->axis != CM_OTHER_AXIS)
			{
				t1 = axis->p1 - (float)whole;
				t2 = axis->p2 - (float)whole;
				offset = axis->extent;
			}
			else
			{
				const cplane_t *plane = CM_PLANE(whole);
				const float *normal = plane->normal;

				if (plane->type < 3)
				{
					t1 = a[plane->type].p1 - plane->dist;
					t2 = a[plane->type].p2 - plane->dist;
					offset = a[plane->type].extent;
				}
				else
				{
					t1 = normal[0] * a[0].p1 + normal[1] * a[1].p1 +
						normal[2] * a[2].p1 - plane->dist;
					t2 = normal[0] * a[0].p2 + normal[1] * a[1].p2 +
						normal[2] * a[2].p2 - plane->dist;
					offset = fabsf(a[0].extent * normal[0]) +
						fabsf(a[1].extent * normal[1]) +
						fabsf(a[2].extent * normal[2]);
				}
			}

			/* see which sides we need to consider */
			if ((t1 >= offset) && (t2 >= offset))
			{
				ref = node->child[1];
				continue;
			}

			if ((t1 < -offset) && (t2 < -offset))
			{
				ref = node->child[0];
				continue;
			}

			i = !(t1 < t2);
			near_ref = node->child[i];
			far_ref = node->child[i ^ 1];

			if (CM_NOTHING(far_ref) && (near_ref < 0))
			{
				ref = near_ref;
				break;
			}

			if (fmaxf(fabsf(t1), fabsf(t2) + 2 * DIST_EPSILON) <= offset)
			{
				/* the plane cuts the box all along the move: what follows
				   would give 1 and 0 */
				frac = 1;
				frac2 = 0;
			}

			/* put the crosspoint DIST_EPSILON pixels on the near side */
			else if (t1 < t2)
			{
				float idist = 1.0f / (t1 - t2);

				frac2 = (t1 + offset + DIST_EPSILON) * idist;
				frac = (t1 - offset + DIST_EPSILON) * idist;
			}
			else if (t1 > t2)
			{
				float idist = 1.0f / (t1 - t2);

				frac2 = (t1 - offset - DIST_EPSILON) * idist;
				frac = (t1 + offset + DIST_EPSILON) * idist;
			}
			else
			{
				frac = 1;
				frac2 = 0;
			}

			if (!CM_NOTHING(far_ref))
			{
				/* past the node, once the near side is done */
				float midf;

				if (frac2 < 0)
				{
					frac2 = 0;
				}

				if (frac2 > 1)
				{
					frac2 = 1;
				}

				midf = p1f + (p2f - p1f) * frac2;

				if (CM_NOTHING(near_ref))
				{
					ref = near_ref;

					if (trace->fraction <= midf)
					{
						break; /* already hit something nearer */
					}

					ref = far_ref;
					p1f = midf;

					if (ref < 0)
					{
						break;
					}

					if (frac2 != 0)
					{
						for (i = 0; i < 3; i++)
						{
							a[i].p1 = a[i].p1 + frac2 * (a[i].p2 - a[i].p1);
						}
					}

					continue;
				}

				top->ref = far_ref;
				top->p1f = midf;
				top->p2f = p2f;

				if (far_ref >= 0)
				{
					for (i = 0; i < 3; i++)
					{
						top->p1[i] = a[i].p1 + frac2 * (a[i].p2 - a[i].p1);
						top->p2[i] = a[i].p2;
					}
				}

				top++;
			}

			/* move up to the node */
			ref = near_ref;

			if (ref < 0)
			{
				break;
			}

			if (frac < 0)
			{
				frac = 0;
			}

			if (frac > 1)
			{
				frac = 1;
			}

			p2f = p1f + (p2f - p1f) * frac;

			for (i = 0; i < 3; i++)
			{
				a[i].p2 = a[i].p1 + frac * (a[i].p2 - a[i].p1);
			}

			if (top == waiting + CM_DEPTH + 1)
			{
				CM_HullCheckDeep(trace, ref, p1f, p2f);
				ref = INTPTR_MIN | 1; /* done */
			}
		}

		if (!CM_NOTHING(ref) && CM_BrushesInLeaf(trace, CM_LEAF(ref), false))
		{
			return; /* everything else lies behind */
		}

		do
		{
			if (top == waiting)
			{
				return;
			}

			top--;
		}
		while (trace->fraction <= top->p1f); /* already hit something nearer */

		ref = top->ref;
		p1f = top->p1f;
		p2f = top->p2f;

		if (ref >= 0)
		{
			for (i = 0; i < 3; i++)
			{
				a[i].p1 = top->p1[i];
				a[i].p2 = top->p2[i];
			}
		}
	}
}

static __attribute__((noinline)) void
CM_HullCheckDeep(trace_t *trace, intptr_t ref, float p1f, float p2f)
{
	CM_HullCheck(trace, ref, p1f, p2f);
}

/*
 * Whole numbers around the space that the move needs, see CM_RANGE; returns
 * where to start in the tree: for the world, at the last node that takes all
 * of it the same way.
 *
 * Everything is read before anything is written: the vectors might be the
 * move's for all that the compiler knows.
 */
static inline __attribute__((always_inline)) intptr_t
CM_SetMove(const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs,
		qboolean world)
{
	float s0 = start[0], s1 = start[1], s2 = start[2];
	float e0 = end[0], e1 = end[1], e2 = end[2];
	float m0 = mins[0], m1 = mins[1], m2 = mins[2];
	float n0 = maxs[0], n1 = maxs[1], n2 = maxs[2];
	float a0 = s0 < e0 ? s0 : e0, b0 = s0 < e0 ? e0 : s0;
	float a1 = s1 < e1 ? s1 : e1, b1 = s1 < e1 ? e1 : s1;
	float a2 = s2 < e2 ? s2 : e2, b2 = s2 < e2 ? e2 : s2;
	float x0 = -m0 > n0 ? -m0 : n0;
	float x1 = -m1 > n1 ? -m1 : n1;
	float x2 = -m2 > n2 ? -m2 : n2;
	float f0 = a0 - x0, f1 = a1 - x1, f2 = a2 - x2;
	float g0 = b0 + x0, g1 = b1 + x1, g2 = b2 + x2;
	float h0 = a0 + m0, h1 = a1 + m1, h2 = a2 + m2;
	float i0 = b0 + n0, i1 = b1 + n1, i2 = b2 + n2;
	float j0 = b0 + m0, j1 = b1 + m1, j2 = b2 + m2;
	float k0 = a0 + n0, k1 = a1 + n1, k2 = a2 + n2;
	unsigned first0 = Q_FloorToInt(f0), first1 = Q_FloorToInt(f1), first2 = Q_FloorToInt(f2);
	unsigned last0 = Q_CeilToInt(g0), last1 = Q_CeilToInt(g1), last2 = Q_CeilToInt(g2);
	unsigned lo0 = Q_FloorToInt(h0), lo1 = Q_FloorToInt(h1), lo2 = Q_FloorToInt(h2);
	unsigned hi0 = Q_CeilToInt(i0), hi1 = Q_CeilToInt(i1), hi2 = Q_CeilToInt(i2);
	unsigned in0 = Q_CeilToInt(j0), in1 = Q_CeilToInt(j1), in2 = Q_CeilToInt(j2);
	unsigned in3 = Q_FloorToInt(k0), in4 = Q_FloorToInt(k1), in5 = Q_FloorToInt(k2);
	int far;

	move.start = start;
	move.end = end;
	move.mins = mins;
	move.maxs = maxs;

	last0++;
	last1++;
	last2++;

	move.axis[0].first = first0;
	move.axis[0].width = last0 - first0;
	move.axis[0].p1 = s0;
	move.axis[0].p2 = e0;
	move.axis[0].extent = x0;
	move.axis[1].first = first1;
	move.axis[1].width = last1 - first1;
	move.axis[1].p1 = s1;
	move.axis[1].p2 = e1;
	move.axis[1].extent = x1;
	move.axis[2].first = first2;
	move.axis[2].width = last2 - first2;
	move.axis[2].p1 = s2;
	move.axis[2].p2 = e2;
	move.axis[2].extent = x2;

	move.lo[0] = lo0;
	move.lo[1] = lo1;
	move.lo[2] = lo2;
	move.hi[0] = hi0;
	move.hi[1] = hi1;
	move.hi[2] = hi2;
	move.inside[0] = in0 + 1;
	move.inside[1] = in1 + 1;
	move.inside[2] = in2 + 1;
	move.inside[3] = 1 - in3;
	move.inside[4] = 1 - in4;
	move.inside[5] = 1 - in5;

	/* negative: far away, or the box is inside out */
	far = (first0 + CM_RANGE) | (first1 + CM_RANGE) | (first2 + CM_RANGE) |
		(CM_RANGE - last0) | (CM_RANGE - last1) | (CM_RANGE - last2) |
		(hi0 - lo0) | (hi1 - lo1) | (hi2 - lo2) |
		(last0 - first0) | (last1 - first1) | (last2 - first2);

	if (__builtin_expect((far < 0) || !(x0 >= 0) || !(x1 >= 0) || !(x2 >= 0), 0))
	{
		int i;

		/* look at everything */
		for (i = 0; i < 3; i++)
		{
			move.axis[i].first = INT_MIN;
			move.axis[i].width = UINT_MAX;
			move.lo[i] = INT_MIN;
			move.hi[i] = INT_MAX;
			move.inside[i] = move.inside[i + 3] = INT_MAX;
		}

		return (intptr_t)tree_nodes;
	}

	return world ? CM_Place(first0, last0, first1, last1, first2, last2) :
		(intptr_t)tree_nodes;
}

/* The box at one place: is it in a brush? */
static __attribute__((noinline)) void
CM_TestPosition(trace_t *trace, int headnode)
{
	int leafs[1024];
	cmleafs_t walk;
	vec3_t c1, c2;
	int i, numleafs;

	VectorAdd(move.start, move.mins, c1);
	VectorAdd(move.start, move.maxs, c2);

	for (i = 0; i < 3; i++)
	{
		c1[i] -= 1;
		c2[i] += 1;
	}

	numleafs = CM_BoxLeafs(&walk, c1, c2, leafs, 1024, 1, headnode);

	for (i = 0; i < numleafs; i++)
	{
		if (CM_BrushesInLeaf(trace, (const cleaf_t *)
					((const byte *)map_leafs + leafs[i]), true))
		{
			break; /* all solid */
		}
	}

	VectorCopy(move.start, trace->endpos);
}

/*
 * openfpga: writes the result to where it is wanted. It must not be the
 * place of one of the vectors.
 */
void
CM_BoxTraceTo(trace_t *trace, const vec3_t start, const vec3_t end,
		const vec3_t mins, const vec3_t maxs, int headnode, int brushmask)
{
	qboolean position;
	intptr_t ref;

	checkcount++; /* for multi-check avoidance */

#ifndef DEDICATED_ONLY
	c_traces++; /* for statistics, may be zeroed */
#endif

	/* fill in a default trace */
	memset(trace, 0, sizeof(*trace));
	trace->fraction = 1;
	trace->surface = &(nullsurface.c);

	if (!tree_nodes)  /* map not loaded */
	{
		return;
	}

	move.contents = brushmask;
	position = (start[0] == end[0]) && (start[1] == end[1]) && (start[2] == end[2]);
	ref = CM_SetMove(start, end, mins, maxs, !headnode && !position);

	/* check for position test special case */
	if (position)
	{
		CM_TestPosition(trace, headnode);
		return;
	}

	/* general sweeping through world */
	CM_HullCheck(trace, headnode ? CM_Ref(headnode) : ref, 0, 1);

	{
		float s0 = start[0], s1 = start[1], s2 = start[2];
		float e0 = end[0], e1 = end[1], e2 = end[2];
		float fraction = trace->fraction;

		if (fraction != 1)
		{
			e0 = s0 + fraction * (e0 - s0);
			e1 = s1 + fraction * (e1 - s1);
			e2 = s2 + fraction * (e2 - s2);
		}

		trace->endpos[0] = e0;
		trace->endpos[1] = e1;
		trace->endpos[2] = e2;
	}
}

trace_t
CM_BoxTrace(const vec3_t start, const vec3_t end, const vec3_t mins, const vec3_t maxs,
		int headnode, int brushmask)
{
	trace_t trace;

	CM_BoxTraceTo(&trace, start, end, mins, maxs, headnode, brushmask);

	return trace;
}

/*
 * Handles offseting and rotation of the end points for moving and
 * rotating entities
 */
trace_t
CM_TransformedBoxTrace(const vec3_t start, const vec3_t end,
		const vec3_t mins, const vec3_t maxs, int headnode, int brushmask,
		const vec3_t origin, const vec3_t angles)
{
	vec3_t forward, right, up;
	vec3_t start_l, end_l;
	qboolean rotated;
	trace_t trace;
	vec3_t temp;

	/* subtract origin offset */
	VectorSubtract(start, origin, start_l);
	VectorSubtract(end, origin, end_l);

	/* rotate start and end into the models frame of reference */
	if ((headnode != box_headnode) &&
		(angles[0] || angles[1] || angles[2]))
	{
		rotated = true;
	}

	else
	{
		rotated = false;
	}

	if (rotated)
	{
		AngleVectors(angles, forward, right, up);

		VectorCopy(start_l, temp);
		start_l[0] = DotProduct(temp, forward);
		start_l[1] = -DotProduct(temp, right);
		start_l[2] = DotProduct(temp, up);

		VectorCopy(end_l, temp);
		end_l[0] = DotProduct(temp, forward);
		end_l[1] = -DotProduct(temp, right);
		end_l[2] = DotProduct(temp, up);
	}

	/* sweep the box through the model */
	CM_BoxTraceTo(&trace, start_l, end_l, mins, maxs, headnode, brushmask);

	if (rotated && (trace.fraction != 1.0))
	{
		vec3_t a;

		VectorNegate(angles, a);
		AngleVectors(a, forward, right, up);

		VectorCopy(trace.plane.normal, temp);
		trace.plane.normal[0] = DotProduct(temp, forward);
		trace.plane.normal[1] = -DotProduct(temp, right);
		trace.plane.normal[2] = DotProduct(temp, up);
	}

	trace.endpos[0] = start[0] + trace.fraction * (end[0] - start[0]);
	trace.endpos[1] = start[1] + trace.fraction * (end[1] - start[1]);
	trace.endpos[2] = start[2] + trace.fraction * (end[2] - start[2]);

	return trace;
}

static void
CMod_LoadSubmodels(const char *name, lump_t *l)
{
	dmodel_t *in;
	cmodel_t *out;
	int i, j, count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: Map %s has funny lump size", __func__, name);
		return;
	}

	count = l->filelen / sizeof(*in);

	if (count < 1)
	{
		Com_Error(ERR_DROP, "%s: Map %s with no models", __func__, name);
		return;
	}

	if (count > MAX_MAP_MODELS)
	{
		Com_Error(ERR_DROP, "%s: Map %s has too many models", __func__, name);
		return;
	}

	numcmodels = count;

	for (i = 0; i < count; i++, in++, out++)
	{
		out = &map_cmodels[i];

		for (j = 0; j < 3; j++)
		{
			/* spread the mins / maxs by a pixel */
			out->mins[j] = LittleFloat(in->mins[j]) - 1;
			out->maxs[j] = LittleFloat(in->maxs[j]) + 1;
			out->origin[j] = LittleFloat(in->origin[j]);
		}

		out->headnode = LittleLong(in->headnode);
	}

	/* The client goes on with the entities of the last map until it has the
	 * new one, and predicts the player's moves against their models. Those
	 * this map does not have must not lead into the tree of the last one. */
	for ( ; i < MAX_MAP_MODELS; i++)
	{
		memset(&map_cmodels[i], 0, sizeof(map_cmodels[i]));
		map_cmodels[i].headnode = -1; /* the leaf outside, with nothing in it */
	}
}

static void
CMod_LoadSurfaces(lump_t *l)
{
	texinfo_t *in;
	mapsurface_t *out;
	int i, count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: funny lump size", __func__);
		return;
	}

	count = l->filelen / sizeof(*in);

	if (count < 1)
	{
		Com_Error(ERR_DROP, "%s: Map with no surfaces", __func__);
		return;
	}

	if (count > MAX_MAP_TEXINFO)
	{
		Com_Error(ERR_DROP, "Map has too many surfaces");
	}

	numtexinfo = count;
	out = map_surfaces;

	for (i = 0; i < count; i++, in++, out++)
	{
		Q_strlcpy(out->c.name, in->texture, sizeof(out->c.name));
		Q_strlcpy(out->rname, in->texture, sizeof(out->rname));
		out->c.flags = LittleLong(in->flags);
		out->c.value = LittleLong(in->value);
	}
}

static void
CMod_LoadNodes(const char *name, lump_t *l)
{
	dnode_t *in;
	int child;
	cnode_t *out;
	int i, j, count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: Map %s funny lump size " YQ2_COM_PRIdS,
			__func__, name, sizeof(*in));
		return;
	}

	count = l->filelen / sizeof(*in);

	if (count < 1)
	{
		Com_Error(ERR_DROP, "%s: Map %s with no nodes", __func__, name);
		return;
	}

	if (count > MAX_MAP_NODES)
	{
		Com_Error(ERR_DROP, "Map has too many nodes");
	}

	out = map_nodes;

	numnodes = count;

	for (i = 0; i < count; i++, out++, in++)
	{
		out->plane = map_planes + LittleLong(in->planenum);

		for (j = 0; j < 2; j++)
		{
			child = LittleLong(in->children[j]);
			out->children[j] = child;
		}
	}
}

static void
CMod_LoadBrushes(const char *name, lump_t *l)
{
	dbrush_t *in;
	cbrush_t *out;
	int i, count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: Map %s funny lump size", __func__, name);
		return;
	}

	count = l->filelen / sizeof(*in);

	if (count > MAX_MAP_BRUSHES)
	{
		Com_Error(ERR_DROP, "Map has too many brushes");
	}

	out = map_brushes;

	numbrushes = count;

	for (i = 0; i < count; i++, out++, in++)
	{
		out->firstbrushside = LittleLong(in->firstside);
		out->numsides = LittleLong(in->numsides);
		out->contents = LittleLong(in->contents);
	}
}

static void
CMod_LoadLeafs(lump_t *l)
{
	int i;
	cleaf_t *out;
	dleaf_t *in;
	int count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: funny lump size", __func__);
		return;
	}

	count = l->filelen / sizeof(*in);

	if (count < 1)
	{
		Com_Error(ERR_DROP, "%s: Map with no leafs", __func__);
		return;
	}

	/* need to save space for box planes */
	if (count > MAX_MAP_PLANES)
	{
		Com_Error(ERR_DROP, "Map has too many planes");
	}

	out = map_leafs;
	numleafs = count;
	numclusters = 0;

	for (i = 0; i < count; i++, in++, out++)
	{
		out->contents = LittleLong(in->contents);
		out->cluster = LittleShort(in->cluster);
		out->area = LittleShort(in->area);
		out->firstleafbrush = LittleShort(in->firstleafbrush);
		out->numleafbrushes = LittleShort(in->numleafbrushes);

		if (out->cluster >= numclusters)
		{
			numclusters = out->cluster + 1;
		}
	}

	if (map_leafs[0].contents != CONTENTS_SOLID)
	{
		Com_Error(ERR_DROP, "Map leaf 0 is not CONTENTS_SOLID");
	}

	solidleaf = 0;
	emptyleaf = -1;

	for (i = 1; i < numleafs; i++)
	{
		if (!map_leafs[i].contents)
		{
			emptyleaf = i;
			break;
		}
	}

	if (emptyleaf == -1)
	{
		Com_Error(ERR_DROP, "Map does not have an empty leaf");
	}
}

static void
CMod_LoadPlanes(lump_t *l)
{
	int i, j;
	cplane_t *out;
	dplane_t *in;
	int count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "Mod_LoadPlanes: funny lump size");
	}

	count = l->filelen / sizeof(*in);

	if (count < 1)
	{
		Com_Error(ERR_DROP, "Map with no planes");
	}

	/* need to save space for box planes */
	if (count > MAX_MAP_PLANES)
	{
		Com_Error(ERR_DROP, "Map has too many planes");
	}

	out = map_planes;
	numplanes = count;

	for (i = 0; i < count; i++, in++, out++)
	{
		int bits;

		bits = 0;

		for (j = 0; j < 3; j++)
		{
			out->normal[j] = LittleFloat(in->normal[j]);

			if (out->normal[j] < 0)
			{
				bits |= 1 << j;
			}
		}

		out->dist = LittleFloat(in->dist);
		out->type = LittleLong(in->type);
		out->signbits = bits;
	}
}

static void
CMod_LoadLeafBrushes(const char *name, lump_t *l)
{
	int i;
	unsigned short *out;
	unsigned short *in;
	int count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: Map %s funny lump size", __func__, name);
	}

	count = l->filelen / sizeof(*in);

	if (count < 1)
	{
		Com_Error(ERR_DROP, "Map with no planes");
	}

	/* need to save space for box planes */
	if (count > MAX_MAP_LEAFBRUSHES)
	{
		Com_Error(ERR_DROP, "Map has too many leafbrushes");
	}

	out = map_leafbrushes;
	numleafbrushes = count;

	for (i = 0; i < count; i++, in++, out++)
	{
		*out = LittleShort(*in);
	}
}

void
CMod_LoadBrushSides(lump_t *l)
{
	int i, j;
	cbrushside_t *out;
	dbrushside_t *in;
	int count;
	int num;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "Mod_LoadBrushSides: funny lump size");
	}

	count = l->filelen / sizeof(*in);

	/* need to save space for box planes */
	if (count > MAX_MAP_BRUSHSIDES)
	{
		Com_Error(ERR_DROP, "Map has too many planes");
	}

	out = map_brushsides;
	numbrushsides = count;

	for (i = 0; i < count; i++, in++, out++)
	{
		num = LittleShort(in->planenum);
		out->plane = &map_planes[num];
		j = LittleShort(in->texinfo);

		if (j >= numtexinfo)
		{
			Com_Error(ERR_DROP, "Bad brushside texinfo");
		}

		out->surface = (j >= 0) ? &map_surfaces[j] : &nullsurface;
	}
}

static void
CMod_LoadAreas(lump_t *l)
{
	int i;
	carea_t *out;
	darea_t *in;
	int count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "Mod_LoadAreas: funny lump size");
	}

	count = l->filelen / sizeof(*in);

	if (count > MAX_MAP_AREAS)
	{
		Com_Error(ERR_DROP, "Map has too many areas");
	}

	out = map_areas;
	numareas = count;

	for (i = 0; i < count; i++, in++, out++)
	{
		out->numareaportals = LittleLong(in->numareaportals);
		out->firstareaportal = LittleLong(in->firstareaportal);
		out->floodvalid = 0;
		out->floodnum = 0;
	}
}

static void
CMod_LoadAreaPortals(lump_t *l)
{
	dareaportal_t *out;
	dareaportal_t *in;
	int count;

	in = (void *)(cmod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "Mod_LoadAreaPortals: funny lump size");
	}

	count = l->filelen / sizeof(*in);

	if (count > MAX_MAP_AREAS)
	{
		Com_Error(ERR_DROP, "Map has too many areas");
	}

	out = map_areaportals;
	numareaportals = count;

	memcpy(out, in, sizeof(dareaportal_t) * count);
}

static void
CMod_LoadVisibility(lump_t *l)
{
	numvisibility = l->filelen;

	if (l->filelen > MAX_MAP_VISIBILITY)
	{
		Com_Error(ERR_DROP, "Map has too large visibility lump");
	}

	memcpy(map_visibility, cmod_base + l->fileofs, l->filelen);

	map_vis->numclusters = LittleLong(map_vis->numclusters);
}

static void
CMod_LoadEntityString(const lump_t *l, const char *name)
{
	if (sv_entfile->value)
	{
		char *buffer = NULL, entname[256];
		size_t nameLen;
		int bufLen = -1;

		nameLen = strlen(name);
		if (strcmp(name + nameLen - 4, ".bsp") || nameLen > (MAX_QPATH - 1))
		{
			Com_Printf("%s: unsupported map format '%s'\n", __func__, name);
		}
		else
		{
			char namewe[MAX_QPATH];

			int crc = 0;

			if (l->filelen > 0) {
				crc = CRC_Block(cmod_base + l->fileofs, l->filelen - 1);
			}

			memset(namewe, 0, sizeof(namewe));
			memcpy(namewe, name, nameLen - 4);

			snprintf(entname, sizeof(entname) -1, "%s@%04x.ent", namewe, crc);

			bufLen = FS_LoadFile(entname, (void **)&buffer);
			if (buffer == NULL)
			{
				Com_Printf("No fixes found as '%s'\n", entname);

				snprintf(entname, sizeof(entname) -1, "%s.ent", namewe);
				bufLen = FS_LoadFile(entname, (void **)&buffer);
				if (buffer != NULL && bufLen > 1)
				{
					Com_Printf("Have used '%s' file without content hash.\n", entname);
				}
			}
		}

		if (buffer != NULL && bufLen > 1 && bufLen < sizeof(map_entitystring) - 1)
		{
			numentitychars = bufLen;

			memcpy(map_entitystring, buffer, bufLen);
			/* jit entity bug - null terminate the entity string! */
			map_entitystring[bufLen] = 0;
			FS_FreeFile(buffer);

			Com_Printf (".ent file %s loaded.\n", entname);
			return;
		}
		else if (bufLen != -1)
		{
			/* If the .ent file is too small or large, don't load. */
			Com_Printf("%s: .ent file %s too small.\n", __func__, entname);
			FS_FreeFile(buffer);
		}
	}

	numentitychars = l->filelen;

	if (l->filelen < 0)
	{
		Com_Error(ERR_DROP, "%s: Map %s has too small entity lump", __func__, name);
	}

	if (l->filelen >= sizeof(map_entitystring))
	{
		Com_Error(ERR_DROP, "%s: Map %s has too large entity lump", __func__, name);
	}

	memcpy(map_entitystring, (const char *)cmod_base + l->fileofs, numentitychars);
	/* jit entity bug - null terminate the entity string! */
	map_entitystring[numentitychars] = 0;
}

/*
 * Loads in the map and all submodels
 */
cmodel_t *
CM_LoadMap(const char *name, qboolean clientload, unsigned *checksum)
{
	unsigned *buf;
	int i;
	dheader_t header;
	int length;
	static unsigned last_checksum;

	map_noareas = Cvar_Get("map_noareas", "0", 0);

	if (strcmp(map_name, name) == 0
		&& (clientload || !Cvar_VariableValue("flushmap")))
	{
		*checksum = last_checksum;

		if (!clientload)
		{
			memset(portalopen, 0, sizeof(portalopen));
			FloodAreaConnections();
		}

		return &map_cmodels[0]; /* still have the right version */
	}

	/* free old stuff */
	numplanes = 0;
	numnodes = 0;
	numleafs = 0;
	numcmodels = 0;
	numvisibility = 0;
	numentitychars = 0;
	map_entitystring[0] = 0;
	map_name[0] = 0;
	tree_nodes = NULL; /* openfpga: rebuilt once the map is in */
	memset(map_cmodel_tight, 0, sizeof(map_cmodel_tight));

	if (!name[0])
	{
		numleafs = 1;
		numclusters = 1;
		numareas = 1;
		*checksum = 0;
		return &map_cmodels[0]; /* cinematic servers won't have anything at all */
	}

	length = FS_LoadFile(name, (void **)&buf);

	if (!buf)
	{
		Com_Error(ERR_DROP, "Couldn't load %s", name);
	}

	last_checksum = LittleLong(Com_BlockChecksum(buf, length));
	*checksum = last_checksum;

	header = *(dheader_t *)buf;

	for (i = 0; i < sizeof(dheader_t) / 4; i++)
	{
		((int *)&header)[i] = LittleLong(((int *)&header)[i]);
	}

	if (header.version != BSPVERSION)
	{
		Com_Error(ERR_DROP,
				"CMod_LoadBrushModel: %s has wrong version number (%i should be %i)",
				name, header.version, BSPVERSION);
	}

	cmod_base = (byte *)buf;

	/* load into heap */
	CMod_LoadSurfaces(&header.lumps[LUMP_TEXINFO]);
	CMod_LoadLeafs(&header.lumps[LUMP_LEAFS]);
	CMod_LoadLeafBrushes(name, &header.lumps[LUMP_LEAFBRUSHES]);
	CMod_LoadPlanes(&header.lumps[LUMP_PLANES]);
	CMod_LoadBrushes(name, &header.lumps[LUMP_BRUSHES]);
	CMod_LoadBrushSides(&header.lumps[LUMP_BRUSHSIDES]);
	CMod_LoadSubmodels(name, &header.lumps[LUMP_MODELS]);
	CMod_LoadNodes(name, &header.lumps[LUMP_NODES]);
	CMod_LoadAreas(&header.lumps[LUMP_AREAS]);
	CMod_LoadAreaPortals(&header.lumps[LUMP_AREAPORTALS]);
	CMod_LoadVisibility(&header.lumps[LUMP_VISIBILITY]);
	/* From kmquake2: adding an extra parameter for .ent support. */
	CMod_LoadEntityString(&header.lumps[LUMP_ENTITIES], name);

	FS_FreeFile(buf);

	CM_InitBoxHull();
	CM_FindTightModels();
	CM_BuildTree();

	memset(portalopen, 0, sizeof(portalopen));
	FloodAreaConnections();

	strcpy(map_name, name);

	return &map_cmodels[0];
}

cmodel_t *
CM_InlineModel(const char *name)
{
	int num;

	if (!name || (name[0] != '*'))
	{
		Com_Error(ERR_DROP, "%s: bad name", __func__);
		return NULL;
	}

	num = (int)strtol(name + 1, (char **)NULL, 10);

	if ((num < 1) || (num >= numcmodels))
	{
		Com_Error(ERR_DROP, "%s: bad number", __func__);
		return NULL;
	}

	return &map_cmodels[num];
}

int
CM_NumClusters(void)
{
	return numclusters;
}

int
CM_NumInlineModels(void)
{
	return numcmodels;
}

char *
CM_EntityString(void)
{
	return map_entitystring;
}

int
CM_LeafContents(int leafnum)
{
	if ((leafnum < 0) || (leafnum >= numleafs))
	{
		Com_Error(ERR_DROP, "CM_LeafContents: bad number");
	}

	return map_leafs[leafnum].contents;
}

int
CM_LeafCluster(int leafnum)
{
	if ((leafnum < 0) || (leafnum >= numleafs))
	{
		Com_Error(ERR_DROP, "CM_LeafCluster: bad number");
	}

	return map_leafs[leafnum].cluster;
}

int
CM_LeafArea(int leafnum)
{
	if ((leafnum < 0) || (leafnum >= numleafs))
	{
		Com_Error(ERR_DROP, "CM_LeafArea: bad number");
	}

	return map_leafs[leafnum].area;
}

void
CM_DecompressVis(byte *in, byte *out)
{
	int c;
	byte *out_p;
	int row;

	row = (numclusters + 7) >> 3;
	out_p = out;

	if (!in || !numvisibility)
	{
		/* no vis info, so make all visible */
		while (row)
		{
			*out_p++ = 0xff;
			row--;
		}

		return;
	}

	do
	{
		if (*in)
		{
			*out_p++ = *in++;
			continue;
		}

		c = in[1];
		in += 2;

		if ((out_p - out) + c > row)
		{
			c = row - (out_p - out);
			Com_DPrintf("warning: Vis decompression overrun\n");
		}

		while (c)
		{
			*out_p++ = 0;
			c--;
		}
	}
	while (out_p - out < row);
}

byte *
CM_ClusterPVS(int cluster)
{
	if (cluster == -1)
	{
		memset(pvsrow, 0, (numclusters + 7) >> 3);
	}
	else
	{
		CM_DecompressVis(map_visibility +
				LittleLong(map_vis->bitofs[cluster][DVIS_PVS]), pvsrow);
	}

	return pvsrow;
}

byte *
CM_ClusterPHS(int cluster)
{
	if (cluster == -1)
	{
		memset(phsrow, 0, (numclusters + 7) >> 3);
	}

	else
	{
		CM_DecompressVis(map_visibility +
				LittleLong(map_vis->bitofs[cluster][DVIS_PHS]), phsrow);
	}

	return phsrow;
}

