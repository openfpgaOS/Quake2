/* The walks through the world without recursion (R_WalkCompact with its tables,
 * R_WalkWorld for the maps and views it leaves alone; R_MarkLeaves) against the
 * recursion they replace, on random trees: the same surfaces in the same order
 * with the same lights, and a surface that is called inside a side of the view
 * (the tag for the backend) really is. */
#include "../../src/quake2/src/client/refresh/gl1/gl1_surf.c"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

enum { NODES = 3000, LEAFS = NODES + 1, SURFACES = 12000, CLUSTERS = 300, MARKS = 60000, IMAGES = 60, CORNERS = 4 };

image_t gltextures[MAX_GLTEXTURES];
int numgltextures = MAX_GLTEXTURES, r_framecount = 1, r_visframecount, c_visible_textures, c_brush_polys;
int r_viewcluster, r_viewcluster2, r_oldviewcluster = -5, r_oldviewcluster2 = -5;
glconfig_t gl_config;
glstate_t gl_state;
gllightmapstate_t gl_lms;
refdef_t r_newrefdef;
model_t *r_worldmodel;
cplane_t frustum[4];
static cvar_t showtris, cull_cv = {.value = 1}, novis, lockpvs, blendorder;
cvar_t *gl_showtris = &showtris, *r_cull = &cull_cv, *r_novis = &novis, *r_lockpvs = &lockpvs;

static cvar_t *Blendorder(const char *name, const char *value, int flags) { (void)value; (void)flags; assert(!strcmp(name, "of_blendorder")); return &blendorder; }
refimport_t ri = {.Cvar_Get = Blendorder};

void *Hunk_Alloc(int bytes) { void *p = calloc(1, bytes); assert(p); return p; }
void Com_Error(int code, const char *fmt, ...) { (void)code; (void)fmt; abort(); }
int OFGL_WorldPolysEnabled(void) { return 1; }

/* As in gl1_light.c */
unsigned R_SurfaceLights(const msurface_t *surf, unsigned lights)
{
	unsigned bits = 0;
	for (int i = 0; i < 32; i++)
	{
		const dlight_t *light = &r_newrefdef.dlights[i];
		if ((lights & (1u << i)) &&
			((DotProduct(light->origin, surf->plane->normal) - surf->plane->dist >= 0) ==
				!(surf->flags & SURF_PLANEBACK))) bits |= 1u << i;
	}
	return bits;
}

static model_t world;
static msurface_t surfaces[SURFACES];
static mtexinfo_t info[IMAGES];
static cplane_t planes[NODES + SURFACES];
static dnode_t disk[NODES];
static mleaf_t *leafs;
static msurface_t *marksurfaces[MARKS];
static float corner[SURFACES][CORNERS][3];
static int numnodes, numleafs, numsurfaces, nummarks, numplanes;
static int clustered;	/* every leaf that is not solid has a cluster */
static int tidy;	/* leafs show what a map compiler gives them: surfaces above that look to their side */
static int path_side[400];
static byte pvs[2][(LEAFS + 7) / 8 + 4];
static msurface_t *sky[SURFACES];
static int skies;

const byte *Mod_ClusterPVS(int cluster, const model_t *model) { (void)model; return pvs[cluster & 1]; }
void R_AddSkySurface(msurface_t *s) { sky[skies++] = s; }

static uint32_t rng = 1;
static unsigned Random(unsigned n)
{
	rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
	return rng % n;
}
static float Uniform(float lo, float hi) { return lo + (hi - lo) * (float)(Random(1u << 24)) / 16777216.0f; }

/* A tree over the box, as the map compiler and the loader hand it over: whole
 * bounds, cut towards zero. Returns the child number of a dnode_t. */
static int Make(const float lo[3], const float hi[3], int depth, int chain, int *path, int length)
{
	if (!depth || numnodes == NODES || (!chain && depth < 9 && Random(7) == 0))
	{
		mleaf_t *leaf = &leafs[numleafs];

		leaf->contents = Random(6) ? 0 : CONTENTS_SOLID;
		leaf->area = Random(16);
		for (int k = 0; k < 3; k++) { leaf->minmaxs[k] = (short)lo[k]; leaf->minmaxs[k + 3] = (short)hi[k]; }
		leaf->firstmarksurface = marksurfaces + nummarks;
		for (int n = Random(14); n && nummarks < MARKS && numsurfaces && tidy && leaf->contents != CONTENTS_SOLID && length; n--)
		{
			const int above = length - 1 - Random(length < 8 ? length : 8);
			const dnode_t *node = &disk[path[above]];
			if (!node->numfaces) continue;
			msurface_t *s = &surfaces[node->firstface + Random(node->numfaces)];
			if (((s->flags & SURF_PLANEBACK) != 0) != path_side[above]) continue;
			marksurfaces[nummarks++] = s;
			leaf->nummarksurfaces++;
		}
		for (int n = Random(14); n && nummarks < MARKS && numsurfaces && !tidy; n--)
		{
			/* mostly the surfaces of the nodes above, as in a map */
			const dnode_t *node = &disk[length && Random(5) ? path[length - 1 - Random(length < 8 ? length : 8)] : (int)Random(numnodes)];
			if (!node->numfaces) continue;
			marksurfaces[nummarks++] = &surfaces[node->firstface + Random(node->numfaces)];
			leaf->nummarksurfaces++;
		}
		return -1 - numleafs++;
	}

	const int number = numnodes++;
	dnode_t *node = &disk[number];
	cplane_t *plane = &planes[number];
	float point[3][3], box[2][2][3];

	for (int i = 0; i < 3; i++) for (int k = 0; k < 3; k++) point[i][k] = Uniform(lo[k], hi[k]);
	for (int c = 0; c < 2; c++) { memcpy(box[c][0], lo, sizeof(box[c][0])); memcpy(box[c][1], hi, sizeof(box[c][1])); }
	node->planenum = number;
	node->firstface = numsurfaces;
	plane->type = Random(10) < 7 ? (int)Random(3) : 3;
	if (plane->type < 3)
	{
		int a = plane->type;
		VectorClear(plane->normal);
		plane->normal[a] = 1;
		plane->dist = Random(3) ? floorf(point[0][a]) : point[0][a];
		if (plane->dist < lo[a]) plane->dist = lo[a];
		box[0][0][a] = box[1][1][a] = plane->dist;
	}
	else
	{
		vec3_t u, v;
		VectorSubtract(point[1], point[0], u); VectorSubtract(point[2], point[0], v);
		CrossProduct(u, v, plane->normal);
		if (VectorNormalize(plane->normal) == 0) { plane->normal[0] = 1; }
		plane->dist = DotProduct(point[0], plane->normal);
	}
	for (int n = Random(20) ? Random(5) : Random(30); n && numsurfaces < SURFACES; n--)
	{
		msurface_t *s = &surfaces[numsurfaces];
		float (*c)[3] = corner[numsurfaces++];

		s->plane = plane;
		if (Random(40) == 0)
		{
			/* on another plane: close by, or turned round */
			s->plane = &planes[numplanes++];
			*s->plane = *plane;
			if (Random(2)) { VectorNegate(plane->normal, s->plane->normal); s->plane->dist = -plane->dist; s->plane->type = 3; }
			else s->plane->dist += Uniform(-3, 3);
		}
		s->flags = (Random(2) ? SURF_PLANEBACK : 0) | (Random(9) ? 0 : SURF_DRAWTURB);
		s->of_texflags = Random(12) == 0 ? SURF_SKY : Random(12) == 0 ? SURF_TRANS33 : Random(12) == 0 ? SURF_WARP : 0;
		s->texinfo = &info[Random(IMAGES)];
		s->of_image = Random(9) ? (short)(s->texinfo->image - gltextures) : -1;
		s->of_world = (void *)(uintptr_t)(16 + 16 * (s - surfaces));
		s->styles[0] = Random(4) ? 255 : Random(8);
		s->styles[1] = 255;
		s->lightmaptexturenum = 1 + Random(MAX_LIGHTMAPS - 1);
		for (int i = 0; i < CORNERS; i++)
		{
			if (plane->type < 3)
			{
				for (int k = 0; k < 3; k++) c[i][k] = Uniform(lo[k], hi[k]);
				c[i][plane->type] = plane->dist;
			}
			else
			{
				/* in the triangle of the three points */
				float a = Uniform(0, 1), b = Uniform(0, 1 - a);
				for (int k = 0; k < 3; k++) c[i][k] = point[0][k] * a + point[1][k] * b + point[2][k] * (1 - a - b);
			}
		}
		if (Random(50) == 0) c[0][Random(3)] += Uniform(-60, 60);	/* leaves the bounds */
	}
	node->numfaces = numsurfaces - node->firstface;
	for (int k = 0; k < 3; k++) { node->mins[k] = (short)lo[k]; node->maxs[k] = (short)hi[k]; }
	for (int c = 0; c < 2; c++)
	{
		int a = Random(3);
		if (Random(4) == 0) box[c][0][a] += Uniform(0, 1) * (box[c][1][a] - box[c][0][a]) * 0.3f;
		if (Random(25) == 0) box[c][1][a] += Uniform(0, 90);	/* some maps have such children */
	}
	path[length] = number;
	int side = Random(2);
	for (int i = 0; i < 2; i++, side ^= 1)
	{
		path_side[length] = side;
		disk[number].children[side] = Make(box[side][0], box[side][1],
			chain && i ? 0 : depth - 1, chain, path, length + 1);
	}
	return number;
}

static void Load(int kind)
{
	static int path[400];
	const float lo[3] = {-4000, -4000, -2000}, hi[3] = {4000, 4000, 2000};
	lump_t lump = {.fileofs = 0};

	free(world.of_clusterfirst); free(world.of_clusterleafs);
	free(world.nodes); free(leafs);
	memset(surfaces, 0, sizeof(surfaces));
	leafs = aligned_alloc(64, sizeof(mleaf_t) * LEAFS); assert(leafs);
	memset(leafs, 0, sizeof(mleaf_t) * LEAFS);
	numnodes = numleafs = numsurfaces = nummarks = 0; numplanes = NODES;
	assert(Make(lo, hi, kind == 2 ? 170 : kind ? 40 : 12, kind == 2, path, 0) == 0);
	if (tidy && Random(2) && numnodes < NODES && numleafs + 2 <= LEAFS && nummarks + 2 <= MARKS && numsurfaces)
	{
		/* the tree of a door: not below the root, and its leafs show anything */
		dnode_t *node = &disk[numnodes];
		planes[numnodes] = planes[0];
		*node = disk[0];
		node->planenum = numnodes++;
		for (int side = 0; side < 2; side++)
		{
			mleaf_t *leaf = &leafs[numleafs];
			leaf->firstmarksurface = marksurfaces + nummarks;
			leaf->nummarksurfaces = 1;
			marksurfaces[nummarks++] = &surfaces[Random(numsurfaces)];
			node->children[side] = -1 - numleafs++;
		}
	}
	/* never more clusters than leafs */
	for (int i = 0; i < numleafs; i++)
		leafs[i].cluster = leafs[i].contents == CONTENTS_SOLID || (!clustered && Random(30) == 0) ? -1 :
			(int)Random(numleafs < CLUSTERS ? numleafs : CLUSTERS);
	lump.filelen = numnodes * sizeof(dnode_t);
	/* the production loader: children, bounds, containment, parents */
	Mod_LoadNodes("test", planes, numplanes, leafs, numleafs, &world.nodes, &world.numnodes, (const byte *)disk, &lump);
	/* The rest of Mod_LoadBrushModel for these fields */
	for (int i = 0; i < world.numnodes; i++)
	{
		mnode_t *node = &world.nodes[i];
		for (int k = 0; k < node->numsurfaces; k++)
		{
			const int s = node->firstsurface + k;
			if (surfaces[s].plane != node->plane) node->clip_children |= OF_NODE_MIXED;
			for (int v = 0; v < CORNERS * 3; v++)
				if (!(corner[s][v / 3][v % 3] >= node->minmaxs[v % 3] - 1.0f && corner[s][v / 3][v % 3] <= node->minmaxs[v % 3 + 3] + 1.0f))
					node->clip_children |= OF_NODE_LOOSE;
		}
	}
	world.leafs = leafs; world.numleafs = numleafs;
	world.surfaces = surfaces; world.numsurfaces = numsurfaces;
	world.marksurfaces = marksurfaces; world.nummarksurfaces = nummarks;
	world.vis = (dvis_t *)&world;	/* not NULL */
	free(world.of_marksurfs); free(world.of_surfmarks); free(world.of_draws);
	world.of_marksurfs = calloc(nummarks + 1, sizeof(short));
	world.of_surfmarks = calloc(numsurfaces + 1, sizeof(short));
	world.of_draws = calloc(numsurfaces + 1, sizeof(of_draw_t));
	for (int i = 0; i < nummarks; i++) world.of_marksurfs[i] = marksurfaces[i] - surfaces;
	/* Mod_ListClusterLeafs */
	world.of_numclusters = ((numleafs < CLUSTERS ? numleafs : CLUSTERS) + 7) & ~7;
	world.of_clusterfirst = calloc(world.of_numclusters + 1, sizeof(int));
	world.of_clusterleafs = calloc(numleafs, sizeof(short));
	int n = 0;
	for (int c = 0; c < world.of_numclusters; c++)
	{
		world.of_clusterfirst[c] = n;
		for (int i = 0; i < numleafs; i++) if (leafs[i].cluster == c) world.of_clusterleafs[n++] = i;
	}
	world.of_clusterfirst[world.of_numclusters] = n;
	if (world.of_walk) { free(world.of_walk); }
	int open = 0;
	for (int i = 0; i < numleafs; i++) open += leafs[i].contents != CONTENTS_SOLID;
	R_ListWalk(&world, open, world.of_numclusters);
}

/* ---- the original ---- */
static byte ref_visible_node[NODES], ref_visible_leaf[LEAFS];
static int ref_mark[SURFACES], ref_bits[SURFACES];
static msurface_t *ref_drawn[SURFACES], *ref_sky[SURFACES], *ref_alpha[SURFACES];
static int ref_blended, ref_draws, ref_skies, ref_alphas, deepest;

static void Visible(const mnode_t *node)
{
	for (; node; node = node->parent)
	{
		if (node->contents == CONTENTS_NODE) ref_visible_node[node - world.nodes] = 1;
		else ref_visible_leaf[(const mleaf_t *)node - leafs] = 1;
	}
}
static void MarkSurfaceLights(dlight_t *light, int bit, mnode_t *node, int lightframecount)
{
	(void)lightframecount;
	for (int i = 0; i < node->numsurfaces; i++)
	{
		const msurface_t *s = &surfaces[node->firstsurface + i];
		float dist = DotProduct(light->origin, s->plane->normal) - s->plane->dist;
		if ((s->flags & SURF_PLANEBACK) == (dist >= 0 ? 0 : SURF_PLANEBACK)) ref_bits[s - surfaces] |= bit;
	}
}
static void Recursion(mnode_t *node, int depth)
{
	int side;
	float dot;

	if (depth > deepest) deepest = depth;
	if (node->contents == CONTENTS_SOLID) return;
	if (node->contents == CONTENTS_NODE ? !ref_visible_node[node - world.nodes] : !ref_visible_leaf[(mleaf_t *)node - leafs]) return;
	if (r_cull->value && R_CullBox(node->minmaxs, node->minmaxs + 3, frustum)) return;
	if (node->contents != CONTENTS_NODE)
	{
		mleaf_t *leaf = (mleaf_t *)node;
		if (!R_AreaVisible(r_newrefdef.areabits, leaf)) return;
		for (unsigned i = 0; i < leaf->nummarksurfaces; i++) ref_mark[leaf->firstmarksurface[i] - surfaces] = r_framecount;
		return;
	}
	switch (node->plane->type)
	{
		case PLANE_X: dot = modelorg[0] - node->plane->dist; break;
		case PLANE_Y: dot = modelorg[1] - node->plane->dist; break;
		case PLANE_Z: dot = modelorg[2] - node->plane->dist; break;
		default: dot = DotProduct(modelorg, node->plane->normal) - node->plane->dist; break;
	}
	side = !(dot >= 0);
	Recursion(node->children[side], depth + 1);
	for (int i = 0; i < node->numsurfaces; i++)
	{
		msurface_t *s = &surfaces[node->firstsurface + i];
		if (ref_mark[s - surfaces] != r_framecount) continue;
		if ((s->flags & SURF_PLANEBACK) != (side ? SURF_PLANEBACK : 0)) continue;
		if (s->of_texflags & SURF_SKY) ref_sky[ref_skies++] = s;
		else if ((s->of_texflags & (SURF_TRANS33 | SURF_TRANS66)) && !ref_blended) ref_alpha[ref_alphas++] = s;
		else ref_drawn[ref_draws++] = s;
	}
	Recursion(node->children[!side], depth + 1);
}

int main(void)
{
	static dlight_t dlights[MAX_DLIGHTS];
	static lightstyle_t styles[MAX_LIGHTSTYLES];
	static byte areabits[2];
	unsigned total = 0, tagged[4] = {0}, untagged = 0, lit = 0, chained = 0, longest = 0, unknown = 0;
	unsigned compact = 0, compact_total = 0, compact_lit = 0, compact_all = 0, trees = 0, still = 0;

	r_worldmodel = &world;
	r_newrefdef.lightstyles = styles;
	r_newrefdef.dlights = dlights;
	for (int i = 0; i < IMAGES; i++) { gltextures[i].registration_sequence = 1; info[i].image = &gltextures[i]; }
	for (int tree = 0; tree < 120; tree++)
	{
		tidy = tree >= 30;
		clustered = tree & 1;
		Load(tree % 3);
		/* without the right order of the leafs' surfaces it must stay away */
		assert(tidy || !world.of_walk || nummarks < 20);
		trees += world.of_walk != NULL;
		if (tree % 5 == 1) { r_visframecount = 0; of_surfmark = 65520; }
		for (int frame = 0; frame < 60; frame++)
		{
			vec3_t angles = {Uniform(-90, 90), Uniform(0, 360), Random(4) ? 0 : Uniform(-30, 30)}, vpn, vright, vup;
			const float fov_x = Random(4) ? 90 : Uniform(20, 150), fov_y = Random(4) ? 73.74f : Uniform(20, 130);
			const float tx = tanf(fov_x * (float)M_PI / 360), ty = tanf(fov_y * (float)M_PI / 360);

			/* the short marks wrap and meet those of the first pictures again */
			if (tree % 5 == 1 && frame == 30) r_visframecount = 65532;
			r_framecount++;
			for (int k = 0; k < 3; k++) r_newrefdef.vieworg[k] = Uniform(k == 2 ? -2000 : -4000, k == 2 ? 2000 : 4000);
			if (Random(5) == 0) r_newrefdef.vieworg[Random(3)] = planes[Random(numnodes)].dist;
			VectorCopy(r_newrefdef.vieworg, modelorg);
			AngleVectors(angles, vpn, vright, vup);
			R_SetFrustum(vup, vpn, vright, modelorg, fov_x, fov_y, frustum);
			if (Random(2))
			{
				/* a side of the view close to the corner of some bounds */
				const mnode_t *node = &world.nodes[Random(numnodes)];
				const cplane_t *f = &frustum[Random(4)];
				float corner_dist = 0;
				for (int k = 0; k < 3; k++) corner_dist += f->normal[k] * node->minmaxs[f->normal[k] < 0 ? k + 3 : k];
				VectorMA(modelorg, corner_dist - f->dist - Uniform(-0.5f, 2.5f), f->normal, modelorg);
				VectorCopy(modelorg, r_newrefdef.vieworg);
				R_SetFrustum(vup, vpn, vright, modelorg, fov_x, fov_y, frustum);
			}
			if (Random(30) == 0) { frustum[Random(4)].signbits ^= 1; }	/* unexpected: every node is tested */
			unknown += R_WorldPlaneMask() < 0;
			cull_cv.value = Random(15) != 0;
			blendorder.value = frame & 1;
			/* few visible leafs there: old marks last until the short ones meet them */
			const int sparse = tree % 5 == 1;
			novis.value = !sparse && Random(15) == 0;
			gl_config.multitexture = Random(5) != 0;
			showtris.value = Random(25) == 0;
			for (int i = 0; i < 2; i++) areabits[i] = Random(256) | Random(256);
			r_newrefdef.areabits = Random(3) ? areabits : NULL;
			if (Random(3) == 0) for (int i = 0; i < 8; i++) styles[i].white = Random(3);
			r_newrefdef.num_dlights = Random(3) ? (int)Random(9) : (int)Random(33);
			for (int i = 0; i < r_newrefdef.num_dlights; i++)
			{
				for (int k = 0; k < 3; k++) dlights[i].origin[k] = Uniform(-3000, 3000);
				if (Random(9) == 0) dlights[i].origin[Random(3)] = planes[Random(numnodes)].dist;
				dlights[i].intensity = Uniform(100, 900);
			}

			/* which leafs the view cluster sees */
			if (frame % 3 == 0)
			{
				for (unsigned i = 0; i < sizeof(pvs[0]); i++) for (int p = 0; p < 2; p++) pvs[p][i] = sparse ? (Random(9) ? 0 : 1 << Random(8)) : Random(3) ? Random(256) : 0;
				r_oldviewcluster = -5;
			}
			r_viewcluster = sparse || Random(40) ? 0 : -1;
			r_viewcluster2 = Random(4) ? r_viewcluster : 1;
			{
				const int everything = novis.value || r_viewcluster == -1;
				const int same = r_oldviewcluster == r_viewcluster && r_oldviewcluster2 == r_viewcluster2 && !novis.value && r_viewcluster != -1;
				if (!same)
				{
					memset(ref_visible_node, everything, sizeof(ref_visible_node));
					memset(ref_visible_leaf, everything, sizeof(ref_visible_leaf));
					for (int i = 0; i < numleafs && !everything; i++)
					{
						const int c = leafs[i].cluster;
						if (c >= 0 && (((r_viewcluster2 != r_viewcluster ? pvs[0][c >> 3] | pvs[1][c >> 3] : pvs[0][c >> 3]) >> (c & 7)) & 1))
							Visible((mnode_t *)&leafs[i]);
					}
				}
			}
			R_MarkLeaves();
			const int listed = world.of_walk && world.of_walk->listed == r_visframecount;
			for (int i = 0; i < numleafs && listed; i++)
			{
				const int c = leafs[i].cluster;
				if (c >= 0) assert((world.of_walk->next[c] == c) == ref_visible_leaf[i]);
				else assert(of_all_visible || !ref_visible_leaf[i]);
			}
			for (int c = 0; c < world.of_numclusters && listed; c++)
				assert(world.of_walk->next[c] == c || world.of_walk->next[c] == world.of_walk->next[c + 1]);

			/* the walk, as R_DrawWorld starts it */
			entity_t ent;
			memset(&ent, 0, sizeof(ent));
			memset(gl_lms.lightmap_surfaces, 0, sizeof(gl_lms.lightmap_surfaces));
			skies = 0; r_alpha_surfaces = NULL;
			if (++of_surfmark == 0) { memset(world.of_surfmarks, 0, numsurfaces * sizeof(short)); of_surfmark = 1; }
			const unsigned all_lights = r_newrefdef.num_dlights >= 32 ? ~0u : (1u << r_newrefdef.num_dlights) - 1;
			R_WorldDrawBegin();
			const int done = R_WalkCompact(&ent, all_lights);
			if (!done)
			{
				if (of_nodes_marked != r_visframecount) R_MarkNodes();
				for (int i = 0; i < world.numnodes; i++) assert((world.nodes[i].visframe == r_visframecount) == ref_visible_node[i]);
				for (int i = 0; i < numleafs; i++) assert((leafs[i].visframe == r_visframecount) == ref_visible_leaf[i]);
				R_WalkWorld(&ent, world.nodes, R_WorldPlaneMask(), all_lights);
			}
			compact += done;
			compact_all += done && of_all_visible;

			ref_draws = ref_skies = ref_alphas = 0;
			/* R_WalkCompact lists the translucent surfaces with the others, if asked to; R_WalkWorld never does */
			ref_blended = done && blendorder.value != 0;
			memset(ref_bits, 0, sizeof(ref_bits));
			for (int i = 0; i < r_newrefdef.num_dlights; i++)
				R_MarkLights(&dlights[i], (int)(1u << i), world.nodes, r_framecount, MarkSurfaceLights);
			Recursion(world.nodes, 0);

			assert((int)of_draw_count == ref_draws && skies == ref_skies);
			assert(!memcmp(sky, ref_sky, skies * sizeof(sky[0])));
			const msurface_t *a = r_alpha_surfaces;
			for (int i = ref_alphas - 1; i >= 0; i--, a = a->texturechain) assert(a == ref_alpha[i]);
			assert(!a);
			for (int i = 0; i < ref_draws; i++)
			{
				const msurface_t *s = ref_drawn[i];
				const int n = s - surfaces;
				const unsigned tag = (uintptr_t)of_draws[i].world & 15;

				assert(of_draws[i].surf == n);
				assert((uintptr_t)of_draws[i].world - tag == (of_draw_cached ? (uintptr_t)s->of_world : 0));
				assert((s->dlightframe == r_framecount ? s->dlightbits : 0) == ref_bits[n]);
				lit += ref_bits[n] != 0;
				untagged += !tag;
				for (int c = 0; c < CORNERS && tag; c++)
				{
					/* left, right, bottom and top as the backend names them */
					vec3_t d;
					VectorSubtract(corner[n][c], modelorg, d);
					const float z = DotProduct(d, vpn), x = DotProduct(d, vright), y = DotProduct(d, vup);
					assert(!(tag & 1) || x > -tx * z);
					assert(!(tag & 2) || x < tx * z);
					assert(!(tag & 4) || y > -ty * z);
					assert(!(tag & 8) || y < ty * z);
				}
				for (int f = 0; f < 4; f++) tagged[f] += (tag >> f) & 1;
			}
			for (int i = 0; i < ref_skies; i++) assert((ref_sky[i]->dlightframe == r_framecount ? ref_sky[i]->dlightbits : 0) == ref_bits[ref_sky[i] - surfaces]);
			/* the lightmaps that change, each chain from its last surface */
			static msurface_t *chain[MAX_LIGHTMAPS + 1];
			memcpy(chain, gl_lms.lightmap_surfaces, sizeof(gl_lms.lightmap_surfaces) < sizeof(chain) ? sizeof(gl_lms.lightmap_surfaces) : sizeof(chain));
			for (int i = ref_draws - 1; i >= 0; i--)
			{
				msurface_t *s = ref_drawn[i];
				if (!gl_config.multitexture || (s->of_texflags & SURF_WARP) || !R_LightmapChanges(s)) continue;
				assert(chain[s->lightmaptexturenum] == s);
				chain[s->lightmaptexturenum] = s->lightmapchain;
				chained++;
			}
			for (int i = 0; i < MAX_LIGHTMAPS; i++) assert(!chain[i]);
			/* most of the lightmaps are brought up to date (R_RegenAllLightmaps) */
			for (int i = 0; i < ref_draws; i++)
			{
				msurface_t *s = ref_drawn[i];
				if (Random(20) == 0) continue;
				for (int k = 0; k < MAXLIGHTMAPS && s->styles[k] != 255; k++) s->cached_light[k] = styles[s->styles[k]].white;
				s->dirty_lightmap = s->dlightframe == r_framecount;
			}
			if (done)
			{
				compact_total += ref_draws;
				for (int i = 0; i < ref_draws; i++) compact_lit += ref_bits[ref_drawn[i] - surfaces] != 0;
				for (int i = 0; i < numsurfaces; i++) still += (world.of_walk->faces[i].kind & WALK_STILL) != 0;
			}
			total += ref_draws;
			if ((unsigned)ref_draws > longest) longest = ref_draws;
		}
	}
	printf("tables for %u trees, %u views (%u without a PVS), %u surfaces, %u lit, %u times a lightmap was known to be up to date\n",
		trees, compact, compact_all, compact_total, compact_lit, still);
	assert(total > 100000 && deepest > 100 && lit > 1000 && chained > 1000 && unknown > 20);
	assert(trees > 40 && compact > 2000 && compact_all > 20 && compact_total > 50000 && compact_lit > 1000 && still > 10000);
	for (int f = 0; f < 4; f++) assert(tagged[f] > total / 50);
	printf("PASS: %u surfaces in the order of the recursion (up to %u in a picture, %d levels, %u lit), "
		"inside the left/right/lower/upper side: %u/%u/%u/%u\n", total, longest, deepest, lit,
		tagged[0], tagged[1], tagged[2], tagged[3]);
	(void)untagged;
	return 0;
}
