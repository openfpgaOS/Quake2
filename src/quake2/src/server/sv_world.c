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
 * Interface to the world model. Clipping and stuff like that...
 *
 * =======================================================================
 */

#include "header/server.h"

#define AREA_DEPTH 4
#define AREA_NODES 32
#define MAX_TOTAL_ENT_LEAFS 128

/*
 * openfpga: the lists hold what a query needs to know of an edict in 16
 * bytes: whole numbers around its box, by the number of the edict. Only the
 * few edicts that these let through are looked at themselves. Both sides of
 * a comparison are rounded the same way (SV_AreaLow, SV_AreaHigh), so what
 * they refuse does not touch.
 *
 * The game asks for nothing but whether edict_t.area is NULL, so that is all
 * it still says.
 */
typedef struct areanode_s
{
	int axis; /* -1 = leaf node */
	float dist;
	int low, high; /* dist, rounded like the boxes */
	struct areanode_s *children[2];
	short first[2], last[2]; /* triggers, solids; edict 0 is never linked */
} areanode_t;

typedef struct
{
	short mins[3], maxs[3];
	short next, prev;
} areabox_t;

static areanode_t sv_areanodes[AREA_NODES];
static int sv_numareanodes;
static areabox_t sv_areaboxes[MAX_EDICTS];
static signed char sv_arealists[MAX_EDICTS]; /* 2 * node + solid, -1: none */

static int SV_HullForEntity(edict_t *ent);

static inline int
SV_AreaLimit(int i)
{
	return (i < -32768) ? -32768 : ((i > 32767) ? 32767 : i);
}

/* for upper ends: those of a query, and what is compared to them */
static inline int
SV_AreaLow(float f)
{
	return SV_AreaLimit(Q_FloorToInt(f));
}

/* for lower ends */
static inline int
SV_AreaHigh(float f)
{
	return SV_AreaLimit(Q_CeilToInt(f));
}

/*
 * Builds a uniformly subdivided tree for the given world size
 */
static areanode_t *
SV_CreateAreaNode(int depth, vec3_t mins, vec3_t maxs)
{
	areanode_t *anode;
	vec3_t size;
	vec3_t mins1, maxs1, mins2, maxs2;

	anode = &sv_areanodes[sv_numareanodes];
	sv_numareanodes++;

	if (depth == AREA_DEPTH)
	{
		anode->axis = -1;
		anode->children[0] = anode->children[1] = NULL;
		return anode;
	}

	VectorSubtract(maxs, mins, size);

	if (size[0] > size[1])
	{
		anode->axis = 0;
	}
	else
	{
		anode->axis = 1;
	}

	anode->dist = 0.5f * (maxs[anode->axis] + mins[anode->axis]);
	anode->low = SV_AreaLow(anode->dist);
	anode->high = SV_AreaHigh(anode->dist);
	VectorCopy(mins, mins1);
	VectorCopy(mins, mins2);
	VectorCopy(maxs, maxs1);
	VectorCopy(maxs, maxs2);

	maxs1[anode->axis] = mins2[anode->axis] = anode->dist;

	anode->children[0] = SV_CreateAreaNode(depth + 1, mins2, maxs2);
	anode->children[1] = SV_CreateAreaNode(depth + 1, mins1, maxs1);

	return anode;
}

void
SV_ClearWorld(void)
{
	memset(sv_areanodes, 0, sizeof(sv_areanodes));
	memset(sv_arealists, -1, sizeof(sv_arealists));
	sv_numareanodes = 0;
	if (sv.models[1])
	{
		SV_CreateAreaNode(0, sv.models[1]->mins, sv.models[1]->maxs);
	}
}

static void
SV_AreaRemove(int num)
{
	const areabox_t *box = &sv_areaboxes[num];
	int list = sv_arealists[num];
	areanode_t *node;

	if (list < 0)
	{
		return;
	}

	node = &sv_areanodes[list >> 1];

	if (box->prev)
	{
		sv_areaboxes[box->prev].next = box->next;
	}
	else
	{
		node->first[list & 1] = box->next;
	}

	if (box->next)
	{
		sv_areaboxes[box->next].prev = box->prev;
	}
	else
	{
		node->last[list & 1] = box->prev;
	}

	sv_arealists[num] = -1;
}

/* at the end of the list */
static void
SV_AreaInsert(int num, areanode_t *node, int solid, const edict_t *ent)
{
	areabox_t *box = &sv_areaboxes[num];
	int i;

	for (i = 0; i < 3; i++)
	{
		box->mins[i] = SV_AreaLow(ent->absmin[i]);
		box->maxs[i] = SV_AreaHigh(ent->absmax[i]);
	}

	box->next = 0;
	box->prev = node->last[solid];

	if (box->prev)
	{
		sv_areaboxes[box->prev].next = num;
	}
	else
	{
		node->first[solid] = num;
	}

	node->last[solid] = num;
	sv_arealists[num] = 2 * (node - sv_areanodes) + solid;
}

void
SV_UnlinkEdict(edict_t *ent)
{
	if (!ent->area.prev)
	{
		return; /* not linked in anywhere */
	}

	SV_AreaRemove(NUM_FOR_EDICT(ent));
	ent->area.prev = ent->area.next = NULL;
}

void
SV_LinkEdict(edict_t *ent)
{
	areanode_t *node;
	int leafs[MAX_TOTAL_ENT_LEAFS];
	int clusters[MAX_TOTAL_ENT_LEAFS];
	int num_leafs, topnode, i;

	if (ent->area.prev)
	{
		SV_UnlinkEdict(ent); /* unlink from old position */
	}

	if (ent == ge->edicts)
	{
		return; /* don't add the world */
	}

	if (!ent->inuse)
	{
		return;
	}

	/* set the size */
	VectorSubtract(ent->maxs, ent->mins, ent->size);

	/* encode the size into the entity_state for client prediction */
	if ((ent->solid == SOLID_BBOX) && !(ent->svflags & SVF_DEADMONSTER))
	{
		int j, k;

		/* assume that x/y are equal and symetric */
		i = (int)ent->maxs[0] / 8;

		if (i < 1)
		{
			i = 1;
		}

		if (i > 31)
		{
			i = 31;
		}

		/* z is not symetric */
		j = (int)(-ent->mins[2]) / 8;

		if (j < 1)
		{
			j = 1;
		}

		if (j > 31)
		{
			j = 31;
		}

		/* and z maxs can be negative... */
		k = (int)(ent->maxs[2] + 32) / 8;

		if (k < 1)
		{
			k = 1;
		}

		if (k > 63)
		{
			k = 63;
		}

		ent->s.solid = (k << 10) | (j << 5) | i;
	}
	else if (ent->solid == SOLID_BSP)
	{
		ent->s.solid = 31; /* a solid_bbox will never create this value */
	}
	else
	{
		ent->s.solid = 0;
	}

	/* set the abs box */
	if ((ent->solid == SOLID_BSP) &&
		(ent->s.angles[PITCH] || ent->s.angles[YAW] ||
		 ent->s.angles[ROLL]))
	{
		/* expand for rotation */
		float max;

		max = 0;

		for (i = 0; i < 3; i++)
		{
			float v;
			v = (float)fabs(ent->mins[i]);

			if (v > max)
			{
				max = v;
			}

			v = (float)fabs(ent->maxs[i]);

			if (v > max)
			{
				max = v;
			}
		}

		for (i = 0; i < 3; i++)
		{
			ent->absmin[i] = ent->s.origin[i] - max;
			ent->absmax[i] = ent->s.origin[i] + max;
		}
	}
	else
	{
		/* normal */
		VectorAdd(ent->s.origin, ent->mins, ent->absmin);
		VectorAdd(ent->s.origin, ent->maxs, ent->absmax);
	}

	/* because movement is clipped an epsilon away from an actual edge,
	   we must fully check even when bounding boxes don't quite touch */
	ent->absmin[0] -= 1;
	ent->absmin[1] -= 1;
	ent->absmin[2] -= 1;
	ent->absmax[0] += 1;
	ent->absmax[1] += 1;
	ent->absmax[2] += 1;

	/* link to PVS leafs */
	ent->num_clusters = 0;
	ent->areanum = 0;
	ent->areanum2 = 0;

	/* get all leafs, including solids */
	num_leafs = CM_BoxLeafnums(ent->absmin, ent->absmax,
			leafs, MAX_TOTAL_ENT_LEAFS, &topnode);

	/* set areas */
	for (i = 0; i < num_leafs; i++)
	{
		int area;

		clusters[i] = CM_LeafCluster(leafs[i]);
		area = CM_LeafArea(leafs[i]);

		if (area)
		{
			/* doors may legally straggle two areas,
			   but nothing should evern need more than that */
			if (ent->areanum && (ent->areanum != area))
			{
				if (ent->areanum2 && (ent->areanum2 != area) &&
					(sv.state == ss_loading))
				{
					Com_DPrintf("Object touching 3 areas at %f %f %f\n",
							ent->absmin[0], ent->absmin[1], ent->absmin[2]);
				}

				ent->areanum2 = area;
			}
			else
			{
				ent->areanum = area;
			}
		}
	}

	if (num_leafs >= MAX_TOTAL_ENT_LEAFS)
	{
		/* assume we missed some leafs, and mark by headnode */
		ent->num_clusters = -1;
		ent->headnode = topnode;
	}
	else
	{
		int j;

		ent->num_clusters = 0;

		for (i = 0; i < num_leafs; i++)
		{
			if (clusters[i] == -1)
			{
				continue; /* not a visible leaf */
			}

			/* dedup against the clusters we have already stored. Since
			   num_clusters is capped at MAX_ENT_CLUSTERS (16), this is
			   O(n*16) instead of scanning all previous leafs (O(n^2)). */
			for (j = 0; j < ent->num_clusters; j++)
			{
				if (ent->clusternums[j] == clusters[i])
				{
					break;
				}
			}

			if (j == ent->num_clusters)
			{
				if (ent->num_clusters == MAX_ENT_CLUSTERS)
				{
					/* assume we missed some leafs, and mark by headnode */
					ent->num_clusters = -1;
					ent->headnode = topnode;
					break;
				}

				ent->clusternums[ent->num_clusters++] = clusters[i];
			}
		}
	}

	/* if first time, make sure old_origin is valid */
	if (!ent->linkcount)
	{
		VectorCopy(ent->s.origin, ent->s.old_origin);
	}

	ent->linkcount++;

	if (ent->solid == SOLID_NOT)
	{
		return;
	}

	/* find the first node that the ent's box crosses */
	node = sv_areanodes;

	while (1)
	{
		if (node->axis == -1)
		{
			break;
		}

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
			break; /* crosses the node */
		}
	}

	/* link it in */
	SV_AreaInsert(NUM_FOR_EDICT(ent), node, ent->solid != SOLID_TRIGGER, ent);
	ent->area.prev = ent->area.next = &ent->area;
}

int
SV_AreaEdicts(const vec3_t mins, const vec3_t maxs, edict_t **list,
		int maxcount, int areatype)
{
	const areanode_t *waiting[AREA_DEPTH + 2], *node = sv_areanodes;
	int solid = (areatype == AREA_SOLID), depth = 0, count = 0;
	int low[2], high[2]; /* what x and y are compared to */
	int minx = Q_CeilToInt(mins[0]), maxx = Q_FloorToInt(maxs[0]);
	int miny = Q_CeilToInt(mins[1]), maxy = Q_FloorToInt(maxs[1]);
	int minz = Q_CeilToInt(mins[2]), maxz = Q_FloorToInt(maxs[2]);

	if ((((unsigned)minx + 32768) | ((unsigned)maxx + 32768) |
				((unsigned)miny + 32768) | ((unsigned)maxy + 32768) |
				((unsigned)minz + 32768) | ((unsigned)maxz + 32768)) > 65535)
	{
		minx = SV_AreaLimit(minx);
		maxx = SV_AreaLimit(maxx);
		miny = SV_AreaLimit(miny);
		maxy = SV_AreaLimit(maxy);
		minz = SV_AreaLimit(minz);
		maxz = SV_AreaLimit(maxz);
	}

	low[0] = minx;
	low[1] = miny;
	high[0] = maxx;
	high[1] = maxy;

	for ( ; ; )
	{
		int num;

		/* touch linked edicts */
		for (num = node->first[solid]; num; )
		{
			const areabox_t *box = &sv_areaboxes[num];
			edict_t *check;

			if ((box->mins[0] > maxx) || (box->maxs[0] < minx) ||
				(box->mins[1] > maxy) || (box->maxs[1] < miny) ||
				(box->mins[2] > maxz) || (box->maxs[2] < minz))
			{
				num = box->next;
				continue; /* not touching */
			}

			check = EDICT_NUM(num);
			num = box->next;

			if (check->solid == SOLID_NOT)
			{
				continue; /* deactivated */
			}

			if ((check->absmin[0] > maxs[0]) ||
				(check->absmin[1] > maxs[1]) ||
				(check->absmin[2] > maxs[2]) ||
				(check->absmax[0] < mins[0]) ||
				(check->absmax[1] < mins[1]) ||
				(check->absmax[2] < mins[2]))
			{
				continue; /* not touching */
			}

			if (count == maxcount)
			{
				Com_Printf("SV_AreaEdicts: MAXCOUNT\n");
				goto done; /* with this node */
			}

			list[count] = check;
			count++;
		}

		/* down both sides */
		if (node->axis >= 0)
		{
			int axis = node->axis;

			if (low[axis] <= node->high)
			{
				waiting[depth++] = node->children[1];
			}

			if (high[axis] >= node->low)
			{
				waiting[depth++] = node->children[0];
			}
		}

done:
		if (!depth)
		{
			return count;
		}

		node = waiting[--depth];
	}
}

int
SV_PointContents(const vec3_t p)
{
	edict_t *touch[MAX_EDICTS];
	int i, num, contents;

	/* get base contents from world */
	contents = CM_PointContents(p, sv.models[1]->headnode);

	/* or in contents from all the other entities */
	num = SV_AreaEdicts(p, p, touch, MAX_EDICTS, AREA_SOLID);

	for (i = 0; i < num; i++)
	{
		edict_t *hit;
		int headnode, c2;

		hit = touch[i];

		/* might intersect, so do an exact clip */
		headnode = SV_HullForEntity(hit);
		c2 = CM_TransformedPointContents(p, headnode,
				hit->s.origin, hit->s.angles);

		contents |= c2;
	}

	return contents;
}

typedef struct
{
	vec3_t boxmins, boxmaxs; /* enclose the test object along entire move */
	const float *mins, *maxs; /* size of the moving object */
	vec3_t mins2, maxs2; /* size when clipping against mosnters */
	const float *start, *end;
	trace_t trace;
	const edict_t *passedict;
	int contentmask;
} moveclip_t;

/*
 * Returns a headnode that can be used for testing or clipping an
 * object of mins/maxs size. Offset is filled in to contain the
 * adjustment that must be added to the testing object's origin
 * to get a point to use with the returned hull.
 */
static int
SV_HullForEntity(edict_t *ent)
{
	/* decide which clipping hull to use, based on the size */
	if (ent->solid == SOLID_BSP)
	{
		const cmodel_t *model;

		/* explicit hulls in the BSP model */
		model = sv.models[ent->s.modelindex];

		if (!model)
		{
			Com_Error(ERR_FATAL, "MOVETYPE_PUSH with a non bsp model");
			return 0;
		}

		return model->headnode;
	}

	/* create a temp hull from bounding box sizes */
	return CM_HeadnodeForBox(ent->mins, ent->maxs);
}

static void
SV_ClipMoveToEntities(moveclip_t *clip)
{
	int i, num;
	edict_t *touchlist[MAX_EDICTS], *touch;
	trace_t trace;
	int headnode;
	float *angles;

	num = SV_AreaEdicts(clip->boxmins, clip->boxmaxs, touchlist,
			MAX_EDICTS, AREA_SOLID);

	/* be careful, it is possible to have an entity in this
	   list removed before we get to it (killtriggered) */
	for (i = 0; i < num; i++)
	{
		touch = touchlist[i];

		if (touch->solid == SOLID_NOT)
		{
			continue;
		}

		if (touch == clip->passedict)
		{
			continue;
		}

		if (clip->trace.allsolid)
		{
			return;
		}

		if (clip->passedict)
		{
			if (touch->owner == clip->passedict)
			{
				continue; /* don't clip against own missiles */
			}

			if (clip->passedict->owner == touch)
			{
				continue; /* don't clip against owner */
			}
		}

		if (!(clip->contentmask & CONTENTS_DEADMONSTER) &&
			(touch->svflags & SVF_DEADMONSTER))
		{
			continue;
		}

		/* might intersect, so do an exact clip */
		headnode = SV_HullForEntity(touch);
		angles = touch->s.angles;

		if (touch->solid != SOLID_BSP)
		{
			angles = vec3_origin; /* boxes don't rotate */
		}

		if (touch->svflags & SVF_MONSTER)
		{
			trace = CM_TransformedBoxTrace(clip->start, clip->end,
					clip->mins2, clip->maxs2, headnode, clip->contentmask,
					touch->s.origin, angles);
		}
		else
		{
			trace = CM_TransformedBoxTrace(clip->start, clip->end,
					clip->mins, clip->maxs, headnode, clip->contentmask,
					touch->s.origin, angles);
		}

		if (trace.allsolid || trace.startsolid ||
			(trace.fraction < clip->trace.fraction))
		{
			trace.ent = touch;

			if (clip->trace.startsolid)
			{
				clip->trace = trace;
				clip->trace.startsolid = true;
			}
			else
			{
				clip->trace = trace;
			}
		}
	}
}

static void
SV_TraceBounds(const vec3_t start, const vec3_t mins, const vec3_t maxs,
		const vec3_t end, vec3_t boxmins, vec3_t boxmaxs)
{
	int i;

	for (i = 0; i < 3; i++)
	{
		if (end[i] > start[i])
		{
			boxmins[i] = start[i] + mins[i] - 1;
			boxmaxs[i] = end[i] + maxs[i] + 1;
		}
		else
		{
			boxmins[i] = end[i] + mins[i] - 1;
			boxmaxs[i] = start[i] + maxs[i] + 1;
		}
	}
}

/*
 * Moves the given mins/maxs volume through the world from start to end.
 * Passedict and edicts owned by passedict are explicitly not checked.
 */
trace_t
SV_Trace(const vec3_t start, const vec3_t mins, const vec3_t maxs, const vec3_t end,
		const edict_t *passedict, int contentmask)
{
	moveclip_t clip;

	if (!mins)
	{
		mins = vec3_origin;
	}

	if (!maxs)
	{
		maxs = vec3_origin;
	}

	memset(&clip, 0, sizeof(moveclip_t));

	/* clip to world */
	CM_BoxTraceTo(&clip.trace, start, end, mins, maxs, 0, contentmask);
	clip.trace.ent = ge->edicts;

	if (clip.trace.fraction == 0)
	{
		return clip.trace; /* blocked by the world */
	}

	clip.contentmask = contentmask;
	clip.start = start;
	clip.end = end;
	clip.mins = mins;
	clip.maxs = maxs;
	clip.passedict = passedict;

	VectorCopy(mins, clip.mins2);
	VectorCopy(maxs, clip.maxs2);

	/* create the bounding box of the entire move */
	SV_TraceBounds(start, clip.mins2, clip.maxs2,
			end, clip.boxmins, clip.boxmaxs);

	/* clip to other solid entities */
	SV_ClipMoveToEntities(&clip);

	return clip.trace;
}

