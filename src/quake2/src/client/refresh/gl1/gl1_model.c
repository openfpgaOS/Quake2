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
 * Model loading and caching. Includes the .bsp file format
 *
 * =======================================================================
 */

#include "header/local.h"

#define MAX_MOD_KNOWN 512

int modfilelen;
YQ2_ALIGNAS_TYPE(int) byte mod_novis[MAX_MAP_LEAFS / 8];
static model_t mod_known[MAX_MOD_KNOWN];
static int mod_numknown;
static int mod_max = 0;
int registration_sequence;

static void Mod_LoadBrushModel(model_t *mod, void *buffer, int modfilelen);
void LM_BuildPolygonFromSurface(model_t *currentmodel, msurface_t *fa);
void LM_CreateSurfaceLightmap(msurface_t *surf);
void LM_EndBuildingLightmaps(void);
void LM_BeginBuildingLightmaps(model_t *m);

//===============================================================================

static qboolean
Mod_HasFreeSpace(void)
{
	int		i, used;
	model_t	*mod;

	used = 0;

	for (i=0, mod=mod_known ; i < mod_numknown ; i++, mod++)
	{
		if (!mod->name[0])
			continue;
		if (mod->registration_sequence == registration_sequence)
		{
			used ++;
		}
	}

	if (mod_max < used)
	{
		mod_max = used;
	}

	// should same size of free slots as currently used
	return (mod_numknown + mod_max) < MAX_MOD_KNOWN;
}

const byte *
Mod_ClusterPVS(int cluster, const model_t *model)
{
	if ((cluster == -1) || !model->vis)
	{
		return mod_novis;
	}

	return Mod_DecompressVis((byte *)model->vis +
			model->vis->bitofs[cluster][DVIS_PVS],
			(model->vis->numclusters + 7) >> 3);
}

void
Mod_Modellist_f(void)
{
	int i, total, used;
	model_t *mod;
	qboolean freeup;

	total = 0;
	used = 0;
	Com_Printf("Loaded models:\n");

	for (i = 0, mod = mod_known; i < mod_numknown; i++, mod++)
	{
		char *in_use = "";

		if (mod->registration_sequence == registration_sequence)
		{
			in_use = "*";
			used ++;
		}

		if (!mod->name[0])
		{
			continue;
		}

		Com_Printf("%8i : %s %s\n",
			mod->extradatasize, mod->name, in_use);
		total += mod->extradatasize;
	}

	Com_Printf("Total resident: %i\n", total);
	// update statistics
	freeup = Mod_HasFreeSpace();
	Com_Printf("Used %d of %d models%s.\n", used, mod_max, freeup ? ", has free space" : "");
}

void
Mod_Init(void)
{
	mod_max = 0;
	memset(mod_novis, 0xff, sizeof(mod_novis));
}

/*
 * Loads in a model for the given name
 */
static model_t *
Mod_ForName(const char *name, model_t *parent_model, qboolean crash)
{
	model_t *mod;
	void *buf;
	int i;

	if (!name[0])
	{
		Com_Error(ERR_DROP, "%s: NULL name", __func__);
	}

	/* inline models are grabbed only from worldmodel */
	if (name[0] == '*' && parent_model)
	{
		i = (int)strtol(name + 1, (char **)NULL, 10);

		if (i < 1 || i >= parent_model->numsubmodels)
		{
			Com_Error(ERR_DROP, "%s: bad inline model number",
					__func__);
		}

		return &parent_model->submodels[i];
	}

	/* search the currently loaded models */
	for (i = 0, mod = mod_known; i < mod_numknown; i++, mod++)
	{
		if (!mod->name[0])
		{
			continue;
		}

		if (!strcmp(mod->name, name))
		{
			return mod;
		}
	}

	/* find a free model slot spot */
	for (i = 0, mod = mod_known; i < mod_numknown; i++, mod++)
	{
		if (!mod->name[0])
		{
			break; /* free spot */
		}
	}

	if (i == mod_numknown)
	{
		if (mod_numknown == MAX_MOD_KNOWN)
		{
			Com_Error(ERR_DROP, "%s: mod_numknown == MAX_MOD_KNOWN", __func__);
		}

		mod_numknown++;
	}

	strcpy(mod->name, name);

	/* load the file */
	modfilelen = ri.FS_LoadFile(mod->name, (void **)&buf);

	if (!buf)
	{
		if (crash)
		{
			Com_Error(ERR_DROP, "%s: %s not found",
					__func__, mod->name);
		}

		memset(mod->name, 0, sizeof(mod->name));
		return NULL;
	}

	/* call the apropriate loader */
	switch (LittleLong(*(unsigned *)buf))
	{
		case IDALIASHEADER:
			{
				mod->extradata = Mod_LoadMD2(mod->name, buf, modfilelen,
					mod->mins, mod->maxs,
					(struct image_s **)mod->skins, (findimage_t)R_FindImage,
					&(mod->type));
				if (!mod->extradata)
				{
					Com_Error(ERR_DROP, "%s: Failed to load %s",
						__func__, mod->name);
				}
#ifdef YQ2_OPENFPGA
				mod->of_alias = R_BuildAliasMesh(mod->extradata);
				if (mod->of_alias)
				{
					of_alias_mesh_t *mesh = mod->of_alias;
					OFGL_PrepareAliasPlan(&mesh->plan, mesh->vertices, mesh->numverts,
						(const unsigned short *)(mesh->vertices + mesh->numverts),
						mesh->numindices, strstr(mod->name, "/v_") != NULL);
				}
#endif
			};
			break;

		case IDSPRITEHEADER:
			{
				mod->extradata = Mod_LoadSP2(mod->name, buf, modfilelen,
					(struct image_s **)mod->skins, (findimage_t)R_FindImage,
					&(mod->type));
				if (!mod->extradata)
				{
					Com_Error(ERR_DROP, "%s: Failed to load %s",
						__func__, mod->name);
				}
			}
			break;

		case IDBSPHEADER:
			Mod_LoadBrushModel(mod, buf, modfilelen);
			break;

		default:
			Com_Error(ERR_DROP, "%s: unknown fileid for %s",
					__func__, mod->name);
			break;
	}

	mod->extradatasize = Hunk_End();
	ri.FS_FreeFile(buf);
	return mod;
}

static void
Mod_LoadSubmodels (model_t *loadmodel, byte *mod_base, lump_t *l)
{
	dmodel_t *in;
	model_t	*out;
	int i, j, count;

	in = (void *)(mod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: funny lump size in %s",
				__func__, loadmodel->name);
	}

	count = l->filelen / sizeof(*in);
	out = Hunk_Alloc(count * sizeof(*out));

	loadmodel->submodels = out;
	loadmodel->numsubmodels = count;

	for (i = 0; i < count; i++, in++, out++)
	{
		if (i == 0)
		{
			/* copy parent as template for first model */
			memcpy(out, loadmodel, sizeof(*out));
		}
		else
		{
			/* copy first as template for model */
			memmove(out, loadmodel->submodels, sizeof(*out));
		}

		Com_sprintf (out->name, sizeof(out->name), "*%d", i);

		for (j = 0; j < 3; j++)
		{
			/* spread the mins / maxs by a pixel */
			out->mins[j] = LittleFloat(in->mins[j]) - 1;
			out->maxs[j] = LittleFloat(in->maxs[j]) + 1;
			out->origin[j] = LittleFloat(in->origin[j]);
		}

		out->radius = Mod_RadiusFromBounds(out->mins, out->maxs);
		out->firstnode = LittleLong (in->headnode);
		out->firstmodelsurface = LittleLong (in->firstface);
		out->nummodelsurfaces = LittleLong (in->numfaces);
#ifdef YQ2_OPENFPGA
		out->of_seethrough = false;
		for (j = 0; j < out->nummodelsurfaces && out->firstmodelsurface + j < loadmodel->numsurfaces; j++)
		{
			if (loadmodel->surfaces[out->firstmodelsurface + j].texinfo->flags & (SURF_TRANS33 | SURF_TRANS66))
			{
				out->of_seethrough = true;
			}
		}
#endif
		// visleafs
		out->numleafs = 0;
		//  check limits
		if (out->firstnode >= loadmodel->numnodes)
		{
			Com_Error(ERR_DROP, "%s: Inline model %i has bad firstnode",
					__func__, i);
		}
	}
}

/*
 * Fills in s->texturemins[] and s->extents[]
 */
static void
Mod_CalcSurfaceExtents(model_t *loadmodel, msurface_t *s)
{
	float mins[2], maxs[2], val;
	int i, j, e;
	mvertex_t *v;
	mtexinfo_t *tex;
	int bmins[2], bmaxs[2];

	mins[0] = mins[1] = 999999;
	maxs[0] = maxs[1] = -99999;

	tex = s->texinfo;

	for (i = 0; i < s->numedges; i++)
	{
		e = loadmodel->surfedges[s->firstedge + i];

		if (e >= 0)
		{
			v = &loadmodel->vertexes[loadmodel->edges[e].v[0]];
		}
		else
		{
			v = &loadmodel->vertexes[loadmodel->edges[-e].v[1]];
		}

		for (j = 0; j < 2; j++)
		{
			val = v->position[0] * tex->vecs[j][0] +
				  v->position[1] * tex->vecs[j][1] +
				  v->position[2] * tex->vecs[j][2] +
				  tex->vecs[j][3];

			if (val < mins[j])
			{
				mins[j] = val;
			}

			if (val > maxs[j])
			{
				maxs[j] = val;
			}
		}
	}

	for (i = 0; i < 2; i++)
	{
		bmins[i] = floor(mins[i] / 16);
		bmaxs[i] = ceil(maxs[i] / 16);

		s->texturemins[i] = bmins[i] * 16;
		s->extents[i] = (bmaxs[i] - bmins[i]) * 16;
	}
}

static int
calcWarpPolySize(const byte *mod_base, const dheader_t *header, const dface_t *face)
{
	const lump_t *vl = &header->lumps[LUMP_VERTEXES];
	const lump_t *el = &header->lumps[LUMP_EDGES];
	const lump_t *sl = &header->lumps[LUMP_SURFEDGES];
	const dvertex_t *vertexes = (const void *)(mod_base + vl->fileofs);
	const dedge_t *edges = (const void *)(mod_base + el->fileofs);
	const int *surfedges = (const void *)(mod_base + sl->fileofs);
	int numverts = LittleShort(face->numedges);
	int firstedge = LittleLong(face->firstedge);
	vec3_t verts[64]; /* includes the closing vertex written by subdivision */

	if (numverts < 3 || numverts > 60 || firstedge < 0 ||
		firstedge > sl->filelen / (int)sizeof(int) - numverts)
	{
		Com_Error(ERR_DROP, "%s: invalid warp face edges", __func__);
	}
	for (int i = 0; i < numverts; i++)
	{
		int edge = LittleLong(surfedges[firstedge + i]);
		unsigned index = edge > 0 ? (unsigned)edge : -(unsigned)edge;
		if (index >= el->filelen / sizeof(*edges))
		{
			Com_Error(ERR_DROP, "%s: invalid warp edge", __func__);
		}
		unsigned vertex = (unsigned short)LittleShort(edges[index].v[edge <= 0]);
		if (vertex >= vl->filelen / sizeof(*vertexes))
		{
			Com_Error(ERR_DROP, "%s: invalid warp vertex", __func__);
		}
		for (int j = 0; j < 3; j++)
		{
			verts[i][j] = LittleFloat(vertexes[vertex].point[j]);
		}
	}
	return R_SubdividePolygonSize(numverts, verts[0]);
}

static int calcTexinfoAndFacesSize(byte *mod_base, const dheader_t *header)
{
	const lump_t *fl = &header->lumps[LUMP_FACES];
	const lump_t *tl = &header->lumps[LUMP_TEXINFO];
	dface_t* face_in = (void *)(mod_base + fl->fileofs);
	texinfo_t* texinfo_in = (void *)(mod_base + tl->fileofs);

	if (fl->filelen % sizeof(*face_in) || tl->filelen % sizeof(*texinfo_in))
	{
		// will error out when actually loading it
		return 0;
	}

	int ret = 0;

	int face_count = fl->filelen / sizeof(*face_in);
	int texinfo_count = tl->filelen / sizeof(*texinfo_in);

	{
		// out = Hunk_Alloc(count * sizeof(*out));
		int baseSize = face_count * sizeof(msurface_t);
		baseSize = (baseSize + 31) & ~31;
		ret += baseSize;

		int ti_size = texinfo_count * sizeof(mtexinfo_t);
		ti_size = (ti_size + 31) & ~31;
		ret += ti_size;
	}

	for (int surfnum = 0; surfnum < face_count; surfnum++, face_in++)
	{
		int numverts = LittleShort(face_in->numedges);
		int ti = LittleShort(face_in->texinfo);
		if ((ti < 0) || (ti >= texinfo_count))
		{
			return 0; // will error out
		}
		int texFlags = LittleLong(texinfo_in[ti].flags);

		/* set the drawing flags */
		if (texFlags & SURF_WARP)
		{
			ret += calcWarpPolySize(mod_base, header, face_in);
		}
		else
		{
			// LM_BuildPolygonFromSurface(out);
			// => poly = Hunk_Alloc(sizeof(glpoly_t) + (numverts - 4) * VERTEXSIZE * sizeof(float));
			int polySize = sizeof(glpoly_t) + (numverts - 4) * VERTEXSIZE * sizeof(float);
#ifdef YQ2_OPENFPGA
			polySize = (polySize + 7) & ~7;
			polySize += OFGL_WorldPolyBytes(numverts);
#endif
			polySize = (polySize + 31) & ~31;
			ret += polySize;
		}
	}

	return ret;
}

static void
Mod_LoadFaces(model_t *loadmodel, byte *mod_base, lump_t *l)
{
	dface_t *in;
	msurface_t *out;
	int i, count, surfnum;
	int planenum, side;
	int ti;

	in = (void *)(mod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: funny lump size in %s",
				__func__, loadmodel->name);
	}

	count = l->filelen / sizeof(*in);
#ifdef YQ2_OPENFPGA
	out = (void *)(((uintptr_t)Hunk_Alloc(count * sizeof(*out) + 32) + 63) & ~(uintptr_t)63);
#else
	out = Hunk_Alloc(count * sizeof(*out));
#endif

	loadmodel->surfaces = out;
	loadmodel->numsurfaces = count;

	LM_BeginBuildingLightmaps(loadmodel);

	for (surfnum = 0; surfnum < count; surfnum++, in++, out++)
	{
		out->firstedge = LittleLong(in->firstedge);
		out->numedges = LittleShort(in->numedges);
		out->flags = 0;
		out->polys = NULL;

		planenum = LittleShort(in->planenum);
		side = LittleShort(in->side);

		if (side)
		{
			out->flags |= SURF_PLANEBACK;
		}

		if (planenum < 0 || planenum >= loadmodel->numplanes)
		{
			Com_Error(ERR_DROP, "%s: Incorrect %d planenum.",
					__func__, planenum);
		}
		out->plane = loadmodel->planes + planenum;

		ti = LittleShort(in->texinfo);

		if ((ti < 0) || (ti >= loadmodel->numtexinfo))
		{
			Com_Error(ERR_DROP, "%s: bad texinfo number",
					__func__);
		}

		out->texinfo = loadmodel->texinfo + ti;

		Mod_CalcSurfaceExtents(loadmodel, out);

		/* lighting info */
		for (i = 0; i < MAXLIGHTMAPS; i++)
		{
			out->styles[i] = in->styles[i];
		}

		i = LittleLong(in->lightofs);

		if (i == -1)
		{
			out->samples = NULL;
		}
		else
		{
			out->samples = loadmodel->lightdata + i;
		}

		/* set the drawing flags */
		if (out->texinfo->flags & SURF_WARP)
		{
			out->flags |= SURF_DRAWTURB;

			for (i = 0; i < 2; i++)
			{
				out->extents[i] = 16384;
				out->texturemins[i] = -8192;
			}

			R_SubdivideSurface(loadmodel, out); /* cut up polygon for warps */
		}

		if (r_fixsurfsky->value)
		{
			if (out->texinfo->flags & SURF_SKY)
			{
				out->flags |= SURF_DRAWSKY;
			}
		}

		/* create lightmaps and polygons */
		if (!(out->texinfo->flags & (SURF_SKY | SURF_TRANS33 | SURF_TRANS66 | SURF_WARP)))
		{
			LM_CreateSurfaceLightmap(out);
		}

		if (!(out->texinfo->flags & SURF_WARP))
		{
			LM_BuildPolygonFromSurface(loadmodel, out);
		}
#ifdef YQ2_OPENFPGA
		out->of_texflags = out->texinfo->flags;
		out->of_image = out->texinfo->next ? -1 : out->texinfo->image - gltextures;
		if (!(out->texinfo->flags & (SURF_SKY | SURF_TRANS33 | SURF_TRANS66 |
				SURF_WARP | SURF_FLOWING)) && !out->polys->next)
		{
			out->of_world = out->polys->of_world;
		}
#endif
	}

	LM_EndBuildingLightmaps();
}

static void
Mod_LoadLeafs(model_t *loadmodel, byte *mod_base, lump_t *l)
{
	dleaf_t *in;
	mleaf_t *out;
	int i, j, count, p;

	in = (void *)(mod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: funny lump size in %s",
				__func__, loadmodel->name);
	}

	count = l->filelen / sizeof(*in);
#ifdef YQ2_OPENFPGA
	out = (void *)(((uintptr_t)Hunk_Alloc(count * sizeof(*out) + 32) + 63) & ~(uintptr_t)63);
#else
	out = Hunk_Alloc(count * sizeof(*out));
#endif

	loadmodel->leafs = out;
	loadmodel->numleafs = count;

	for (i = 0; i < count; i++, in++, out++)
	{
		unsigned firstleafface;

		for (j = 0; j < 3; j++)
		{
			out->minmaxs[j] = LittleShort(in->mins[j]);
			out->minmaxs[3 + j] = LittleShort(in->maxs[j]);
		}

		p = LittleLong(in->contents);
		out->contents = p;

		out->cluster = LittleShort(in->cluster);
		out->area = LittleShort(in->area);

		// make unsigned long from signed short
		firstleafface = LittleShort(in->firstleafface) & 0xFFFF;
		out->nummarksurfaces = LittleShort(in->numleaffaces) & 0xFFFF;

		out->firstmarksurface = loadmodel->marksurfaces + firstleafface;
		if ((firstleafface + out->nummarksurfaces) > loadmodel->nummarksurfaces)
		{
			Com_Error(ERR_DROP, "%s: wrong marksurfaces position in %s",
				__func__, loadmodel->name);
		}
	}
}

#ifdef YQ2_OPENFPGA
/* The bits of a PVS row, whole bytes of them */
static int
Mod_NumClusters(const byte *mod_base, const lump_t *l)
{
	int clusters = 0;

	if (l->filelen >= (int)sizeof(clusters))
	{
		memcpy(&clusters, mod_base + l->fileofs, sizeof(clusters));
		clusters = LittleLong(clusters);
	}

	return (Q_min(Q_max(clusters, 0), MAX_MAP_LEAFS) + 7) & ~7;
}

/* The leafs that are not solid */
static int
Mod_NumOpenLeafs(const byte *mod_base, const lump_t *l)
{
	const dleaf_t *in = (const void *)(mod_base + l->fileofs);
	int open = 0;

	for (int i = l->filelen / sizeof(*in); i > 0; i--, in++)
	{
		open += LittleLong(in->contents) != CONTENTS_SOLID;
	}
	return open;
}

/* The leafs of every cluster, for R_MarkNodes */
static void
Mod_ListClusterLeafs(model_t *loadmodel, int clusters)
{
	const mleaf_t *leafs = loadmodel->leafs;
	int i, c, sum = 0;
	int *first = Hunk_Alloc((clusters + 1) * sizeof(*first)); /* zero */
	unsigned short *list = Hunk_Alloc(loadmodel->numleafs * sizeof(*list));

	for (i = 0; i < loadmodel->numleafs; i++)
	{
		if (leafs[i].cluster >= 0 && leafs[i].cluster < clusters)
		{
			first[leafs[i].cluster]++;
		}
	}

	/* first[c] is the end of c here; every leaf moves it down by one */
	for (c = 0; c < clusters; c++)
	{
		sum += first[c];
		first[c] = sum;
	}
	first[clusters] = sum;

	for (i = loadmodel->numleafs - 1; i >= 0; i--)
	{
		if (leafs[i].cluster >= 0 && leafs[i].cluster < clusters)
		{
			list[--first[leafs[i].cluster]] = i;
		}
	}

	loadmodel->of_numclusters = clusters;
	loadmodel->of_clusterfirst = first;
	loadmodel->of_clusterleafs = list;
}
#endif

static void
Mod_LoadMarksurfaces(model_t *loadmodel, byte *mod_base, lump_t *l)
{
	int i, j, count;
	short *in;
	msurface_t **out;

	in = (void *)(mod_base + l->fileofs);

	if (l->filelen % sizeof(*in))
	{
		Com_Error(ERR_DROP, "%s: funny lump size in %s",
				__func__, loadmodel->name);
	}

	count = l->filelen / sizeof(*in);
	out = Hunk_Alloc(count * sizeof(*out));

	loadmodel->marksurfaces = out;
	loadmodel->nummarksurfaces = count;
#ifdef YQ2_OPENFPGA
	loadmodel->of_marksurfs = Hunk_Alloc(count * sizeof(short));
	loadmodel->of_surfmarks = Hunk_Alloc(loadmodel->numsurfaces * sizeof(short)); /* zero */
	loadmodel->of_draws = Hunk_Alloc(loadmodel->numsurfaces * sizeof(of_draw_t));
#endif

	for (i = 0; i < count; i++)
	{
		j = LittleShort(in[i]);

		if ((j < 0) || (j >= loadmodel->numsurfaces))
		{
			Com_Error(ERR_DROP, "%s: bad surface number",
					__func__);
		}

		out[i] = loadmodel->surfaces + j;
#ifdef YQ2_OPENFPGA
		loadmodel->of_marksurfs[i] = j;
#endif
	}
}

static void
Mod_LoadBrushModel(model_t *mod, void *buffer, int modfilelen)
{
	int i;
	dheader_t *header;
	byte *mod_base;

	if (mod != mod_known)
	{
		Com_Error(ERR_DROP, "%s: Loaded a brush model after the world", __func__);
	}

	header = (dheader_t *)buffer;

	i = LittleLong(header->version);

	if (i != BSPVERSION)
	{
		Com_Error(ERR_DROP, "%s: %s has wrong version number (%i should be %i)",
				__func__, mod->name, i, BSPVERSION);
	}

	/* swap all the lumps */
	mod_base = (byte *)header;

	for (i = 0; i < sizeof(dheader_t) / 4; i++)
	{
		((int *)header)[i] = LittleLong(((int *)header)[i]);
	}

	// calculate the needed hunksize from the lumps
	int hunkSize = 0;
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_VERTEXES], sizeof(dvertex_t), sizeof(mvertex_t), 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_EDGES], sizeof(dedge_t), sizeof(medge_t), 0);
	hunkSize += sizeof(medge_t) + 31; // for count+1 in Mod_LoadEdges()
	int surfEdgeCount = (header->lumps[LUMP_SURFEDGES].filelen+sizeof(int)-1)/sizeof(int);
	if(surfEdgeCount < MAX_MAP_SURFEDGES) // else it errors out later anyway
		hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_SURFEDGES], sizeof(int), sizeof(int), 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_LIGHTING], 1, 1, 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_PLANES], sizeof(dplane_t), sizeof(cplane_t)*2, 0);
	hunkSize += calcTexinfoAndFacesSize(mod_base, header);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_LEAFFACES], sizeof(short), sizeof(msurface_t *), 0); // yes, out is indeed a pointer!
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_VISIBILITY], 1, 1, 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_LEAFS], sizeof(dleaf_t), sizeof(mleaf_t), 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_NODES], sizeof(dnode_t), sizeof(mnode_t), 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_MODELS], sizeof(dmodel_t), sizeof(model_t), 0);
#ifdef YQ2_OPENFPGA
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_LEAFS], sizeof(dleaf_t), sizeof(short), 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_LEAFFACES], sizeof(short), sizeof(short), 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_FACES], sizeof(dface_t), sizeof(short), 0);
	hunkSize += Mod_CalcLumpHunkSize(&header->lumps[LUMP_FACES], sizeof(dface_t), sizeof(of_draw_t), 0);
	hunkSize += (Mod_NumClusters(mod_base, &header->lumps[LUMP_VISIBILITY]) + 1) * sizeof(int) + 31;
	hunkSize += R_WalkBytes(header->lumps[LUMP_NODES].filelen / sizeof(dnode_t),
		Mod_NumOpenLeafs(mod_base, &header->lumps[LUMP_LEAFS]),
		header->lumps[LUMP_FACES].filelen / sizeof(dface_t),
		Mod_NumClusters(mod_base, &header->lumps[LUMP_VISIBILITY]));
	hunkSize += 3 * 32; /* surfaces, leafs and nodes start on a cache line */
#endif

	mod->extradata = Hunk_Begin(hunkSize);
	mod->type = mod_brush;

	/* load into heap */
	Mod_LoadVertexes(mod->name, &mod->vertexes, &mod->numvertexes, mod_base,
		&header->lumps[LUMP_VERTEXES], 0);
	Mod_LoadEdges(mod->name, &mod->edges, &mod->numedges,
		mod_base, &header->lumps[LUMP_EDGES], 1);
	Mod_LoadSurfedges(mod->name, &mod->surfedges, &mod->numsurfedges,
		mod_base, &header->lumps[LUMP_SURFEDGES], 0);
	Mod_LoadLighting(&mod->lightdata, mod_base, &header->lumps[LUMP_LIGHTING]);
	Mod_LoadPlanes (mod->name, &mod->planes, &mod->numplanes,
		mod_base, &header->lumps[LUMP_PLANES], 0);
	Mod_LoadTexinfo(mod->name, &mod->texinfo, &mod->numtexinfo,
		mod_base, &header->lumps[LUMP_TEXINFO], (findimage_t)R_FindImage,
		r_notexture, 0);
	Mod_LoadFaces(mod, mod_base, &header->lumps[LUMP_FACES]);
	Mod_LoadMarksurfaces(mod, mod_base, &header->lumps[LUMP_LEAFFACES]);
	Mod_LoadVisibility (&mod->vis, mod_base, &header->lumps[LUMP_VISIBILITY]);
	Mod_LoadLeafs(mod, mod_base, &header->lumps[LUMP_LEAFS]);
#ifdef YQ2_OPENFPGA
	Mod_ListClusterLeafs(mod, Mod_NumClusters(mod_base, &header->lumps[LUMP_VISIBILITY]));
#endif
	Mod_LoadNodes(mod->name, mod->planes, mod->numplanes, mod->leafs,
		mod->numleafs, &mod->nodes, &mod->numnodes, mod_base,
		&header->lumps[LUMP_NODES]);
#ifdef YQ2_OPENFPGA
	for (i = 0; i < mod->numnodes; i++)
	{
		mnode_t *node = &mod->nodes[i];

		for (int k = 0; k < node->numsurfaces; k++)
		{
			if (node->firstsurface + k >= mod->numsurfaces ||
				mod->surfaces[node->firstsurface + k].plane != node->plane)
			{
				node->clip_children |= OF_NODE_MIXED;
			}
			if (node->firstsurface + k < mod->numsurfaces)
			{
				const glpoly_t *poly = mod->surfaces[node->firstsurface + k].polys;

				for (int v = 0; poly && v < poly->numverts * 3; v++)
				{
					/* The stored bounds are cut to whole units. */
					float at = poly->verts[v / 3][v % 3];

					if (!(at >= node->minmaxs[v % 3] - 1.0f && at <= node->minmaxs[v % 3 + 3] + 1.0f))
					{
						node->clip_children |= OF_NODE_LOOSE;
					}
				}
			}
		}
	}
	R_ListWalk(mod, Mod_NumOpenLeafs(mod_base, &header->lumps[LUMP_LEAFS]), mod->of_numclusters);
#endif
	Mod_LoadSubmodels (mod, mod_base, &header->lumps[LUMP_MODELS]);
	mod->numframes = 2; /* regular and alternate animation */
}

void
Mod_Free(model_t *mod)
{
#ifdef YQ2_OPENFPGA
	R_FreeAliasMesh(mod->of_alias);
	/* The GPU may still be fetching world command lists from this hunk. */
	OFGL_WorldStorageRelease();
#endif
	Hunk_Free(mod->extradata);
	memset(mod, 0, sizeof(*mod));
}

void
Mod_FreeAll(void)
{
	int i;

	for (i = 0; i < mod_numknown; i++)
	{
		if (mod_known[i].extradatasize)
		{
			Mod_Free(&mod_known[i]);
		}
	}
}

/*
 * Specifies the model that will be used as the world
 */
void
RI_BeginRegistration(const char *model)
{
	char fullname[MAX_QPATH];
	cvar_t *flushmap;

	registration_sequence++;
	r_oldviewcluster = -1; /* force markleafs */

	Com_sprintf(fullname, sizeof(fullname), "maps/%s.bsp", model);

	/* explicitly free the old map if different
	   this guarantees that mod_known[0] is the
	   world map */
	flushmap = ri.Cvar_Get("flushmap", "0", 0);

	if (strcmp(mod_known[0].name, fullname) || flushmap->value)
	{
		Mod_Free(&mod_known[0]);
	}

	r_worldmodel = Mod_ForName(fullname, NULL, true);

	r_viewcluster = -1;
}

#ifdef YQ2_OPENFPGA
/* The next level is not the one in memory: free that one (about 11 MB) before
 * the next is read, not after. The caller sees to it that nothing is drawn
 * until RI_BeginRegistration. r_worldmodel stays at its emptied place. */
qboolean
OF_FreeWorldUnless(const char *next)
{
	if (mod_known[0].name[0] && (r_worldmodel == &mod_known[0]) &&
		strcmp(mod_known[0].name, next))
	{
		/* the other models too: a few of them behind it are enough to keep
		 * the memory from becoming one piece */
		for (int i = 0; i < mod_numknown; i++)
		{
			if (mod_known[i].name[0])
			{
				Mod_Free(&mod_known[i]);
			}
		}

		return true;
	}

	return false;
}
#endif

struct model_s *
RI_RegisterModel(const char *name)
{
	model_t *mod;

	mod = Mod_ForName(name, r_worldmodel, false);

	if (mod)
	{
		mod->registration_sequence = registration_sequence;

		/* register any images used by the models */
		if (mod->type == mod_brush)
		{
			int i;

			for (i = 0; i < mod->numtexinfo; i++)
			{
				mod->texinfo[i].image->registration_sequence =
					registration_sequence;
			}
		}
		else
		{
			/* numframes is unused for SP2 but lets set it also  */
			mod->numframes = Mod_ReLoadSkins((struct image_s **)mod->skins,
				(findimage_t)R_FindImage, mod->extradata, mod->type);
		}
	}

	return mod;
}

#ifdef YQ2_OPENFPGA
void OFGL_LevelLoaded(void);
#else
#define OFGL_LevelLoaded() do { } while (0)
#endif

void
RI_EndRegistration(void)
{
	int i;
	model_t *mod;

	OFGL_LevelLoaded();
#ifndef YQ2_OPENFPGA
	if (Mod_HasFreeSpace() && R_ImageHasFreeSpace())
	{
		// should be enough space for load next maps
		return;
	}
#endif
	/* openfpgaOS: the tables would have room for the models of several levels,
	 * but the memory has not, and the next level then finds none left. */

	for (i = 0, mod = mod_known; i < mod_numknown; i++, mod++)
	{
		if (!mod->name[0])
		{
			continue;
		}

		if (mod->registration_sequence != registration_sequence)
		{
			/* don't need this model */
			Mod_Free(mod);
		}
	}

	if (!R_ImageHasFreeSpace())
	{
		R_FreeUnusedImages();
	}
}
