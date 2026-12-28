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
 * Surface generation and drawing
 *
 * =======================================================================
 */

#include <assert.h>

#include "header/local.h"

typedef struct
{
	int top, bottom, left, right;
} lmrect_t;

int c_visible_lightmaps;
int c_visible_textures;
static vec3_t modelorg; /* relative to viewpoint */
msurface_t *r_alpha_surfaces;

gllightmapstate_t gl_lms;
extern int cur_lm_copy;

void LM_InitBlock(void);
void LM_UploadBlock(qboolean dynamic);
qboolean LM_AllocBlock(int w, int h, int *x, int *y);

void R_SetCacheState(msurface_t *surf);
void R_BuildLightMap(msurface_t *surf, byte *dest, int stride);
#ifdef YQ2_OPENFPGA
int R_BuildVertexLightMap(msurface_t *surf, byte *dest, int stride, uint16_t *indices);
int R_LightWorldSurface(msurface_t *surf, int texnum);
#ifdef YQ2_OPENFPGA
void R_BuildLightMap565(msurface_t *surf, uint16_t *dest, int stride, int dlights);
#endif
#endif

static void
R_DrawGLPoly(msurface_t *fa)
{
	int i, nv;
	float *v, scroll;

	v = fa->polys->verts[0];
	nv = fa->polys->numverts;

	if (fa->texinfo->flags & SURF_FLOWING)
	{
		scroll = -64 * ((r_newrefdef.time / 40.0) - (int)(r_newrefdef.time / 40.0));

		if (scroll == 0.0)
		{
			scroll = -64.0;
		}
	}
	else
	{
		scroll = 0.0;
	}

	R_SetBufferIndices(GL_TRIANGLE_FAN, nv);

	for ( i = 0; i < nv; i++, v += VERTEXSIZE )
	{
		GLBUFFER_VERTEX( v[0], v[1], v[2] )
		GLBUFFER_SINGLETEX( v[3] + scroll, v[4] )
	}
}

static void
R_DrawTriangleOutlines(void)
{
	int i, j;
	glpoly_t *p;

	if (!gl_showtris->value)
	{
		return;
	}

	glDisable(GL_TEXTURE_2D);
	glDisable(GL_DEPTH_TEST);
	glColor4f(1, 1, 1, 1);

	for (i = 0; i < MAX_LIGHTMAPS; i++)
	{
		msurface_t *surf;

		for (surf = gl_lms.lightmap_surfaces[i];
			 surf != 0;
			 surf = surf->lightmapchain)
		{
			p = surf->polys;

			for ( ; p; p = p->chain)
			{
				for (j = 2; j < p->numverts; j++)
				{
                    GLfloat vtx[12];
                    unsigned int k;

                    for (k=0; k<3; k++)
                    {
                        vtx[0+k] = p->verts [ 0 ][ k ];
                        vtx[3+k] = p->verts [ j - 1 ][ k ];
                        vtx[6+k] = p->verts [ j ][ k ];
                        vtx[9+k] = p->verts [ 0 ][ k ];
                    }

                    glEnableClientState( GL_VERTEX_ARRAY );

                    glVertexPointer( 3, GL_FLOAT, 0, vtx );
                    glDrawArrays( GL_LINE_STRIP, 0, 4 );

                    glDisableClientState( GL_VERTEX_ARRAY );
				}
			}
		}
	}

	glEnable(GL_DEPTH_TEST);
	glEnable(GL_TEXTURE_2D);
}

static void
R_DrawGLPolyChain(glpoly_t *p, float soffset, float toffset)
{
	if ((soffset == 0) && (toffset == 0))
	{
		for ( ; p != 0; p = p->chain)
		{
			float *v;

			v = p->verts[0];

            glEnableClientState( GL_VERTEX_ARRAY );
            glEnableClientState( GL_TEXTURE_COORD_ARRAY );

            glVertexPointer( 3, GL_FLOAT, VERTEXSIZE*sizeof(GLfloat), v );
            glTexCoordPointer( 2, GL_FLOAT, VERTEXSIZE*sizeof(GLfloat), v+5 );
#ifdef YQ2_OPENFPGA
            OFGL_SetWorldDraw(1);
#endif
            glDrawArrays( GL_TRIANGLE_FAN, 0, p->numverts );
#ifdef YQ2_OPENFPGA
            OFGL_SetWorldDraw(0);
#endif

            glDisableClientState( GL_VERTEX_ARRAY );
            glDisableClientState( GL_TEXTURE_COORD_ARRAY );
		}
	}
	else
	{
		// workaround for lack of VLAs (=> our workaround uses alloca() which is bad in loops)
#ifdef _MSC_VER
		int maxNumVerts = 0;
		for (glpoly_t* tmp = p; tmp; tmp = tmp->chain)
		{
			if ( tmp->numverts > maxNumVerts )
				maxNumVerts = tmp->numverts;
		}

		YQ2_VLA( GLfloat, tex, 2 * maxNumVerts );
#endif

		for ( ; p != 0; p = p->chain)
		{
			float *v;
			int j;

			v = p->verts[0];
#ifndef _MSC_VER // we have real VLAs, so it's safe to use one in this loop
            YQ2_VLA(GLfloat, tex, 2*p->numverts);
#endif

            unsigned int index_tex = 0;

			for ( j = 0; j < p->numverts; j++, v += VERTEXSIZE )
			{
			    tex[index_tex++] = v [ 5 ] - soffset;
			    tex[index_tex++] = v [ 6 ] - toffset;
			}

			v = p->verts [ 0 ];

            glEnableClientState( GL_VERTEX_ARRAY );
            glEnableClientState( GL_TEXTURE_COORD_ARRAY );

            glVertexPointer( 3, GL_FLOAT, VERTEXSIZE*sizeof(GLfloat), v );
            glTexCoordPointer( 2, GL_FLOAT, 0, tex );
#ifdef YQ2_OPENFPGA
            OFGL_SetWorldDraw(1);
#endif
            glDrawArrays( GL_TRIANGLE_FAN, 0, p->numverts );
#ifdef YQ2_OPENFPGA
            OFGL_SetWorldDraw(0);
#endif

            glDisableClientState( GL_VERTEX_ARRAY );
            glDisableClientState( GL_TEXTURE_COORD_ARRAY );
		}

		YQ2_VLAFREE( tex );
	}
}

/*
 * This routine takes all the given light mapped surfaces
 * in the world and blends them into the framebuffer.
 */
static void
R_BlendLightmaps(const model_t *currentmodel)
{
	int i;
	msurface_t *surf, *newdrawsurf = 0;

	/* don't bother if we're set to fullbright or multitexture is enabled */
	if (gl_config.multitexture || r_fullbright->value || !r_worldmodel->lightdata)
	{
		return;
	}

	/* don't bother writing Z */
	glDepthMask(GL_FALSE);

	/* set the appropriate blending mode unless
	   we're only looking at the lightmaps. */
	if (!gl_lightmap->value)
	{
		glEnable(GL_BLEND);

		if (gl1_saturatelighting->value)
		{
			glBlendFunc(GL_ONE, GL_ONE);
		}
		else
		{
			glBlendFunc(GL_ZERO, GL_SRC_COLOR);
		}
	}

	if (currentmodel == r_worldmodel)
	{
		c_visible_lightmaps = 0;
	}

	/* render static lightmaps first */
	for (i = 1; i < MAX_LIGHTMAPS; i++)
	{
		if (gl_lms.lightmap_surfaces[i])
		{
			if (currentmodel == r_worldmodel)
			{
				c_visible_lightmaps++;
			}

			R_Bind(gl_state.lightmap_textures + i);

			for (surf = gl_lms.lightmap_surfaces[i];
				 surf != 0;
				 surf = surf->lightmapchain)
			{
				if (surf->polys)
				{
					// Apply overbright bits to the static lightmaps
					if (gl1_overbrightbits->value)
					{
						R_TexEnv(GL_COMBINE);
						glTexEnvi(GL_TEXTURE_ENV, GL_RGB_SCALE, gl1_overbrightbits->value);
					}

					R_DrawGLPolyChain(surf->polys, 0, 0);
				}
			}
		}
	}

	/* render dynamic lightmaps */
	if (gl1_dynamic->value)
	{
		LM_InitBlock();

		R_Bind(gl_state.lightmap_textures + 0);

		if (currentmodel == r_worldmodel)
		{
			c_visible_lightmaps++;
		}

		newdrawsurf = gl_lms.lightmap_surfaces[0];

		for (surf = gl_lms.lightmap_surfaces[0];
			 surf != 0;
			 surf = surf->lightmapchain)
		{
			int smax, tmax;
			byte *base;

			smax = (surf->extents[0] >> 4) + 1;
			tmax = (surf->extents[1] >> 4) + 1;

			if (LM_AllocBlock(smax, tmax, &surf->dlight_s, &surf->dlight_t))
			{
				base = gl_lms.lightmap_buffer[0];
				base += (surf->dlight_t * BLOCK_WIDTH +
						surf->dlight_s) * LIGHTMAP_BYTES;

				R_BuildLightMap(surf, base, BLOCK_WIDTH * LIGHTMAP_BYTES);
			}
			else
			{
				msurface_t *drawsurf;

				/* upload what we have so far */
				LM_UploadBlock(true);

				/* draw all surfaces that use this lightmap */
				for (drawsurf = newdrawsurf;
					 drawsurf != surf;
					 drawsurf = drawsurf->lightmapchain)
				{
					if (drawsurf->polys)
					{
						// Apply overbright bits to the dynamic lightmaps
						if (gl1_overbrightbits->value)
						{
							R_TexEnv(GL_COMBINE);
							glTexEnvi(GL_TEXTURE_ENV, GL_RGB_SCALE, gl1_overbrightbits->value);
						}

						R_DrawGLPolyChain(drawsurf->polys,
								(drawsurf->light_s - drawsurf->dlight_s) * (float)(1.0 / BLOCK_WIDTH),
								(drawsurf->light_t - drawsurf->dlight_t) * (float)(1.0 / BLOCK_HEIGHT));
					}
				}

				newdrawsurf = drawsurf;

				/* clear the block */
				LM_InitBlock();

				/* try uploading the block now */
				if (!LM_AllocBlock(smax, tmax, &surf->dlight_s, &surf->dlight_t))
				{
					Com_Error(ERR_FATAL,
							"%s: Consecutive calls to LM_AllocBlock(%d,%d) failed (dynamic)\n",
							__func__, smax, tmax);
				}

				base = gl_lms.lightmap_buffer[0];
				base += (surf->dlight_t * BLOCK_WIDTH +
						surf->dlight_s) * LIGHTMAP_BYTES;

				R_BuildLightMap(surf, base, BLOCK_WIDTH * LIGHTMAP_BYTES);
			}
		}

		/* draw remainder of dynamic lightmaps that haven't been uploaded yet */
		if (newdrawsurf)
		{
			LM_UploadBlock(true);
		}

		for (surf = newdrawsurf; surf != 0; surf = surf->lightmapchain)
		{
			if (surf->polys)
			{
				// Apply overbright bits to the remainder lightmaps
				if (gl1_overbrightbits->value)
				{
					R_TexEnv(GL_COMBINE);
					glTexEnvi(GL_TEXTURE_ENV, GL_RGB_SCALE, gl1_overbrightbits->value);
				}

				R_DrawGLPolyChain(surf->polys,
						(surf->light_s - surf->dlight_s) * (float)(1.0 / BLOCK_WIDTH),
						(surf->light_t - surf->dlight_t) * (float)(1.0 / BLOCK_HEIGHT));
			}
		}
	}

	/* restore state */
	glDisable(GL_BLEND);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_TRUE);
}

static void
R_RenderBrushPoly(msurface_t *fa)
{
	int maps;
	qboolean is_dynamic = false;

	c_brush_polys++;

	if (fa->flags & SURF_DRAWTURB)
	{
		R_EmitWaterPolys(fa);
		return;
	}

	R_DrawGLPoly(fa);

	if (gl_config.multitexture)
	{
		return;	// lighting already done at this point for mtex
	}

	/* check for lightmap modification */
	for (maps = 0; maps < MAXLIGHTMAPS && fa->styles[maps] != 255; maps++)
	{
		if (r_newrefdef.lightstyles[fa->styles[maps]].white !=
			fa->cached_light[maps])
		{
			goto dynamic;
		}
	}

	/* dynamic this frame or dynamic previously */
	if (fa->dlightframe == r_framecount)
	{
	dynamic:

		if (gl1_dynamic->value)
		{
			if (!(fa->texinfo->flags &
				  (SURF_SKY | SURF_TRANS33 |
				   SURF_TRANS66 | SURF_WARP)))
			{
				is_dynamic = true;
			}
		}
	}

	if (is_dynamic)
	{
		if (maps < MAXLIGHTMAPS &&
			((fa->styles[maps] >= 32) ||
			 (fa->styles[maps] == 0)) &&
			  (fa->dlightframe != r_framecount))
		{
			unsigned temp[34 * 34];
			int smax, tmax;

			smax = (fa->extents[0] >> 4) + 1;
			tmax = (fa->extents[1] >> 4) + 1;

			R_BuildLightMap(fa, (void *)temp, smax * 4);
			R_SetCacheState(fa);

			R_Bind(gl_state.lightmap_textures + fa->lightmaptexturenum);

			glTexSubImage2D(GL_TEXTURE_2D, 0, fa->light_s, fa->light_t,
					smax, tmax, GL_LIGHTMAP_FORMAT, GL_UNSIGNED_BYTE, temp);

			fa->lightmapchain = gl_lms.lightmap_surfaces[fa->lightmaptexturenum];
			gl_lms.lightmap_surfaces[fa->lightmaptexturenum] = fa;
		}
		else
		{
			fa->lightmapchain = gl_lms.lightmap_surfaces[0];
			gl_lms.lightmap_surfaces[0] = fa;
		}
	}
	else
	{
		fa->lightmapchain = gl_lms.lightmap_surfaces[fa->lightmaptexturenum];
		gl_lms.lightmap_surfaces[fa->lightmaptexturenum] = fa;
	}
}

/*
 * Draw water surfaces and windows.
 * The BSP tree is waled front to back, so unwinding the chain
 * of alpha_surfaces will draw back to front, giving proper ordering.
 */
void
R_DrawAlphaSurfaces(void)
{
	msurface_t *s;
	float alpha;

	/* go back to the world matrix */
	glLoadMatrixf(r_world_matrix);

	glEnable(GL_BLEND);
	R_TexEnv(GL_MODULATE);

	for (s = r_alpha_surfaces; s; s = s->texturechain)
	{
		c_brush_polys++;

		if (s->texinfo->flags & SURF_TRANS33)
		{
			alpha = 0.33f;
		}
		else if (s->texinfo->flags & SURF_TRANS66)
		{
			alpha = 0.66f;
		}
		else
		{
			alpha = 1.0f;
		}

		R_UpdateGLBuffer(buf_alpha, s->texinfo->image->texnum, 0, 0, alpha);

		if (s->flags & SURF_DRAWTURB)
		{
			R_EmitWaterPolys(s);
		}
		else
		{
			R_DrawGLPoly(s);
		}
	}
	R_ApplyGLBuffer();	// Flush the last batched array

	R_TexEnv(GL_REPLACE);
	glColor4f(1, 1, 1, 1);
	glDisable(GL_BLEND);

	r_alpha_surfaces = NULL;
}

static void
R_RenderLightmappedPoly(msurface_t *surf)
{
	const int nv = surf->polys->numverts;
	int i;
	float scroll;
	float *v;

	c_brush_polys++;
#ifdef YQ2_OPENFPGA
	if (!(surf->texinfo->flags & SURF_FLOWING) && R_BufferWorldPoly(surf->polys))
	{
		return;
	}
#endif
	v = surf->polys->verts[0];

	if (surf->texinfo->flags & SURF_FLOWING)
	{
		scroll = -64 * ((r_newrefdef.time / 40.0) - (int) (r_newrefdef.time / 40.0));

		if (scroll == 0.0)
		{
			scroll = -64.0;
		}
	}
	else
	{
		scroll = 0.0;
	}

	R_SetBufferIndices(GL_TRIANGLE_FAN, nv);

	for (i = 0; i < nv; i++, v += VERTEXSIZE)
	{
		GLBUFFER_VERTEX( v[0], v[1], v[2] )
		GLBUFFER_MULTITEX( v[3] + scroll, v[4], v[5], v[6] )
	}
}

/* Add "adding" area to "obj" */
static void
R_JoinAreas(lmrect_t *adding, lmrect_t *obj)
{
	if (adding->top < obj->top)
	{
		obj->top = adding->top;
	}
	if (adding->bottom > obj->bottom)
	{
		obj->bottom = adding->bottom;
	}
	if (adding->left < obj->left)
	{
		obj->left = adding->left;
	}
	if (adding->right > obj->right)
	{
		obj->right = adding->right;
	}
}

#ifdef YQ2_OPENFPGA
/* The GPU's copy of the lightmap pages was just switched on: pages that were
 * kept current only at the vertices the per-vertex path samples (see
 * R_BuildVertexLightMap below) must be complete again. Rebuild every lit
 * surface with the current light styles and send each page once. */
static void
R_RebuildAllLightmaps(void)
{
	static qboolean touched[MAX_LIGHTMAPS];
	int i;

	if (!r_worldmodel || !r_worldmodel->surfaces || !gl_config.multitexture)
	{
		return;
	}
	memset(touched, 0, sizeof(touched));
	for (i = 0; i < r_worldmodel->numsurfaces; i++)
	{
		msurface_t *surf = &r_worldmodel->surfaces[i];
		int page = surf->lightmaptexturenum;
		byte *base;

		if ((surf->flags & (SURF_DRAWSKY | SURF_DRAWTURB)) ||
			(surf->texinfo->flags & (SURF_SKY | SURF_TRANS33 | SURF_TRANS66 | SURF_WARP)) ||
			page <= 0 || page >= MAX_LIGHTMAPS || !gl_lms.lightmap_buffer[page])
		{
			continue;
		}
		base = gl_lms.lightmap_buffer[page] +
			(surf->light_t * BLOCK_WIDTH + surf->light_s) * LIGHTMAP_BYTES;
		R_BuildLightMap(surf, base, BLOCK_WIDTH * LIGHTMAP_BYTES);
		touched[page] = true;
	}
	for (i = 1; i < MAX_LIGHTMAPS; i++)
	{
		if (touched[i])
		{
			OFGL_UpdateLightmapRect(gl_state.lightmap_textures + i, 0, 0,
				BLOCK_WIDTH, BLOCK_HEIGHT,
				(const uint32_t *)gl_lms.lightmap_buffer[i], BLOCK_WIDTH);
		}
	}
}
#endif

#ifdef YQ2_OPENFPGA
/* GPU dynamic lights: the visible world surfaces under a dynamic light this
 * frame, collected by R_RegenAllLightmaps, drawn after the world. */
#define GPU_DLIGHT_SURFACES 1024
static msurface_t *gpu_dlight_surfaces[GPU_DLIGHT_SURFACES];
static int gpu_dlight_count;

/* A world (not inline brush model) surface with one cached backend polygon:
 * its dynamic lights can be drawn as passes over that polygon. */
static qboolean
R_GPUDlightSurface(const msurface_t *surf)
{
	const model_t *world = r_worldmodel->submodels;
	int index = (int)(surf - r_worldmodel->surfaces);

	/* Flowing surfaces take the generic path: their lights stay CPU-built. */
	return world && index >= world->firstmodelsurface &&
		index < world->firstmodelsurface + world->nummodelsurfaces &&
		!(surf->texinfo->flags & SURF_FLOWING) && OFGL_WorldPolysEnabled() &&
		surf->polys && !surf->polys->next && surf->polys->of_world;
}

static void
R_DrawGPUDlights(void)
{
	static ofgl_dlight_surface_t list[GPU_DLIGHT_SURFACES];
	int k, n, i;

	if (!gpu_dlight_count)
	{
		return;
	}
	R_ApplyGLBuffer();
	for (k = 0; k < r_newrefdef.num_dlights; k++)
	{
		const dlight_t *dl = &r_newrefdef.dlights[k];

		for (n = i = 0; i < gpu_dlight_count; i++)
		{
			const msurface_t *surf = gpu_dlight_surfaces[i];

			if (!(surf->dlightbits & (1u << k)))
			{
				continue;
			}
			list[n].poly = surf->polys->of_world;
			list[n].normal = surf->plane->normal;
			list[n].dist = surf->plane->dist;
			list[n].texnum = surf->texinfo->image ? surf->texinfo->image->texnum : 0;
			n++;
		}
		if (n)
		{
			OFGL_DrawDynamicLight(dl->origin, dl->color, dl->intensity, list, n);
		}
	}
	gpu_dlight_count = 0;
}
#endif

/* Upload dynamic lights to each lightmap texture (multitexture path only) */
static void
R_RegenAllLightmaps()
{
#ifndef YQ2_OPENFPGA
	static lmrect_t lmchange[MAX_LIGHTMAPS][MAX_LIGHTMAP_COPIES];
	static qboolean altered[MAX_LIGHTMAPS][MAX_LIGHTMAP_COPIES];
#endif

	int i, lmtex;
#ifndef YQ2_GL1_GLES
	qboolean pixelstore_set = false;
#endif

#ifdef YQ2_OPENFPGA
	/* 1: the GPU lights every pixel from a copy of the pages, so a changed
	 * surface is rebuilt whole and sent as its own rectangle. */
	int per_pixel = OFGL_LightmapUnitFrame();

	if (per_pixel == 2 && gl_config.multitexture && !r_fullbright->value)
	{
		R_RebuildAllLightmaps();
	}
	/* Dynamic lights as GPU passes: world lightmaps stay static. */
	int gpu_dlights = per_pixel && OFGL_GPUDynamicLights();
	gpu_dlight_count = 0;
#endif
	if ( !gl_config.multitexture || r_fullbright->value || !gl1_dynamic->value )
	{
		return;
	}

	if (gl_config.lightmapcopies)
	{
		cur_lm_copy = (cur_lm_copy + 1) % MAX_LIGHTMAP_COPIES;	// select the next lightmap copy
		lmtex = MAX_LIGHTMAPS * cur_lm_copy;	// ...and its corresponding texture
	}
	else
	{
		lmtex = 0;
	}

	for (i = 1; i < MAX_LIGHTMAPS; i++)
	{
		lmrect_t current, best;
		msurface_t *surf;
		byte *base;
		qboolean affected_lightmap;

		if (!gl_lms.lightmap_surfaces[i] || !gl_lms.lightmap_buffer[i])
		{
			continue;
		}

		affected_lightmap = false;
		best.top = BLOCK_HEIGHT;
		best.left = BLOCK_WIDTH;
		best.bottom = best.right = 0;

		for (surf = gl_lms.lightmap_surfaces[i];
			 surf != 0;
			 surf = surf->lightmapchain)
		{
			int map;

#ifdef YQ2_OPENFPGA
			/* The usual kind: one polygon, lit at its corners. */
			if (surf->of_world && !per_pixel)
			{
				const int fresh = R_LightWorldSurface(surf, gl_state.lightmap_textures + i + lmtex);

				if (fresh >= 0)
				{
					affected_lightmap |= fresh;
					continue;
				}
			}
#endif
			if (surf->texinfo->flags & (SURF_SKY | SURF_TRANS33 | SURF_TRANS66 | SURF_WARP))
			{
				continue;
			}
#ifdef YQ2_OPENFPGA
			/* Only surfaces under a light now or last frame need the test
			 * (it reads the cold polygon). */
			qboolean gpu_surf = gpu_dlights &&
				(surf->dlightframe == r_framecount || surf->dirty_lightmap) &&
				R_GPUDlightSurface(surf);

			if (gpu_surf && surf->dlightframe == r_framecount &&
				gpu_dlight_count < GPU_DLIGHT_SURFACES)
			{
				gpu_dlight_surfaces[gpu_dlight_count++] = surf;
				OFGL_WorldPolyLit(surf->polys->of_world);
			}
			else if (gpu_surf && surf->dlightframe == r_framecount)
			{
				gpu_surf = false;	/* list full: this one lights on the CPU */
			}
#endif

			// Any dynamic lights on this surface?
			for (map = 0; map < MAXLIGHTMAPS && surf->styles[map] != 255; map++)
			{
				if (r_newrefdef.lightstyles[surf->styles[map]].white != surf->cached_light[map])
				{
					goto dynamic_surf;
				}
			}

#ifdef YQ2_OPENFPGA
			/* Its lightmap never holds a dynamic light here; rebuild it only
			 * if it still holds one from the CPU path. */
			if (gpu_surf && !surf->dirty_lightmap)
			{
				continue;
			}
#endif
			// Surface is considered to have dynamic lights if it had them in the previous frame
			if ( surf->dlightframe != r_framecount && !surf->dirty_lightmap )
			{
				continue;	// no dynamic lights affect this surface in this frame
			}

dynamic_surf:
			affected_lightmap = true;

			current.left = surf->light_s;
			current.right = surf->light_s + (surf->extents[0] >> 4) + 1;	// + smax
			current.top = surf->light_t;
			current.bottom = surf->light_t + (surf->extents[1] >> 4) + 1;	// + tmax

			base = gl_lms.lightmap_buffer[i];
			base += (current.top * BLOCK_WIDTH + current.left) * LIGHTMAP_BYTES;

			/* Update exactly the original-vertex samples the backend consumes.
			 * The full rectangle remains the fallback for unsupported polygons. */
#ifdef YQ2_OPENFPGA
			uint16_t indices[64];
			int count = 0;
			uint16_t *page565 = per_pixel ?
				OFGL_LightmapPage(gl_state.lightmap_textures + i + lmtex) : NULL;
			if (page565)
			{
				/* The whole surface, straight into the backend's page. */
				R_BuildLightMap565(surf, page565 + current.top * BLOCK_WIDTH + current.left,
					BLOCK_WIDTH, !gpu_surf);
				OFGL_LightmapPageChanged(gl_state.lightmap_textures + i + lmtex,
					current.left, current.top, current.right - current.left,
					current.bottom - current.top);
				count = -1;
			}
			else
				count = R_BuildVertexLightMap(surf, base, BLOCK_WIDTH * LIGHTMAP_BYTES, indices);
			if (count > 0)
				OFGL_UpdateWorldPolyLight(surf->of_world, gl_state.lightmap_textures + i + lmtex,
					(const uint32_t *)gl_lms.lightmap_buffer[i], indices, count);
			else if (count < 0)
				;
			else
			{
				/* Alone: the RGBA page does not hold the light of its
				 * neighbours (R_LightWorldSurface). */
				R_BuildLightMap(surf, base, BLOCK_WIDTH * LIGHTMAP_BYTES);
				R_Bind(gl_state.lightmap_textures + i + lmtex);
				OFGL_UpdateLightmapRect(gl_state.lightmap_textures + i + lmtex,
					current.left, current.top, current.right - current.left,
					current.bottom - current.top, (const uint32_t *)base, BLOCK_WIDTH);
			}
#else
			R_BuildLightMap(surf, base, BLOCK_WIDTH * LIGHTMAP_BYTES);
			R_JoinAreas(&current, &best);
#endif

			surf->dirty_lightmap = (surf->dlightframe == r_framecount);
#ifdef YQ2_OPENFPGA
			if (gpu_surf)
			{
				surf->dirty_lightmap = false;
			}
			if (per_pixel)
			{
				/* One page, no copies: the styles it was built with are
				 * current until they change (gl1 otherwise rebuilds
				 * animated styles 1..31 every frame, for its copies). */
				R_SetCacheState(surf);
				continue;
			}
#endif
			if (!surf->dirty_lightmap || gl_config.lightmapcopies)
			{
				for (map = 0; map < MAXLIGHTMAPS && surf->styles[map] != 255; map++)
				{
					if ( (surf->styles[map] >= 32) || (surf->styles[map] == 0) )
					{
						R_SetCacheState(surf);
						break;
					}
				}
			}
		}

#ifdef YQ2_OPENFPGA
		/* The OpenFPGA backend folds every texture copy onto the same
		 * synchronous CPU RGB565 page, and all of it was sent above. */
		if (affected_lightmap)
		{
			/* Match upload binding state even when only scattered samples changed. */
			R_Bind(gl_state.lightmap_textures + i + lmtex);
		}
#else
		if (!gl_config.lightmapcopies && !affected_lightmap)
		{
			continue;
		}

		if (gl_config.lightmapcopies)
		{
			// Add all the changes that have happened in the last few frames,
			// at least just for consistency between them.
			qboolean apply_changes = affected_lightmap;
			current = best;		// save state for next frames... +

			for (int k = 0; k < MAX_LIGHTMAP_COPIES; k++)
			{
				if (altered[i][k])
				{
					apply_changes = true;
					R_JoinAreas(&lmchange[i][k], &best);
				}
			}

			altered[i][cur_lm_copy] = affected_lightmap;
			if (affected_lightmap)
			{
				lmchange[i][cur_lm_copy] = current;	// + ...here
			}

			if (!apply_changes)
			{
				continue;
			}
		}

#ifndef YQ2_GL1_GLES
		if (!pixelstore_set)
		{
			glPixelStorei(GL_UNPACK_ROW_LENGTH, BLOCK_WIDTH);
			pixelstore_set = true;
		}
#endif

		// upload changes
		base = gl_lms.lightmap_buffer[i];

#ifdef YQ2_GL1_GLES
		base += (best.top * BLOCK_WIDTH) * LIGHTMAP_BYTES;

		R_Bind(gl_state.lightmap_textures + i + lmtex);

		glTexSubImage2D(GL_TEXTURE_2D, 0, 0, best.top,
			BLOCK_WIDTH, best.bottom - best.top,
			GL_LIGHTMAP_FORMAT, GL_UNSIGNED_BYTE, base);
#else
		base += (best.top * BLOCK_WIDTH + best.left) * LIGHTMAP_BYTES;

		R_Bind(gl_state.lightmap_textures + i + lmtex);

		glTexSubImage2D(GL_TEXTURE_2D, 0, best.left, best.top,
			best.right - best.left, best.bottom - best.top,
			GL_LIGHTMAP_FORMAT, GL_UNSIGNED_BYTE, base);
#endif
#endif
	}

#ifndef YQ2_GL1_GLES
	if (pixelstore_set)
	{
		glPixelStorei(GL_UNPACK_ROW_LENGTH, 0);
	}
#endif
}

#ifdef YQ2_OPENFPGA
/* The world surfaces of a picture in the order of the walk, from near to far,
 * chained per image. The list is small and stays in the cache; the surfaces
 * themselves are read again only where the backend has no cached polygon. */
static of_draw_t *of_draws;
static unsigned of_draw_count;
static qboolean of_draw_cached;	/* draw from the cached polygons */
static struct
{
	unsigned short first, last;	/* places in of_draws + 1; last 0: none in this picture */
} of_draw_chain[MAX_GLTEXTURES];

/* The images with surfaces in the list: [0] of the usual kind, [1] water. */
#define IMAGE_WORDS ((MAX_GLTEXTURES + 31) / 32)
static unsigned of_draw_images[2][IMAGE_WORDS];

static void
R_WorldDrawBegin(void)
{
	of_draws = r_worldmodel->of_draws;
	of_draw_count = 0;
	of_draw_cached = gl_config.multitexture && OFGL_WorldPolysEnabled();
	for (int word = 0; word < IMAGE_WORDS; word++)
	{
		/* the images of the last picture */
		unsigned bits = of_draw_images[0][word] | of_draw_images[1][word];

		of_draw_images[0][word] = of_draw_images[1][word] = 0;
		for (; bits; bits &= bits - 1)
		{
			of_draw_chain[word * 32 + __builtin_ctz(bits)].last = 0;
		}
	}
}

static inline void
R_WorldDrawAdd(int image, const msurface_t *surf, unsigned inside)
{
	const unsigned word = (unsigned)image >> 5, bit = 1u << (image & 31);
	of_draw_t *draw = &of_draws[of_draw_count++];

	draw->world = of_draw_cached && surf->of_world ?
		(struct ofgl_world_poly_s *)((uintptr_t)surf->of_world | inside) : NULL;
	draw->surf = surf - r_worldmodel->surfaces;
	draw->next = 0;

	if (of_draw_chain[image].last)
	{
		of_draws[of_draw_chain[image].last - 1].next = of_draw_count;
	}
	else
	{
		of_draw_chain[image].first = of_draw_count;
	}
	of_draw_chain[image].last = of_draw_count;
	of_draw_images[(surf->flags & SURF_DRAWTURB) != 0][word] |= bit;
}

/* Does the lightmap of this surface change in this picture? The others need
 * not go through R_RegenAllLightmaps. */
static inline qboolean
R_LightmapChanges(const msurface_t *surf)
{
	int map;

	if (surf->dlightframe == r_framecount || surf->dirty_lightmap)
	{
		return true;
	}
	for (map = 0; map < MAXLIGHTMAPS && surf->styles[map] != 255; map++)
	{
		if (r_newrefdef.lightstyles[surf->styles[map]].white != surf->cached_light[map])
		{
			return true;
		}
	}
	return gl_showtris->value != 0;	/* its outlines follow the lightmap chains */
}

/* Draw the surfaces of an image, either its water or the others. */
static inline qboolean R_Translucent(unsigned surf);

static void
R_DrawImageSurfaces(int number, qboolean water, qboolean pages_apart)
{
	const image_t *image = &gltextures[number];
	int k, page = -1;

	if (!image->registration_sequence)
	{
		return;
	}

	for (k = of_draw_chain[number].first; k; )
	{
		const of_draw_t *draw = &of_draws[k - 1];
		msurface_t *s;

		k = draw->next;
		if (draw->world)
		{
			if (water)
			{
				continue;
			}
			if (page < 0 || pages_apart)
			{
				page = r_worldmodel->surfaces[draw->surf].lightmaptexturenum;
			}
			c_brush_polys++;
			R_BufferWorld(image->texnum, page, draw->world);
			continue;
		}

		s = &r_worldmodel->surfaces[draw->surf];
		if (R_Translucent(draw->surf))
		{
			continue;	/* R_BlendAllLater */
		}
		if (!gl_config.multitexture)	// classic path
		{
			R_UpdateGLBuffer(buf_singletex, image->texnum, 0, s->flags, 1);
			R_RenderBrushPoly(s);
		}
		else if (((s->flags & SURF_DRAWTURB) != 0) != water)
		{
			continue;
		}
		else if (water)
		{
			R_UpdateGLBuffer(buf_singletex, image->texnum, 0, s->flags, 1);
			R_RenderBrushPoly(s);
		}
		else
		{
			R_UpdateGLBuffer(buf_mtex, image->texnum, s->lightmaptexturenum, 0, 1);
			R_RenderLightmappedPoly(s);
		}
	}
}

/* The world from near to far, after the solid entities: the GPU then skips
 * the writes of what they hide. It is the exact reverse of the original
 * order with the strict depth test, so that the same surface wins every
 * pixel, also between surfaces of equal depth: there the last one of those
 * as near or nearer, here the first one of the nearest. */
static qboolean
R_DrawWorldNearToFar(void)
{
	int kind, word;
	qboolean pages_apart;

	if (!gl_config.multitexture || gl_showtris->value || !R_SolidEntitiesFirst() ||
		!OFGL_StrictDepth(false))
	{
		return false;
	}

	R_DrawSolidEntities();
	glColor4f(1, 1, 1, 1);
	OFGL_StrictDepth(true);
	pages_apart = OFGL_WorldPagesApart();

	for (kind = 1; kind >= 0; kind--)
	{
		for (word = IMAGE_WORDS - 1; word >= 0; word--)
		{
			unsigned bits = of_draw_images[kind][word];

			while (bits)
			{
				int bit = 31 - __builtin_clz(bits);

				bits ^= 1u << bit;
				R_DrawImageSurfaces(word * 32 + bit, kind, pages_apart);
				c_visible_textures += !kind;
			}
		}
	}
	R_ApplyGLBuffer();
	R_EnableMultitexture(false);
	OFGL_StrictDepth(false);
	return true;
}

/* The original order: images by number, each chain from far to near, water
 * after the rest. */
static void
R_DrawTextureChains(void)
{
	int kind, word;
	qboolean pages_apart;

	c_visible_textures = 0;
	if (R_DrawWorldNearToFar())
	{
		return;
	}
	pages_apart = OFGL_WorldPagesApart();

	for (word = 0; word < IMAGE_WORDS; word++)
	{
		unsigned bits = of_draw_images[0][word] | of_draw_images[1][word];

		for (; bits; bits &= bits - 1)
		{
			int number = word * 32 + __builtin_ctz(bits);
			unsigned k = of_draw_chain[number].first, done = 0;

			while (k)
			{
				unsigned next = of_draws[k - 1].next;

				of_draws[k - 1].next = done;
				done = k;
				k = next;
			}
			of_draw_chain[number].first = done;
		}
	}

	for (kind = 0; kind < 2; kind++)
	{
		for (word = 0; word < IMAGE_WORDS; word++)
		{
			unsigned bits = of_draw_images[kind][word];

			if (!gl_config.multitexture)	// classic path: all kinds at once
			{
				bits = kind ? 0 : bits | of_draw_images[1][word];
			}
			for (; bits; bits &= bits - 1)
			{
				R_DrawImageSurfaces(word * 32 + __builtin_ctz(bits), kind, pages_apart);
				c_visible_textures += !kind;
			}
		}
		R_ApplyGLBuffer();
		R_EnableMultitexture(false);	// force disabling, SURF_DRAWTURB surfaces may not exist
	}
}
#else
static void
R_DrawTextureChains(void)
{
	int i;
	msurface_t *s;
	image_t *image;

	c_visible_textures = 0;

	if (!gl_config.multitexture)	// classic path
	{
		for (i = 0; i < numgltextures;
			i++)
		{
			image = &gltextures[i];
			if (!image->registration_sequence)
			{
				continue;
			}

			s = image->texturechain;

			if (!s)
			{
				continue;
			}

			c_visible_textures++;

			for ( ; s; s = s->texturechain)
			{
				R_UpdateGLBuffer(buf_singletex, image->texnum, 0, s->flags, 1);
				R_RenderBrushPoly(s);
			}

			image->texturechain = NULL;
		}
		R_ApplyGLBuffer();	// Flush the last batched array
	}
	else	// multitexture
	{
		for (i = 0; i < numgltextures;
			i++)
		{
			image = &gltextures[i];
			if (!image->registration_sequence || !image->texturechain)
			{
				continue;
			}

			c_visible_textures++;

			for (s = image->texturechain; s; s = s->texturechain)
			{
				if (!(s->flags & SURF_DRAWTURB))
				{
					R_UpdateGLBuffer(buf_mtex, image->texnum, s->lightmaptexturenum, 0, 1);
					R_RenderLightmappedPoly(s);
				}
			}
		}
		R_ApplyGLBuffer();

		R_EnableMultitexture(false);	// force disabling, SURF_DRAWTURB surfaces may not exist

		for (i = 0; i < numgltextures;
			i++)
		{
			image = &gltextures[i];
			if (!image->registration_sequence || !image->texturechain)
			{
				continue;
			}

			for (s = image->texturechain; s; s = s->texturechain)
			{
				if (s->flags & SURF_DRAWTURB)
				{
					R_UpdateGLBuffer(buf_singletex, image->texnum, 0, s->flags, 1);
					R_RenderBrushPoly(s);
				}
			}

			image->texturechain = NULL;
		}
		R_ApplyGLBuffer();
	}
}
#endif

static void
R_DrawInlineBModel(entity_t *currententity, const model_t *currentmodel)
{
	int i, k;
	cplane_t *pplane;
	float dot;
	msurface_t *psurf;
	dlight_t *lt;
	image_t *image;

	/* calculate dynamic lighting for bmodel */
	if (!gl_config.multitexture && !gl1_flashblend->value)
	{
		lt = r_newrefdef.dlights;

		for (k = 0; k < r_newrefdef.num_dlights; k++, lt++)
		{
			R_MarkLights(lt, 1 << k,
				currentmodel->nodes + currentmodel->firstnode,
				r_dlightframecount, R_MarkSurfaceLights);
		}
	}

	psurf = &currentmodel->surfaces[currentmodel->firstmodelsurface];

	if (currententity->flags & RF_TRANSLUCENT)
	{
		glEnable(GL_BLEND);
		glColor4f(1, 1, 1, 0.25);
		R_TexEnv(GL_MODULATE);
	}

	/* draw texture */
	for (i = 0; i < currentmodel->nummodelsurfaces; i++, psurf++)
	{
		/* find which side of the node we are on */
		pplane = psurf->plane;

		dot = DotProduct(modelorg, pplane->normal) - pplane->dist;

		/* draw the polygon */
		if (((psurf->flags & SURF_PLANEBACK) && (dot < -BACKFACE_EPSILON)) ||
			(!(psurf->flags & SURF_PLANEBACK) && (dot > BACKFACE_EPSILON)))
		{
			if (psurf->texinfo->flags & (SURF_TRANS33 | SURF_TRANS66))
			{
				/* add to the translucent chain */
				psurf->texturechain = r_alpha_surfaces;
				r_alpha_surfaces = psurf;
			}
			else
			{
				image = R_TextureAnimation(currententity, psurf->texinfo);

#ifdef YQ2_OPENFPGA
				if (psurf->of_world && gl_config.multitexture && OFGL_WorldPolysEnabled())
				{
					c_brush_polys++;
					R_BufferWorld(image->texnum, psurf->lightmaptexturenum, psurf->of_world);
				}
				else
#endif
				if (gl_config.multitexture && !(psurf->flags & SURF_DRAWTURB))
				{
					// Dynamic lighting already generated in R_GetBrushesLighting()
					R_UpdateGLBuffer(buf_mtex, image->texnum, psurf->lightmaptexturenum, 0, 1);
					R_RenderLightmappedPoly(psurf);
				}
				else
				{
					R_UpdateGLBuffer(buf_singletex, image->texnum, 0, psurf->flags, 1);
					R_RenderBrushPoly(psurf);
				}
			}
		}
	}
	R_ApplyGLBuffer();

	if (!(currententity->flags & RF_TRANSLUCENT))
	{
		R_BlendLightmaps(currentmodel);
	}
	else
	{
		glDisable(GL_BLEND);
		glColor4f(1, 1, 1, 1);
		R_TexEnv(GL_REPLACE);
	}
}

void
R_DrawBrushModel(entity_t *currententity, const model_t *currentmodel)
{
	vec3_t mins, maxs;
	int i;
	qboolean rotated;

	if (currentmodel->nummodelsurfaces == 0)
	{
		return;
	}

	gl_state.currenttextures[0] = gl_state.currenttextures[1] = -1;

	if (currententity->angles[0] || currententity->angles[1] || currententity->angles[2])
	{
		rotated = true;

		for (i = 0; i < 3; i++)
		{
			mins[i] = currententity->origin[i] - currentmodel->radius;
			maxs[i] = currententity->origin[i] + currentmodel->radius;
		}
	}
	else
	{
		rotated = false;
		VectorAdd(currententity->origin, currentmodel->mins, mins);
		VectorAdd(currententity->origin, currentmodel->maxs, maxs);
	}

	if (r_cull->value && R_CullBox(mins, maxs, frustum))
	{
		return;
	}

	if (gl_zfix->value)
	{
		glEnable(GL_POLYGON_OFFSET_FILL);
	}

	glColor4f(1, 1, 1, 1);
	memset(gl_lms.lightmap_surfaces, 0, sizeof(gl_lms.lightmap_surfaces));

	VectorSubtract(r_newrefdef.vieworg, currententity->origin, modelorg);

	if (rotated)
	{
		vec3_t temp;
		vec3_t forward, right, up;

		VectorCopy(modelorg, temp);
		AngleVectors(currententity->angles, forward, right, up);
		modelorg[0] = DotProduct(temp, forward);
		modelorg[1] = -DotProduct(temp, right);
		modelorg[2] = DotProduct(temp, up);
	}

	glPushMatrix();
	currententity->angles[0] = -currententity->angles[0];
	currententity->angles[2] = -currententity->angles[2];
	R_RotateForEntity(currententity);
	currententity->angles[0] = -currententity->angles[0];
	currententity->angles[2] = -currententity->angles[2];

	if (gl_lightmap->value)
	{
		R_TexEnv(GL_REPLACE);
	}
	else
	{
		R_TexEnv(GL_MODULATE);
	}

	R_DrawInlineBModel(currententity, currentmodel);

	glPopMatrix();

	if (gl_zfix->value)
	{
		glDisable(GL_POLYGON_OFFSET_FILL);
	}
}

#ifdef YQ2_OPENFPGA
/* Stored BSP bounds are signed shorts. Bound the live frustum as well so
 * support-corner dot products remain finite and monotonic under rounding.
 * Unexpected planes retain the original all-plane traversal. */
static int
R_WorldPlaneMask(void)
{
	for (int f = 0; f < 4; f++)
	{
		uint32_t bits;
		memcpy(&bits, &frustum[f].dist, sizeof(bits));
		if ((bits & 0x7fffffffu) >= 0x7f800000u) return -1;
		if (frustum[f].type >= 3)
		{
			unsigned signs = 0;
			for (int j = 0; j < 3; j++)
			{
				memcpy(&bits, &frustum[f].normal[j], sizeof(bits));
				unsigned magnitude = bits & 0x7fffffffu;
				if (magnitude > 0x47800000u) return -1;
				if ((bits >> 31) && magnitude) signs |= 1u << j;
			}
			if (signs != frustum[f].signbits) return -1;
		}
	}
	return 15;
}
#else
#define R_WorldPlaneMask() (-1)
#endif

#ifdef YQ2_OPENFPGA
/* The mark of the surfaces in the visible leafs of this picture */
static unsigned short of_surfmark;
#endif

#ifdef YQ2_OPENFPGA
static void R_WalkWorldDeep(entity_t *currententity, mnode_t *node, unsigned planes,
	unsigned lights);
#endif

#ifdef YQ2_OPENFPGA
/* The box of a node against one side of the view: products with both bounds
 * per axis, the larger ones belong to the corner farthest inside. */
#define WALK_SIDE(f) \
	if (planes & (1u << (f))) \
	{ \
		const cplane_t *side_plane = &frustum[f]; \
		const float ax = side_plane->normal[0] * x0, bx = side_plane->normal[0] * x1; \
		const float ay = side_plane->normal[1] * y0, by = side_plane->normal[1] * y1; \
		const float az = side_plane->normal[2] * z0, bz = side_plane->normal[2] * z1; \
		if ((ax > bx ? ax : bx) + (ay > by ? ay : by) + (az > bz ? az : bz) < \
			side_plane->dist) goto next; \
		if ((ax < bx ? ax : bx) + (ay < by ? ay : by) + (az < bz ? az : bz) >= \
			side_plane->dist + WALK_MARGIN) planes &= ~(1u << (f)); \
	}

/* A side is done with only when the box is that far inside it. The surfaces
 * of the node then are too, although its bounds are cut to whole units: the
 * backend need not test them (R_WorldDrawAdd). */
#define WALK_MARGIN 2.0f

/* Marks the surfaces of the visible leafs and lists those that face the viewer
 * from near to far. Only children in the view's PVS (R_MarkLeaves) are read. */
static void
R_WalkWorld(entity_t *currententity, mnode_t *node, int plane_mask,
	unsigned lights /* dynamic lights that reach this node */)
{
	/* Nodes whose own surfaces and far child are still to come. */
	struct
	{
		mnode_t *node;
		unsigned planes, lights, far_lights, side;
	} later[48];
	int depth = 0;
	/* 2: unexpected frustum planes, test all of them at every node */
	const int cull = !r_cull->value ? 0 : plane_mask < 0 ? 2 : 1;
	unsigned planes = 15;
	const unsigned short visible = (unsigned short)r_visframecount;
	const unsigned short mark = of_surfmark;
	unsigned short *const marks = r_worldmodel->of_surfmarks;

	if (node->visframe != r_visframecount)
	{
		return;
	}

	for (;;)
	{
		unsigned far_lights, side;

		if (cull == 1)
		{
			const float x0 = node->minmaxs[0], y0 = node->minmaxs[1], z0 = node->minmaxs[2];
			const float x1 = node->minmaxs[3], y1 = node->minmaxs[4], z1 = node->minmaxs[5];

			WALK_SIDE(0)
			WALK_SIDE(1)
			WALK_SIDE(2)
			WALK_SIDE(3)
		}
		else if (cull && R_CullBox(node->minmaxs, node->minmaxs + 3, frustum))
		{
			goto next;
		}

		/* if a leaf node, draw stuff */
		if (node->contents != CONTENTS_NODE)
		{
			mleaf_t *pleaf = (mleaf_t *)node;

			/* check for door connected areas */
			if (node->contents != CONTENTS_SOLID && R_AreaVisible(r_newrefdef.areabits, pleaf))
			{
				/* 2 bytes per surface instead of a write into each surface */
				const unsigned short *number = r_worldmodel->of_marksurfs +
					(pleaf->firstmarksurface - r_worldmodel->marksurfaces);

				for (int c = pleaf->nummarksurfaces; c > 0; c--)
				{
					marks[*number++] = mark;
				}
			}
			goto next;
		}

		/* node is just a decision point, so go down the apropriate
		   sides find which side of the node we are on */
		{
			float dot;

			if (node->of_planetype < 3)
			{
				dot = modelorg[node->of_planetype] - node->of_planedist;
			}
			else
			{
				dot = DotProduct(modelorg, node->plane->normal) - node->plane->dist;
			}
			side = !(dot >= 0);
		}

		/* R_MarkLights and R_MarkSurfaceLights for this node. Its surfaces lie on
		 * its plane, and the ones drawn below face the viewer. */
		unsigned near_lights = far_lights = lights;

		if (lights)
		{
			const cplane_t *plane = node->plane;
			unsigned rest = lights, back = 0, front = 0;

			lights = 0;
			do
			{
				unsigned bit = rest & -rest;
				const dlight_t *light = &r_newrefdef.dlights[__builtin_ctz(rest)];
				float dist = DotProduct(light->origin, plane->normal) - plane->dist;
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
				else if ((dist >= 0) == !side || (node->clip_children & OF_NODE_MIXED))
				{
					lights |= bit;
				}
			}
			while (rest);
			near_lights ^= side ? back : front;
			far_lights ^= side ? front : back;
		}

		/* recurse down the children, front side first */
		if (node->of_childvis[side] == visible)
		{
			const unsigned child_planes = planes | ((node->clip_children >> side) & 1 ? 0 : 15);

			if (depth < (int)(sizeof(later) / sizeof(later[0])))
			{
				later[depth].node = node;
				later[depth].planes = planes;
				later[depth].lights = lights;
				later[depth].far_lights = far_lights;
				later[depth].side = side;
				depth++;
				node = node->children[side];
				planes = child_planes;
				lights = near_lights;
				continue;
			}
			R_WalkWorldDeep(currententity, node->children[side], child_planes, near_lights);
		}

surfaces:	/* draw stuff */
		{
			const unsigned sidebit = side ? SURF_PLANEBACK : 0;
			const unsigned inside = node->clip_children & OF_NODE_LOOSE ? 0 : ~planes & 15;
			const unsigned short *mark_of = marks + node->firstsurface;
			msurface_t *surf = r_worldmodel->surfaces + node->firstsurface;

			for (int c = node->numsurfaces; c; c--, surf++)
			{
				if (*mark_of++ != mark)
				{
					continue;
				}

				if ((surf->flags & SURF_PLANEBACK) != sidebit)
				{
					continue; /* wrong side */
				}
				if (lights)
				{
					unsigned bits = (node->clip_children & OF_NODE_MIXED) ?
						R_SurfaceLights(surf, lights) : lights;

					if (bits)
					{
						surf->dlightframe = r_framecount;
						surf->dlightbits = bits;
					}
				}

				const int texflags = surf->of_texflags;

				if (texflags & SURF_SKY)
				{
					/* just adds to visible sky bounds */
					R_AddSkySurface(surf);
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
					/* the polygon is visible, so add it to the texture sorted chain */
					R_WorldDrawAdd(surf->of_image >= 0 ? surf->of_image :
						(int)(R_TextureAnimation(currententity, surf->texinfo) - gltextures),
						surf, inside);

					if (gl_config.multitexture && !(texflags & SURF_WARP) && R_LightmapChanges(surf))
					{
						surf->lightmapchain = gl_lms.lightmap_surfaces[surf->lightmaptexturenum];
						gl_lms.lightmap_surfaces[surf->lightmaptexturenum] = surf;
					}
				}
			}
		}

		/* recurse down the back side */
		if (node->of_childvis[side ^ 1] == visible)
		{
			planes |= (node->clip_children >> (side ^ 1)) & 1 ? 0 : 15;
			lights = far_lights;
			node = node->children[side ^ 1];
			continue;
		}

next:
		if (!depth)
		{
			return;
		}
		depth--;
		node = later[depth].node;
		planes = later[depth].planes;
		lights = later[depth].lights;
		far_lights = later[depth].far_lights;
		side = later[depth].side;
		goto surfaces;
	}
}

/* A map deeper than the list of nodes to come back to */
static void __attribute__((noinline))
R_WalkWorldDeep(entity_t *currententity, mnode_t *node, unsigned planes, unsigned lights)
{
	(void)planes;	/* all sides are tested again */
	R_WalkWorld(currententity, node, R_WorldPlaneMask(), lights);
}

static int of_nodes_marked;	/* the r_visframecount of the last R_MarkNodes */
static void R_MarkNodes(void);

#include "of_walk.h"
#include "of_painter.h"
#else
static void
R_RecursiveWorldNode(entity_t *currententity, mnode_t *node, int plane_mask
	)
{
	int c, side, sidebit;
	cplane_t *plane;
	msurface_t *surf, **mark;
	mleaf_t *pleaf;
	float dot;
	image_t *image;

	if (node->contents == CONTENTS_SOLID)
	{
		return; /* solid */
	}

	if (node->visframe != r_visframecount)
	{
		return;
	}

	if (r_cull->value)
	{
		if (R_CullBox(node->minmaxs, node->minmaxs + 3, frustum))
			return;
	}

	/* if a leaf node, draw stuff */
	if (node->contents != CONTENTS_NODE)
	{
		pleaf = (mleaf_t *)node;

		/* check for door connected areas */
		if (!R_AreaVisible(r_newrefdef.areabits, pleaf))
			return;	// not visible

		mark = pleaf->firstmarksurface;
		c = pleaf->nummarksurfaces;

		if (c)
		{
			do
			{
				(*mark)->visframe = r_framecount;
				mark++;
			}
			while (--c);
		}

		return;
	}

	/* node is just a decision point, so go down the apropriate
	   sides find which side of the node we are on */
	plane = node->plane;

	switch (plane->type)
	{
		case PLANE_X:
			dot = modelorg[0] - plane->dist;
			break;
		case PLANE_Y:
			dot = modelorg[1] - plane->dist;
			break;
		case PLANE_Z:
			dot = modelorg[2] - plane->dist;
			break;
		default:
			dot = DotProduct(modelorg, plane->normal) - plane->dist;
			break;
	}

	if (dot >= 0)
	{
		side = 0;
		sidebit = 0;
	}
	else
	{
		side = 1;
		sidebit = SURF_PLANEBACK;
	}


	/* recurse down the children, front side first */
	R_RecursiveWorldNode(currententity, node->children[side],
		-1
	);

	/* draw stuff */
	for (c = node->numsurfaces,
		 surf = r_worldmodel->surfaces + node->firstsurface;
		 c; c--, surf++)
	{
		if (surf->visframe != r_framecount)
		{
			continue;
		}

		if ((surf->flags & SURF_PLANEBACK) != sidebit)
		{
			continue; /* wrong side */
		}

		const int texflags = surf->texinfo->flags;

		if (texflags & SURF_SKY)
		{
			/* just adds to visible sky bounds */
			R_AddSkySurface(surf);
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
			/* the polygon is visible, so add it to the texture sorted chain */
			image = R_TextureAnimation(currententity, surf->texinfo);
			surf->texturechain = image->texturechain;
			image->texturechain = surf;

			if (gl_config.multitexture && !(texflags & SURF_WARP))	// needed for R_RegenAllLightmaps()
			{
				surf->lightmapchain = gl_lms.lightmap_surfaces[surf->lightmaptexturenum];
				gl_lms.lightmap_surfaces[surf->lightmaptexturenum] = surf;
			}
		}
	}

	/* recurse down the back side */
	R_RecursiveWorldNode(currententity, node->children[!side],
		-1
	);
}
#endif

/*
 * This is for the RegenAllLightmaps() function to be able to regenerate
 * lighting not only for the world, but also for the brushes in the entity list.
 * Logic extracted from R_DrawBrushModel() & R_DrawInlineBModel().
 */
static void
R_GetBrushesLighting(void)
{
	int i, k;
	vec3_t mins, maxs;
	msurface_t *surf;
	cplane_t *pplane;
	dlight_t *lt;
	float dot;

	if (!gl_config.multitexture || !r_drawentities->value || gl1_flashblend->value)
	{
		return;
	}

	for (i = 0; i < r_newrefdef.num_entities; i++)
	{
		entity_t *currententity = &r_newrefdef.entities[i];

		if (currententity->flags & RF_BEAM)
		{
			continue;
		}

		const model_t *currentmodel = currententity->model;

		if (!currentmodel || currentmodel->type != mod_brush || currentmodel->nummodelsurfaces == 0)
		{
			continue;
		}

		// from R_DrawBrushModel()
		if (currententity->angles[0] || currententity->angles[1] || currententity->angles[2])
		{
			for (k = 0; k < 3; k++)
			{
				mins[k] = currententity->origin[k] - currentmodel->radius;
				maxs[k] = currententity->origin[k] + currentmodel->radius;
			}
		}
		else
		{
			VectorAdd(currententity->origin, currentmodel->mins, mins);
			VectorAdd(currententity->origin, currentmodel->maxs, maxs);
		}

		if (r_cull->value && R_CullBox(mins, maxs, frustum))
		{
			continue;
		}

		// from R_DrawInlineBModel()
		lt = r_newrefdef.dlights;

		for (k = 0; k < r_newrefdef.num_dlights; k++, lt++)
		{
			R_MarkLights(lt, 1 << k,
				currentmodel->nodes + currentmodel->firstnode,
				r_dlightframecount, R_MarkSurfaceLights);
		}

		surf = &currentmodel->surfaces[currentmodel->firstmodelsurface];

		for (k = 0; k < currentmodel->nummodelsurfaces; k++, surf++)
		{
#ifdef YQ2_OPENFPGA
			if (!R_LightmapChanges(surf))
			{
				continue;
			}
#endif
			if (surf->texinfo->flags & (SURF_TRANS33 | SURF_TRANS66 | SURF_WARP)
				|| surf->flags & SURF_DRAWTURB || surf->lmchain_frame == r_framecount)
			{
				continue;	// either not affected by light, or already in the chain
			}

			// find which side of the node we are on
			pplane = surf->plane;
			dot = DotProduct(modelorg, pplane->normal) - pplane->dist;

			if (((surf->flags & SURF_PLANEBACK) && (dot < -BACKFACE_EPSILON)) ||
				(!(surf->flags & SURF_PLANEBACK) && (dot > BACKFACE_EPSILON)))
			{
				surf->lmchain_frame = r_framecount;	// don't add this twice to the chain
				surf->lightmapchain = gl_lms.lightmap_surfaces[surf->lightmaptexturenum];
				gl_lms.lightmap_surfaces[surf->lightmaptexturenum] = surf;
			}
		}
	}
}

void
R_DrawWorld(void)
{
	entity_t ent;

	if (!r_drawworld->value)
	{
		return;
	}

	if (r_newrefdef.rdflags & RDF_NOWORLDMODEL)
	{
		return;
	}

	VectorCopy(r_newrefdef.vieworg, modelorg);

	/* auto cycle the world frame for texture animation */
	memset(&ent, 0, sizeof(ent));
	ent.frame = (int)(r_newrefdef.time * 2);

	gl_state.currenttextures[0] = gl_state.currenttextures[1] = -1;

	glColor4f(1, 1, 1, 1);
	memset(gl_lms.lightmap_surfaces, 0, sizeof(gl_lms.lightmap_surfaces));

	R_ClearSkyBox();
#ifdef YQ2_OPENFPGA
	if (++of_surfmark == 0)
	{
		memset(r_worldmodel->of_surfmarks, 0, r_worldmodel->numsurfaces * sizeof(short));
		of_surfmark = 1;
	}
	R_WorldDrawBegin();
#endif
#ifdef YQ2_OPENFPGA
	if (!R_WalkCompact(&ent, R_WorldLights()))
	{
		if (of_nodes_marked != r_visframecount)
		{
			R_MarkNodes();
		}
		R_WalkWorld(&ent, r_worldmodel->nodes, R_WorldPlaneMask(), R_WorldLights());
	}
#else
	R_RecursiveWorldNode(&ent, r_worldmodel->nodes, R_WorldPlaneMask());
#endif
	R_GetBrushesLighting();
	R_RegenAllLightmaps();
#ifdef YQ2_OPENFPGA
	if (R_DrawWorldFarToNear(&ent))
	{
		return;
	}
	R_BlendAllLater();
#endif
	R_DrawTextureChains();
#ifdef YQ2_OPENFPGA
	R_DrawGPUDlights();
#endif
	R_BlendLightmaps(r_worldmodel);
	R_DrawSkyBox();
	R_DrawTriangleOutlines();
}

#ifdef YQ2_OPENFPGA
static qboolean of_all_visible;	/* the last R_MarkLeaves found no PVS to go by */

/* The PVS row for the clusters of the last R_MarkLeaves, both when there are two */
static const byte *
R_ViewPVS(int fatvis[(MAX_MAP_LEAFS + 31) / 32])
{
	const byte *vis = Mod_ClusterPVS(r_oldviewcluster, r_worldmodel);

	/* may have to combine two clusters because of solid water boundaries */
	if (r_oldviewcluster2 != r_oldviewcluster)
	{
		memcpy(fatvis, vis, (r_worldmodel->numleafs + 7) / 8);
		vis = Mod_ClusterPVS(r_oldviewcluster2, r_worldmodel);

		for (int i = 0; i < (r_worldmodel->numleafs + 31) / 32; i++)
		{
			fatvis[i] |= ((const int *)vis)[i];
		}

		vis = (const byte *)fatvis;
	}
	return vis;
}

/* For R_WalkWorld: marks the visible leafs and the nodes above them, and tells
 * the parents. */
static void
R_MarkNodes(void)
{
	int fatvis[(MAX_MAP_LEAFS + 31) / 32];
	const int *first = r_worldmodel->of_clusterfirst;
	const byte *vis;
	int i, c, cluster;

	of_nodes_marked = r_visframecount;

	if (of_all_visible)
	{
		for (i = 0; i < r_worldmodel->numleafs; i++)
		{
			r_worldmodel->leafs[i].visframe = r_visframecount;
		}

		for (i = 0; i < r_worldmodel->numnodes; i++)
		{
			r_worldmodel->nodes[i].visframe = r_visframecount;
			r_worldmodel->nodes[i].of_childvis[0] = r_visframecount;
			r_worldmodel->nodes[i].of_childvis[1] = r_visframecount;
		}

		return;
	}

	vis = R_ViewPVS(fatvis);

	/* Only the leafs of the visible clusters: most of a PVS row is zero */
	for (cluster = 0; cluster < r_worldmodel->of_numclusters; cluster += 8)
	{
		unsigned visible = vis[cluster >> 3];

		for (c = cluster; visible; c++, visible >>= 1)
		{
			if (!(visible & 1))
			{
				continue;
			}

			for (i = first[c]; i < first[c + 1]; i++)
			{
				mnode_t *node = (mnode_t *)(r_worldmodel->leafs + r_worldmodel->of_clusterleafs[i]);

				while (node->visframe != r_visframecount)
				{
					mnode_t *parent = node->parent;

					node->visframe = r_visframecount;
					if (!parent)
					{
						break;
					}
					parent->of_childvis[parent->children[1] == node] = r_visframecount;
					node = parent;
				}
			}
		}
	}
}

/*
 * Lists the clusters in the PVS of the current one for R_WalkCompact, or marks
 * the leaves and nodes in it for R_WalkWorld
 */
void
R_MarkLeaves(void)
{
	struct of_walk_s *walk;

	if ((r_oldviewcluster == r_viewcluster) &&
		(r_oldviewcluster2 == r_viewcluster2) &&
		!r_novis->value &&
		(r_viewcluster != -1))
	{
		return;
	}

	/* development aid to let you run around
	   and see exactly where the pvs ends */
	if (r_lockpvs->value)
	{
		return;
	}

	r_visframecount++;
	r_oldviewcluster = r_viewcluster;
	r_oldviewcluster2 = r_viewcluster2;
	of_all_visible = r_novis->value || (r_viewcluster == -1) || !r_worldmodel->vis;

	/* The parents keep the low half of their children's visframe. */
	if (!(r_visframecount & 0xffff))
	{
		r_visframecount++;
		for (int i = 0; i < r_worldmodel->numnodes; i++)
		{
			r_worldmodel->nodes[i].of_childvis[0] = r_worldmodel->nodes[i].of_childvis[1] = 0;
		}
	}

	walk = r_worldmodel->of_walk;
	if (walk && (!of_all_visible || walk->everything))
	{
		int fatvis[(MAX_MAP_LEAFS + 31) / 32];

		R_ListVisibleClusters(walk, of_all_visible ? NULL : R_ViewPVS(fatvis));
		walk->listed = r_visframecount;
	}
	else
	{
		R_MarkNodes();
	}
}
#else
/*
 * Mark the leaves and nodes that are
 * in the PVS for the current cluster
 */
void
R_MarkLeaves(void)
{
	const byte *vis;
	YQ2_ALIGNAS_TYPE(int) byte fatvis[MAX_MAP_LEAFS / 8];
	mnode_t *node;
	int i, c;
	mleaf_t *leaf;
	int cluster;

	if ((r_oldviewcluster == r_viewcluster) &&
		(r_oldviewcluster2 == r_viewcluster2) &&
		!r_novis->value &&
		(r_viewcluster != -1))
	{
		return;
	}

	/* development aid to let you run around
	   and see exactly where the pvs ends */
	if (r_lockpvs->value)
	{
		return;
	}

	r_visframecount++;
	r_oldviewcluster = r_viewcluster;
	r_oldviewcluster2 = r_viewcluster2;


	if (r_novis->value || (r_viewcluster == -1) || !r_worldmodel->vis)
	{
		/* mark everything */
		for (i = 0; i < r_worldmodel->numleafs; i++)
		{
			r_worldmodel->leafs[i].visframe = r_visframecount;
		}

		for (i = 0; i < r_worldmodel->numnodes; i++)
		{
			r_worldmodel->nodes[i].visframe = r_visframecount;
		}

		return;
	}

	vis = Mod_ClusterPVS(r_viewcluster, r_worldmodel);

	/* may have to combine two clusters because of solid water boundaries */
	if (r_viewcluster2 != r_viewcluster)
	{
		memcpy(fatvis, vis, (r_worldmodel->numleafs + 7) / 8);
		vis = Mod_ClusterPVS(r_viewcluster2, r_worldmodel);
		c = (r_worldmodel->numleafs + 31) / 32;

		for (i = 0; i < c; i++)
		{
			((int *)fatvis)[i] |= ((int *)vis)[i];
		}

		vis = fatvis;
	}

	for (i = 0, leaf = r_worldmodel->leafs;
		 i < r_worldmodel->numleafs;
		 i++, leaf++)
	{
		cluster = leaf->cluster;

		if (cluster == -1)
		{
			continue;
		}

		if (vis[cluster >> 3] & (1 << (cluster & 7)))
		{
			node = (mnode_t *)leaf;

			do
			{
				if (node->visframe == r_visframecount)
				{
					break;
				}

				node->visframe = r_visframecount;
				node = node->parent;
			}
			while (node);
		}
	}
}
#endif
