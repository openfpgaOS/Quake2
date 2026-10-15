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
// sw_polyset.c: routines for drawing sets of polygons sharing the same
// texture (used for Alias models)

#include "header/local.h"

#ifdef YQ2_OPENFPGA
#include "openfpga/of_emit_q2.h"
#include <stddef.h>
#endif
#include <limits.h>

typedef struct {
	int	numleftedges;
	compactvert_t	*pleftedgevert0;
	compactvert_t	*pleftedgevert1;
	compactvert_t	*pleftedgevert2;
	int	numrightedges;
	compactvert_t	*prightedgevert0;
	compactvert_t	*prightedgevert1;
	compactvert_t	*prightedgevert2;
} edgetable;

static int	ubasestep, errorterm, erroradjustup, erroradjustdown;

static compactvert_t r_p0, r_p1, r_p2;

static int	d_xdenom;

static edgetable *pedgetable;

static edgetable edgetables[12] = {
	{1, &r_p0, &r_p2, &r_p2, 2, &r_p0, &r_p1, &r_p2},
	{2, &r_p1, &r_p0, &r_p2, 1, &r_p1, &r_p2, &r_p2},
	{1, &r_p0, &r_p2, &r_p2, 1, &r_p1, &r_p2, &r_p2},	// flat top
	{1, &r_p1, &r_p0, &r_p0, 2, &r_p1, &r_p2, &r_p0},
	{2, &r_p0, &r_p2, &r_p1, 1, &r_p0, &r_p1, &r_p1},
	{1, &r_p2, &r_p1, &r_p1, 1, &r_p2, &r_p0, &r_p0},
	{1, &r_p2, &r_p1, &r_p1, 2, &r_p2, &r_p0, &r_p1},
	{2, &r_p2, &r_p1, &r_p0, 1, &r_p2, &r_p0, &r_p0},
	{1, &r_p1, &r_p0, &r_p0, 1, &r_p1, &r_p2, &r_p2},
	{1, &r_p2, &r_p1, &r_p1, 1, &r_p0, &r_p1, &r_p1},	// flat top
	{1, &r_p1, &r_p0, &r_p0, 1, &r_p2, &r_p0, &r_p0},	// flat top
	{1, &r_p0, &r_p2, &r_p2, 1, &r_p0, &r_p1, &r_p1},
};

// FIXME: some of these can become statics
static int	a_sstepxfrac, a_tstepxfrac, a_ststepxwhole;
static int	r_sstepx, r_tstepx, r_sstepy, r_tstepy;
static light3_t	r_lstepx, r_lstepy;
static zvalue_t	r_zistepx, r_zistepy;
static int	d_aspancount;

static spanpackage_t	*d_pedgespanpackage;

spanpackage_t	*triangle_spans, *triangles_max;

static int	d_sfrac, d_tfrac;
static light3_t d_light;
static zvalue_t	d_zi;
static int	d_ptexextrastep, d_sfracextrastep;
static int	d_tfracextrastep, d_ptexbasestep;
static light3_t	d_lightbasestep, d_lightextrastep;
static int	d_sfracbasestep, d_tfracbasestep;
static zvalue_t	d_ziextrastep, d_zibasestep;

void	(*d_pdrawspans)(const entity_t *currententity, spanpackage_t *pspanpackage);

static void R_PolysetSetEdgeTable(void);
static void R_RasterizeAliasPolySmooth(const entity_t *currententity);

// ======================
// 64 65 66 67 68 69 70 71   72 73 74 75 76 77 78 79
static const byte irtable[256] = {
	79, 78, 77, 76, 75, 74, 73, 72,		// black/white
	71, 70, 69, 68, 67, 66, 65, 64,
	64, 65, 66, 67, 68, 69, 70, 71,		// dark taupe
	72, 73, 74, 75, 76, 77, 78, 79,

	64, 65, 66, 67, 68, 69, 70, 71,		// slate grey
	72, 73, 74, 75, 76, 77, 78, 79,
	208, 208, 208, 208, 208, 208, 208, 208,	// unused?'
	64, 66, 68, 70, 72, 74, 76, 78,		// dark yellow

	64, 65, 66, 67, 68, 69, 70, 71,		// dark red
	72, 73, 74, 75, 76, 77, 78, 79,
	64, 65, 66, 67, 68, 69, 70, 71,		// grey/tan
	72, 73, 74, 75, 76, 77, 78, 79,

	64, 66, 68, 70, 72, 74, 76, 78,		// chocolate
	68, 67, 66, 65, 64, 65, 66, 67,		// mauve / teal
	68, 69, 70, 71, 72, 73, 74, 75,
	76, 76, 77, 77, 78, 78, 79, 79,

	64, 65, 66, 67, 68, 69, 70, 71,		// more mauve
	72, 73, 74, 75, 76, 77, 78, 79,
	64, 65, 66, 67, 68, 69, 70, 71,		// olive
	72, 73, 74, 75, 76, 77, 78, 79,

	64, 65, 66, 67, 68, 69, 70, 71,		// maroon
	72, 73, 74, 75, 76, 77, 78, 79,
	64, 65, 66, 67, 68, 69, 70, 71,		// sky blue
	72, 73, 74, 75, 76, 77, 78, 79,

	64, 65, 66, 67, 68, 69, 70, 71,		// olive again
	72, 73, 74, 75, 76, 77, 78, 79,
	64, 65, 66, 67, 68, 69, 70, 71,		// nuclear green
	64, 65, 66, 67, 68, 69, 70, 71,		// bright yellow

	64, 65, 66, 67, 68, 69, 70, 71,		// fire colors
	72, 73, 74, 75, 76, 77, 78, 79,
	208, 208, 64, 64, 70, 71, 72, 64,		// mishmash1
	66, 68, 70, 64, 65, 66, 67, 68};		// mishmash2

// ======================

#ifdef YQ2_OPENFPGA

/* palookup slot 0 holds this colormap (shared by the alias and world
 * triangle paths and the span-record path) */
static const pixel_t *gpu_alias_colormap_for;
static uint32_t gpu_alias_colormap_gen;

void
R_EnsureGPUColormap(void)
{
	uint32_t gen = OFQ2_TexGeneration();

	/* Re-set when the palette changes OR a level reset (OFQ2_TexReset)
	 * bumped the generation — the latter wipes the fast colormap copy even
	 * though vid_colormap's pointer is unchanged. of_texture co-locates the
	 * colormap in fast + SDRAM and moves GPU_PALOOKUP_BASE with the domain. */
	if (gpu_alias_colormap_for != vid_colormap || gpu_alias_colormap_gen != gen)
	{
		OFQ2_TexSetColormap(vid_colormap, 64 * 256);
		gpu_alias_colormap_for = vid_colormap;
		gpu_alias_colormap_gen = gen;
	}
}

/*
================
R_DrawTriangleGPU

Submit one alias triangle to the hardware edge walker
(CMD_DRAW_PARAM_TRI). Returns false to fall back to the CPU
rasterizer (colored per-vertex light, degenerate/sliver planes,
plane-anchor overflow). See the encode notes above
R_PolysetDrawSpans8_GPU.
================
*/
static qboolean
R_DrawTriangleGPU(const entity_t *currententity,
		const finalvert_t *a, const finalvert_t *b, const finalvert_t *c)
{
	ofq2_param_span_list_t params;
	const compactvert_t *p0 = &a->cv, *p1 = &b->cv, *p2 = &c->cv;
	const pixel_t *pskin = r_affinetridesc.pskin;
	const int skinwidth = r_affinetridesc.skinwidth;
	float inv_det, f0, f1, f2, du, dv, f00;
	float zv0f, zv1f, zv2f;
	float plane[4][3];	/* [attr0 s, attr1 t, attr2 zv, light] x {origin, du, dv} */
	int16_t vx[3], vy[3];
	int i;

	/* one light channel only; colored per-vertex light needs the CPU
	 * drawer's three-channel R_ApplyLight */
	if (p0->l[0] != p0->l[1] || p0->l[0] != p0->l[2] ||
		p1->l[0] != p1->l[1] || p1->l[0] != p1->l[2] ||
		p2->l[0] != p2->l[1] || p2->l[0] != p2->l[2])
	{
		return false;
	}

	if (!pskin || skinwidth <= 0 || skinwidth > 0xFFFF)
	{
		return false;
	}

	/* vertex x is signed Q12.4 in an int16: screen columns above 2047
	 * would wrap (only reachable at >=2048-wide modes, not the 320x240
	 * target — guard anyway) */
	if (r_refdef.vrectright > 2047 || r_refdef.vrectbottom > 32767)
	{
		return false;
	}

	/* colormap (palookup) upload + fetch-domain routing via the fast-aware
	 * path (same as the world): R_EnsureGPUColormap uploads the fast colormap
	 * copy BEFORE the flip, then route to where this skin lives (CRAM1/SDRAM).
	 * Per-triangle is a no-op once the domain is set; restored to SDRAM at the
	 * end of R_DrawAliasModel for interleaved bmodels/sprites. */
	R_EnsureGPUColormap();
	OFQ2_TexBindDomain(r_affinetridesc.skin_ftex);
	/* skins are immutable after load; one writeback per skin */
	OFQ2_CacheCleanOnce(pskin,
		(uint32_t)(skinwidth * r_affinetridesc.skinheight));

	/* Hardware vertex-triangle path (CMD_DRAW_VERT_TRI): the GPU
	 * derives all four planes (s*zi, t*zi, zi, light) from the raw
	 * per-vertex values — no CPU 2x2 solve. We just convert units and
	 * stream. Strictly better than the param-tri plane-fit below; that
	 * stays as the fallback for bitstreams without the cap. */
	if (OFQ2_Supports(OFQ2_CAP_VERT_TRI))
	{
		ofq2_tri_state_t st;
		const compactvert_t *vp[3];
		int16_t tx[3], ty[3];
		int32_t ts[3], tt[3], tzi[3];
		uint8_t tl[3];
		int k;

		memset(&st, 0, sizeof(st));
		st.fb_base = (uint32_t)(uintptr_t)d_viewbuffer;
		st.fb_major_step = vid_buffer_width;
		st.fb_minor_step = 1;
		st.tex_addr = r_affinetridesc.skin_ftex->addr;
		st.tex_width = (uint16_t)skinwidth;
		st.flags = OFQ2_EMIT_COLORMAP;
		st.colormap_id = 0;
		st.z_mode = (gpu_tri_mode == 2) ? OFQ2_PARAM_Z_NONE
			: OFQ2_PARAM_Z_TEST_WRITE;
		st.clamp_min[0] = 0;
		st.clamp_max[0] = (skinwidth << SHIFT16XYZ) - 1;
		st.clamp_min[1] = 0;
		st.clamp_max[1] = (r_affinetridesc.skinheight << SHIFT16XYZ) - 1;
		if (gpu_tri_mode != 2)
		{
			st.z_base = (uint32_t)(uintptr_t)d_pzbuffer;
			st.z_major_step = (int32_t)vid_buffer_width *
				(int32_t)sizeof(zbuf_t);
			st.z_minor_step = (int32_t)sizeof(zbuf_t);
		}
		st.clip_x0 = (int16_t)r_refdef.vrect.x;
		st.clip_x1 = (int16_t)r_refdef.vrectright;
		st.clip_y0 = (int16_t)r_refdef.vrect.y;
		st.clip_y1 = (int16_t)r_refdef.vrectbottom;

		vp[0] = p0;
		vp[1] = p1;
		vp[2] = p2;
		for (k = 0; k < 3; k++)
		{
			const compactvert_t *vk = vp[k];
			int row = (vk->l[0] >> 8);

			tx[k] = (int16_t)(vk->u << 4);
			ty[k] = (int16_t)vk->v;
			/* RAW asset texel, Q16.16: cv.s/t are model-skin space,
			 * scaled to the loaded asset like the CPU drawers */
			ts[k] = (int32_t)((float)vk->s * r_affinetridesc.scalewidth);
			tt[k] = (int32_t)((float)vk->t * r_affinetridesc.scaleheight);
			/* zi Q16.16 of 1/z (cv.zi is lzi*0x8000*65536; >>15
			 * gives (1/z)*65536). The depth-hack *3 cancels in the
			 * s,t ratio and Z_NONE skips the test. */
			tzi[k] = (int32_t)(vk->zi >> 15);
			if (row < 0) row = 0;
			else if (row > 63) row = 63;
			tl[k] = (uint8_t)row;
		}

		OFQ2_SetTriState(&st);
		if (OFQ2_DrawVertTri(tx, ty, ts, tt, tzi, tl))
		{
			if (gpu_tri_mode != 2)
			{
				VID_DamageZBuffer(r_refdef.vrect.x, r_refdef.vrect.y);
				VID_DamageZBuffer(r_refdef.vrectright,
					r_refdef.vrectbottom);
			}

			{
				static qboolean announced;

				if (!announced)
				{
					announced = true;
					Com_Printf("openfpgaOS: GPU vertex-triangle "
						"alias path active\n");
				}
			}
			return true;
		}
		/* DrawVertTri only fails if the sticky state wasn't current;
		 * fall through to the param-tri plane fit below. */
	}

	/* d_xdenom (2x signed area) was just computed by the caller and is
	 * strictly negative here */
	inv_det = 1.0f / (float)d_xdenom;

	/* z attr: the RTL's z halfword is attr2's bits [16:1]; the CPU
	 * writes lzi>>16, so attr2 = lzi>>15 */
	zv0f = (float)(p0->zi >> 15);
	zv1f = (float)(p1->zi >> 15);
	zv2f = (float)(p2->zi >> 15);

	for (i = 0; i < 4; i++)
	{
		switch (i)
		{
		case 0:	/* attr0: s numerator = s_asset_16.16 * zv / 65536.
			 * cv.s is MODEL skin space (md2 header dims); the loaded
			 * asset may differ — the CPU path multiplies by
			 * scalewidth (= asset_width / mdl skinwidth) in
			 * R_ProcessLeftEdge, so the encode must too. */
			f0 = (float)p0->s * r_affinetridesc.scalewidth *
				zv0f * (1.0f / 65536.0f);
			f1 = (float)p1->s * r_affinetridesc.scalewidth *
				zv1f * (1.0f / 65536.0f);
			f2 = (float)p2->s * r_affinetridesc.scalewidth *
				zv2f * (1.0f / 65536.0f);
			break;
		case 1:	/* attr1: t numerator (asset space, see case 0) */
			f0 = (float)p0->t * r_affinetridesc.scaleheight *
				zv0f * (1.0f / 65536.0f);
			f1 = (float)p1->t * r_affinetridesc.scaleheight *
				zv1f * (1.0f / 65536.0f);
			f2 = (float)p2->t * r_affinetridesc.scaleheight *
				zv2f * (1.0f / 65536.0f);
			break;
		case 2:	/* attr2: zv plane (divisor and z source) */
			f0 = zv0f;
			f1 = zv1f;
			f2 = zv2f;
			break;
		default: /* light plane, Q6.16 in a 24-bit window */
			f0 = (float)(p0->l[0] << 8);
			f1 = (float)(p1->l[0] << 8);
			f2 = (float)(p2->l[0] << 8);
			break;
		}

		/* plane through the three vertices; same determinant layout as
		 * the caller's d_xdenom = (u0-u2)(v0-v1) - (u0-u1)(v0-v2) */
		du = ((f0 - f1) * (float)(p0->v - p2->v) -
			(f0 - f2) * (float)(p0->v - p1->v)) * -inv_det;
		dv = ((f0 - f2) * (float)(p0->u - p1->u) -
			(f0 - f1) * (float)(p0->u - p2->u)) * -inv_det;
		f00 = f0 - du * (float)p0->u - dv * (float)p0->v;

		/* saturation guards: sliver triangles blow the gradients up
		 * and extrapolating to screen (0,0) can overflow. The s/t/z
		 * planes are full int32 in the RTL; the LIGHT plane is a
		 * signed 24-bit register (gpu_core.v keeps data[23:0]) — out
		 * of range there wraps, so use the tight bound the span path
		 * uses. */
		{
			const float lim = (i == 3) ? 8388607.0f : 2.1e9f;

			if (f00 < -lim || f00 > lim ||
				du < -lim || du > lim ||
				dv < -lim || dv > lim)
			{
				return false;
			}
		}

		plane[i][0] = f00;
		plane[i][1] = du;
		plane[i][2] = dv;
	}

	memset(&params, 0, sizeof(params));
	params.fb_base = (uint32_t)(uintptr_t)d_viewbuffer;
	params.fb_major_step = vid_buffer_width;
	params.fb_minor_step = 1;
	params.tex_addr = r_affinetridesc.skin_ftex->addr;
	params.tex_width = (uint16_t)skinwidth;
	params.flags = OFQ2_EMIT_COLORMAP;
	params.colormap_id = 0;
	params.attr_mode = OFQ2_PARAM_ATTR_PERSP;
	params.span_axis = OFQ2_PARAM_AXIS_X;
	params.z_mode = (gpu_tri_mode == 2) ? OFQ2_PARAM_Z_NONE
		: OFQ2_PARAM_Z_TEST_WRITE;

	for (i = 0; i < 3; i++)
	{
		params.attr_origin[i] = (int32_t)plane[i][0];
		params.attr_du[i] = (int32_t)plane[i][1];
		params.attr_dv[i] = (int32_t)plane[i][2];
	}
	params.light_origin = (int32_t)plane[3][0];
	params.light_du = (int32_t)plane[3][1];
	params.light_dv = (int32_t)plane[3][2];

	/* clamp s,t into the skin: the walker's ceil fill can sample a
	 * sub-texel outside the CPU path's exact edge math */
	params.clamp_min[0] = 0;
	params.clamp_max[0] = (skinwidth << SHIFT16XYZ) - 1;
	params.clamp_min[1] = 0;
	params.clamp_max[1] = (r_affinetridesc.skinheight << SHIFT16XYZ) - 1;

	if (gpu_tri_mode == 2)
	{
		params.z_base = 0;
		params.z_major_step = 0;
		params.z_minor_step = 0;
	}
	else
	{
		params.z_base = (uint32_t)(uintptr_t)d_pzbuffer;
		params.z_major_step = (int32_t)vid_buffer_width *
			(int32_t)sizeof(zbuf_t);
		params.z_minor_step = (int32_t)sizeof(zbuf_t);
	}

	vx[0] = (int16_t)(p0->u << 4);
	vy[0] = (int16_t)p0->v;
	vx[1] = (int16_t)(p1->u << 4);
	vy[1] = (int16_t)p1->v;
	vx[2] = (int16_t)(p2->u << 4);
	vy[2] = (int16_t)p2->v;

	if (!OFQ2_DrawParamTri(&params, vx, vy,
		(int16_t)r_refdef.vrect.x, (int16_t)r_refdef.vrectright,
		(int16_t)r_refdef.vrect.y, (int16_t)r_refdef.vrectbottom))
	{
		return false;
	}

	if (gpu_tri_mode != 2)
	{
		/* GPU co-writes depth */
		VID_DamageZBuffer(r_refdef.vrect.x, r_refdef.vrect.y);
		VID_DamageZBuffer(r_refdef.vrectright, r_refdef.vrectbottom);
	}

	{
		static qboolean announced;

		if (!announced)
		{
			announced = true;
			Com_Printf("openfpgaOS: GPU triangle walker active (%s)\n",
				gpu_tri_mode == 2 ? "viewmodel" : "z-tested");
		}
	}

	return true;
}

#endif /* YQ2_OPENFPGA */

/*
================
R_DrawTriangle
================
*/
int
R_DrawTriangleArea(const finalvert_t *a, const finalvert_t *b, const finalvert_t *c)
{
	/* 2x signed screen area: <0 front-facing, 0 degenerate/backface.
	 * Lets the caller cull before the per-triangle s/t insert. */
	int dv0_ab = a->cv.u - b->cv.u;
	int dv1_ab = a->cv.v - b->cv.v;
	int dv0_ac, dv1_ac;

	if ( !( dv0_ab | dv1_ab ) )
		return 0;

	dv0_ac = a->cv.u - c->cv.u;
	dv1_ac = a->cv.v - c->cv.v;

	if ( !( dv0_ac | dv1_ac ) )
		return 0;

	return ( dv0_ac * dv1_ab ) - ( dv0_ab * dv1_ac );
}

/* Draw a front-facing triangle whose d_xdenom is already set (<0).
 * Split out of R_DrawTriangle so R_AliasPreparePoints can backface-cull
 * before paying the s/t insert. */
void
R_DrawTriangleAccepted(const entity_t *currententity, const finalvert_t *a,
		const finalvert_t *b, const finalvert_t *c)
{
#ifdef YQ2_OPENFPGA
	if (gpu_tri_mode && R_DrawTriangleGPU(currententity, a, b, c))
	{
		return;
	}
#endif

	memcpy(&r_p0, &a->cv, sizeof(compactvert_t));
	memcpy(&r_p1, &b->cv, sizeof(compactvert_t));
	memcpy(&r_p2, &c->cv, sizeof(compactvert_t));

	R_PolysetSetEdgeTable ();
	R_RasterizeAliasPolySmooth(currententity);
}

void
R_DrawTriangle(const entity_t *currententity, const finalvert_t *a, const finalvert_t *b, const finalvert_t *c)
{
	d_xdenom = R_DrawTriangleArea(a, b, c);

	if ( d_xdenom < 0 )
	{
		R_DrawTriangleAccepted(currententity, a, b, c);
	}
}

/* Draw a triangle whose 2x signed area was already computed (and found
 * front-facing) by the caller's backface cull, so we skip recomputing it. */
void
R_DrawTrianglePrearea(const entity_t *currententity, const finalvert_t *a,
		const finalvert_t *b, const finalvert_t *c, int area)
{
	d_xdenom = area;
	R_DrawTriangleAccepted(currententity, a, b, c);
}

static void
R_PushEdgesSpan(int u, int v, int count,
		pixel_t* d_ptex, int d_sfrac, int d_tfrac, light3_t d_light, zvalue_t d_zi)
{
	d_pedgespanpackage->u = u;
	d_pedgespanpackage->v = v;
	d_pedgespanpackage->count = count;
	d_pedgespanpackage->ptex = d_ptex;

	d_pedgespanpackage->sfrac = d_sfrac;
	d_pedgespanpackage->tfrac = d_tfrac;

	// FIXME: need to clamp l, s, t, at both ends?
	memcpy(d_pedgespanpackage->light, d_light, sizeof(light3_t));
	d_pedgespanpackage->zi = d_zi;

	d_pedgespanpackage++;
}

/*
===================
R_PolysetScanLeftEdge_C
====================
*/
static void
R_PolysetScanLeftEdge_C(int height, pixel_t *d_ptex, int u, int v)
{
	do
	{
		R_PushEdgesSpan(u, v, d_aspancount,
				d_ptex, d_sfrac, d_tfrac, d_light, d_zi);

		v ++;
		u += ubasestep;
		d_aspancount += ubasestep;

		errorterm += erroradjustup;
		if (errorterm >= 0)
		{
			int i;

			// addtional step for compensate error
			u ++;
			d_aspancount ++;

			d_ptex += d_ptexextrastep;
			d_sfrac += d_sfracextrastep;
			d_ptex += d_sfrac >> SHIFT16XYZ;

			d_sfrac &= 0xFFFF;
			d_tfrac += d_tfracextrastep;
			if (d_tfrac & 0x10000)
			{
				d_ptex += r_affinetridesc.skinwidth;
				d_tfrac &= 0xFFFF;
			}

			for(i=0; i<3; i++)
				d_light[i] += d_lightextrastep[i];

			d_zi += d_ziextrastep;
			errorterm -= erroradjustdown;
		}
		else
		{
			int i;

			d_ptex += d_ptexbasestep;
			d_sfrac += d_sfracbasestep;
			d_ptex += d_sfrac >> SHIFT16XYZ;
			d_sfrac &= 0xFFFF;
			d_tfrac += d_tfracbasestep;
			if (d_tfrac & 0x10000)
			{
				d_ptex += r_affinetridesc.skinwidth;
				d_tfrac &= 0xFFFF;
			}

			for(i=0; i<3; i++)
				d_light[i] += d_lightbasestep[i];

			d_zi += d_zibasestep;
		}
	} while (--height);
}

/*
===================
FloorDivMod

Returns mathematically correct (floor-based) quotient and remainder for
numer and denom, both of which should contain no fractional part. The
quotient must fit in 32 bits.
FIXME: GET RID OF THIS! (FloorDivMod)
====================
*/
static void
FloorDivMod(int numer, int denom, int *quo, int *rem)
{
	int q, r;

// just exclude ARM32 with FPU, e.g. Pi 1
#if defined(__i386__) || defined(__amd64__)
	q = numer / denom;
	r = numer - q * denom;

	if (-1/2 || 1/-2 || -1/-2) {
		// long live C89
		if (r < 0 && r < denom) {
			q += 1;
			r -= denom;
		}
	}
	else
	{
		// C99 always truncates to 0
		if ((numer ^ denom) < 0 && r != 0)
		{
			q -= 1;
			r += denom;
		}
	}

	if ((numer < 0) ^ (denom < 0))
	{
		assert(q <= 0);
	}
	else
	{
		assert(q >= 0);
	}

	if (denom < 0)
	{
		assert(r > denom && r <= 0);
	}
	else
	{
		assert(r >= 0 && r < denom);
	}
#else
	// numer and denom carry no fractional part (fixed8_t integers), so do
	// the floored divide entirely in integer arithmetic: same result as the
	// old floorf() path (quotient floored, remainder takes the sign of denom,
	// 0 <= r < denom for denom > 0) without any softfloat divides.
	q = numer / denom;
	r = numer - q * denom;
	if (r != 0 && ((numer ^ denom) < 0))
	{
		q--;
		r += denom;
	}
#endif
	*quo = q;
	*rem = r;
}

/*
===================
R_PolysetSetUpForLineScan
====================
*/
static void
R_PolysetSetUpForLineScan(fixed8_t startvertu, fixed8_t startvertv,
		fixed8_t endvertu, fixed8_t endvertv)
{
	int tm, tn;

	tm = endvertu - startvertu;
	tn = endvertv - startvertv;

	errorterm = -1;
	erroradjustdown = tn;

	FloorDivMod (tm, tn, &ubasestep, &erroradjustup);
}

/*
================
R_PolysetCalcGradients
================
*/
static void
R_PolysetCalcGradients (int skinwidth)
{
	float	xstepdenominv, ystepdenominv, t0, t1;
	float	p01_minus_p21, p11_minus_p21, p00_minus_p20, p10_minus_p20;
	int i;

	p00_minus_p20 = r_p0.u - r_p2.u;
	p01_minus_p21 = r_p0.v - r_p2.v;
	p10_minus_p20 = r_p1.u - r_p2.u;
	p11_minus_p21 = r_p1.v - r_p2.v;

	xstepdenominv = 1.0 / (float)d_xdenom;

	ystepdenominv = -xstepdenominv;

	// ceil () for light so positive steps are exaggerated, negative steps
	// diminished,  pushing us away from underflow toward overflow. Underflow is
	// very visible, overflow is very unlikely, because of ambient lighting
	for (i=0; i<3; i++)
	{
		t0 = r_p0.l[i] - r_p2.l[i];
		t1 = r_p1.l[i] - r_p2.l[i];
		r_lstepx[i] = (int)
				ceil((t1 * p01_minus_p21 - t0 * p11_minus_p21) * xstepdenominv);
		r_lstepy[i] = (int)
				ceil((t1 * p00_minus_p20 - t0 * p10_minus_p20) * ystepdenominv);
	}

	t0 = r_p0.s - r_p2.s;
	t1 = r_p1.s - r_p2.s;
	r_sstepx = (int)((t1 * p01_minus_p21 - t0 * p11_minus_p21) *
			xstepdenominv);
	r_sstepy = (int)((t1 * p00_minus_p20 - t0* p10_minus_p20) *
			ystepdenominv);

	t0 = r_p0.t - r_p2.t;
	t1 = r_p1.t - r_p2.t;
	r_tstepx = (int)((t1 * p01_minus_p21 - t0 * p11_minus_p21) *
			xstepdenominv);
	r_tstepy = (int)((t1 * p00_minus_p20 - t0 * p10_minus_p20) *
			ystepdenominv);

	t0 = r_p0.zi - r_p2.zi;
	t1 = r_p1.zi - r_p2.zi;
	r_zistepx = (int)((t1 * p01_minus_p21 - t0 * p11_minus_p21) *
			xstepdenominv);
	r_zistepy = (int)((t1 * p00_minus_p20 - t0 * p10_minus_p20) *
			ystepdenominv);

	{
		a_sstepxfrac = r_sstepx & 0xFFFF;
		a_tstepxfrac = r_tstepx & 0xFFFF;
	}

	a_ststepxwhole = skinwidth * (r_tstepx >> SHIFT16XYZ) + (r_sstepx >> SHIFT16XYZ);
}


/*
================
R_PolysetDrawSpans8
================
*/
void
R_PolysetDrawSpans8_33(const entity_t *currententity, spanpackage_t *pspanpackage)
{
	pixel_t		*lpdest;
	pixel_t		*lptex;
	int		lsfrac, ltfrac;
	light3_t	llight;
	zvalue_t	lzi;
	zbuf_t	*lpz;

#ifdef YQ2_OPENFPGA
	/* CPU z-test/blend against GPU-written depth and pixels. */
	OFQ2_PrepareForCPU();
#endif

	do
	{
		int lcount;

		lcount = d_aspancount - pspanpackage->count;

		errorterm += erroradjustup;
		d_aspancount += ubasestep;

		if (errorterm >= 0)
		{
			// addtional step for compensate error
			d_aspancount ++;
			errorterm -= erroradjustdown;
		}

		if (lcount > 0)
		{
			int	pos_shift = (pspanpackage->v * vid_buffer_width) + pspanpackage->u;

			lpdest = d_viewbuffer + pos_shift;
			lpz = d_pzbuffer + pos_shift;
			lptex = pspanpackage->ptex;
			lsfrac = pspanpackage->sfrac;
			ltfrac = pspanpackage->tfrac;
			memcpy(llight, pspanpackage->light, sizeof(light3_t));
			lzi = pspanpackage->zi;

			do
			{
				int i;

				if ((lzi >> SHIFT16XYZ) >= *lpz)
				{
					int temp = R_ApplyLight(*lptex, llight);

					*lpdest = vid_alphamap[temp + *lpdest*256];
				}
				lpdest++;
				lzi += r_zistepx;
				lpz++;
				for(i=0; i<3; i++)
					llight[i] += r_lstepx[i];
				lptex += a_ststepxwhole;
				lsfrac += a_sstepxfrac;
				lptex += lsfrac >> SHIFT16XYZ;
				lsfrac &= 0xFFFF;
				ltfrac += a_tstepxfrac;
				if (ltfrac & 0x10000)
				{
					lptex += r_affinetridesc.skinwidth;
					ltfrac &= 0xFFFF;
				}
			} while (--lcount);
		}

		pspanpackage++;
	} while (pspanpackage->count != INT_MIN);
}

void
R_PolysetDrawSpansConstant8_33(const entity_t *currententity, spanpackage_t *pspanpackage)
{
	pixel_t		*lpdest;
	int		lzi;
	zbuf_t	*lpz;

#ifdef YQ2_OPENFPGA
	/* CPU z-test/blend against GPU-written depth and pixels. */
	OFQ2_PrepareForCPU();
#endif

	do
	{
		int lcount;

		lcount = d_aspancount - pspanpackage->count;

		errorterm += erroradjustup;
		d_aspancount += ubasestep;

		if (errorterm >= 0)
		{
			// addtional step for compensate error
			d_aspancount ++;
			errorterm -= erroradjustdown;
		}

		if (lcount > 0)
		{
			int	pos_shift = (pspanpackage->v * vid_buffer_width) + pspanpackage->u;

			lpdest = d_viewbuffer + pos_shift;
			lpz = d_pzbuffer + pos_shift;
			lzi = pspanpackage->zi;

			do
			{
				if ((lzi >> SHIFT16XYZ) >= *lpz)
				{
					*lpdest = vid_alphamap[r_aliasblendcolor + *lpdest*256];
				}
				lpdest++;
				lzi += r_zistepx;
				lpz++;
			} while (--lcount);
		}

		pspanpackage++;
	} while (pspanpackage->count != INT_MIN);
}

void
R_PolysetDrawSpans8_66(const entity_t *currententity, spanpackage_t *pspanpackage)
{
	pixel_t		*lpdest;
	pixel_t		*lptex;
	int		lsfrac, ltfrac;
	light3_t	llight;
	zvalue_t	lzi;
	zbuf_t	*lpz;

#ifdef YQ2_OPENFPGA
	/* CPU z-test/blend against GPU-written depth and pixels. */
	OFQ2_PrepareForCPU();
#endif

	do
	{
		int lcount;

		lcount = d_aspancount - pspanpackage->count;

		errorterm += erroradjustup;
		d_aspancount += ubasestep;

		if (errorterm >= 0)
		{
			// addtional step for compensate error
			d_aspancount ++;
			errorterm -= erroradjustdown;
		}

		if (lcount > 0)
		{
			int	pos_shift = (pspanpackage->v * vid_buffer_width) + pspanpackage->u;
			qboolean	zdamaged = false;

			lpdest = d_viewbuffer + pos_shift;
			lpz = d_pzbuffer + pos_shift;
			lptex = pspanpackage->ptex;
			lsfrac = pspanpackage->sfrac;
			ltfrac = pspanpackage->tfrac;
			memcpy(llight, pspanpackage->light, sizeof(light3_t));
			lzi = pspanpackage->zi;

			do
			{
				int i;

				if ((lzi >> SHIFT16XYZ) >= *lpz)
				{
					int temp = R_ApplyLight(*lptex, llight);

					*lpdest = vid_alphamap[temp*256 + *lpdest];
					*lpz = lzi >> SHIFT16XYZ;
					zdamaged = true;
				}
				lpdest++;
				lzi += r_zistepx;
				lpz++;
				for(i=0; i<3; i++)
					llight[i] += r_lstepx[i];
				lptex += a_ststepxwhole;
				lsfrac += a_sstepxfrac;
				lptex += lsfrac >> SHIFT16XYZ;
				lsfrac &= 0xFFFF;
				ltfrac += a_tstepxfrac;
				if (ltfrac & 0x10000)
				{
					lptex += r_affinetridesc.skinwidth;
					ltfrac &= 0xFFFF;
				}
			} while (--lcount);

			if (zdamaged)
			{
				// damaged only current line
				VID_DamageZBuffer(pspanpackage->u, pspanpackage->v);
				VID_DamageZBuffer(
					pspanpackage->u + d_aspancount - pspanpackage->count,
					pspanpackage->v);
			}
		}

		pspanpackage++;
	} while (pspanpackage->count != INT_MIN);
}

void
R_PolysetDrawSpansConstant8_66(const entity_t *currententity, spanpackage_t *pspanpackage)
{
	pixel_t		*lpdest;
	zvalue_t	lzi;
	zbuf_t	*lpz;

#ifdef YQ2_OPENFPGA
	/* CPU z-test/blend against GPU-written depth and pixels. */
	OFQ2_PrepareForCPU();
#endif

	do
	{
		int lcount;

		lcount = d_aspancount - pspanpackage->count;

		errorterm += erroradjustup;
		d_aspancount += ubasestep;

		if (errorterm >= 0)
		{
			// addtional step for compensate error
			d_aspancount ++;
			errorterm -= erroradjustdown;
		}

		if (lcount > 0)
		{
			int	pos_shift = (pspanpackage->v * vid_buffer_width) + pspanpackage->u;
			qboolean	zdamaged = false;

			lpdest = d_viewbuffer + pos_shift;
			lpz = d_pzbuffer + pos_shift;
			lzi = pspanpackage->zi;

			do
			{
				if ((lzi >> SHIFT16XYZ) >= *lpz)
				{
					*lpdest = vid_alphamap[r_aliasblendcolor*256 + *lpdest];
					zdamaged = true;
				}
				lpdest++;
				lzi += r_zistepx;
				lpz++;
			} while (--lcount);

			if (zdamaged)
			{
				// damaged only current line
				VID_DamageZBuffer(pspanpackage->u, pspanpackage->v);
				VID_DamageZBuffer(
					pspanpackage->u + d_aspancount - pspanpackage->count,
					pspanpackage->v);
			}
		}

		pspanpackage++;
	} while (pspanpackage->count != INT_MIN);
}

void
R_PolysetDrawSpans8_Opaque (const entity_t *currententity, spanpackage_t *pspanpackage)
{
#ifdef YQ2_OPENFPGA
	/* CPU z-test/blend against GPU-written depth and pixels. */
	OFQ2_PrepareForCPU();
#endif

	do
	{
		int lcount;

		lcount = d_aspancount - pspanpackage->count;
		errorterm += erroradjustup;
		d_aspancount += ubasestep;

		if (errorterm >= 0)
		{
			// addtional step for compensate error
			d_aspancount ++;
			errorterm -= erroradjustdown;
		}

		if (lcount > 0)
		{
			int		lsfrac, ltfrac;
			pixel_t		*lpdest;
			pixel_t		*lptex;
			light3_t	llight;
			zvalue_t	lzi;
			zbuf_t	*lpz;
			int		pos_shift = (pspanpackage->v * vid_buffer_width) + pspanpackage->u;
			qboolean	zdamaged = false;

			lpdest = d_viewbuffer + pos_shift;
			lpz = d_pzbuffer + pos_shift;

			lptex = pspanpackage->ptex;
			lsfrac = pspanpackage->sfrac;
			ltfrac = pspanpackage->tfrac;
			memcpy(llight, pspanpackage->light, sizeof(light3_t));
			lzi = pspanpackage->zi;

			/* Loop-invariant, but the *lpdest pixel_t store aliases these
			 * int globals under strict aliasing so the compiler can't hoist
			 * it on its own — hoist it by hand. */
			qboolean lirgoggles =
				(r_newrefdef.rdflags & RDF_IRGOGGLES) &&
				(currententity->flags & RF_IR_VISIBLE);

			do
			{
				int i;

				if ((lzi >> SHIFT16XYZ) >= *lpz)
				{
					if (lirgoggles)
						*lpdest = vid_colormap[irtable[*lptex]];
					else
						*lpdest = R_ApplyLight(*lptex, llight);

					*lpz = lzi >> SHIFT16XYZ;
					zdamaged = true;
				}
				lpdest++;
				lzi += r_zistepx;
				lpz++;
				for(i=0; i<3; i++)
					llight[i] += r_lstepx[i];
				lptex += a_ststepxwhole;
				lsfrac += a_sstepxfrac;
				lptex += lsfrac >> SHIFT16XYZ;
				lsfrac &= 0xFFFF;
				ltfrac += a_tstepxfrac;
				if (ltfrac & 0x10000)
				{
					lptex += r_affinetridesc.skinwidth;
					ltfrac &= 0xFFFF;
				}
			} while (--lcount);

			if (zdamaged)
			{
				// damaged only current line
				VID_DamageZBuffer(pspanpackage->u, pspanpackage->v);
				VID_DamageZBuffer(
					pspanpackage->u + d_aspancount - pspanpackage->count,
					pspanpackage->v);
			}
		}

		pspanpackage++;
	} while (pspanpackage->count != INT_MIN);
}

#ifdef YQ2_OPENFPGA

/*
================
R_PolysetDrawSpans8_GPU

Lower one right-edge segment's spanpackages into a single z-tested
parametric span list (OFQ2_PARAM_Z_TEST_WRITE). Per-triangle attribute
planes come from the calc-gradients state; record origins are exact
because the left-edge stepping IS plane arithmetic (basestep/extrastep
decompose the plane steps, error-term-matched to the integer x walk).

The z plane is the package 16.16 zi rescaled so the RTL's z window
(sp_z_value[16:1]) reads the same 16-bit value the CPU writes
(lzi >> 16): attr2 = lzi >> 15. Light is one Q6.16 channel — colored
per-vertex light (channels differ) falls back to the CPU drawer, as do
plane-anchor overflows (sliver-triangle gradient blowup).

With OF_HW_GPU_PARAM_TRI the span-record walk above is superseded by
R_DrawTriangleGPU: the GPU's hardware edge walker generates the
per-scanline records itself from three vertices (CMD_DRAW_PARAM_TRI),
and the ATTR_PERSP re-encode lifts the affine+z header restriction —
z-tested world aliases render on the GPU, not just the depth-hack
viewmodel. Encode (anchored to the hardware-proven persp sprite path):
s_out_16.16 = (attr0/attr2)<<16 and the z halfword is attr2's bits
[16:1], so attr2's absolute scale is pinned by z: attr2_i = zi_i>>15
(zi in the engine's lzi convention), which forces
attr0_i = s_i_16.16 * attr2_i / 65536. Planes are fitted through the
three vertices with one reciprocal of the (already-computed) d_xdenom
area term. The span-record path below is retained as the fallback for
hardware without the walker.
================
*/

static ofq2_param_span_record_t gpu_alias_records[OFQ2_PARAM_SPAN_MAX_RECORDS];

/* The RTL only honours z modes with the perspective attr bit set, so
 * AFFINE+Z_TEST_WRITE commands are silently dropped (gpu_core.v header
 * gate). Until the path is re-encoded via ATTR_PERSP, the GPU draws
 * only the DEPTH-HACK viewmodel: it always wins the z test by design
 * (s_ziscale*3), so Z_NONE is visually equivalent — the same shape the
 * reference port shipped for its viewmodel. */
static qboolean gpu_alias_noz;

/* triangle-level HW walker mode, selected per entity in sw_alias.c:
 * 0 = off (CPU or span-record path), 1 = z-tested, 2 = z-less (the
 * depth-hack viewmodel, which always wins the z test by design) */
int gpu_tri_mode;

qboolean
R_PolysetGPUSpansEligible(const entity_t *currententity)
{
	if (!sw_gpu_alias || !sw_gpu_alias->value ||
		!OFQ2_Supports(OFQ2_CAP_PARAM_SPAN_LIST | OFQ2_CAP_PARAM_SPAN_ZTEST) ||
		!vid_buffer || d_viewbuffer != vid_buffer ||
		!d_pzbuffer || !vid_colormap)
	{
		return false;
	}

	/* IR goggles remap texels through irtable per pixel — CPU only. */
	if ((r_newrefdef.rdflags & RDF_IRGOGGLES) &&
		(currententity->flags & RF_IR_VISIBLE))
	{
		return false;
	}

	return true;
}

void
R_PolysetDrawSpans8_GPU(const entity_t *currententity, spanpackage_t *pspanpackage)
{
	spanpackage_t	*pstart = pspanpackage;
	const spanpackage_t	*first = NULL;
	uint32_t	nrec = 0;
	qboolean	overflow = false;
	int	base_u = 0, base_v = 0, max_u = 0, max_v = 0;
	int	saved_errorterm = errorterm;
	int	saved_aspancount = d_aspancount;

	/* The GPU interpolates a single light channel; colored per-vertex
	 * light needs R_ApplyLight's three-channel path. */
	if (r_lstepx[0] != r_lstepx[1] || r_lstepx[0] != r_lstepx[2] ||
		r_lstepy[0] != r_lstepy[1] || r_lstepy[0] != r_lstepy[2])
	{
		R_PolysetDrawSpans8_Opaque(currententity, pstart);
		return;
	}

	/* Walk the right edge exactly like the CPU drawer; collect one
	 * record per visible scanline (absolute coords, rebased below). */
	do
	{
		int lcount;

		lcount = d_aspancount - pspanpackage->count;

		errorterm += erroradjustup;
		d_aspancount += ubasestep;

		if (errorterm >= 0)
		{
			d_aspancount ++;
			errorterm -= erroradjustdown;
		}

		if (lcount > 0)
		{
			int	last_u = pspanpackage->u + lcount;

			if (nrec == OFQ2_PARAM_SPAN_MAX_RECORDS)
			{
				/* can't happen at handheld heights; route the
				 * whole segment to the CPU rather than drop spans */
				overflow = true;
			}

			if (!first)
			{
				first = pspanpackage;
				base_u = pspanpackage->u;
				base_v = pspanpackage->v;
				max_u = last_u;
				max_v = pspanpackage->v;
			}
			else
			{
				if (pspanpackage->u < base_u)
					base_u = pspanpackage->u;
				if (pspanpackage->v < base_v)
					base_v = pspanpackage->v;
				if (last_u > max_u)
					max_u = last_u;
				if (pspanpackage->v > max_v)
					max_v = pspanpackage->v;
			}

			if (!overflow)
			{
				gpu_alias_records[nrec].u = (uint16_t)pspanpackage->u;
				gpu_alias_records[nrec].v = (uint16_t)pspanpackage->v;
				gpu_alias_records[nrec].count = (uint16_t)lcount;
				nrec++;
			}
		}

		pspanpackage++;
	} while (pspanpackage->count != INT_MIN);

	if (!first)
	{
		return;		/* fully right-clipped segment: nothing visible */
	}

	if (overflow ||
		first->light[0] != first->light[1] ||
		first->light[0] != first->light[2])
	{
		errorterm = saved_errorterm;
		d_aspancount = saved_aspancount;
		R_PolysetDrawSpans8_Opaque(currententity, pstart);
		return;
	}

	{
		const pixel_t	*pskin = r_affinetridesc.pskin;
		const int	skinwidth = r_affinetridesc.skinwidth;
		ptrdiff_t	texoff = first->ptex - pskin;
		int	rel_u = base_u - first->u;
		int	rel_v = base_v - first->v;
		int64_t	s0, t0, zi0, l0, zv0, zvdu, zvdv, lq0, lqdu, lqdv;
		ofq2_param_span_list_t	params;
		uint32_t	i;

		if (texoff < 0 || skinwidth <= 0)
		{
			errorterm = saved_errorterm;
			d_aspancount = saved_aspancount;
			R_PolysetDrawSpans8_Opaque(currententity, pstart);
			return;
		}

		/* Reconstruct the 16.16 s/t accumulators at the first span
		 * start (any (s,t) split of the combined texel offset yields
		 * the same address — no clamps/masks, matching the CPU), then
		 * evaluate every plane at the batch origin (base_u, base_v). */
		s0 = ((int64_t)(texoff % skinwidth) << SHIFT16XYZ) + first->sfrac;
		t0 = ((int64_t)(texoff / skinwidth) << SHIFT16XYZ) + first->tfrac;
		zi0 = first->zi;
		l0 = first->light[0];

		s0 += (int64_t)rel_u * r_sstepx + (int64_t)rel_v * r_sstepy;
		t0 += (int64_t)rel_u * r_tstepx + (int64_t)rel_v * r_tstepy;
		zi0 += (int64_t)rel_u * r_zistepx + (int64_t)rel_v * r_zistepy;
		l0 += (int64_t)rel_u * r_lstepx[0] + (int64_t)rel_v * r_lstepy[0];

		/* RTL z window is sp_z_value[16:1]; CPU writes lzi >> 16. */
		zv0 = gpu_alias_noz ? 0 : (zi0 >> 15);
		zvdu = gpu_alias_noz ? 0 : (((int64_t)r_zistepx + 16384) >> 15);
		zvdv = gpu_alias_noz ? 0 : (((int64_t)r_zistepy + 16384) >> 15);

		/* Light plane is signed Q6.16, decoded from 24 bits. */
		lq0 = l0 << 8;
		lqdu = (int64_t)r_lstepx[0] << 8;
		lqdv = (int64_t)r_lstepy[0] << 8;

		if (s0 != (int32_t)s0 || t0 != (int32_t)t0 ||
			zv0 != (int32_t)zv0 ||
			lq0 < -(1 << 23) || lq0 > (1 << 23) - 1 ||
			lqdu < -(1 << 23) || lqdu > (1 << 23) - 1 ||
			lqdv < -(1 << 23) || lqdv > (1 << 23) - 1)
		{
			errorterm = saved_errorterm;
			d_aspancount = saved_aspancount;
			R_PolysetDrawSpans8_Opaque(currententity, pstart);
			return;
		}

		/* fast-aware colormap upload + route the fetch to this skin's tier
		 * (CRAM1/SDRAM), same as the world / vert-tri path. */
		R_EnsureGPUColormap();
		OFQ2_TexBindDomain(r_affinetridesc.skin_ftex);

		/* Skins are immutable after load; one writeback per skin. */
		OFQ2_CacheCleanOnce(pskin,
			(uint32_t)(skinwidth * r_affinetridesc.skinheight));

		memset(&params, 0, sizeof(params));
		params.fb_base = (uint32_t)(uintptr_t)
			(d_viewbuffer + (size_t)base_v * vid_buffer_width + base_u);
		params.fb_major_step = vid_buffer_width;
		params.fb_minor_step = 1;
		params.tex_addr = r_affinetridesc.skin_ftex->addr;
		params.tex_width = (uint16_t)skinwidth;
		params.flags = OFQ2_EMIT_COLORMAP;
		params.colormap_id = 0;
		params.attr_mode = OFQ2_PARAM_ATTR_AFFINE;
		params.span_axis = OFQ2_PARAM_AXIS_X;
		params.z_mode = gpu_alias_noz ? OFQ2_PARAM_Z_NONE
			: OFQ2_PARAM_Z_TEST_WRITE;
		params.attr_origin[0] = (int32_t)s0;
		params.attr_du[0] = r_sstepx;
		params.attr_dv[0] = r_sstepy;
		params.attr_origin[1] = (int32_t)t0;
		params.attr_du[1] = r_tstepx;
		params.attr_dv[1] = r_tstepy;
		params.attr_origin[2] = (int32_t)zv0;
		params.attr_du[2] = (int32_t)zvdu;
		params.attr_dv[2] = (int32_t)zvdv;
		params.light_origin = (int32_t)lq0;
		params.light_du = (int32_t)lqdu;
		params.light_dv = (int32_t)lqdv;
		if (gpu_alias_noz)
		{
			params.z_base = 0;
			params.z_major_step = 0;
			params.z_minor_step = 0;
		}
		else
		{
			params.z_base = (uint32_t)(uintptr_t)
				(d_pzbuffer + (size_t)base_v * vid_buffer_width + base_u);
			params.z_major_step = (int32_t)vid_buffer_width *
				(int32_t)sizeof(zbuf_t);
			params.z_minor_step = (int32_t)sizeof(zbuf_t);
		}

		for (i = 0; i < nrec; i++)
		{
			gpu_alias_records[i].u =
				(uint16_t)(gpu_alias_records[i].u - base_u);
			gpu_alias_records[i].v =
				(uint16_t)(gpu_alias_records[i].v - base_v);
		}

		if (!OFQ2_DrawParamSpanList(&params, gpu_alias_records, nrec))
		{
			errorterm = saved_errorterm;
			d_aspancount = saved_aspancount;
			R_PolysetDrawSpans8_Opaque(currententity, pstart);
			return;
		}

		/* GPU co-wrote depth: mark the segment's z bbox damaged. */
		VID_DamageZBuffer(base_u, base_v);
		VID_DamageZBuffer(max_u, max_v);

		{
			static qboolean announced;

			if (!announced)
			{
				announced = true;
				Com_Printf("openfpgaOS: GPU alias span path active\n");
			}
		}
	}
}

void
R_PolysetDrawSpans8_GPUNoZ(const entity_t *currententity, spanpackage_t *pspanpackage)
{
	gpu_alias_noz = true;
	R_PolysetDrawSpans8_GPU(currententity, pspanpackage);
	gpu_alias_noz = false;
}

#endif /* YQ2_OPENFPGA */

static void
R_ProcessLeftEdge(const compactvert_t *plefttop, const compactvert_t *prighttop,
		const compactvert_t *pleftbottom)
{
	light3_t working_lstepx;
	pixel_t	*d_ptex;
	int u, v;
	int s, t;
	int height;
	int i;

	u = plefttop->u;
	v = plefttop->v;
	d_aspancount = plefttop->u - prighttop->u;

	s = plefttop->s * r_affinetridesc.scalewidth;
	t = plefttop->t * r_affinetridesc.scaleheight;
	i = (s >> SHIFT16XYZ) + (t >> SHIFT16XYZ) * r_affinetridesc.skinwidth;
	d_ptex = &r_affinetridesc.pskin[i];
	d_sfrac = s & 0xFFFF;
	d_tfrac = t & 0xFFFF;

	memcpy(d_light, plefttop->l, sizeof(light3_t));
	d_zi = plefttop->zi;

	height = pleftbottom->v - plefttop->v;
	if (height == 1)
	{
		// skip calculations needed for 2+ spans
		R_PushEdgesSpan(u, v, d_aspancount,
				d_ptex, d_sfrac, d_tfrac, d_light, d_zi);
		return;
	}
	R_PolysetSetUpForLineScan(plefttop->u, plefttop->v,
				  pleftbottom->u, pleftbottom->v);

	// for negative steps in x along left edge, bias toward overflow rather than
	// underflow (sort of turning the floor () we did in the gradient calcs into
	// ceil (), but plus a little bit)
	t = ubasestep < 0;
	for (i = 0; i < 3; i++)
	{
		working_lstepx[i] = r_lstepx[i] - t;
	}

	// base steps for drawers
	s = r_sstepy + r_sstepx * ubasestep;
	t = r_tstepy + r_tstepx * ubasestep;
	d_ptexbasestep = (s >> SHIFT16XYZ) +
			 (t >> SHIFT16XYZ) * r_affinetridesc.skinwidth;
	d_sfracbasestep = s & 0xFFFF;
	d_tfracbasestep = t & 0xFFFF;

	for (i = 0; i < 3; i++)
	{
		d_lightbasestep[i] = r_lstepy[i] + working_lstepx[i] * ubasestep;
	}

	d_zibasestep = r_zistepy + r_zistepx * ubasestep;

	// extra steps for drawers
	s += r_sstepx;
	t += r_tstepx;
	d_ptexextrastep = (s >> SHIFT16XYZ) +
			  (t >> SHIFT16XYZ) * r_affinetridesc.skinwidth;
	d_sfracextrastep = s & 0xFFFF;
	d_tfracextrastep = t & 0xFFFF;

	for (i = 0; i < 3; i++)
	{
		d_lightextrastep[i] = d_lightbasestep[i] + working_lstepx[i];
	}

	d_ziextrastep = d_zibasestep + r_zistepx;

	R_PolysetScanLeftEdge_C(height, d_ptex, u, v);
}

/*
================
R_RasterizeAliasPolySmooth
================
*/
static void
R_RasterizeAliasPolySmooth(const entity_t *currententity)
{
	const compactvert_t *pleftbottom, *prightbottom;
	const compactvert_t *plefttop, *prighttop;
	spanpackage_t *pstart;
	int originalcount;
	int leftheight, rightheight;

	// set the s, t, and light gradients, which are consistent across
	// the triangle because being a triangle, things are affine
	R_PolysetCalcGradients (r_affinetridesc.skinwidth);

	plefttop = pedgetable->pleftedgevert0;
	prighttop = pedgetable->prightedgevert0;

	pleftbottom = pedgetable->pleftedgevert1;
	prightbottom = pedgetable->prightedgevert1;

	// make sure we have enough spans for the full height
	// plus 1 more for the list terminator.
	// vert2 in the edgetable is always the lowest.
	// (this is silly anyway, just allocate vid.height+1)
	leftheight = pedgetable->pleftedgevert2->v - plefttop->v;
	rightheight = pedgetable->prightedgevert2->v - prighttop->v;
	if (leftheight < rightheight)
		leftheight = rightheight;
	if (&triangle_spans[leftheight] >= triangles_max)
	{
		r_outoftriangles = true;
		return;
	}
	// init span allocation ptr
	d_pedgespanpackage = triangle_spans;

	// 1. scan out the top (and possibly only) part of the left edge
	R_ProcessLeftEdge(plefttop, prighttop, pleftbottom);

	// 2. scan out the bottom part of the left edge, if it exists
	if (pedgetable->numleftedges == 2)
	{
		plefttop = pleftbottom;
		pleftbottom = pedgetable->pleftedgevert2;

		R_ProcessLeftEdge(plefttop, prighttop, pleftbottom);
	}
	assert(d_pedgespanpackage <= triangles_max);

	// 3. scan out the top (and possibly only) part of the right edge,
	//  drawing spans that terminate on it
	rightheight = prightbottom->v - prighttop->v;

	// reset u delta before drawing the top
	d_aspancount = 0;

	// save for step 4
	pstart = &triangle_spans[rightheight];
	originalcount = pstart->count;
	// mark end of the spanpackages
	pstart->count = INT_MIN;

	R_PolysetSetUpForLineScan(prighttop->u, prighttop->v,
				  prightbottom->u, prightbottom->v);
	(*d_pdrawspans) (currententity, triangle_spans);

	// 4. scan out the bottom part of the right edge, if it exists
	if (pedgetable->numrightedges == 2)
	{
		// 4.1 restore the starting span count
		pstart->count = originalcount;

		d_aspancount = prightbottom->u - prighttop->u;

		// 4.2 shift verts like in step 2
		prighttop = prightbottom;
		prightbottom = pedgetable->prightedgevert2;

		// 4.3 increase right height
		rightheight += prightbottom->v - prighttop->v;

		// mark end of the spanpackages
		triangle_spans[rightheight].count = INT_MIN;

		R_PolysetSetUpForLineScan(prighttop->u, prighttop->v,
					  prightbottom->u, prightbottom->v);
		(*d_pdrawspans) (currententity, pstart);
	}
}

/*
================
R_PolysetSetEdgeTable
================
*/
static void
R_PolysetSetEdgeTable(void)
{
	int			edgetableindex;

	edgetableindex = 0;	// assume the vertices are already in
				//  top to bottom order

	//
	// determine which edges are right & left, and the order in which
	// to rasterize them
	//
	if (r_p0.v >= r_p1.v)
	{
		if (r_p0.v == r_p1.v)
		{
			if (r_p0.v < r_p2.v)
				pedgetable = &edgetables[2];
			else
				pedgetable = &edgetables[5];

			return;
		}
		else
		{
			edgetableindex = 1;
		}
	}

	if (r_p0.v == r_p2.v)
	{
		if (edgetableindex)
			pedgetable = &edgetables[8];
		else
			pedgetable = &edgetables[9];

		return;
	}
	else if (r_p1.v == r_p2.v)
	{
		if (edgetableindex)
			pedgetable = &edgetables[10];
		else
			pedgetable = &edgetables[11];

		return;
	}

	if (r_p0.v > r_p2.v)
		edgetableindex += 2;

	if (r_p1.v > r_p2.v)
		edgetableindex += 4;

	pedgetable = &edgetables[edgetableindex];
}
