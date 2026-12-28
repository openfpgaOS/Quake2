/*
 * The walk through the world with tables of its own (a part of gl1_surf.c).
 *
 * R_WalkWorld reads 64 bytes of every node and leaf and the first 64 bytes of
 * every surface it finds, and R_MarkLeaves goes from every visible leaf up to
 * the root whenever the view enters another cluster. Here
 *  - a node or leaf is a record of 32 bytes, children[0] right behind its
 *    parent, without the leafs that show no surface,
 *  - a surface is 8 bytes, with the mark of the leafs that show it,
 *  - every child knows the first and the last cluster below it. Whether the
 *    view's PVS reaches it is one look into the list of the next visible
 *    cluster, and that list is all R_MarkLeaves has to make. (The map compiler
 *    numbers the clusters on its way down the tree: they have no gaps. With
 *    gaps the walk would only look at more nodes.)
 *  - boxes are compared with the sides of the view in integers. When that is
 *    too close to call, the calculation of R_WalkWorld decides.
 * The surfaces, their order, lights and tags are those of R_WalkWorld. It stays
 * for the maps and views this walk leaves alone (R_WalkCompact returns false).
 */

enum
{
	WALK_LEAF = 4,			/* of_walknode_t.type; below: of the plane, 3: not axial */
	WALK_DEPTH = 128,		/* no deeper maps */
	WALK_RANGE = 4608,		/* no larger coordinates */
	WALK_FAR = 8000,		/* nor sides of the view farther from the origin */

	/* of_walkface_t.kind */
	WALK_BACK = 1,			/* SURF_PLANEBACK */
	WALK_ODD = 2,			/* sky, translucent, animated, water or its image: R_WalkOdd */
	WALK_WARP = 4,			/* no lightmap */
	WALK_STILL = 8			/* its lightmap is up to date while style 0 stays */
};

/* Distances in 1/65536 unit. A side's normal is off by half of 1/32768, that
 * makes 3 * 9216 / 2; the floats' own rounding is below 200. */
#define WALK_UNSURE 16384

typedef struct
{
	short middle[3], size[3];	/* of the box, in half units */
	unsigned short first, count;	/* the node's surfaces, or the leaf's in of_marksurfs */
	unsigned short low[2], end[2];	/* the clusters below children[0] and [1], end 0: none; a leaf: low[0] is its area */
	union
	{
		float dist;		/* type 0 to 2 */
		const cplane_t *plane;
	} split;
	unsigned short other;		/* the record of children[1]; children[0] is the next one */
	byte type;			/* of the plane, or WALK_LEAF */
	byte flags;			/* mnode_t.clip_children */
} of_walknode_t;

typedef struct
{
	struct ofgl_world_poly_s *world;	/* msurface_t.of_world */
	short image;			/* msurface_t.of_image */
	byte kind;			/* WALK_BACK... */
	byte mark;			/* the last walk that saw a leaf with it */
} of_walkface_t;

/* Translucent surfaces of the world go into the list of the solid ones */
static qboolean of_blend_order;
static cvar_t *of_blendorder;

static inline qboolean
R_Translucent(unsigned surf)
{
	return (r_worldmodel->surfaces[surf].of_texflags & (SURF_TRANS33 | SURF_TRANS66)) != 0;
}

struct of_walk_s
{
	of_walknode_t *nodes;
	of_walkface_t *faces;
	unsigned short *next;	/* per cluster: the next one the view sees, itself included */
	int clusters;
	int listed;		/* the r_visframecount of 'next' */
	qboolean everything;	/* every leaf with surfaces has a cluster */
	float white;		/* of light style 0 for WALK_STILL, -1: no surface is */
	byte mark;		/* of the last walk */
};

/* Records from *count on for a node and what is below; false: not for this map.
 * low, end: its clusters, end 0: nothing to see. */
static qboolean
R_ListWalkNode(model_t *mod, struct of_walk_s *walk, const mnode_t *node, int depth,
	int *count, int limit, unsigned *low, unsigned *end)
{
	const int number = *count;
	of_walknode_t *record = walk->nodes + number;
	const mleaf_t *leaf = (const mleaf_t *)node;

	*low = *end = 0;
	if (node->contents != CONTENTS_NODE)
	{
		if (node->contents == CONTENTS_SOLID || !leaf->nummarksurfaces)
		{
			return true;
		}
		if (leaf->cluster < 0)
		{
			walk->everything = false;	/* seen only when all is */
			return true;
		}
		if (leaf->cluster >= walk->clusters || leaf->nummarksurfaces > 0xffff ||
			leaf->area < 0 || leaf->area > 0xffff)
		{
			return false;
		}
	}
	if (number >= limit || depth >= WALK_DEPTH)
	{
		return false;
	}
	*count = number + 1;

	for (int k = 0; k < 3; k++)
	{
		const float lo = node->minmaxs[k], hi = node->minmaxs[k + 3];

		if (!(lo >= -WALK_RANGE && hi <= WALK_RANGE && lo <= hi) ||
			lo != (int)lo || hi != (int)hi)
		{
			return false;
		}
		record->middle[k] = (short)((int)lo + (int)hi);
		record->size[k] = (short)((int)hi - (int)lo);
	}

	if (node->contents != CONTENTS_NODE)
	{
		record->type = WALK_LEAF;
		record->first = leaf->firstmarksurface - mod->marksurfaces;
		if (record->first != leaf->firstmarksurface - mod->marksurfaces)
		{
			return false;
		}
		record->count = leaf->nummarksurfaces;
		record->low[0] = leaf->area;
		*low = leaf->cluster;
		*end = leaf->cluster + 1;
		return true;
	}

	const cplane_t *plane = node->plane;

	if (plane->type < 3)
	{
		/* The dynamic lights count on this: normals along the axis. */
		for (int k = 0; k < 3; k++)
		{
			if (plane->normal[k] != (k == plane->type))
			{
				return false;
			}
		}
		record->split.dist = plane->dist;
	}
	else
	{
		record->split.plane = plane;
	}
	record->type = plane->type < 3 ? plane->type : 3;
	record->flags = node->clip_children;
	record->first = node->firstsurface;
	record->count = node->numsurfaces;

	for (int side = 0; side < 2; side++)
	{
		unsigned child_low, child_end;

		if (side)
		{
			record->other = *count;
		}
		if (!R_ListWalkNode(mod, walk, node->children[side], depth + 1, count, limit,
				&child_low, &child_end))
		{
			return false;
		}
		record->low[side] = child_low;
		record->end[side] = child_end;
		if (child_end)
		{
			*low = *end && *low < child_low ? *low : child_low;
			*end = *end > child_end ? *end : child_end;
		}
	}
	if (!*end)
	{
		*count = number;
	}
	return true;
}

/* A leaf shows the surfaces of the nodes above it that look to its side. The
 * walk can then leave out the surfaces of a node when it saw nothing in front
 * of it, and need not ask a surface for its side. */
static qboolean
R_WalkFacesInFront(const model_t *mod)
{
	int *owner = malloc(mod->numsurfaces * sizeof(*owner));
	qboolean good = owner != NULL;

	for (int i = 0; good && i < mod->numsurfaces; i++)
	{
		owner[i] = -1;
	}
	for (int i = 0; good && i < mod->numnodes; i++)
	{
		const mnode_t *node = &mod->nodes[i];

		for (int k = 0; k < node->numsurfaces; k++)
		{
			if (node->firstsurface + k >= mod->numsurfaces)
			{
				good = false;
				break;
			}
			owner[node->firstsurface + k] = i;
		}
	}
	for (int i = 0; good && i < mod->numleafs; i++)
	{
		const mleaf_t *leaf = &mod->leafs[i];

		if (leaf->contents == CONTENTS_SOLID || !leaf->parent)
		{
			continue;	/* the leafs of doors and lifts have no parent: they are not in the world's tree */
		}
		for (unsigned k = 0; k < leaf->nummarksurfaces; k++)
		{
			const int number = leaf->firstmarksurface[k] - mod->surfaces;
			const mnode_t *child = (const mnode_t *)leaf, *node = child->parent;

			while (node && node - mod->nodes != owner[number])
			{
				child = node;
				node = node->parent;
			}
			if (!node || node->children[(mod->surfaces[number].flags & SURF_PLANEBACK) != 0] != child)
			{
				good = false;
				break;
			}
		}
	}
	free(owner);
	return good;
}

/* The most records and clusters of a map, for the size of its hunk */
int
R_WalkBytes(int nodes, int leafs, int surfaces, int clusters)
{
	return sizeof(struct of_walk_s) + (nodes + leafs) * sizeof(of_walknode_t) +
		surfaces * sizeof(of_walkface_t) + (clusters + 1) * sizeof(short) + 5 * 32;
}

/* Makes the tables of the world when it is loaded. leafs: how many are not solid */
void
R_ListWalk(model_t *mod, int leafs, int clusters)
{
	struct of_walk_s *walk = Hunk_Alloc(sizeof(*walk));
	const int limit = mod->numnodes + leafs;
	unsigned water[IMAGE_WORDS] = {0};	/* images of flowing surfaces */
	int count = 0;
	unsigned low, end;

	mod->of_walk = NULL;
	walk->nodes = (void *)(((uintptr_t)Hunk_Alloc(limit * sizeof(*walk->nodes) + 32) + 63) & ~(uintptr_t)63);
	walk->faces = Hunk_Alloc(mod->numsurfaces * sizeof(*walk->faces));
	walk->next = Hunk_Alloc((clusters + 1) * sizeof(*walk->next));
	walk->clusters = clusters;
	walk->everything = true;

	if (clusters <= 0 || limit > 0xffff || mod->numsurfaces > 0xffff ||
		mod->numnodes <= 0 || mod->nodes->contents != CONTENTS_NODE ||
		!R_ListWalkNode(mod, walk, mod->nodes, 0, &count, limit, &low, &end) || !count ||
		!R_WalkFacesInFront(mod))
	{
		return;
	}

	for (int i = 0; i < mod->numsurfaces; i++)
	{
		const mtexinfo_t *info = mod->surfaces[i].texinfo;

		if (!(mod->surfaces[i].flags & SURF_DRAWTURB))
		{
			continue;
		}
		do
		{
			const unsigned image = info->image - gltextures;

			water[image >> 5] |= 1u << (image & 31);
			info = info->next;
		}
		while (info && info != mod->surfaces[i].texinfo);
	}
	for (int i = 0; i < mod->numsurfaces; i++)
	{
		const msurface_t *surf = &mod->surfaces[i];
		of_walkface_t *face = &walk->faces[i];

		face->world = surf->of_world;
		face->image = surf->of_image;
		if (surf->flags & SURF_PLANEBACK)
		{
			face->kind |= WALK_BACK;
		}
		if (surf->of_texflags & SURF_WARP)
		{
			face->kind |= WALK_WARP;
		}
		if ((surf->of_texflags & (SURF_SKY | SURF_TRANS33 | SURF_TRANS66)) ||
			(surf->flags & SURF_DRAWTURB) || surf->of_image < 0 ||
			(water[surf->of_image >> 5] >> (surf->of_image & 31) & 1))
		{
			face->kind |= WALK_ODD;
		}
	}
	mod->of_walk = walk;
}

/* The list for a row of the PVS, NULL: all clusters */
static void
R_ListVisibleClusters(struct of_walk_s *walk, const byte *vis)
{
	unsigned short *next = walk->next;
	unsigned near = 0xffff;

	next[walk->clusters] = near;
	for (int c = walk->clusters - 8; c >= 0; c -= 8)	/* they fill whole bytes */
	{
		const unsigned bits = vis ? vis[c >> 3] : 255;

		if (!bits)
		{
			next[c] = next[c + 1] = next[c + 2] = next[c + 3] =
				next[c + 4] = next[c + 5] = next[c + 6] = next[c + 7] = near;
			continue;
		}
		for (int i = 7; i >= 0; i--)
		{
			if (bits >> i & 1)
			{
				near = c + i;
			}
			next[c + i] = near;
		}
	}
}

typedef struct
{
	int normal[3], size[3];	/* the normal and its absolute values, * 32768 */
	int dist;		/* * 65536 */
} of_walkside_t;

/* The box of a record against a side of the view, as WALK_SIDE does it. 0: it is
 * outside, 1: on the side, 2: so far inside that the side is done with */
static int __attribute__((noinline))
R_WalkUnsure(const of_walknode_t *node, const cplane_t *side_plane)
{
	const float x0 = (node->middle[0] - node->size[0]) / 2, x1 = (node->middle[0] + node->size[0]) / 2;
	const float y0 = (node->middle[1] - node->size[1]) / 2, y1 = (node->middle[1] + node->size[1]) / 2;
	const float z0 = (node->middle[2] - node->size[2]) / 2, z1 = (node->middle[2] + node->size[2]) / 2;
	const float ax = side_plane->normal[0] * x0, bx = side_plane->normal[0] * x1;
	const float ay = side_plane->normal[1] * y0, by = side_plane->normal[1] * y1;
	const float az = side_plane->normal[2] * z0, bz = side_plane->normal[2] * z1;

	if ((ax > bx ? ax : bx) + (ay > by ? ay : by) + (az > bz ? az : bz) < side_plane->dist)
	{
		return 0;
	}
	return (ax < bx ? ax : bx) + (ay < by ? ay : by) + (az < bz ? az : bz) >=
		side_plane->dist + WALK_MARGIN ? 2 : 1;
}

/* A surface that is not simply drawn with its image and lightmap */
static void __attribute__((noinline))
R_WalkOdd(entity_t *currententity, msurface_t *surf, unsigned inside)
{
	const int texflags = surf->of_texflags;

	if (texflags & SURF_SKY)
	{
		/* just adds to visible sky bounds */
		R_AddSkySurface(surf);
	}
	else if ((texflags & (SURF_TRANS33 | SURF_TRANS66)) && of_blend_order)
	{
		/* R_DrawWorldFarToNear blends it where it comes, R_BlendLater puts it on the chain */
		R_WorldDrawAdd((int)(R_TextureAnimation(currententity, surf->texinfo) - gltextures), surf, inside);
	}
	else if (texflags & (SURF_TRANS33 | SURF_TRANS66))
	{
		/* add to the translucent chain */
		surf->texturechain = r_alpha_surfaces;
		r_alpha_surfaces = surf;
		r_alpha_surfaces->texinfo->image = R_TextureAnimation(currententity, surf->texinfo);
	}
	else
	{
		R_WorldDrawAdd(surf->of_image >= 0 ? surf->of_image :
			(int)(R_TextureAnimation(currententity, surf->texinfo) - gltextures), surf, inside);
	}
}

/* Its lightmap may have to change in this picture. Afterwards most need not be asked again. */
static void __attribute__((noinline))
R_WalkLightmap(of_walkface_t *face, msurface_t *surf)
{
	if (R_LightmapChanges(surf))
	{
		surf->lightmapchain = gl_lms.lightmap_surfaces[surf->lightmaptexturenum];
		gl_lms.lightmap_surfaces[surf->lightmaptexturenum] = surf;
	}
	else if (surf->styles[0] == 255 || (surf->styles[0] == 0 && surf->styles[1] == 255))
	{
		face->kind |= WALK_STILL;
	}
}

/* The dynamic lights at a node (as in R_WalkWorld). Returns those that light its
 * surfaces, children[]: those that reach the near and the far child. */
static unsigned __attribute__((noinline))
R_WalkLights(const of_walknode_t *node, int side, unsigned lights, unsigned children[2])
{
	unsigned rest = lights, back = 0, front = 0, here = 0;

	do
	{
		unsigned bit = rest & -rest;
		const dlight_t *light = &r_newrefdef.dlights[__builtin_ctz(rest)];
		float dist = node->type < 3 ? light->origin[node->type] - node->split.dist :
			DotProduct(light->origin, node->split.plane->normal) - node->split.plane->dist;
		int intensity = light->intensity;

		rest ^= bit;
		if (dist > intensity - DLIGHT_CUTOFF)
		{
			back |= bit;	/* does not reach the back child */
		}
		else if (dist < -intensity + DLIGHT_CUTOFF)
		{
			front |= bit;
		}
		else if ((dist >= 0) == !side || (node->flags & OF_NODE_MIXED))
		{
			here |= bit;
		}
	}
	while (rest);
	children[0] = lights ^ (side ? back : front);
	children[1] = lights ^ (side ? front : back);
	return here;
}

/* One side of the view: 'next' when the box lies outside of it, its bit goes when
 * the box is inside. */
#define WALK_BOX(f) \
	if (planes & (1u << (f))) \
	{ \
		const int middle = m0 * sides[f].normal[0] + m1 * sides[f].normal[1] + \
			m2 * sides[f].normal[2] - sides[f].dist; \
		const int reach = s0 * sides[f].size[0] + s1 * sides[f].size[1] + s2 * sides[f].size[2]; \
		const int out = middle + reach, in = middle - reach - (int)(WALK_MARGIN * 65536); \
		\
		if (__builtin_expect(out < WALK_UNSURE, 0)) \
		{ \
			if (out < -WALK_UNSURE || !R_WalkUnsure(node, &frustum[f])) goto next; \
		} \
		if (in >= -WALK_UNSURE && (in >= WALK_UNSURE || R_WalkUnsure(node, &frustum[f]) == 2)) \
			planes &= ~(1u << (f)); \
	}

/* lit: 0 without dynamic lights */
static inline __attribute__((always_inline)) void
R_WalkTables(struct of_walk_s *walk, const of_walkside_t *sides, entity_t *currententity,
	unsigned lights, const int lit)
{
	/* Nodes whose surfaces and far child are still to come */
	struct
	{
		const of_walknode_t *node;
		byte planes, side, far;
	} later[WALK_DEPTH];
	unsigned here[lit ? WALK_DEPTH : 1], behind[lit ? WALK_DEPTH : 1];	/* and the lights there */
	const float eye[3] = {modelorg[0], modelorg[1], modelorg[2]};
	const of_walknode_t *const nodes = walk->nodes, *node = nodes;
	of_walkface_t *const faces = walk->faces;
	const unsigned short *const next_visible = walk->next;
	const unsigned short *const numbers = r_worldmodel->of_marksurfs;
	msurface_t *const surfaces = r_worldmodel->surfaces;
	of_draw_t *const draws = of_draws;
	const byte mark = walk->mark;
	const qboolean cached = of_draw_cached;
	const qboolean chains = gl_config.multitexture;	/* of the lightmaps that change */
	const unsigned settled = gl_showtris->value != 0 ? WALK_WARP : WALK_WARP | WALK_STILL;
	unsigned planes = 15, count = of_draw_count;
	int depth = 0;

	for (;;)
	{
		if (planes)
		{
			const int m0 = node->middle[0], m1 = node->middle[1], m2 = node->middle[2];
			const int s0 = node->size[0], s1 = node->size[1], s2 = node->size[2];

			WALK_BOX(0)
			WALK_BOX(1)
			WALK_BOX(2)
			WALK_BOX(3)
		}

		const unsigned type = node->type;
		float dot;

		if (type < 3)
		{
			dot = eye[type] - node->split.dist;
		}
		else if (type == WALK_LEAF)
		{
			const byte *areabits = r_newrefdef.areabits;
			const unsigned area = node->low[0];

			/* check for door connected areas */
			if (!areabits || (areabits[area >> 3] & (1 << (area & 7))))
			{
				const unsigned short *number = numbers + node->first;

				for (int c = node->count; c > 0; c--)
				{
					faces[*number++].mark = mark;
				}
			}
			goto next;
		}
		else
		{
			dot = DotProduct(modelorg, node->split.plane->normal) - node->split.plane->dist;
		}

		{
			const unsigned side = !(dot >= 0);
			const unsigned far = next_visible[node->low[side ^ 1]] < node->end[side ^ 1];
			unsigned reach[2];

			if (lit)
			{
				here[depth] = 0;
				reach[0] = reach[1] = 0;
				if (lights)
				{
					here[depth] = R_WalkLights(node, side, lights, reach);
				}
				behind[depth] = reach[1];
				lights = reach[0];
			}
			if (next_visible[node->low[side]] < node->end[side])
			{
				later[depth].node = node;
				later[depth].planes = planes;
				later[depth].side = side;
				later[depth].far = far;
				depth++;
				planes |= (node->flags >> side) & 1 ? 0 : 15;
				node = side ? nodes + node->other : node + 1;
				continue;
			}
			if (far)
			{
				/* nothing seen in front of it: none of its surfaces */
				planes |= (node->flags >> (side ^ 1)) & 1 ? 0 : 15;
				node = side ? node + 1 : nodes + node->other;
				if (lit)
				{
					lights = reach[1];
				}
				continue;
			}
		}

next:
		if (!depth)
		{
			break;
		}
		depth--;
		node = later[depth].node;
		planes = later[depth].planes;

		/* draw stuff */
		{
			const unsigned inside = node->flags & OF_NODE_LOOSE ? 0 : ~planes & 15;
			of_walkface_t *face = faces + node->first;

			for (int c = node->count; c; c--, face++)
			{
				if (face->mark != mark)
				{
					continue;
				}

				const unsigned number = face - faces;
				unsigned kind = face->kind;

				if (lit && here[depth])
				{
					msurface_t *surf = surfaces + number;
					unsigned bits = (node->flags & OF_NODE_MIXED) ?
						R_SurfaceLights(surf, here[depth]) : here[depth];

					if (bits)
					{
						surf->dlightframe = r_framecount;
						surf->dlightbits = bits;
						kind = face->kind &= ~WALK_STILL;
					}
				}

				if (kind & WALK_ODD)
				{
					of_draw_count = count;
					R_WalkOdd(currententity, surfaces + number, inside);
					if (of_draw_count == count)
					{
						continue;	/* sky or translucent */
					}
					count = of_draw_count;
				}
				else
				{
					const unsigned image = face->image;
					const unsigned last = of_draw_chain[image].last;
					of_draw_t *draw = &draws[count++];

					draw->world = cached && face->world ?
						(struct ofgl_world_poly_s *)((uintptr_t)face->world | inside) : NULL;
					draw->surf = number;
					draw->next = 0;
					of_draw_chain[image].last = count;
					if (last)
					{
						draws[last - 1].next = count;
					}
					else
					{
						of_draw_chain[image].first = count;
						of_draw_images[0][image >> 5] |= 1u << (image & 31);
					}
				}

				if (!(kind & settled) && chains)
				{
					R_WalkLightmap(face, surfaces + number);
				}
			}
		}

		/* and down the back side */
		if (!later[depth].far)
		{
			goto next;
		}
		if (lit)
		{
			lights = behind[depth];
		}
		planes |= (node->flags >> (later[depth].side ^ 1)) & 1 ? 0 : 15;
		node = later[depth].side ? node + 1 : nodes + node->other;
	}
	of_draw_count = count;
}

static void __attribute__((noinline))
R_WalkDark(struct of_walk_s *walk, const of_walkside_t *sides, entity_t *currententity)
{
	R_WalkTables(walk, sides, currententity, 0, 0);
}

static void __attribute__((noinline))
R_WalkLit(struct of_walk_s *walk, const of_walkside_t *sides, entity_t *currententity, unsigned lights)
{
	R_WalkTables(walk, sides, currententity, lights, 1);
}

/* The whole walk of a picture. false: this map or view is one for R_WalkWorld */
static qboolean
R_WalkCompact(entity_t *currententity, unsigned lights)
{
	struct of_walk_s *walk = r_worldmodel->of_walk;
	of_walkside_t sides[4];

	if (!of_blendorder)
	{
		of_blendorder = ri.Cvar_Get("of_blendorder", "1", 0);
	}
	of_blend_order = of_blendorder->value != 0;
	if (!walk)
	{
		return false;
	}
	if (!r_cull->value || walk->listed != r_visframecount || R_WorldPlaneMask() < 0)
	{
		goto other;
	}
	for (int f = 0; f < 4; f++)
	{
		if (!(frustum[f].dist >= -WALK_FAR && frustum[f].dist <= WALK_FAR))
		{
			goto other;
		}
		for (int k = 0; k < 3; k++)
		{
			const float n = frustum[f].normal[k] * 32768.0f;

			sides[f].normal[k] = (int)(n < 0 ? n - 0.5f : n + 0.5f);
			sides[f].size[k] = abs(sides[f].normal[k]);
			if (sides[f].size[k] > 32768)
			{
				goto other;
			}
		}
		sides[f].dist = (int)(frustum[f].dist * 65536.0f);
	}

	if (r_newrefdef.lightstyles && r_newrefdef.lightstyles[0].white != walk->white)
	{
		/* the lightmaps with style 0 alone are out of date */
		walk->white = r_newrefdef.lightstyles[0].white;
		for (int i = 0; i < r_worldmodel->numsurfaces; i++)
		{
			walk->faces[i].kind &= ~WALK_STILL;
		}
	}
	if (++walk->mark == 0)
	{
		for (int i = 0; i < r_worldmodel->numsurfaces; i++)
		{
			walk->faces[i].mark = 0;
		}
		walk->mark = 1;
	}

	if (lights)
	{
		R_WalkLit(walk, sides, currententity, lights);
	}
	else
	{
		R_WalkDark(walk, sides, currententity);
	}
	return true;

other:
	/* the lights of R_WalkWorld change lightmaps without a word to these tables */
	walk->white = -1;
	return false;
}
