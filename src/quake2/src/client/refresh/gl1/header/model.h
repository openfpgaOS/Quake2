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
 * Header for the model stuff.
 *
 * =======================================================================
 */

#ifndef REF_MODEL_H
#define REF_MODEL_H

#define VERTEXSIZE 7

/* in memory representation */

typedef struct glpoly_s
{
	struct  glpoly_s *next;
	struct  glpoly_s *chain;
	int numverts;
	int flags; /* for SURF_UNDERWATER (not needed anymore?) */
#ifdef YQ2_OPENFPGA
	struct ofgl_world_poly_s *of_world;
#endif
	float verts[4][VERTEXSIZE]; /* variable sized (xyz s1t1 s2t2) */
} glpoly_t;

#ifdef YQ2_OPENFPGA
typedef struct
{
	int xyz;
	float s, t;
} of_alias_vertex_t;

typedef struct
{
	size_t bytes;
	void *plan; /* the backend's (OFGL_DrawAliasPose) */
	/* The normals of frame f, each once: normals[normal_first[f]] up to
	 * normals[normal_first[f + 1] - 1]. NULL: not listed. */
	unsigned *normal_first;
	byte *normals;
	size_t normal_bytes;
	int numverts, numindices;
	of_alias_vertex_t vertices[]; /* followed by numindices unsigned shorts */
} of_alias_mesh_t;
#endif

#ifdef YQ2_OPENFPGA
/* A world surface of this picture (R_WorldDrawAdd). */
typedef struct
{
	struct ofgl_world_poly_s *world;	/* msurface_t.of_world, tagged for the backend */
	unsigned short surf;	/* number of the surface */
	unsigned short next;	/* place of the next one with this image + 1 */
} of_draw_t;

/* The fields of every drawn surface fill the first cache line, in the order
 * in which the walk through the world reads them. */
typedef struct msurface_s
{
	int flags;
	byte of_texflags;		/* the SURF_ flags of texinfo */
	byte dirty_lightmap;	// lightmap has dynamic lights from previous frame (mtex only)
	short of_image;			/* gltextures[] number, -1: animated, see texinfo */
	struct ofgl_world_poly_s *of_world;	/* set if lit, not flowing and in one piece */
	int dlightframe;
	byte styles[MAXLIGHTMAPS];
	float cached_light[MAXLIGHTMAPS];       /* values currently used in lightmap */
	short lightmaptexturenum;
	mtexinfo_t *texinfo;
	glpoly_t *polys;                /* multiple if warped */
	struct  msurface_s *lightmapchain;
	int dlightbits;
	cplane_t *plane;
	byte *samples;                          /* [numstyles*surfsize] */

	short texturemins[2];
	short extents[2];
	int light_s, light_t;           /* gl lightmap coordinates */
	int dlight_s, dlight_t;         /* gl lightmap coordinates for dynamic lightmaps */
	int firstedge;          /* look up in model->surfedges[], negative numbers */
	int numedges;           /* are backwards edges */
	int lmchain_frame;	// avoids adding this surface twice to the lightmap chain
	int visframe; /* should be drawn when node is crossed */
	struct  msurface_s *texturechain;	/* translucent surfaces only */
} __attribute__((aligned(64))) msurface_t;
#else
typedef struct msurface_s
{
	int visframe; /* should be drawn when node is crossed */

	cplane_t *plane;
	int flags;

	int firstedge;          /* look up in model->surfedges[], negative numbers */
	int numedges;           /* are backwards edges */

	short texturemins[2];
	short extents[2];

	int light_s, light_t;           /* gl lightmap coordinates */
	int dlight_s, dlight_t;         /* gl lightmap coordinates for dynamic lightmaps */

	glpoly_t *polys;                /* multiple if warped */
	struct  msurface_s *texturechain;
	struct  msurface_s *lightmapchain;
	int lmchain_frame;	// avoids adding this surface twice to the lightmap chain

	mtexinfo_t *texinfo;

	/* lighting info */
	int dlightframe;
	int dlightbits;
	qboolean dirty_lightmap;	// lightmap has dynamic lights from previous frame (mtex only)

	int lightmaptexturenum;
	byte styles[MAXLIGHTMAPS];
	float cached_light[MAXLIGHTMAPS];       /* values currently used in lightmap */
	byte *samples;                          /* [numstyles*surfsize] */
} msurface_t;
#endif

/* Whole model */

typedef struct model_s
{
#ifdef YQ2_OPENFPGA
	of_alias_mesh_t *of_alias;
#endif
	char name[MAX_QPATH];

	int registration_sequence;

	modtype_t type;
	int numframes;

	int flags;

	/* volume occupied by the model graphics */
	vec3_t mins, maxs;
	float radius;

	/* solid volume for clipping */
	qboolean clipbox;
	vec3_t clipmins, clipmaxs;

	/* brush model */
	int firstmodelsurface, nummodelsurfaces;
#ifdef YQ2_OPENFPGA
	qboolean of_seethrough;			/* submodel with translucent surfaces */
#endif
	int lightmap; /* only for submodels */

	int numsubmodels;
	struct model_s *submodels;

	int numplanes;
	cplane_t *planes;

	int numleafs; /* number of visible leafs, not counting 0 */
	mleaf_t *leafs;

	int numvertexes;
	mvertex_t *vertexes;

	int numedges;
	medge_t *edges;

	int numnodes;
	int firstnode;
	mnode_t *nodes;

	int numtexinfo;
	mtexinfo_t *texinfo;

	int numsurfaces;
	msurface_t *surfaces;

	int numsurfedges;
	int *surfedges;

	int nummarksurfaces;
	msurface_t **marksurfaces;
#ifdef YQ2_OPENFPGA
	int of_numclusters;				/* rounded up to whole bytes of a PVS row */
	int *of_clusterfirst;			/* cluster c has the leafs */
	unsigned short *of_clusterleafs;	/* [first[c]] to [first[c + 1] - 1] */
	unsigned short *of_marksurfs;	/* marksurfaces as surface numbers */
	unsigned short *of_surfmarks;	/* world: drawn in the picture with this mark */
	of_draw_t *of_draws;			/* world: the surfaces of this picture */
	struct of_walk_s *of_walk;		/* world: tables for the walk, see of_walk.h */
#endif

	dvis_t *vis;

	byte *lightdata;

	/* for alias models and skins */
	image_t *skins[MAX_MD2SKINS];

	int extradatasize;
	void *extradata;

	// submodules
	vec3_t		origin;	// for sounds or lights
} model_t;

void Mod_Init(void);
void Mod_ClearAll(void);
const byte *Mod_ClusterPVS(int cluster, const model_t *model);
#ifdef YQ2_OPENFPGA
int R_WalkBytes(int nodes, int leafs, int surfaces, int clusters);
void R_ListWalk(model_t *mod, int leafs, int clusters);
#endif

void Mod_Modellist_f(void);

void *Hunk_Begin(int maxsize);
void *Hunk_Alloc(int size);
int Hunk_End(void);
void Hunk_Free(void *base);

void Mod_FreeAll(void);
void Mod_Free(model_t *mod);

#endif
