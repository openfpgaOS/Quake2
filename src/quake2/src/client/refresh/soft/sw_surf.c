/*
Copyright (C) 1997-2001 Id Software, Inc.

This program is free software; you can redistribute it and/or
modify it under the terms of the GNU General Public License
as published by the Free Software Foundation; either version 2
of the License, or (at your option) any later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.

See the GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; if not, write to the Free Software
Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA  02111-1307, USA.

*/
// sw_surf.c: surface-related refresh code

#include "header/local.h"

static int		sourcetstep;
static void		*prowdestbase;
static unsigned char	*pbasesource;
static int		r_stepback;
static int		r_lightwidth;
static int		r_numvblocks;
static unsigned char	*r_source, *r_sourcemax;
static unsigned		*r_lightptr;

void R_BuildLightMap (drawsurf_t *drawsurf);

static int	sc_size;
static surfcache_t	*sc_rover;
surfcache_t	*sc_base;

/*
 * Color light apply is not required
 */
static int
R_GreyscaledLight(const light3_t light)
{
	light3_t light_masked;

	light_masked[0] = light[0] & LIGHTMASK;
	light_masked[1] = light[1] & LIGHTMASK;
	light_masked[2] = light[2] & LIGHTMASK;

	if (light_masked[0] == light_masked[1] && light_masked[0] == light_masked[2])
		return light_masked[0];

	return LIGHTMASK;
}

static void
R_DrawSurfaceBlock_Light (pixel_t *prowdest, pixel_t *psource, size_t size,
						int level, light3_t lightleft, light3_t lightright)
{
	int light_masked_right, light_masked_left;

	light_masked_right = R_GreyscaledLight(lightright);
	if (light_masked_right != LIGHTMASK)
	{
		light_masked_left = R_GreyscaledLight(lightleft);
	}

	// Full same light from both side
	if (light_masked_right != LIGHTMASK && light_masked_left == light_masked_right)
	{
		pixel_t *dest, *dest_max, *src;

		dest = prowdest;
		dest_max = prowdest + size;
		src = psource;

		while (dest < dest_max)
		{
			*dest = vid_colormap[*src + light_masked_right];

			dest++;
			src++;
		}

		return;
	}

	// same color light shades
	{
		int b, j;
		light3_t lightstep, light;

		for(j=0; j<3; j++)
		{
			int lighttemp;

			lighttemp = lightleft[j] - lightright[j];
			lightstep[j] = lighttemp >> level;
		}

		memcpy(light, lightright, sizeof(light3_t));

		for (b=(size-1); b>=0; b--)
		{
			prowdest[b] = R_ApplyLight(psource[b], light);

			/* last pixel's light value is never used again */
			if (b)
			{
				light[0] += lightstep[0];
				light[1] += lightstep[1];
				light[2] += lightstep[2];
			}
		}
	}
}


/*
================
R_DrawSurfaceBlock8_anymip
================
*/
static void
R_DrawSurfaceBlock8_anymip (int level, int surfrowbytes)
{
	int		v, i, size;
	pixel_t	*psource, *prowdest;

	size = 1 << level;
	psource = pbasesource;
	prowdest = prowdestbase;

	for (v=0 ; v<r_numvblocks ; v++)
	{
		light3_t	lightleft, lightright;
		light3_t	lightleftstep, lightrightstep;

		// FIXME: use delta rather than both right and left, like ASM?
		memcpy(lightleft, r_lightptr, sizeof(light3_t));
		memcpy(lightright, r_lightptr + 3, sizeof(light3_t));
		r_lightptr += r_lightwidth * 3;
		for(i=0; i<3; i++)
		{
			lightleftstep[i] = (r_lightptr[i] - lightleft[i]) >> level;
			lightrightstep[i] = (r_lightptr[i + 3] - lightright[i]) >> level;
		}

		for (i=0 ; i<size ; i++)
		{
			int j;

			R_DrawSurfaceBlock_Light(prowdest, psource, size, level, lightleft, lightright);

			psource += sourcetstep;

			for(j=0; j<3; j++)
			{
				lightright[j] += lightrightstep[j];
				lightleft[j] += lightleftstep[j];
			}

			prowdest += surfrowbytes;
		}

		if (psource >= r_sourcemax)
			psource -= r_stepback;
	}
}


/*
===============
R_DrawSurface
===============
*/
static void
R_DrawSurface (drawsurf_t *drawsurf)
{
	unsigned char	*basetptr;
	int		smax, tmax, twidth;
	int		u;
	int		soffset, basetoffset, texwidth;
	int		blocksize;
	unsigned char	*pcolumndest;
	image_t		*mt;
	int		blockdivshift;
	int		r_numhblocks;

	mt = drawsurf->image;

	r_source = mt->pixels[drawsurf->surfmip];

	// the fractional light values should range from 0 to (VID_GRADES - 1) << 16
	// from a source range of 0 - 255

	texwidth = mt->width >> drawsurf->surfmip;

	blocksize = 16 >> drawsurf->surfmip;
	blockdivshift = NUM_MIPS - drawsurf->surfmip;

	r_lightwidth = (drawsurf->surf->extents[0]>>4)+1;

	r_numhblocks = drawsurf->surfwidth >> blockdivshift;
	r_numvblocks = drawsurf->surfheight >> blockdivshift;

	//==============================

	smax = mt->width >> drawsurf->surfmip;
	twidth = texwidth;
	tmax = mt->height >> drawsurf->surfmip;
	sourcetstep = texwidth;
	r_stepback = tmax * twidth;

	r_sourcemax = r_source + (tmax * smax);

	soffset = drawsurf->surf->texturemins[0];
	basetoffset = drawsurf->surf->texturemins[1];

	// << 16 components are to guarantee positive values for %
	soffset = ((soffset >> drawsurf->surfmip) + (smax << SHIFT16XYZ)) % smax;
	basetptr = &r_source[((((basetoffset >> drawsurf->surfmip)
		+ (tmax << SHIFT16XYZ)) % tmax) * twidth)];

	pcolumndest = drawsurf->surfdat;

	for (u=0 ; u<r_numhblocks; u++)
	{
		r_lightptr = blocklights + u * 3;

		if (r_lightptr >= blocklight_max)
		{
			r_outoflights = true;
			continue;
		}

		prowdestbase = pcolumndest;

		pbasesource = basetptr + soffset;

		R_DrawSurfaceBlock8_anymip(NUM_MIPS - drawsurf->surfmip, drawsurf->rowbytes);

		soffset = soffset + blocksize;
		if (soffset >= smax)
			soffset = 0;

		pcolumndest += blocksize;
	}
}


//=============================================================================

/*
================
R_InitCaches

================
*/
void
R_InitCaches (void)
{
	int		size;

	// calculate size to allocate
	int pix;
	// surface cache size at 320X240
	size = 1024*768;

	pix = vid_buffer_width*vid_buffer_height;
	if (pix > 64000)
		size += (pix-64000)*3;

	if (r_farsee->value > 0)
		size *= 2;

#ifdef YQ2_OPENFPGA
	/* ~800KB thrashes on texture-dense retail maps: every cache miss
	 * is a CPU relight + rebuild + D-cache clean before the GPU can
	 * sample the block. 2x balances that against the tight app heap
	 * (game-DLL spawn needs ~2MB contiguous on top of all assets). */
	size *= 2;
#endif

	if (sw_surfcacheoverride->value > size)
	{
		size = sw_surfcacheoverride->value;
	}

	// round up to page size
	size = (size + 8191) & ~8191;

	Com_DPrintf("%ik surface cache.\n", size / 1024);

	sc_size = size;
	sc_base = (surfcache_t *)malloc(size);
	if (!sc_base)
	{
		Com_Error(ERR_FATAL, "%s: Can't allocate cache.", __func__);
		// code never returns after ERR_FATAL
		return;
	}
	sc_rover = sc_base;

	sc_base->next = NULL;
	sc_base->owner = NULL;
	sc_base->size = sc_size;
}


/*
==================
D_FlushCaches
==================
*/
void
D_FlushCaches (void)
{
	surfcache_t     *c;

	if (!sc_base)
		return;

	for (c = sc_base ; c ; c = c->next)
	{
		if (c->owner)
			*c->owner = NULL;
	}

	sc_rover = sc_base;
	sc_base->next = NULL;
	sc_base->owner = NULL;
	sc_base->size = sc_size;
}

/*
=================
D_SCAlloc
=================
*/
static surfcache_t *
D_SCAlloc (int width, int size)
{
	surfcache_t	*new;

	if ((width < 0) || (width > 256))
	{
		Com_Error(ERR_FATAL, "%s: bad cache width %d\n", __func__, width);
	}

	if ((size <= 0) || (size > 0x10000))
	{
		Com_Error(ERR_FATAL, "%s: bad cache size %d\n", __func__, size);
	}

	// Add header size
	size += ((char*)sc_base->data - (char*)sc_base);
	size = (size + 3) & ~3;
	if (size > sc_size)
	{
		Com_Error(ERR_FATAL, "%s: %i > cache size of %i", __func__, size, sc_size);
	}

	// if there is not size bytes after the rover, reset to the start
	if ( !sc_rover || (byte *)sc_rover - (byte *)sc_base > sc_size - size)
	{
		sc_rover = sc_base;
	}

	// colect and free surfcache_t blocks until the rover block is large enough
	new = sc_rover;
	if (sc_rover->owner)
		*sc_rover->owner = NULL;

	while (new->size < size)
	{
		// free another
		sc_rover = sc_rover->next;
		if (!sc_rover)
		{
			Com_Error(ERR_FATAL, "%s: hit the end of memory", __func__);
		}
		if (sc_rover->owner)
			*sc_rover->owner = NULL;

		new->size += sc_rover->size;
		new->next = sc_rover->next;
	}

	// create a fragment out of any leftovers
	if (new->size - size > 256)
	{
		sc_rover = (surfcache_t *)( (byte *)new + size);
		sc_rover->size = new->size - size;
		sc_rover->next = new->next;
		sc_rover->width = 0;
		sc_rover->owner = NULL;
		new->next = sc_rover;
		new->size = size;
	}
	else
		sc_rover = new->next;

	new->width = width;
	// DEBUG
	if (width > 0)
		new->height = (size - sizeof(*new) + sizeof(new->data)) / width;

	new->owner = NULL; // should be set properly after return

	return new;
}

//=============================================================================

static drawsurf_t	r_drawsurf;

/*
================
D_CacheSurface
================
*/
surfcache_t *
D_CacheSurface (const entity_t *currententity, msurface_t *surface, int miplevel)
{
	surfcache_t	*cache;
	float		surfscale;
#ifdef YQ2_OPENFPGA
	/* Pre-rebuild snapshot for the rebuild-reason classifier (below). Must
	 * be captured BEFORE the alloc + cache->image/dlight overwrite, else the
	 * classifier reads the just-written values and every rebuild collapses
	 * into the 'style' bucket — the measurement bug that made 'st' look like
	 * the driver when animated textures / dlights actually are. */
	image_t		*of_prev_img = NULL;
	int		of_had_cache = 0, of_prev_dlight = 0;
	int		of_prev_lightadj[MAXLIGHTMAPS] = {0};
	int		of_lm_off = -1, of_lm_count = 0, of_lm_alloc = 0;
#endif

	//
	// if the surface is animating or flashing, flush the cache
	//
	r_drawsurf.image = R_TextureAnimation (currententity, surface->texinfo);
	r_drawsurf.lightadj[0] = r_newrefdef.lightstyles[surface->styles[0]].white*128;
	r_drawsurf.lightadj[1] = r_newrefdef.lightstyles[surface->styles[1]].white*128;
	r_drawsurf.lightadj[2] = r_newrefdef.lightstyles[surface->styles[2]].white*128;
	r_drawsurf.lightadj[3] = r_newrefdef.lightstyles[surface->styles[3]].white*128;

	//
	// see if the cache holds apropriate data
	//
	cache = surface->cachespots[miplevel];

#ifdef YQ2_OPENFPGA
	/* Animated lightstyles tick at 10 Hz; at low frame rates every
	 * rendered frame straddles a tick, so exact lightadj comparison
	 * rebuilds dozens of surfaces per frame at ~2 ms each (relight +
	 * texel fill + D-cache clean) — a vicious cycle that keeps the
	 * frame rate low. Quantize the comparison to 16-unit buckets
	 * (~6% brightness on the 0..256 scale): flicker still animates on
	 * its big steps, micro-oscillation stops thrashing the cache. */
#define OFQ2_LIGHTADJ_Q 4
	if (cache && !cache->dlight && surface->dlightframe != r_framecount
			&& cache->image == r_drawsurf.image
			&& (cache->lightadj[0] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[0] >> OFQ2_LIGHTADJ_Q)
			&& (cache->lightadj[1] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[1] >> OFQ2_LIGHTADJ_Q)
			&& (cache->lightadj[2] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[2] >> OFQ2_LIGHTADJ_Q)
			&& (cache->lightadj[3] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[3] >> OFQ2_LIGHTADJ_Q) )
		return cache;
#else
	if (cache && !cache->dlight && surface->dlightframe != r_framecount
			&& cache->image == r_drawsurf.image
			&& cache->lightadj[0] == r_drawsurf.lightadj[0]
			&& cache->lightadj[1] == r_drawsurf.lightadj[1]
			&& cache->lightadj[2] == r_drawsurf.lightadj[2]
			&& cache->lightadj[3] == r_drawsurf.lightadj[3] )
		return cache;
#endif

#ifdef YQ2_OPENFPGA
	/* miss path: snapshot the prior cache state before it is overwritten */
	of_had_cache = (cache != NULL);
	of_prev_img = cache ? cache->image : NULL;
	of_prev_dlight = cache ? cache->dlight : 0;
	if (cache)
		memcpy(of_prev_lightadj, cache->lightadj, sizeof(of_prev_lightadj));
#endif

	//
	// determine shape of surface
	//
	surfscale = 1.0 / (1<<miplevel);
	r_drawsurf.surfmip = miplevel;
	r_drawsurf.surfwidth = surface->extents[0] >> miplevel;
	r_drawsurf.rowbytes = r_drawsurf.surfwidth;
	r_drawsurf.surfheight = surface->extents[1] >> miplevel;

#ifdef YQ2_OPENFPGA
	/* Size the inline lightmap copy (smax*tmax*3 light_t, matching
	 * R_BuildLightMap) so an animated-texture rebuild can reuse it. Stored
	 * only when texels + lightmap fit the surfcache block cap (0x10000);
	 * the biggest surfaces fall back to a plain rebuild (light_off = -1). */
	{
		int smax = (surface->extents[0] >> 4) + 1;
		int tmax = (surface->extents[1] >> 4) + 1;
		int texelsize = r_drawsurf.surfwidth * r_drawsurf.surfheight;
		int loff = (texelsize + 3) & ~3;

		of_lm_count = smax * tmax * 3;
		if (loff + of_lm_count * (int)sizeof(light_t) <= 0x10000)
		{
			of_lm_off = loff;
			of_lm_alloc = loff + of_lm_count * (int)sizeof(light_t);
		}
		else
		{
			of_lm_off = -1;
			of_lm_alloc = texelsize;
		}
	}
#endif

	//
	// allocate memory if needed
	//
	if (!cache) // if a texture just animated, don't reallocate it
	{
#ifdef YQ2_OPENFPGA
		cache = D_SCAlloc (r_drawsurf.surfwidth, of_lm_alloc);
#else
		cache = D_SCAlloc (r_drawsurf.surfwidth,
						   r_drawsurf.surfwidth * r_drawsurf.surfheight);
#endif
		surface->cachespots[miplevel] = cache;
		cache->owner = &surface->cachespots[miplevel];
		cache->mipscale = surfscale;
#ifdef YQ2_OPENFPGA
		cache->light_off = of_lm_off;
#endif
	}

	if (surface->dlightframe == r_framecount)
		cache->dlight = 1;
	else
		cache->dlight = 0;

	r_drawsurf.surfdat = (pixel_t *)cache->data;

	cache->image = r_drawsurf.image;
	cache->lightadj[0] = r_drawsurf.lightadj[0];
	cache->lightadj[1] = r_drawsurf.lightadj[1];
	cache->lightadj[2] = r_drawsurf.lightadj[2];
	cache->lightadj[3] = r_drawsurf.lightadj[3];

	//
	// draw and light the surface texture
	//
	r_drawsurf.surf = surface;

	c_surf++;

#ifdef YQ2_OPENFPGA
	/* classify what invalidated this surface (uses the pre-overwrite
	 * snapshot, so the buckets are now real: dlight / anim-texture /
	 * lightstyle / fresh-alloc instead of everything reading as 'style') */
	if (surface->dlightframe == r_framecount || of_prev_dlight)
		of_prof_surf_dlight++;
	else if (of_had_cache && of_prev_img != r_drawsurf.image)
		of_prof_surf_anim++;
	else if (of_had_cache)
		of_prof_surf_style++;
	else
		of_prof_surf_alloc++;

	{
		unsigned int t0 = (unsigned int)Sys_Microseconds();
#endif

	// calculate the lightings (or restore a reusable cached lightmap)
#ifdef YQ2_OPENFPGA
	if (of_had_cache && cache->light_off >= 0
			&& surface->dlightframe != r_framecount
			&& !of_prev_dlight
			&& (of_prev_lightadj[0] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[0] >> OFQ2_LIGHTADJ_Q)
			&& (of_prev_lightadj[1] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[1] >> OFQ2_LIGHTADJ_Q)
			&& (of_prev_lightadj[2] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[2] >> OFQ2_LIGHTADJ_Q)
			&& (of_prev_lightadj[3] >> OFQ2_LIGHTADJ_Q) ==
				(r_drawsurf.lightadj[3] >> OFQ2_LIGHTADJ_Q))
	{
		/* image changed but lighting unchanged (within the existing
		 * lightstyle quant tolerance): reuse the cached lightmap, skip the
		 * ~half-the-rebuild relight. R_DrawSurface still re-rasterizes the
		 * new texels below. */
		memcpy(blocklights, cache->data + cache->light_off,
			of_lm_count * sizeof(light_t));
	}
	else
	{
		R_BuildLightMap (&r_drawsurf);
		if (cache->light_off >= 0)
			memcpy(cache->data + cache->light_off, blocklights,
				of_lm_count * sizeof(light_t));
	}
#else
	R_BuildLightMap (&r_drawsurf);
#endif

	// rasterize the surface into the cache
	R_DrawSurface (&r_drawsurf);

#ifdef YQ2_OPENFPGA
		of_prof_surf_us += (unsigned int)Sys_Microseconds() - t0;
		of_prof_surf_n++;
	}
#endif

#ifdef YQ2_OPENFPGA
	// CPU rebuilt data[]; the GPU span path must writeback the D-cache
	// before sampling this block (sw_edge.c clears the flag after).
	cache->gpu_dirty = 1;
#endif

	return cache;
}
