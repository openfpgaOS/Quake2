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
 * Lightmaps and dynamic lighting
 *
 * =======================================================================
 */

#include "header/local.h"

int r_dlightframecount;
vec3_t pointcolor;
cplane_t *lightplane; /* used as shadow plane */
vec3_t lightspot;
static float s_blocklights[34 * 34 * 3];

unsigned char minlight[256];

void
R_RenderDlight(dlight_t *light)
{
	const float rad = light->intensity * 0.35;
	int i, j, clr[3];
	float vtx[3], a;

	R_SetBufferIndices(GL_TRIANGLE_FAN, 18);

	for ( i = 0; i < 3; i++ )
	{
		vtx [ i ] = light->origin [ i ] - vpn [ i ] * rad;
		clr [ i ] = light->color [ i ] * 51;	// 255 * 0.2 = 51
	}

	GLBUFFER_VERTEX( vtx[0], vtx[1], vtx[2] )
	GLBUFFER_COLOR( clr[0], clr[1], clr[2], 255 )

	for ( i = 16; i >= 0; i-- )
	{
		a = i / 16.0 * M_PI * 2;

		for ( j = 0; j < 3; j++ )
		{
			vtx[ j ] = light->origin [ j ] + vright [ j ] * cos( a ) * rad
				+ vup [ j ] * sin( a ) * rad;
		}

		GLBUFFER_VERTEX( vtx[0], vtx[1], vtx[2] )
		GLBUFFER_COLOR( 0, 0, 0, 255 )
	}
}

void
R_RenderDlights(void)
{
	int i;
	dlight_t *l;

	if (!gl1_flashblend->value)
	{
		return;
	}
	R_UpdateGLBuffer(buf_flash, 0, 0, 0, 1);

	/* because the count hasn't advanced yet for this frame */
	r_dlightframecount = r_framecount + 1;

	glDepthMask(GL_FALSE);
	glDisable(GL_TEXTURE_2D);
	glShadeModel(GL_SMOOTH);
	glEnable(GL_BLEND);
	glBlendFunc(GL_ONE, GL_ONE);

	l = r_newrefdef.dlights;

	for (i = 0; i < r_newrefdef.num_dlights; i++, l++)
	{
		R_RenderDlight(l);
	}
	R_ApplyGLBuffer();

	glColor4f(1, 1, 1, 1);
	glDisable(GL_BLEND);
	glEnable(GL_TEXTURE_2D);
	glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
	glDepthMask(GL_TRUE);
}

void
R_MarkSurfaceLights(dlight_t *light, int bit, mnode_t *node, int lightframecount)
{
	msurface_t	*surf;
	int			i;

	/* mark the polygons */
	surf = r_worldmodel->surfaces + node->firstsurface;

	for (i = 0; i < node->numsurfaces; i++, surf++)
	{
		int sidebit;
		float dist;

		dist = DotProduct(light->origin, surf->plane->normal) - surf->plane->dist;

		if (dist >= 0)
		{
			sidebit = 0;
		}
		else
		{
			sidebit = SURF_PLANEBACK;
		}

		if ((surf->flags & SURF_PLANEBACK) != sidebit)
		{
			continue;
		}

		if (surf->dlightframe != lightframecount)
		{
			surf->dlightbits = 0;
			surf->dlightframe = lightframecount;
		}

		surf->dlightbits |= bit;
	}
}

void
R_PushDlights(void)
{
	int i;
	dlight_t *l;

	if (gl1_flashblend->value)
	{
		return;
	}

	/* because the count hasn't advanced yet for this frame */
	r_dlightframecount = r_framecount + 1;

#ifdef YQ2_OPENFPGA
	/* R_RecursiveWorldNode marks the world for the visible nodes */
	(void)l;
	(void)i;
#else
	l = r_newrefdef.dlights;

	for (i = 0; i < r_newrefdef.num_dlights; i++, l++)
	{
		R_MarkLights(l, 1 << i, r_worldmodel->nodes, r_dlightframecount,
			R_MarkSurfaceLights);
	}
#endif
}

#ifdef YQ2_OPENFPGA
/* The dynamic lights R_RecursiveWorldNode has to follow, one bit each */
unsigned
R_WorldLights(void)
{
	int n = r_newrefdef.num_dlights;

	if (gl1_flashblend->value || n <= 0)
	{
		return 0;
	}
	return n >= 32 ? ~0u : (1u << n) - 1;
}

/* The ones that light the drawn side of a surface. Only for the few surfaces
 * whose plane is not exactly the one of their node. */
unsigned
R_SurfaceLights(const msurface_t *surf, unsigned lights)
{
	unsigned bits = 0;

	for (int i = 0; lights >> i; i++)
	{
		const dlight_t *light = &r_newrefdef.dlights[i];

		if ((lights & (1u << i)) &&
			((DotProduct(light->origin, surf->plane->normal) - surf->plane->dist >= 0) ==
				!(surf->flags & SURF_PLANEBACK)))
		{
			bits |= 1u << i;
		}
		if (i == 31)
		{
			break;
		}
	}
	return bits;
}
#endif

int
R_RecursiveLightPoint(mnode_t *node, vec3_t start, vec3_t end)
{
	float front, back, frac;
	int side;
	cplane_t *plane;
	vec3_t mid;
	msurface_t *surf;
	int s, t, ds, dt;
	int i;
	mtexinfo_t *tex;
	byte *lightmap;
	int maps;
	int r;

	if (node->contents != CONTENTS_NODE)
	{
		return -1;     /* didn't hit anything */
	}

	/* calculate mid point */
	plane = node->plane;
	front = DotProduct(start, plane->normal) - plane->dist;
	back = DotProduct(end, plane->normal) - plane->dist;
	side = front < 0;

	if ((back < 0) == side)
	{
		return R_RecursiveLightPoint(node->children[side], start, end);
	}

	frac = front / (front - back);
	mid[0] = start[0] + (end[0] - start[0]) * frac;
	mid[1] = start[1] + (end[1] - start[1]) * frac;
	mid[2] = start[2] + (end[2] - start[2]) * frac;

	/* go down front side */
	r = R_RecursiveLightPoint(node->children[side], start, mid);

	if (r >= 0)
	{
		return r;     /* hit something */
	}

	if ((back < 0) == side)
	{
		return -1;     /* didn't hit anuthing */
	}

	/* check for impact on this node */
	VectorCopy(mid, lightspot);
	lightplane = plane;

	surf = r_worldmodel->surfaces + node->firstsurface;

	for (i = 0; i < node->numsurfaces; i++, surf++)
	{
		if (surf->flags & (SURF_DRAWTURB | SURF_DRAWSKY))
		{
			continue; /* no lightmaps */
		}

		tex = surf->texinfo;

		s = DotProduct(mid, tex->vecs[0]) + tex->vecs[0][3];
		t = DotProduct(mid, tex->vecs[1]) + tex->vecs[1][3];

		if ((s < surf->texturemins[0]) ||
			(t < surf->texturemins[1]))
		{
			continue;
		}

		ds = s - surf->texturemins[0];
		dt = t - surf->texturemins[1];

		if ((ds > surf->extents[0]) || (dt > surf->extents[1]))
		{
			continue;
		}

		if (!surf->samples)
		{
			return 0;
		}

		ds >>= 4;
		dt >>= 4;

		lightmap = surf->samples;
		VectorCopy(vec3_origin, pointcolor);

		lightmap += 3 * (dt * ((surf->extents[0] >> 4) + 1) + ds);

		for (maps = 0; maps < MAXLIGHTMAPS && surf->styles[maps] != 255;
			 maps++)
		{
			const float *rgb;
			int j;

			rgb = r_newrefdef.lightstyles[surf->styles[maps]].rgb;

			/* Apply light level to models */
			for (j = 0; j < 3; j++)
			{
				float	scale;

				scale = rgb[j] * r_modulate->value;
				pointcolor[j] += lightmap[j] * scale * (1.0 / 255);
			}

			lightmap += 3 * ((surf->extents[0] >> 4) + 1) *
						((surf->extents[1] >> 4) + 1);
		}

		return 1;
	}

	/* go down back side */
	return R_RecursiveLightPoint(node->children[!side], mid, end);
}

void
R_LightPoint(entity_t *currententity, vec3_t p, vec3_t color)
{
	vec3_t end;
	float r;
	int lnum;
	dlight_t *dl;
	vec3_t dist;
	float add;

	if (!r_worldmodel->lightdata || !currententity)
	{
		color[0] = color[1] = color[2] = 1.0;
		return;
	}

	end[0] = p[0];
	end[1] = p[1];
	end[2] = p[2] - 2048;

	r = R_RecursiveLightPoint(r_worldmodel->nodes, p, end);

	if (r == -1)
	{
		VectorCopy(vec3_origin, color);
	}
	else
	{
		VectorCopy(pointcolor, color);
	}

	/* add dynamic lights */
	dl = r_newrefdef.dlights;

	for (lnum = 0; lnum < r_newrefdef.num_dlights; lnum++, dl++)
	{
		VectorSubtract(currententity->origin,
				dl->origin, dist);
		add = dl->intensity - VectorLength(dist);
		add *= (1.0 / 256);

		if (add > 0)
		{
			VectorMA(color, add, dl->color, color);
		}
	}

	VectorScale(color, r_modulate->value, color);
}

void
R_AddDynamicLights(msurface_t *surf)
{
	int lnum;
	int sd, td;
	float fdist, frad, fminlight;
	vec3_t impact, local;
	int s, t, first;
	int i;
	int smax, tmax;
	mtexinfo_t *tex;
	dlight_t *dl;
	float *pfBL;
	int sdist[34];

	smax = (surf->extents[0] >> 4) + 1;
	tmax = (surf->extents[1] >> 4) + 1;
	tex = surf->texinfo;

	for (lnum = 0; lnum < r_newrefdef.num_dlights; lnum++)
	{
		if (!(surf->dlightbits & (1 << lnum)))
		{
			continue; /* not lit by this light */
		}

		dl = &r_newrefdef.dlights[lnum];
		frad = dl->intensity;
		fdist = DotProduct(dl->origin, surf->plane->normal) -
				surf->plane->dist;
		frad -= fabs(fdist);

		/* rad is now the highest intensity on the plane */
		fminlight = DLIGHT_CUTOFF;

		if (frad < fminlight)
		{
			continue;
		}

		fminlight = frad - fminlight;

		for (i = 0; i < 3; i++)
		{
			impact[i] = dl->origin[i] -
						surf->plane->normal[i] * fdist;
		}

		local[0] = DotProduct(impact,
				   tex->vecs[0]) + tex->vecs[0][3] - surf->texturemins[0];
		local[1] = DotProduct(impact,
				   tex->vecs[1]) + tex->vecs[1][3] - surf->texturemins[1];

		/* Each horizontal distance is shared by every row. Work in bounded
		 * chunks so unusually wide BSP surfaces need no larger stack array. */
		for (first = 0; first < smax; first += 34)
		{
			int count = Q_min(smax - first, 34);
			int start = count, end = 0;

			for (s = 0; s < count; s++)
			{
				sd = Q_ftol(local[0] - (float)((first + s) * 16));
				if (sd < 0)
				{
					sd = -sd;
				}
				sdist[s] = sd;
				if (sd < fminlight)
				{
					if (start == count) start = s;
					end = s + 1;
				}
			}

			if (start == count)
			{
				continue;
			}

			for (t = 0; t < tmax; t++)
			{
				td = local[1] - (float)(t * 16);
				if (td < 0)
				{
					td = -td;
				}

				/* The approximate distance is at least each axis distance. */
				if (td >= fminlight)
				{
					continue;
				}
				pfBL = s_blocklights + (t * smax + first + start) * 3;
				for (s = start; s < end; s++, pfBL += 3)
				{
					sd = sdist[s];
					if (sd > td)
					{
						fdist = sd + (td >> 1);
					}
					else
					{
						fdist = td + (sd >> 1);
					}

					if (fdist < fminlight)
					{
						pfBL[0] += (frad - fdist) * dl->color[0];
						pfBL[1] += (frad - fdist) * dl->color[1];
						pfBL[2] += (frad - fdist) * dl->color[2];
					}
				}
			}
		}
	}
}

void
R_SetCacheState(msurface_t *surf)
{
	int maps;

	for (maps = 0; maps < MAXLIGHTMAPS && surf->styles[maps] != 255;
		 maps++)
	{
		surf->cached_light[maps] =
			r_newrefdef.lightstyles[surf->styles[maps]].white;
	}
}

/*
 * Combine and scale multiple lightmaps into the floating format in blocklights
 */
void
R_BuildLightMap(msurface_t *surf, byte *dest, int stride)
{
	int smax, tmax;
	int r, g, b, a, max;
	int i, j, size;
	byte *lightmap;
	float scale[4];
	int nummaps;
	float *bl;

	if (surf->texinfo->flags &
		(SURF_SKY | SURF_TRANS33 | SURF_TRANS66 | SURF_WARP))
	{
		Com_Error(ERR_DROP, "%s called for non-lit surface", __func__);
	}

	smax = (surf->extents[0] >> 4) + 1;
	tmax = (surf->extents[1] >> 4) + 1;
	size = smax * tmax;

	if (size > (sizeof(s_blocklights) >> 4))
	{
		Com_Error(ERR_DROP, "%s: Bad s_blocklights size", __func__);
	}

	/* set to full bright if no light data */
	if (!surf->samples)
	{
		for (i = 0; i < size * 3; i++)
		{
			s_blocklights[i] = 255;
		}

		goto store;
	}

	/* count the # of maps */
	for (nummaps = 0; nummaps < MAXLIGHTMAPS && surf->styles[nummaps] != 255;
		 nummaps++)
	{
	}

	lightmap = surf->samples;

	/* add all the lightmaps */
	if (nummaps == 1)
	{
		int maps;

		for (maps = 0; maps < MAXLIGHTMAPS && surf->styles[maps] != 255; maps++)
		{
			bl = s_blocklights;

			for (i = 0; i < 3; i++)
			{
				scale[i] = r_modulate->value *
						   r_newrefdef.lightstyles[surf->styles[maps]].rgb[i];
			}

			if ((scale[0] == 1.0F) &&
				(scale[1] == 1.0F) &&
				(scale[2] == 1.0F))
			{
				for (i = 0; i < size; i++, bl += 3)
				{
					bl[0] = lightmap[i * 3 + 0];
					bl[1] = lightmap[i * 3 + 1];
					bl[2] = lightmap[i * 3 + 2];
				}
			}
			else
			{
				for (i = 0; i < size; i++, bl += 3)
				{
					bl[0] = lightmap[i * 3 + 0] * scale[0];
					bl[1] = lightmap[i * 3 + 1] * scale[1];
					bl[2] = lightmap[i * 3 + 2] * scale[2];
				}
			}

			lightmap += size * 3; /* skip to next lightmap */
		}
	}
	else
	{
		int maps;

		memset(s_blocklights, 0, sizeof(s_blocklights[0]) * size * 3);

		for (maps = 0; maps < MAXLIGHTMAPS && surf->styles[maps] != 255; maps++)
		{
			bl = s_blocklights;

			for (i = 0; i < 3; i++)
			{
				scale[i] = r_modulate->value *
						   r_newrefdef.lightstyles[surf->styles[maps]].rgb[i];
			}

			if ((scale[0] == 1.0F) &&
				(scale[1] == 1.0F) &&
				(scale[2] == 1.0F))
			{
				for (i = 0; i < size; i++, bl += 3)
				{
					bl[0] += lightmap[i * 3 + 0];
					bl[1] += lightmap[i * 3 + 1];
					bl[2] += lightmap[i * 3 + 2];
				}
			}
			else
			{
				for (i = 0; i < size; i++, bl += 3)
				{
					bl[0] += lightmap[i * 3 + 0] * scale[0];
					bl[1] += lightmap[i * 3 + 1] * scale[1];
					bl[2] += lightmap[i * 3 + 2] * scale[2];
				}
			}

			lightmap += size * 3; /* skip to next lightmap */
		}
	}

	/* add all the dynamic lights */
	if (surf->dlightframe == r_framecount)
	{
		R_AddDynamicLights(surf);
	}

store:

	stride -= (smax << 2);
	bl = s_blocklights;

	for (i = 0; i < tmax; i++, dest += stride)
	{
		for (j = 0; j < smax; j++)
		{
			r = Q_ftol(bl[0]);
			g = Q_ftol(bl[1]);
			b = Q_ftol(bl[2]);

			/* catch negative lights */
			if (r < 0)
			{
				r = 0;
			}

			if (g < 0)
			{
				g = 0;
			}

			if (b < 0)
			{
				b = 0;
			}

			/* determine the brightest of the three color components */
			if (r > g)
			{
				max = r;
			}
			else
			{
				max = g;
			}

			if (b > max)
			{
				max = b;
			}

			/* alpha is ONLY used for the mono lightmap case. For this
			   reason we set it to the brightest of the color components
			   so that things don't get too dim. */
			a = max;

			/* rescale all the color components if the
			   intensity of the greatest channel exceeds
			   1.0 */
			if (max > 255)
			{
				float t = 255.0F / max;

				r = r * t;
				g = g * t;
				b = b * t;
				a = a * t;
			}

			if (gl_state.minlight_set)
			{
				r = minlight[r];
				g = minlight[g];
				b = minlight[b];
			}

			dest[0] = gammatable[r];
			dest[1] = gammatable[g];
			dest[2] = gammatable[b];
			dest[3] = a;

			bl += 3;
			dest += 4;
		}
	}
}


#ifdef YQ2_OPENFPGA
/* R_BuildLightMap's light stored straight as the RGB565 luxels the OpenFPGA
 * backend keeps (dest: the surface's first luxel in its page, stride in
 * luxels), for the GPU's per-pixel lightmaps. A changed surface is sent whole
 * every frame, mostly under a dynamic light, so this works in integers: light
 * styles in 8.8 fixed point, each dynamic light's (rad - dist) * colour as
 * rad * colour - dist * colour with both terms in 8.8, no RGBA staging and no
 * conversion pass. The single-style, unit-scale case is exactly
 * R_BuildLightMap's; the others can differ from its float rounding by one step
 * of 0..255 before the gamma table. */
static int s_blocklights565[34 * 34 * 3];

/* gammatable (and minlight) folded into RGB565 channel bits, rebuilt when
 * either changes (R_LightTablesCheck). */
static uint16_t s_lut565[3][256];
static byte s_lut_gamma[256], s_lut_minlight[256];
static qboolean s_lut_valid, s_lut_minlight_set;

static void
R_LightTablesCheck(void)
{
	if (s_lut_valid && s_lut_minlight_set == gl_state.minlight_set &&
		!memcmp(s_lut_gamma, gammatable, 256) &&
		(!gl_state.minlight_set || !memcmp(s_lut_minlight, minlight, 256)))
	{
		return;
	}
	memcpy(s_lut_gamma, gammatable, 256);
	memcpy(s_lut_minlight, minlight, 256);
	s_lut_minlight_set = gl_state.minlight_set;
	for (int v = 0; v < 256; v++)
	{
		byte c = gammatable[gl_state.minlight_set ? minlight[v] : v];
		s_lut565[0][v] = (uint16_t)((c & 0xF8) << 8);
		s_lut565[1][v] = (uint16_t)((c & 0xFC) << 3);
		s_lut565[2][v] = (uint16_t)(c >> 3);
	}
	s_lut_valid = true;
}

/* The tables for of_alias.h, checked once per picture. */
const uint16_t (*
R_LightTables565(void))[256]
{
	static int checked = -1;
	if (checked != r_framecount)
	{
		checked = r_framecount;
		R_LightTablesCheck();
	}
	return s_lut565;
}

static inline uint16_t
R_LightToRGB565(int r, int g, int b)
{
	int max;

	/* Common case: every channel already in 0..255. */
	if ((unsigned)(r | g | b) <= 255u)
	{
		return s_lut565[0][r] | s_lut565[1][g] | s_lut565[2][b];
	}

	if (r < 0) r = 0;
	if (g < 0) g = 0;
	if (b < 0) b = 0;
	max = r > g ? r : g;
	if (b > max) max = b;
	if (max > 255)
	{
		float t = 255.0F / max;

		r = r * t;
		g = g * t;
		b = b * t;
	}
	if (gl_state.minlight_set)
	{
		r = minlight[r];
		g = minlight[g];
		b = minlight[b];
	}
	return (uint16_t)(((gammatable[r] & 0xF8) << 8) |
		((gammatable[g] & 0xFC) << 3) | (gammatable[b] >> 3));
}

static void
R_AddDynamicLights565(msurface_t *surf, int *blocklights)
{
	int smax = (surf->extents[0] >> 4) + 1;
	int tmax = (surf->extents[1] >> 4) + 1;
	mtexinfo_t *tex = surf->texinfo;
	int sdist[34];

	for (int lnum = 0; lnum < r_newrefdef.num_dlights; lnum++)
	{
		dlight_t *dl;
		float frad, fdist;
		int minlight_i, add[3], step[3], first;
		vec3_t impact, local;

		if (!(surf->dlightbits & (1 << lnum)))
		{
			continue;
		}
		dl = &r_newrefdef.dlights[lnum];
		frad = dl->intensity;
		fdist = DotProduct(dl->origin, surf->plane->normal) - surf->plane->dist;
		frad -= fabs(fdist);
		if (frad < DLIGHT_CUTOFF)
		{
			continue;
		}
		/* An integer distance is below frad - cutoff exactly when it is below
		 * the ceiling of it. */
		minlight_i = (int)ceilf(frad - DLIGHT_CUTOFF);
		for (int i = 0; i < 3; i++)
		{
			impact[i] = dl->origin[i] - surf->plane->normal[i] * fdist;
			add[i] = (int)(frad * dl->color[i] * 256.0f);
			step[i] = (int)(dl->color[i] * 256.0f);
		}
		local[0] = DotProduct(impact, tex->vecs[0]) + tex->vecs[0][3] - surf->texturemins[0];
		local[1] = DotProduct(impact, tex->vecs[1]) + tex->vecs[1][3] - surf->texturemins[1];

		for (first = 0; first < smax; first += 34)
		{
			int count = Q_min(smax - first, 34);
			int start = count, end = 0;

			for (int s = 0; s < count; s++)
			{
				int sd = Q_ftol(local[0] - (float)((first + s) * 16));
				if (sd < 0) sd = -sd;
				sdist[s] = sd;
				if (sd < minlight_i)
				{
					if (start == count) start = s;
					end = s + 1;
				}
			}
			if (start == count)
			{
				continue;
			}
			for (int t = 0; t < tmax; t++)
			{
				int td = local[1] - (float)(t * 16);
				int *bl;

				if (td < 0) td = -td;
				if (td >= minlight_i)
				{
					continue;
				}
				bl = blocklights + (t * smax + first + start) * 3;
				for (int s = start; s < end; s++, bl += 3)
				{
					int sd = sdist[s];
					int d = sd > td ? sd + (td >> 1) : td + (sd >> 1);

					if (d < minlight_i)
					{
						bl[0] += add[0] - d * step[0];
						bl[1] += add[1] - d * step[1];
						bl[2] += add[2] - d * step[2];
					}
				}
			}
		}
	}
}

void
R_BuildLightMap565(msurface_t *surf, uint16_t *dest, int stride, int dlights)
{
	int smax, tmax, size, nummaps, i, j;
	const byte *lightmap;
	int *bl;

	if (surf->texinfo->flags &
		(SURF_SKY | SURF_TRANS33 | SURF_TRANS66 | SURF_WARP))
	{
		Com_Error(ERR_DROP, "%s called for non-lit surface", __func__);
	}
	smax = (surf->extents[0] >> 4) + 1;
	tmax = (surf->extents[1] >> 4) + 1;
	size = smax * tmax;
	if (size > (int)(sizeof(s_blocklights565) / (3 * sizeof(int))))
	{
		Com_Error(ERR_DROP, "%s: Bad s_blocklights size", __func__);
	}

	{
		static int checked_frame = -1;

		if (checked_frame != r_framecount)
		{
			R_LightTablesCheck();
			checked_frame = r_framecount;
		}
	}
	if (!surf->samples)
	{
		uint16_t c = R_LightToRGB565(255, 255, 255);

		for (i = 0; i < tmax; i++, dest += stride)
			for (j = 0; j < smax; j++)
				dest[j] = c;
		return;
	}

	for (nummaps = 0; nummaps < MAXLIGHTMAPS && surf->styles[nummaps] != 255;
		 nummaps++)
	{
	}
	lightmap = surf->samples;
	bl = s_blocklights565;
	for (int maps = 0; maps < nummaps; maps++, lightmap += size * 3)
	{
		int scale[3];
		const lightstyle_t *style = &r_newrefdef.lightstyles[surf->styles[maps]];

		for (i = 0; i < 3; i++)
		{
			scale[i] = (int)(r_modulate->value * style->rgb[i] * 256.0f + 0.5f);
		}
		if (nummaps == 1 && (!dlights || surf->dlightframe != r_framecount) &&
			scale[0] == 256 && scale[1] == 256 && scale[2] == 256)
		{
			/* R_BuildLightMap's exact result, without the staging. */
			for (i = 0; i < tmax; i++, dest += stride)
			{
				for (j = 0; j < smax; j++, lightmap += 3)
					dest[j] = R_LightToRGB565(lightmap[0], lightmap[1], lightmap[2]);
			}
			return;
		}
		if (maps == 0)
		{
			for (i = 0; i < size; i++)
			{
				bl[i * 3 + 0] = lightmap[i * 3 + 0] * scale[0];
				bl[i * 3 + 1] = lightmap[i * 3 + 1] * scale[1];
				bl[i * 3 + 2] = lightmap[i * 3 + 2] * scale[2];
			}
		}
		else
		{
			for (i = 0; i < size; i++)
			{
				bl[i * 3 + 0] += lightmap[i * 3 + 0] * scale[0];
				bl[i * 3 + 1] += lightmap[i * 3 + 1] * scale[1];
				bl[i * 3 + 2] += lightmap[i * 3 + 2] * scale[2];
			}
		}
	}
	if (!nummaps)
	{
		memset(bl, 0, sizeof(bl[0]) * size * 3);
	}

	if (dlights && surf->dlightframe == r_framecount)
	{
		R_AddDynamicLights565(surf, bl);
	}

	for (i = 0; i < tmax; i++, dest += stride)
	{
		for (j = 0; j < smax; j++, bl += 3)
			dest[j] = R_LightToRGB565(bl[0] >> 8, bl[1] >> 8, bl[2] >> 8);
	}
}
#endif

#ifdef YQ2_OPENFPGA
/* This backend reads lightmaps at original BSP vertices, then interpolates
 * their RGB565 colours during clipping/rasterization. Rebuild exactly those
 * texels; the general/full lightmap path remains available for other callers.
 * Collect every polygon before writing so unsupported inputs fall back cleanly. */
int
R_BuildVertexLightMap(msurface_t *surf, byte *dest, int stride, uint16_t *indices)
{
	int sx[64], sy[64], count = 0, visits = 0;
	float values[64][3];
	int smax = (surf->extents[0] >> 4) + 1;
	int tmax = (surf->extents[1] >> 4) + 1;
	int size = smax * tmax;
	if (!surf->polys || smax <= 0 || tmax <= 0 ||
		size > (sizeof(s_blocklights) >> 4) ||
		(surf->texinfo->flags & (SURF_SKY | SURF_TRANS33 | SURF_TRANS66 | SURF_WARP)))
		return false;
	glpoly_t *p = surf->polys;
	if (surf->of_world && !p->next)
	{
		/* The backend's record has the luxels of the only polygon. */
		int corners;
		const uint16_t *luxel = OFGL_WorldPolyLuxels(surf->of_world, &corners);
		uint16_t seen[64];
		if (corners > 64) return false;
		for (int v = 0; v < corners; v++)
		{
			unsigned at = luxel[v];
			int x = (int)(at % BLOCK_WIDTH) - surf->light_s;
			int y = (int)(at / BLOCK_WIDTH) - surf->light_t;
			if (x < 0 || x >= smax || y < 0 || y >= tmax) return false;
			int k;
			for (k = 0; k < count; k++) if (seen[k] == at) break;
			if (k < count) continue;
			seen[count] = (uint16_t)at; sx[count] = x; sy[count] = y; count++;
		}
		p = NULL;
	}
	for (; p; p = p->next)
	{
		if (p->numverts <= 0 || p->numverts > 256 - visits) return false;
		visits += p->numverts;
		for (int v = 0; v < p->numverts; v++)
		{
			float u = p->verts[v][5] * BLOCK_WIDTH;
			float vcoord = p->verts[v][6] * BLOCK_HEIGHT;
			/* The conversion turns NaN and infinity into INT_MAX: the integer
			 * range test guards against them too under -ffast-math. */
			int x = (int)u, y = (int)vcoord;
			if (!(u >= 0 && vcoord >= 0) || (unsigned)x >= BLOCK_WIDTH ||
				(unsigned)y >= BLOCK_HEIGHT)
				return false;
			x -= surf->light_s; y -= surf->light_t;
			if (x < 0 || x >= smax || y < 0 || y >= tmax) return false;
			int k;
			for (k = 0; k < count; k++) if (sx[k] == x && sy[k] == y) break;
			if (k < count) continue;
			if (count == 64) return false;
			sx[count] = x; sy[count] = y; count++;
		}
	}
	if (!count) return false;

	int nummaps = 0;
	while (nummaps < MAXLIGHTMAPS && surf->styles[nummaps] != 255) nummaps++;
	for (int k = 0; k < count; k++)
		for (int c = 0; c < 3; c++) values[k][c] = surf->samples ? 0 : 255;
	if (surf->samples)
	{
		for (int map = 0; map < nummaps; map++)
		{
			float scale[3];
			for (int c = 0; c < 3; c++)
				scale[c] = r_modulate->value * r_newrefdef.lightstyles[surf->styles[map]].rgb[c];
			int unity = scale[0] == 1.0f && scale[1] == 1.0f && scale[2] == 1.0f;
			for (int k = 0; k < count; k++)
			{
				const byte *in = surf->samples + (map * size + sy[k] * smax + sx[k]) * 3;
				for (int c = 0; c < 3; c++)
				{
					float value = unity ? in[c] : in[c] * scale[c];
					if (nummaps == 1) values[k][c] = value;
					else values[k][c] += value;
				}
			}
		}
		/* Preserve light order and the original truncation of axis distances. */
		if (surf->dlightframe == r_framecount)
		for (int lnum = 0; lnum < r_newrefdef.num_dlights; lnum++)
		{
			if (!(surf->dlightbits & (1u << lnum))) continue;
			dlight_t *dl = &r_newrefdef.dlights[lnum];
			float fdist = DotProduct(dl->origin, surf->plane->normal) - surf->plane->dist;
			float frad = dl->intensity;
			frad -= fabs(fdist);
			if (frad < DLIGHT_CUTOFF) continue;
			float fminlight = frad - DLIGHT_CUTOFF;
			vec3_t impact;
			for (int c = 0; c < 3; c++) impact[c] = dl->origin[c] - surf->plane->normal[c] * fdist;
			float ls = DotProduct(impact, surf->texinfo->vecs[0]) + surf->texinfo->vecs[0][3] - surf->texturemins[0];
			float lt = DotProduct(impact, surf->texinfo->vecs[1]) + surf->texinfo->vecs[1][3] - surf->texturemins[1];
			for (int k = 0; k < count; k++)
			{
				int sd = Q_ftol(ls - (float)(sx[k] * 16));
				int td = lt - (float)(sy[k] * 16);
				if (sd < 0) sd = -sd;
				if (td < 0) td = -td;
				/* Match the full builder before adding the integer distances. */
				if (sd >= fminlight || td >= fminlight) continue;
				fdist = sd > td ? sd + (td >> 1) : td + (sd >> 1);
				if (fdist < fminlight)
					for (int c = 0; c < 3; c++) values[k][c] += (frad - fdist) * dl->color[c];
			}
		}
	}
	for (int k = 0; k < count; k++)
	{
		int r = Q_ftol(values[k][0]), g = Q_ftol(values[k][1]), b = Q_ftol(values[k][2]);
		if (r < 0) r = 0;
		if (g < 0) g = 0;
		if (b < 0) b = 0;
		int max = r > g ? r : g;
		if (b > max) max = b;
		int a = max;
		if (max > 255)
		{
			float t = 255.0f / max;
			r = r * t; g = g * t; b = b * t; a = a * t;
		}
		if (gl_state.minlight_set) { r = minlight[r]; g = minlight[g]; b = minlight[b]; }
		byte *out = dest + sy[k] * stride + sx[k] * 4;
		out[0] = gammatable[r]; out[1] = gammatable[g]; out[2] = gammatable[b]; out[3] = a;
		if (indices) indices[k] = (surf->light_t + sy[k]) * BLOCK_WIDTH + surf->light_s + sx[k];
	}
	return count;
}

/* A dynamic light as a surface sees it: the foot on its plane in texels from
 * the first luxel, the light there, and the distance (a whole number) from
 * which on it adds nothing. */
typedef struct
{
	float s, t, rad;
	int reach;
	const float *color;
} of_facelight_t;

/* The dynamic lights that may reach a luxel of the surface. All surfaces whose
 * plane is near a light are marked, but half of them or more lie beside it. */
static int
R_FaceLights(const msurface_t *surf, of_facelight_t *list)
{
	const cplane_t *plane = surf->plane;
	const mtexinfo_t *tex = surf->texinfo;
	const float smax = surf->extents[0] & ~15, tmax = surf->extents[1] & ~15;
	const dlight_t *dl = r_newrefdef.dlights;
	int count = 0;

	for (unsigned bits = surf->dlightbits; bits; bits >>= 1, dl++)
	{
		vec3_t impact;

		if (!(bits & 1))
		{
			continue;
		}
		const float dist = DotProduct(dl->origin, plane->normal) - plane->dist;
		const float rad = dl->intensity - fabsf(dist);
		if (rad < DLIGHT_CUTOFF)
		{
			continue;
		}
		for (int c = 0; c < 3; c++) impact[c] = dl->origin[c] - plane->normal[c] * dist;
		const float s = DotProduct(impact, tex->vecs[0]) + tex->vecs[0][3] - surf->texturemins[0];
		const float t = DotProduct(impact, tex->vecs[1]) + tex->vecs[1][3] - surf->texturemins[1];
		const float reach = rad - DLIGHT_CUTOFF;

		/* How far the foot is outside. The distance to a luxel is made of
		 * whole numbers, cut off: up to 2 less than from these. */
		const float ds = fmaxf(fmaxf(-s, s - smax), 0.0f);
		const float dt = fmaxf(fmaxf(-t, t - tmax), 0.0f);
		if (fmaxf(ds, dt) + 0.5f * fminf(ds, dt) >= reach + 2.0f)
		{
			continue;
		}
		list[count++] = (of_facelight_t){s, t, rad, (int)ceilf(reach), dl->color};
	}
	return count;
}

/* The light at up to 32 luxels of a surface (page row * BLOCK_WIDTH + column)
 * as rgb565: what R_BuildLightMap makes of them, with the same operations in
 * the same order for each. Four at a time, so that the sums of one are made
 * while those of another one wait for their results. Returns whether a dynamic
 * light adds to one of them; -1: they are not all on the surface. */
static int
R_CornerLight(const msurface_t *surf, const uint16_t *luxel, int corners,
	const of_facelight_t *lights, int count, uint16_t *rgb)
{
	float red[32], green[32], blue[32], s[32], t[32];
	int at[32], outside = 0, lit = 0, k;
	const int smax = (surf->extents[0] >> 4) + 1, tmax = (surf->extents[1] >> 4) + 1;

	if (corners < 1 || corners > 32)
	{
		return -1;
	}
	for (k = 0; k < corners; k++)
	{
		const int x = luxel[k] % BLOCK_WIDTH - surf->light_s;
		const int y = luxel[k] / BLOCK_WIDTH - surf->light_t;

		outside |= x | y | (smax - 1 - x) | (tmax - 1 - y);
		at[k] = (y * smax + x) * 3;
		s[k] = x * 16;
		t[k] = y * 16;
	}
	if (outside < 0)
	{
		return -1;
	}
	R_LightTables565();
	if (!surf->samples)
	{
		const uint16_t white = R_LightToRGB565(255, 255, 255);

		for (k = 0; k < corners; k++) rgb[k] = white;
		return 0;
	}
	for (; k & 3; k++)
	{
		at[k] = at[k - 1];
		s[k] = s[k - 1];
		t[k] = t[k - 1];
	}
	const int fours = k;
	const byte *in = surf->samples;

	for (int map = 0; map < MAXLIGHTMAPS && surf->styles[map] != 255; map++, in += smax * tmax * 3)
	{
		const float *style = r_newrefdef.lightstyles[surf->styles[map]].rgb;
		const float r = r_modulate->value * style[0], g = r_modulate->value * style[1],
			b = r_modulate->value * style[2];

		if (!map)
		{
			for (k = 0; k < fours; k += 4)
				for (int j = k; j < k + 4; j++)
				{
					const byte *c = in + at[j];
					red[j] = c[0] * r;
					green[j] = c[1] * g;
					blue[j] = c[2] * b;
				}
			continue;
		}
		for (k = 0; k < fours; k += 4)
			for (int j = k; j < k + 4; j++)
			{
				const byte *c = in + at[j];
				red[j] += c[0] * r;
				green[j] += c[1] * g;
				blue[j] += c[2] * b;
			}
	}
	if (surf->styles[0] == 255)
	{
		for (k = 0; k < fours; k++) red[k] = green[k] = blue[k] = 0.0f;
	}
	for (; count > 0; count--, lights++)
	{
		const float ls = lights->s, lt = lights->t, rad = lights->rad;
		const int reach = lights->reach;

		for (k = 0; k < fours; k += 4)
		{
			int far[4];

			for (int j = 0; j < 4; j++)
			{
				int sd = (int)(ls - s[k + j]), td = (int)(lt - t[k + j]);

				sd = (sd ^ sd >> 31) - (sd >> 31);
				td = (td ^ td >> 31) - (td >> 31);
				/* the larger one and half of the other */
				const int less = (sd - td) & (sd - td) >> 31;
				far[j] = sd - less + ((td + less) >> 1);
			}
			for (int j = 0; j < 4; j++)
			{
				if (far[j] < reach)
				{
					const float light = rad - (float)far[j];

					red[k + j] += light * lights->color[0];
					green[k + j] += light * lights->color[1];
					blue[k + j] += light * lights->color[2];
					lit = 1;
				}
			}
		}
	}
	for (k = 0; k < corners; k += 4)
	{
		int r[4], g[4], b[4];

		for (int j = 0; j < 4; j++)
		{
			r[j] = (int)red[k + j];
			g[j] = (int)green[k + j];
			b[j] = (int)blue[k + j];
		}
		for (int j = 0; j < 4 && k + j < corners; j++)
			rgb[k + j] = R_LightToRGB565(r[j], g[j], b[j]);
	}
	return lit;
}

/* The light of a surface that is one polygon of the backend, straight into its
 * record. 1: it is new, 0: neither a light nor a style has changed it, -1: it
 * needs R_BuildLightMap. */
int
R_LightWorldSurface(msurface_t *surf, int texnum)
{
	of_facelight_t lights[MAX_DLIGHTS];
	uint16_t rgb[32];
	int corners, count = 0;

	if (surf->dlightframe == r_framecount)
	{
		count = R_FaceLights(surf, lights);
	}
	if (!count && !surf->dirty_lightmap)
	{
		int map = 0;

		while (map < MAXLIGHTMAPS && surf->styles[map] != 255 &&
			r_newrefdef.lightstyles[surf->styles[map]].white == surf->cached_light[map])
		{
			map++;
		}
		if (map == MAXLIGHTMAPS || surf->styles[map] == 255)
		{
			return 0;
		}
	}
	const uint16_t *luxel = OFGL_WorldPolyLuxels(surf->of_world, &corners);
	const int lit = R_CornerLight(surf, luxel, corners, lights, count, rgb);
	if (lit < 0)
	{
		return -1;
	}
	OFGL_SetWorldPolyLight(surf->of_world, texnum, rgb);
	/* One page, no copies: right until a light or a style changes. */
	surf->dirty_lightmap = lit;
	R_SetCacheState(surf);
	return 1;
}
#endif
