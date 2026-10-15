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
// d_scan.c
//
// Portable C scan-level rasterization code, all pixel depths.

#include <stdint.h>

#include "header/local.h"

#ifdef YQ2_OPENFPGA
#include "openfpga/of_emit_q2.h"
#endif


#define SPANSTEP_SHIFT	4

byte	**warp_rowptr;
int	*warp_column;

#ifdef YQ2_OPENFPGA

extern cvar_t	*sw_texture_filtering;

/* Set by D_DrawSpansPow2 when the GPU span list co-wrote compatible
 * 16-bit depth for the surface, so sw_edge.c skips the CPU z-fill. */
qboolean	ofq2_skip_zspans;

/* Sky surfaces draw their color spans with real perspective gradients
 * but their depth as a constant at-infinity fill; the sky caller
 * clears this so the GPU doesn't co-write perspective z there. */
qboolean	ofq2_allow_combined_z = true;

/* Turbulent (water/slime/lava) spans keep their per-pixel sine warp on
 * the CPU, but write into cached scratch rows instead of the uncached
 * framebuffer alias; the GPU then streams each row to the screen.
 * Mirrors the Quake reference's d_turb_scratch_rows ring: when the
 * ring wraps we wait for the GPU and invalidate its texture cache
 * before rows are rewritten. */
#define D_TURB_SCRATCH_ROWS 128
#define D_TURB_SCRATCH_WIDTH 640

static byte d_turb_scratch_rows[D_TURB_SCRATCH_ROWS][D_TURB_SCRATCH_WIDTH]
	__attribute__((aligned(64)));
static int d_turb_scratch_row_next;

static byte *
D_AllocTurbScratchRow (void)
{
	if (d_turb_scratch_row_next >= D_TURB_SCRATCH_ROWS)
	{
		OFQ2_Finish();
		OFQ2_TextureCacheFlush();
		d_turb_scratch_row_next = 0;
	}

	return d_turb_scratch_rows[d_turb_scratch_row_next++];
}

static qboolean
D_TurbGPUEnabled (void)
{
	return D_GPUSpansEnabled() &&
		vid_buffer_width <= D_TURB_SCRATCH_WIDTH;
}

static void
D_EmitTurbScratchRow (pixel_t *fb_dest, byte *scratch, int count)
{
	OFQ2_CacheClean(scratch, (uint32_t)count);
	OFQ2_Blit((uint8_t *)fb_dest, vid_buffer_width, count, 1,
		scratch, count, 0);
}

static ofq2_param_span_record_t d_param_span_records[OFQ2_PARAM_SPAN_MAX_RECORDS];

/*
==============================================================================
World surfaces as hardware triangles (CMD_DRAW_PARAM_TRI).

Ported from the reference's D_GPU_WORLD_TRIS experiment (d_scan.c
R_DrawSurfaceTris and helpers), re-emitted through the param-tri
encoder the alias path proved: each visible surface polygon is
near-clipped, tessellated at texture-period tiles where it straddles
them, lit per VERTEX from blocklights[] (Gouraud), and drawn as
z-tested perspective triangles sampling the RAW mip texture with the
GPU colormap. The surface cache is not touched at all — lightstyle
and dynamic-light changes only alter per-vertex light values, so the
relight+texel-rebuild storms disappear categorically.

The edge/span pipeline still runs for surface SELECTION (and sky /
water / bmodels keep their existing paths); z comes from the GPU
z-test against a per-frame GPU z-clear (z=0 == farthest under the
RTL's unsigned compare).
==============================================================================
*/

#define R_WTRI_MAX_VERTS 32
#define R_WTRI_CLIP_BUF (R_WTRI_MAX_VERTS + 8)
#define R_WTRI_MAX_TILES 2

typedef struct {
	vec3_t cam;	/* camera space; cam[2] = depth */
	float s, t;	/* absolute mip-0 texels */
} r_wtri_vert_t;

typedef struct {
	float u, v;	/* float screen position */
	int light;	/* colormap row value <<16 (light plane units) */
} r_wtri_screen_t;

static int
R_WTriCollect(const msurface_t *fa, const model_t *model, r_wtri_vert_t *poly)
{
	const medge_t *pedges = model->edges;
	const int *psurfedges = model->surfedges + fa->firstedge;
	const mtexinfo_t *tex = fa->texinfo;
	int n = fa->numedges;
	int i;

	if (n > R_WTRI_MAX_VERTS)
		n = R_WTRI_MAX_VERTS;

	for (i = 0; i < n; i++)
	{
		int lindex = psurfedges[i];
		const float *world;
		vec3_t local;
		r_wtri_vert_t *v = &poly[i];

		if (lindex > 0)
			world = model->vertexes[pedges[lindex].v[0]].position;
		else
			world = model->vertexes[pedges[-lindex].v[1]].position;

		VectorSubtract(world, modelorg, local);
		TransformVector(local, v->cam);

		v->s = DotProduct(world, tex->vecs[0]) + tex->vecs[0][3];
		v->t = DotProduct(world, tex->vecs[1]) + tex->vecs[1][3];
	}

	return n;
}

static float
R_WTriField(const r_wtri_vert_t *v, int axis)
{
	switch (axis)
	{
	case 0: return v->cam[2];
	case 1: return v->s;
	default: return v->t;
	}
}

static void
R_WTriLerp(const r_wtri_vert_t *a, const r_wtri_vert_t *b, float t,
	r_wtri_vert_t *out)
{
	out->cam[0] = a->cam[0] + t * (b->cam[0] - a->cam[0]);
	out->cam[1] = a->cam[1] + t * (b->cam[1] - a->cam[1]);
	out->cam[2] = a->cam[2] + t * (b->cam[2] - a->cam[2]);
	out->s = a->s + t * (b->s - a->s);
	out->t = a->t + t * (b->t - a->t);
}

static int
R_WTriClip(const r_wtri_vert_t *in, int n_in, r_wtri_vert_t *out,
	int axis, float bound, int sign)
{
	int n_out = 0;
	const r_wtri_vert_t *prev;
	float prev_f;
	int prev_in, i;

	if (n_in <= 0)
		return 0;

	prev = &in[n_in - 1];
	prev_f = R_WTriField(prev, axis);
	prev_in = (sign > 0) ? (prev_f >= bound) : (prev_f <= bound);

	for (i = 0; i < n_in; i++)
	{
		const r_wtri_vert_t *curr = &in[i];
		float curr_f = R_WTriField(curr, axis);
		int curr_in = (sign > 0) ? (curr_f >= bound) : (curr_f <= bound);

		if (curr_in)
		{
			if (!prev_in)
				R_WTriLerp(prev, curr,
					(bound - prev_f) / (curr_f - prev_f),
					&out[n_out++]);
			out[n_out++] = *curr;
		}
		else if (prev_in)
		{
			R_WTriLerp(prev, curr,
				(bound - prev_f) / (curr_f - prev_f),
				&out[n_out++]);
		}

		prev = curr;
		prev_f = curr_f;
		prev_in = curr_in;
	}

	return n_out;
}

/* colormap-row plane value (<<16) from blocklights[], channel 0
 * (channels are equal with sw_colorlight 0) */
static int
R_WTriLight(const msurface_t *fa, const r_wtri_vert_t *v)
{
	int smax = (fa->extents[0] >> 4) + 1;
	int tmax = (fa->extents[1] >> 4) + 1;
	int lx = ((int)v->s - fa->texturemins[0]) >> 4;
	int ly = ((int)v->t - fa->texturemins[1]) >> 4;
	int lt;

	if (lx < 0) lx = 0;
	if (ly < 0) ly = 0;
	if (lx >= smax) lx = smax - 1;
	if (ly >= tmax) ly = tmax - 1;

	lt = (int)blocklights[(ly * smax + lx) * 3] & LIGHTMASK;
	if (lt > 0x3F00)
		lt = 0x3F00;

	return lt << 8;
}

extern void R_EnsureGPUColormap(void);

/* Build the Q29 attribute planes for one texture tile of the current
 * surface, from the gradients D_CalcGradients just computed (the
 * caller in sw_edge.c runs it before us). This is the SAME encode the
 * proven world span path uses — value-unit float planes scaled to
 * Q29>>shift with the dynamic shift chosen from the screen-corner
 * magnitude bound — which is why it holds texture precision at world
 * distances where a 16.16 PERSP fit visibly wobbles. Only the s,t
 * adjusts differ: rebased from surface-local (cache space) to
 * tile-local raw-texture texels. */
static void
R_WTriBuildParams(const msurface_t *fa, ofq2_param_span_list_t *params,
	const image_t *image, const pixel_t *texdata, int tex_w, int tex_h, int surfmip,
	float tile_s_lo, float tile_t_lo,
	float d_ziorigin, float d_zistepu, float d_zistepv)
{
	const float mipscale = 1.0f / (float)(1 << surfmip);
	const float fsadj = (float)sadjust * (1.0f / 65536.0f) +
		((float)fa->texturemins[0] - tile_s_lo) * mipscale;
	const float ftadj = (float)tadjust * (1.0f / 65536.0f) +
		((float)fa->texturemins[1] - tile_t_lo) * mipscale;
	float f_org[3], f_du[3], f_dv[3];
	float fmax, scale;
	const float fmu = (float)r_refdef.vrectright;
	const float fmv = (float)r_refdef.vrectbottom;
	int i, sh;

	memset(params, 0, sizeof(*params));
	params->fb_base = (uint32_t)(uintptr_t)d_viewbuffer;
	params->fb_major_step = vid_buffer_width;
	params->fb_minor_step = 1;
	/* GPU fast-texture handle: ftex.addr is the CRAM1 byte offset (or the
	 * SDRAM GPU addr on targets without fast memory). The whole mip block was
	 * uploaded contiguously, so the chosen mip's sub-offset stays valid. */
	params->tex_addr = image->ftex.addr +
		(uint32_t)((const byte *)texdata - (const byte *)image->pixels[0]);
	params->tex_width = (uint16_t)tex_w;
	params->flags = OFQ2_EMIT_PERSP | OFQ2_EMIT_COLORMAP;
	params->colormap_id = 0;
	params->attr_mode = OFQ2_PARAM_ATTR_PERSP_Q29;
	params->span_axis = OFQ2_PARAM_AXIS_X;
	params->z_mode = OFQ2_PARAM_Z_TEST_WRITE;

	f_du[0] = d_sdivzstepu + fsadj * d_zistepu;
	f_dv[0] = d_sdivzstepv + fsadj * d_zistepv;
	f_org[0] = d_sdivzorigin + fsadj * d_ziorigin;
	f_du[1] = d_tdivzstepu + ftadj * d_zistepu;
	f_dv[1] = d_tdivzstepv + ftadj * d_zistepv;
	f_org[1] = d_tdivzorigin + ftadj * d_ziorigin;
	f_du[2] = d_zistepu;
	f_dv[2] = d_zistepv;
	f_org[2] = d_ziorigin;

	/* planes are evaluated at absolute screen coords (the walker's
	 * records are absolute): bound the magnitude over the viewport
	 * corners from (0,0) */
	fmax = 0.0f;
	for (i = 0; i < 3; i++)
	{
		float o = f_org[i];
		float du_span = f_du[i] * fmu;
		float dv_span = f_dv[i] * fmv;
		float c;

		c = fabsf(o);                     if (c > fmax) fmax = c;
		c = fabsf(f_du[i]);               if (c > fmax) fmax = c;
		c = fabsf(f_dv[i]);               if (c > fmax) fmax = c;
		c = fabsf(o + du_span);           if (c > fmax) fmax = c;
		c = fabsf(o + dv_span);           if (c > fmax) fmax = c;
		c = fabsf(o + du_span + dv_span); if (c > fmax) fmax = c;
	}

	{
		union { float f; uint32_t u; } mb, sb;

		mb.f = fmax;
		sh = (int)((mb.u >> 23) & 0xFFu) - 126 - 1;
		if (sh < 0)
			sh = 0;
		else if (sh > 31)
			sh = 31;

		sb.u = (uint32_t)(127 + 29 - sh) << 23;	/* 2^(29-sh) */
		scale = sb.f;
	}

	params->q29_attr_shift = (uint8_t)sh;
	for (i = 0; i < 3; i++)
	{
		params->attr_origin[i] = (int32_t)(f_org[i] * scale);
		params->attr_du[i] = (int32_t)(f_du[i] * scale);
		params->attr_dv[i] = (int32_t)(f_dv[i] * scale);
	}

	params->clamp_min[0] = 0;
	params->clamp_max[0] = (tex_w << SHIFT16XYZ) - 1;
	params->clamp_min[1] = 0;
	params->clamp_max[1] = (tex_h << SHIFT16XYZ) - 1;

	params->z_base = (uint32_t)(uintptr_t)d_pzbuffer;
	params->z_major_step = (int32_t)vid_buffer_width *
		(int32_t)sizeof(zbuf_t);
	params->z_minor_step = (int32_t)sizeof(zbuf_t);
}

static inline int16_t
R_WTriClampQ4(float q4)
{
	int v = (int)(q4 + (q4 >= 0.0f ? 0.5f : -0.5f));

	if (v < -32768) v = -32768;
	else if (v > 32767) v = 32767;
	return (int16_t)v;
}

static inline int16_t
R_WTriClampI16(float f)
{
	int v = (int)f;

	if (v < -32768) v = -32768;
	else if (v > 32767) v = 32767;
	return (int16_t)v;
}

/* fan-triangulate one tile-clipped sub-polygon: the attribute planes
 * in *params are constant for the tile; only the Gouraud light plane
 * and the vertices vary per triangle */
static void
R_WTriEmit(const r_wtri_screen_t *sv, int n, ofq2_param_span_list_t *params)
{
	int i;

	for (i = 0; i < n - 2; i++)
	{
		const r_wtri_screen_t *t0 = &sv[0];
		const r_wtri_screen_t *t1 = &sv[i + 1];
		const r_wtri_screen_t *t2 = &sv[i + 2];
		float det = (t1->u - t0->u) * (t2->v - t0->v) -
			(t2->u - t0->u) * (t1->v - t0->v);
		float inv_det, f0, f1, f2, du, dv, f00;
		int16_t vx[3], vy[3];

		if (det > -0.5f && det < 0.5f)
			continue;	/* degenerate sliver */

		inv_det = 1.0f / det;

		f0 = (float)t0->light;
		f1 = (float)t1->light;
		f2 = (float)t2->light;
		du = ((f1 - f0) * (t2->v - t0->v) -
			(f2 - f0) * (t1->v - t0->v)) * inv_det;
		dv = ((f2 - f0) * (t1->u - t0->u) -
			(f1 - f0) * (t2->u - t0->u)) * inv_det;
		f00 = f0 - du * t0->u - dv * t0->v;

		/* the RTL light plane is a signed 24-bit window */
		if (f00 < -8388607.0f || f00 > 8388607.0f ||
			du < -8388607.0f || du > 8388607.0f ||
			dv < -8388607.0f || dv > 8388607.0f)
		{
			continue;
		}

		params->light_origin = (int32_t)f00;
		params->light_du = (int32_t)du;
		params->light_dv = (int32_t)dv;

		/* Q12.4 vertex x in an int16 maxes at 2047px; a large surface
		 * near the camera projects some verts far off-screen, and an
		 * unclamped cast WRAPS them to garbage positions (the skewed
		 * spurious triangles). Clamp to the int16 range — the walker
		 * clips rasterization to the screen rect, so off-screen verts
		 * up to ~2047px keep the correct edge slope. */
		vx[0] = R_WTriClampQ4(t0->u * 16.0f);
		vy[0] = R_WTriClampI16(t0->v + 0.5f);
		vx[1] = R_WTriClampQ4(t1->u * 16.0f);
		vy[1] = R_WTriClampI16(t1->v + 0.5f);
		vx[2] = R_WTriClampQ4(t2->u * 16.0f);
		vy[2] = R_WTriClampI16(t2->v + 0.5f);

		OFQ2_DrawParamTri(params, vx, vy,
			(int16_t)r_refdef.vrect.x, (int16_t)r_refdef.vrectright,
			(int16_t)r_refdef.vrect.y, (int16_t)r_refdef.vrectbottom);
	}
}

static void
R_WTriProject(const msurface_t *fa, const r_wtri_vert_t *in, int n,
	r_wtri_screen_t *out)
{
	int i;

	for (i = 0; i < n; i++)
	{
		const r_wtri_vert_t *v = &in[i];
		float z = (v->cam[2] < NEAR_CLIP) ? NEAR_CLIP : v->cam[2];
		float lzi = 1.0f / z;

		out[i].u = xcenter + xscale * lzi * v->cam[0];
		out[i].v = ycenter - yscale * lzi * v->cam[1];
		out[i].light = R_WTriLight(fa, v);
	}
}

/* Build Q29 attribute planes for the LIT surface cache (the same
 * texels D_DrawSpansGPU samples), evaluated at absolute screen (0,0)
 * for the param-tri walker. No colormap (cache is final colors), no
 * light plane (light is baked into the texels), no tiling (the cache
 * is the exact surface extent). cacheblock/cachewidth and the d_*divz
 * gradients + sadjust/tadjust + bbextents are set by the caller's
 * D_CacheSurface + D_CalcGradients (sw_edge.c D_SolidSurf). */
/* world-tri overrides (set by R_DrawWorldTris before each call):
 *   tex / texw / texh : non-NULL = raw texture (sky/water), else lit cache
 *   wrap              : 1 = mask-wrap s,t (tiled raw textures), 0 = clamp
 *   znone             : 1 = Z_NONE (sky backdrop), 0 = Z_TEST_WRITE */
const pixel_t *ofq2_wtri_tex;
int ofq2_wtri_texw, ofq2_wtri_texh, ofq2_wtri_wrap, ofq2_wtri_znone;
uint32_t ofq2_wtri_ftex_addr;
/* world-tri `se` breakdown counters (defined + printed/reset in sw_main.c) */
extern uint32_t of_prof_se_xform_us, of_prof_se_planes_us, of_prof_se_emit_us;
/* bmodel support: the model whose verts R_DrawSurfaceLitTris projects
 * (NULL = r_worldmodel). Set with the bmodel transform armed. */
const model_t *ofq2_wtri_model;

static void
R_WTriBuildParamsLit(ofq2_param_span_list_t *params,
	float d_ziorigin, float d_zistepu, float d_zistepv)
{
	const float fsadj = (float)sadjust * (1.0f / 65536.0f);
	const float ftadj = (float)tadjust * (1.0f / 65536.0f);
	const float fmu = (float)r_refdef.vrectright;
	const float fmv = (float)r_refdef.vrectbottom;
	float f_org[3], f_du[3], f_dv[3];
	float fmax, scale;
	int i, sh;

	memset(params, 0, sizeof(*params));
	params->fb_base = (uint32_t)(uintptr_t)d_viewbuffer;
	params->fb_major_step = vid_buffer_width;
	params->fb_minor_step = 1;
	if (ofq2_wtri_ftex_addr)
	{
		/* raw sky/water in fast memory (mode 3): same domain as the
		 * colormap opaque world, so no per-surface domain flip. */
		params->tex_addr = ofq2_wtri_ftex_addr;
		params->tex_width = (uint16_t)ofq2_wtri_texw;
	}
	else if (ofq2_wtri_tex)
	{
		params->tex_addr = (uint32_t)(uintptr_t)ofq2_wtri_tex;
		params->tex_width = (uint16_t)ofq2_wtri_texw;
	}
	else
	{
		params->tex_addr = (uint32_t)(uintptr_t)cacheblock;
		params->tex_width = (uint16_t)cachewidth;
	}
	params->flags = OFQ2_EMIT_PERSP;	/* pre-lit/raw: no colormap */
	params->attr_mode = OFQ2_PARAM_ATTR_PERSP_Q29;
	params->span_axis = OFQ2_PARAM_AXIS_X;
	params->z_mode = ofq2_wtri_znone ? OFQ2_PARAM_Z_NONE
		: OFQ2_PARAM_Z_TEST_WRITE;

	f_du[0] = d_sdivzstepu + fsadj * d_zistepu;
	f_dv[0] = d_sdivzstepv + fsadj * d_zistepv;
	f_org[0] = d_sdivzorigin + fsadj * d_ziorigin;
	f_du[1] = d_tdivzstepu + ftadj * d_zistepu;
	f_dv[1] = d_tdivzstepv + ftadj * d_zistepv;
	f_org[1] = d_tdivzorigin + ftadj * d_ziorigin;
	f_du[2] = d_zistepu;
	f_dv[2] = d_zistepv;
	f_org[2] = d_ziorigin;

	fmax = 0.0f;
	for (i = 0; i < 3; i++)
	{
		float o = f_org[i];
		float du_span = f_du[i] * fmu;
		float dv_span = f_dv[i] * fmv;
		float c;

		c = fabsf(o);                     if (c > fmax) fmax = c;
		c = fabsf(f_du[i]);               if (c > fmax) fmax = c;
		c = fabsf(f_dv[i]);               if (c > fmax) fmax = c;
		c = fabsf(o + du_span);           if (c > fmax) fmax = c;
		c = fabsf(o + dv_span);           if (c > fmax) fmax = c;
		c = fabsf(o + du_span + dv_span); if (c > fmax) fmax = c;
	}

	{
		union { float f; uint32_t u; } mb, sb;

		mb.f = fmax;
		sh = (int)((mb.u >> 23) & 0xFFu) - 126 - 1;
		if (sh < 0) sh = 0;
		else if (sh > 31) sh = 31;
		sb.u = (uint32_t)(127 + 29 - sh) << 23;
		scale = sb.f;
	}

	params->q29_attr_shift = (uint8_t)sh;
	for (i = 0; i < 3; i++)
	{
		params->attr_origin[i] = (int32_t)(f_org[i] * scale);
		params->attr_du[i] = (int32_t)(f_du[i] * scale);
		params->attr_dv[i] = (int32_t)(f_dv[i] * scale);
	}

	if (ofq2_wtri_wrap)
	{
		/* raw tiled textures (sky/water): power-of-two mask-wrap */
		params->tex_w_mask = (uint16_t)(ofq2_wtri_texw - 1);
		params->tex_h_mask = (uint16_t)(ofq2_wtri_texh - 1);
		params->clamp_min[0] = 0;
		params->clamp_max[0] = 0;	/* 0/0 disables clamp */
		params->clamp_min[1] = 0;
		params->clamp_max[1] = 0;
	}
	else
	{
		/* lit cache: clamp to the block extent (D_CalcGradients) */
		params->clamp_min[0] = 0;
		params->clamp_max[0] = bbextents;
		params->clamp_min[1] = 0;
		params->clamp_max[1] = bbextentt;
	}

	params->z_base = (uint32_t)(uintptr_t)d_pzbuffer;
	params->z_major_step = (int32_t)vid_buffer_width *
		(int32_t)sizeof(zbuf_t);
	params->z_minor_step = (int32_t)sizeof(zbuf_t);
}

/* Stage 1: draw one opaque world surface as z-tested triangles sampling
 * the PRE-LIT surface cache (set up by the caller). Same texels and z
 * convention as D_DrawSpansGPU — lighting unchanged — but the GPU
 * walker generates the spans. Returns false to fall back to the span
 * path. */
qboolean
R_DrawSurfaceLitTris(msurface_t *fa, int surfmip,
	float d_ziorigin, float d_zistepu, float d_zistepv)
{
	r_wtri_vert_t poly_a[R_WTRI_MAX_VERTS];
	r_wtri_vert_t poly_b[R_WTRI_CLIP_BUF];
	r_wtri_screen_t sv[R_WTRI_CLIP_BUF];
	ofq2_param_span_list_t params;
	int nverts, i;
	uint32_t se_t;

	(void)surfmip;

	if (r_refdef.vrectright > 2047 || r_refdef.vrectbottom > 32767)
		return false;

	se_t = (uint32_t)Sys_Microseconds();
	nverts = R_WTriCollect(fa,
		ofq2_wtri_model ? ofq2_wtri_model : r_worldmodel, poly_a);
	if (nverts < 3)
		return false;

	nverts = R_WTriClip(poly_a, nverts, poly_b, 0, NEAR_CLIP, +1);
	of_prof_se_xform_us += (uint32_t)Sys_Microseconds() - se_t;
	if (nverts < 3)
		return true;	/* fully behind the camera */

	/* System-22 geometry stage (sw_worldtris==2): the GPU projects AND
	 * derives the planes, so the per-surface CPU plane solve (D_CalcGradients
	 * + R_WTriBuildParamsLit) is pure redundant work — skip it here.  The
	 * clamp comes straight from the surface extents; the Q29 shift from a
	 * cheap per-surface magnitude bound.  Only the plain lit-cache world
	 * surface takes this; raw sky/water + bmodels fall through to the
	 * CPU-solve path (built below), which ==1 also uses for A/B. */
	if (sw_worldtris && sw_worldtris->value >= 2 &&
		OFQ2_Supports(OFQ2_CAP_XFORM_TRI) &&
		!ofq2_wtri_tex && !ofq2_wtri_ftex_addr && !ofq2_wtri_model)
	{
		ofq2_tri_state_t st;
		ofq2_object_state_t obj;
		const float mipscale = 1.0f / (float)(1 << surfmip);
		const int32_t bbext_s = (((int32_t)fa->extents[0] << 16) >> surfmip) - 1;
		const int32_t bbext_t = (((int32_t)fa->extents[1] << 16) >> surfmip) - 1;
		float min_z, inv_min_z, fmax;
		int v1, sh;

		se_t = (uint32_t)Sys_Microseconds();

		/* sticky surface — pre-lit cache (PERSP, no colormap); clamp straight
		 * from the surface extents (== D_CalcGradients' bbextents). */
		memset(&st, 0, sizeof(st));
		st.fb_base = (uint32_t)(uintptr_t)d_viewbuffer;
		st.fb_major_step = vid_buffer_width;
		st.fb_minor_step = 1;
		st.tex_addr = (uint32_t)(uintptr_t)cacheblock;
		st.tex_width = (uint16_t)cachewidth;
		st.flags = OFQ2_EMIT_PERSP;
		st.z_mode = OFQ2_PARAM_Z_TEST_WRITE;
		st.z_base = (uint32_t)(uintptr_t)d_pzbuffer;
		st.z_major_step = (int32_t)vid_buffer_width * (int32_t)sizeof(zbuf_t);
		st.z_minor_step = (int32_t)sizeof(zbuf_t);
		st.clamp_min[0] = 0;	st.clamp_max[0] = bbext_s;
		st.clamp_min[1] = 0;	st.clamp_max[1] = bbext_t;
		st.clip_x0 = (int16_t)r_refdef.vrect.x;
		st.clip_x1 = (int16_t)r_refdef.vrectright;
		st.clip_y0 = (int16_t)r_refdef.vrect.y;
		st.clip_y1 = (int16_t)r_refdef.vrectbottom;
		OFQ2_SetTriState(&st);

		/* Cheap conservative Q29 shift (replaces R_WTriBuildParamsLit's
		 * 18-corner scan): the GPU planes are s/z, t/z, 1/z in cache-texel
		 * units, bounded on-screen at the nearest vertex by
		 * max(|s_cache|,|t_cache|,1)/min(cam.z).  The world-magnitude plane
		 * origin wraps mod 2^32 in the GPU anchor (DRV_ORG_FORM) so it need
		 * not fit; du/dv are sub-value per-pixel deltas, covered by the ×4
		 * headroom.  sh too large only softens texture; too small wraps an
		 * on-screen texel — hence the headroom. */
		min_z = (poly_b[0].cam[2] < NEAR_CLIP) ? NEAR_CLIP : poly_b[0].cam[2];
		for (v1 = 1; v1 < nverts; v1++)
		{
			float z = (poly_b[v1].cam[2] < NEAR_CLIP)
				? NEAR_CLIP : poly_b[v1].cam[2];
			if (z < min_z) min_z = z;
		}
		inv_min_z = 1.0f / min_z;
		fmax = inv_min_z;			/* the 1/z plane */
		for (v1 = 0; v1 < nverts; v1++)
		{
			float sc = fabsf((poly_b[v1].s - (float)fa->texturemins[0])
				* mipscale) * inv_min_z;
			float tc = fabsf((poly_b[v1].t - (float)fa->texturemins[1])
				* mipscale) * inv_min_z;
			if (sc > fmax) fmax = sc;
			if (tc > fmax) fmax = tc;
		}
		fmax *= 4.0f;				/* headroom for du/dv + slop */
		{
			union { float f; uint32_t u; } mb;
			mb.f = fmax;
			sh = (int)((mb.u >> 23) & 0xFFu) - 126 - 1;
			if (sh < 0) sh = 0;
			else if (sh > 31) sh = 31;
		}

		/* identity object matrix: the verts are already camera-space (only
		 * a near clip happened), so M just feeds the projector.  Projection
		 * consts are whole-pixel (the RTL emits X in 1/16-pixel, Y whole). */
		memset(&obj, 0, sizeof(obj));
		obj.matrix[0][0] = 1 << 16;
		obj.matrix[1][1] = 1 << 16;
		obj.matrix[2][2] = 1 << 16;
		obj.xcenter = (int32_t)(xcenter + 0.5f);
		obj.ycenter = (int32_t)(ycenter + 0.5f);
		obj.xscale  = (int32_t)(xscale + 0.5f);
		obj.yscale  = (int32_t)(yscale + 0.5f);
		obj.near_clip = (int32_t)(NEAR_CLIP * 65536.0f);
		obj.rows = 3;			/* s/t passthrough (cache-local) */
		obj.q29_en = 1;
		obj.q29_shift = (uint8_t)sh;
		OFQ2_SetObjectState(&obj);

		/* fan the clipped (convex) polygon; cam verts Q16.16, s/t rebased
		 * to cache-local texels (mip-scaled) — sadjust subtracts the same
		 * texturemins on the span path (sw_edge.c D_CalcGradients), so the
		 * GPU samples the same cache texels. */
		for (v1 = 1; v1 + 1 < nverts; v1++)
		{
			const int idx[3] = { 0, v1, v1 + 1 };
			int32_t vx[3], vy[3], vz[3], ss[3], tt[3];
			uint8_t ll[3] = { 0, 0, 0 };
			int k;

			for (k = 0; k < 3; k++)
			{
				const r_wtri_vert_t *v = &poly_b[idx[k]];

				vx[k] = (int32_t)(v->cam[0] * 65536.0f);
				vy[k] = (int32_t)(v->cam[1] * 65536.0f);
				vz[k] = (int32_t)(v->cam[2] * 65536.0f);
				ss[k] = (int32_t)((v->s - (float)fa->texturemins[0])
					* 65536.0f * mipscale);
				tt[k] = (int32_t)((v->t - (float)fa->texturemins[1])
					* 65536.0f * mipscale);
			}
			OFQ2_DrawXformTri(vx, vy, vz, ss, tt, ll);
		}
		of_prof_se_emit_us += (uint32_t)Sys_Microseconds() - se_t;
		return true;
	}

	/* CPU-solve fallback (mode 1, or raw sky/water / bmodel surfaces the GPU
	 * path declines): build the exact Q29 planes here — only this path needs
	 * them, so the solve is off the mode-2 critical path. */
	se_t = (uint32_t)Sys_Microseconds();
	R_WTriBuildParamsLit(&params, d_ziorigin, d_zistepu, d_zistepv);
	of_prof_se_planes_us += (uint32_t)Sys_Microseconds() - se_t;

	/* project to screen; no per-vertex light (cache is pre-lit, the
	 * light plane is unused with no colormap) */
	for (i = 0; i < nverts; i++)
	{
		const r_wtri_vert_t *v = &poly_b[i];
		float z = (v->cam[2] < NEAR_CLIP) ? NEAR_CLIP : v->cam[2];
		float lzi = 1.0f / z;

		sv[i].u = xcenter + xscale * lzi * v->cam[0];
		sv[i].v = ycenter - yscale * lzi * v->cam[1];
		sv[i].light = 0;
	}

	R_WTriEmit(sv, nverts, &params);
	return true;
}

qboolean
R_DrawSurfaceTrisQ2(msurface_t *fa, int surfmip, const entity_t *cent,
	float d_ziorigin, float d_zistepu, float d_zistepv)
{
	r_wtri_vert_t poly_a[R_WTRI_MAX_VERTS];
	r_wtri_vert_t poly_b[R_WTRI_CLIP_BUF];
	r_wtri_screen_t sv[R_WTRI_CLIP_BUF];
	ofq2_param_span_list_t params;
	const image_t *image;
	const pixel_t *texdata;
	int tex_w, tex_h, tile_w, tile_h;
	float s_min, s_max, t_min, t_max;
	int nverts, i, i_lo, i_hi, j_lo, j_hi, n_tiles;

	nverts = R_WTriCollect(fa, r_worldmodel, poly_a);
	if (nverts < 3)
		return false;

	nverts = R_WTriClip(poly_a, nverts, poly_b, 0, NEAR_CLIP, +1);
	if (nverts < 3)
		return true;	/* fully behind the camera: nothing to draw */

	image = R_TextureAnimation(cent, fa->texinfo);
	if (!image || !image->pixels[surfmip])
		return false;

	tex_w = image->width >> surfmip;
	tex_h = image->height >> surfmip;
	if (tex_w <= 0 || tex_h <= 0 || tex_w > 0xFFFF)
		return false;

	texdata = image->pixels[surfmip];
	tile_w = tex_w << surfmip;
	tile_h = tex_h << surfmip;

	/* lighting is the GPU colormap (palookup); ensure it is uploaded and
	 * route the fetch domain to where this static texture lives (CRAM1 if
	 * packed, else SDRAM). Per-surface is a no-op once the domain is set. */
	R_EnsureGPUColormap();
	OFQ2_TexBindDomain(&image->ftex);

	/* per-vertex light needs fresh blocklights for this surface */
	{
		static drawsurf_t ls;

		ls.surf = fa;
		ls.lightadj[0] = r_newrefdef.lightstyles[fa->styles[0]].white * 128;
		ls.lightadj[1] = r_newrefdef.lightstyles[fa->styles[1]].white * 128;
		ls.lightadj[2] = r_newrefdef.lightstyles[fa->styles[2]].white * 128;
		ls.lightadj[3] = r_newrefdef.lightstyles[fa->styles[3]].white * 128;
		R_BuildLightMap(&ls);
	}

	R_EnsureGPUColormap();
	OFQ2_CacheCleanOnce(texdata, (uint32_t)(tex_w * tex_h));

	s_min = s_max = poly_b[0].s;
	t_min = t_max = poly_b[0].t;
	for (i = 1; i < nverts; i++)
	{
		if (poly_b[i].s < s_min) s_min = poly_b[i].s;
		if (poly_b[i].s > s_max) s_max = poly_b[i].s;
		if (poly_b[i].t < t_min) t_min = poly_b[i].t;
		if (poly_b[i].t > t_max) t_max = poly_b[i].t;
	}

	i_lo = (int)floorf(s_min / (float)tile_w);
	i_hi = (int)floorf((s_max - 1e-3f) / (float)tile_w);
	j_lo = (int)floorf(t_min / (float)tile_h);
	j_hi = (int)floorf((t_max - 1e-3f) / (float)tile_h);
	if (i_hi < i_lo) i_hi = i_lo;
	if (j_hi < j_lo) j_hi = j_lo;
	n_tiles = (i_hi - i_lo + 1) * (j_hi - j_lo + 1);

	if (n_tiles == 1 || n_tiles > R_WTRI_MAX_TILES)
	{
		/* single tile (most surfaces), or over-budget fallback with a
		 * mis-aligned origin (same artifact class as the reference) */
		R_WTriBuildParams(fa, &params, image, texdata, tex_w, tex_h, surfmip,
			(float)(i_lo * tile_w), (float)(j_lo * tile_h),
			d_ziorigin, d_zistepu, d_zistepv);
		R_WTriProject(fa, poly_b, nverts, sv);
		R_WTriEmit(sv, nverts, &params);
		return true;
	}

	{
		r_wtri_vert_t row_buf[R_WTRI_CLIP_BUF];
		r_wtri_vert_t sc1[R_WTRI_CLIP_BUF];
		r_wtri_vert_t sc2[R_WTRI_CLIP_BUF];
		int ti, tj;

		for (tj = j_lo; tj <= j_hi; tj++)
		{
			float t_lo = (float)(tj * tile_h);
			int n = R_WTriClip(poly_b, nverts, sc1, 2, t_lo, +1);

			if (n < 3) continue;
			n = R_WTriClip(sc1, n, row_buf, 2, t_lo + tile_h, -1);
			if (n < 3) continue;

			for (ti = i_lo; ti <= i_hi; ti++)
			{
				float s_lo = (float)(ti * tile_w);
				int m = R_WTriClip(row_buf, n, sc1, 1, s_lo, +1);

				if (m < 3) continue;
				m = R_WTriClip(sc1, m, sc2, 1, s_lo + tile_w, -1);
				if (m < 3) continue;

				R_WTriBuildParams(fa, &params, image, texdata, tex_w, tex_h,
					surfmip, s_lo, t_lo,
					d_ziorigin, d_zistepu, d_zistepv);
				R_WTriProject(fa, sc2, m, sv);
				R_WTriEmit(sv, m, &params);
			}
		}
	}

	return true;
}

qboolean
D_GPUSpansEnabled(void)
{
	/* The GPU only ever rasters into the real (uncached) framebuffer;
	 * underwater warp renders into r_warpbuffer, which the CPU then
	 * reads back — keep that whole frame on the CPU rasterizer. The
	 * filtered-span path is CPU-only as well, but at handheld widths
	 * fastmoving is permanently true so it never runs anyway. */
	return sw_gpu_param && sw_gpu_param->value &&
		OFQ2_Supports(OFQ2_CAP_PARAM_SPAN_LIST | OFQ2_CAP_Q29_SCALE) &&
		vid_buffer && d_viewbuffer == vid_buffer &&
		(fastmoving || !sw_texture_filtering->value);
}

/*
=============
D_DrawSpansGPU

Lower the surface's whole espan list into parametric Q29 perspective
span-list commands, optionally co-writing 16-bit depth (saves the
separate D_DrawZSpans pass). Direct port of the Quake reference
(d_scan.c D_DrawSpans8, FPU setup variant): attribute planes are built
in value units and scaled to Q29>>shift once at pack time, with the
dynamic shift chosen from the rect-corner magnitude bound so attrs stay
< 2^30 (int32-safe plus one headroom bit for interpolator drift).
=============
*/
static qboolean
D_DrawSpansGPU (espan_t *pspan, float d_ziorigin, float d_zistepu, float d_zistepv)
{
	static ofq2_param_span_list_t params;	/* constant-zero fields (masks,
						 * colormap, light plane) stay 0 */
	espan_t	*span;
	int	base_u = 0, base_v = 0, max_u = 0, max_v = 0;
	uint32_t total_records = 0;
	uint32_t batch_count = 0, submitted = 0;
	int	gpu_zwrite;

	for (span = pspan; span != NULL; span = span->pnext)
	{
		int	last_u;

		if (span->count <= 0)
		{
			continue;
		}
		last_u = span->u + span->count - 1;
		if (total_records == 0)
		{
			base_u = span->u;
			base_v = span->v;
			max_u = last_u;
			max_v = span->v;
		}
		else
		{
			if (span->u < base_u)
				base_u = span->u;
			if (span->v < base_v)
				base_v = span->v;
			if (last_u > max_u)
				max_u = last_u;
			if (span->v > max_v)
				max_v = span->v;
		}
		total_records++;
	}

	if (total_records == 0)
	{
		return true;
	}

	gpu_zwrite = ofq2_allow_combined_z &&
		sw_gpu_zwrite && sw_gpu_zwrite->value &&
		OFQ2_Supports(OFQ2_CAP_PARAM_SPAN_LIST | OFQ2_CAP_PARAM_SPAN_Z) &&
		d_pzbuffer != NULL;

	params.fb_base = (uint32_t)(uintptr_t)
		(d_viewbuffer + vid_buffer_width * base_v + base_u);
	params.fb_major_step = vid_buffer_width;
	params.fb_minor_step = 1;
	params.tex_addr = (uint32_t)(uintptr_t)cacheblock;
	params.tex_width = (uint16_t)cachewidth;
	params.flags = OFQ2_EMIT_PERSP;
	params.attr_mode = OFQ2_PARAM_ATTR_PERSP_Q29;
	params.span_axis = OFQ2_PARAM_AXIS_X;
	params.z_mode = gpu_zwrite ? OFQ2_PARAM_Z_WRITE_ZI : OFQ2_PARAM_Z_NONE;

	{
		/* sadjust/tadjust are 16.16 fixed — scale to value units so the
		 * numerator planes bake the adjust in:
		 *   N = divz + (adjust/65536)*zi  →  N/zi*65536 = s_16.16 */
		const float fsadj = (float)sadjust * (1.0f / 65536.0f);
		const float ftadj = (float)tadjust * (1.0f / 65536.0f);
		const float fmu = (float)(max_u - base_u);
		const float fmv = (float)(max_v - base_v);
		float	f_org[3], f_du[3], f_dv[3];
		float	fmax, scale;
		int	i, sh;

		f_du[0]  = d_sdivzstepu  + fsadj * d_zistepu;
		f_dv[0]  = d_sdivzstepv  + fsadj * d_zistepv;
		f_org[0] = d_sdivzorigin + fsadj * d_ziorigin;
		f_du[1]  = d_tdivzstepu  + ftadj * d_zistepu;
		f_dv[1]  = d_tdivzstepv  + ftadj * d_zistepv;
		f_org[1] = d_tdivzorigin + ftadj * d_ziorigin;
		f_du[2]  = d_zistepu;
		f_dv[2]  = d_zistepv;
		f_org[2] = d_ziorigin;

		/* Rebase to the surface batch origin and bound the magnitude
		 * over coefficients and rect corners. */
		fmax = 0.0f;
		for (i = 0; i < 3; i++)
		{
			float	o, du_span, dv_span, c;

			f_org[i] += f_dv[i] * (float)base_v +
				f_du[i] * (float)base_u;
			o = f_org[i];
			du_span = f_du[i] * fmu;
			dv_span = f_dv[i] * fmv;
			c = fabsf(o);                     if (c > fmax) fmax = c;
			c = fabsf(f_du[i]);               if (c > fmax) fmax = c;
			c = fabsf(f_dv[i]);               if (c > fmax) fmax = c;
			c = fabsf(o + du_span);           if (c > fmax) fmax = c;
			c = fabsf(o + dv_span);           if (c > fmax) fmax = c;
			c = fabsf(o + du_span + dv_span); if (c > fmax) fmax = c;
		}

		/* fmax < 2^e (exponent from the float bits).  shift = e-1
		 * keeps attrs < 2^30. */
		{
			union { float f; uint32_t u; } mb, sb;

			mb.f = fmax;
			sh = (int)((mb.u >> 23) & 0xFFu) - 126 - 1;
			if (sh < 0)
				sh = 0;
			else if (sh > 31)
				sh = 31;

			sb.u = (uint32_t)(127 + 29 - sh) << 23;	/* 2^(29-sh) */
			scale = sb.f;
		}

		params.q29_attr_shift = (uint8_t)sh;
		for (i = 0; i < 3; i++)
		{
			params.attr_origin[i] = (int32_t)(f_org[i] * scale);
			params.attr_du[i]     = (int32_t)(f_du[i] * scale);
			params.attr_dv[i]     = (int32_t)(f_dv[i] * scale);
		}
	}

	params.clamp_min[0] = 0;
	params.clamp_max[0] = bbextents;
	params.clamp_min[1] = 0;
	params.clamp_max[1] = bbextentt;
	if (gpu_zwrite)
	{
		params.z_base = (uint32_t)(uintptr_t)
			(d_pzbuffer + vid_buffer_width * base_v + base_u);
		params.z_major_step = (int32_t)vid_buffer_width *
			(int32_t)sizeof(zbuf_t);
		params.z_minor_step = (int32_t)sizeof(zbuf_t);
	}
	else
	{
		params.z_base = 0;
		params.z_major_step = 0;
		params.z_minor_step = 0;
	}

	for (span = pspan; span != NULL; span = span->pnext)
	{
		if (span->count > 0)
		{
			ofq2_param_span_record_t *rec =
				&d_param_span_records[batch_count++];

			rec->u = (uint16_t)(span->u - base_u);
			rec->v = (uint16_t)(span->v - base_v);
			rec->count = (uint16_t)span->count;

			if (batch_count == OFQ2_PARAM_SPAN_MAX_RECORDS)
			{
				submitted += OFQ2_DrawParamSpanList(&params,
					d_param_span_records, batch_count);
				batch_count = 0;
			}
		}
	}

	if (batch_count != 0)
	{
		submitted += OFQ2_DrawParamSpanList(&params,
			d_param_span_records, batch_count);
	}

	ofq2_skip_zspans = gpu_zwrite && submitted == total_records;
	return submitted == total_records;
}

#endif /* YQ2_OPENFPGA */

/*
=============
D_WarpScreen

this performs a slight compression of the screen at the same time as
the sine warp, to keep the edges from wrapping
=============
*/
void
D_WarpScreen (void)
{
	int	w, h;
	int	u,v;
	pixel_t	*dest;
	int	*turb;
	byte	**row;

	static int	cached_width, cached_height;

#ifdef YQ2_OPENFPGA
	/* CPU writes the visible framebuffer here; drain any queued GPU
	 * raster work first. (The warp source buffer itself is CPU-built —
	 * the GPU span path is disabled while rendering into it.) */
	OFQ2_PrepareForCPU();
#endif

	//
	// these are constant over resolutions, and can be saved
	//
	w = r_newrefdef.width;
	h = r_newrefdef.height;
	if (w != cached_width || h != cached_height)
	{
		cached_width = w;
		cached_height = h;
		for (v=0 ; v<h+AMP2*2 ; v++)
		{
			int v2;

			v2 = (int)((float)v/(h + AMP2 * 2) * r_refdef.vrect.height);
			warp_rowptr[v] = r_warpbuffer + (vid_buffer_width * v2);
		}

		for (u=0 ; u<w+AMP2*2 ; u++)
		{
			int u2;

			u2 = (int)((float)u/(w + AMP2 * 2) * r_refdef.vrect.width);
			warp_column[u] = u2;
		}
	}

	turb = intsintable + ((int)(r_newrefdef.time*SPEED)&(CYCLE-1));
	dest = vid_buffer + r_newrefdef.y * vid_buffer_width + r_newrefdef.x;

	for (v=0 ; v<h ; v++, dest += vid_buffer_width)
	{
		int *col;

		col = warp_column + turb[v];
		row = warp_rowptr + v;
		for (u=0 ; u<w ; u++)
		{
			dest[u] = row[turb[u]][col[u]];
		}
	}
}


/*
=============
D_DrawSpanGetStep

Return safe span step for u/z and v/z
=============
*/
static int
D_DrawSpanGetStep(float d_zistepu, float d_zistepv)
{
	int	spanzshift = SPANSTEP_SHIFT;
	int	spanzshift_value = (1 << spanzshift);
	float	d_zistepu_shifted, d_zistepv_shifted;

	d_zistepu_shifted = d_zistepu * SHIFT16XYZ_MULT;
	d_zistepv_shifted = d_zistepv * SHIFT16XYZ_MULT;

	// check that we can draw parallel surfaces to screen surface
	// (both ends have same z value)
	if ((int)(d_zistepu_shifted * spanzshift_value) == 0 &&
	    (int)(d_zistepv_shifted * spanzshift_value) == 0)
	{
		// search next safe value
		do
		{
			spanzshift ++;
			spanzshift_value <<= 1;

			if ((int)(d_zistepu_shifted * spanzshift_value) != 0 ||
			    (int)(d_zistepv_shifted * spanzshift_value) != 0)
			{
				// step back to last safe value
				return spanzshift - 1;
			}

		}
		while (spanzshift_value < vid_buffer_width);
	}
	return spanzshift;
}

/*
=============
D_DrawZSpanGetStepValue

Return safe span step for izistep
=============
*/
static int
D_DrawZSpanGetStepValue(zvalue_t izistep)
{
	// check that we can draw parallel surfaces to screen surface
	// (both ends have same z value)
	int	count = 1;

	while ((izistep * count) >> SHIFT16XYZ == 0 && count < vid_buffer_width)
	{
		count <<= 1;
	}

	return count;
}

/*
=============
D_DrawTurbulentSpan
=============
*/
static pixel_t *
D_DrawTurbulentSpan (pixel_t *pdest, const pixel_t *pbase,
			 int s, int t,
			 int sstep, int tstep,
			 int spancount,
			 const int *turb)
{
	do
	{
		int sturb, tturb;
		sturb = ((s + turb[(t>>SHIFT16XYZ)&(CYCLE-1)])>>16)&63;
		tturb = ((t + turb[(s>>SHIFT16XYZ)&(CYCLE-1)])>>16)&63;
		*pdest++ = *(pbase + (tturb<<6) + sturb);
		s += sstep;
		t += tstep;
	} while (--spancount > 0);
	return pdest;
}

/*
=============
TurbulentPow2
=============
*/
void
TurbulentPow2 (espan_t *pspan, float d_ziorigin, float d_zistepu, float d_zistepv)
{
	float	spancountminus1;
	float	sdivzpow2stepu, tdivzpow2stepu, zipow2stepu;
	pixel_t	*r_turb_pbase;
	int	*r_turb_turb;
	int	spanstep_shift, spanstep_value;
#ifdef YQ2_OPENFPGA
	const qboolean turb_gpu = D_TurbGPUEnabled();
#endif

	spanstep_shift = D_DrawSpanGetStep(d_zistepu, d_zistepv);
	spanstep_value = (1 << spanstep_shift);

	r_turb_turb = sintable + ((int)(r_newrefdef.time*SPEED)&(CYCLE-1));

	r_turb_pbase = (unsigned char *)cacheblock;

	sdivzpow2stepu = d_sdivzstepu * spanstep_value;
	tdivzpow2stepu = d_tdivzstepu * spanstep_value;
	zipow2stepu = d_zistepu * spanstep_value;

	do
	{
		int count, r_turb_s, r_turb_t;
		float sdivz, tdivz, zi, z, du, dv;
		pixel_t	*r_turb_pdest;
#ifdef YQ2_OPENFPGA
		pixel_t	*r_turb_fbdest = NULL;
		byte	*r_turb_scratch = NULL;
#endif

		r_turb_pdest = d_viewbuffer + (vid_buffer_width * pspan->v) + pspan->u;

#ifdef YQ2_OPENFPGA
		if (turb_gpu && pspan->count > 0)
		{
			/* warp into a cached scratch row; the GPU streams it to
			 * the framebuffer afterwards */
			r_turb_fbdest = r_turb_pdest;
			r_turb_scratch = D_AllocTurbScratchRow();
			r_turb_pdest = (pixel_t *)r_turb_scratch;
		}
#endif

		count = pspan->count;

		// calculate the initial s/z, t/z, 1/z, s, and t and clamp
		du = (float)pspan->u;
		dv = (float)pspan->v;

		sdivz = d_sdivzorigin + dv*d_sdivzstepv + du*d_sdivzstepu;
		tdivz = d_tdivzorigin + dv*d_tdivzstepv + du*d_tdivzstepu;
		zi = d_ziorigin + dv*d_zistepv + du*d_zistepu;
		z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point

		r_turb_s = (int)(sdivz * z) + sadjust;
		if (r_turb_s > bbextents)
			r_turb_s = bbextents;
		else if (r_turb_s < 0)
			r_turb_s = 0;

		r_turb_t = (int)(tdivz * z) + tadjust;
		if (r_turb_t > bbextentt)
			r_turb_t = bbextentt;
		else if (r_turb_t < 0)
			r_turb_t = 0;

		do
		{
			int snext, tnext;
			int r_turb_sstep, r_turb_tstep;
			int r_turb_spancount;

			r_turb_sstep = 0;	// keep compiler happy
			r_turb_tstep = 0;	// ditto

			// calculate s and t at the far end of the span
			if (count >= spanstep_value)
				r_turb_spancount = spanstep_value;
			else
				r_turb_spancount = count;

			count -= r_turb_spancount;

			if (count)
			{
				// calculate s/z, t/z, zi->fixed s and t at far end of span,
				// calculate s and t steps across span by shifting
				sdivz += sdivzpow2stepu;
				tdivz += tdivzpow2stepu;
				zi += zipow2stepu;
				z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point

				snext = (int)(sdivz * z) + sadjust;
				if (snext > bbextents)
					snext = bbextents;
				else if (snext < spanstep_value)
					// prevent round-off error on <0 steps from
					//  from causing overstepping & running off the
					//  edge of the texture
					snext = spanstep_value;

				tnext = (int)(tdivz * z) + tadjust;
				if (tnext > bbextentt)
					tnext = bbextentt;
				else if (tnext < spanstep_value)
					// guard against round-off error on <0 steps
					tnext = spanstep_value;

				r_turb_sstep = (snext - r_turb_s) >> spanstep_shift;
				r_turb_tstep = (tnext - r_turb_t) >> spanstep_shift;
			}
			else
			{
				// calculate s/z, t/z, zi->fixed s and t at last pixel in span (so
				// can't step off polygon), clamp, calculate s and t steps across
				// span by division, biasing steps low so we don't run off the
				// texture
				spancountminus1 = (float)(r_turb_spancount - 1);
				sdivz += d_sdivzstepu * spancountminus1;
				tdivz += d_tdivzstepu * spancountminus1;
				zi += d_zistepu * spancountminus1;
				z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point
				snext = (int)(sdivz * z) + sadjust;
				if (snext > bbextents)
					snext = bbextents;
				else if (snext < spanstep_value)
					// prevent round-off error on <0 steps from
					//  from causing overstepping & running off the
					//  edge of the texture
					snext = spanstep_value;

				tnext = (int)(tdivz * z) + tadjust;
				if (tnext > bbextentt)
					tnext = bbextentt;
				else if (tnext < spanstep_value)
					// guard against round-off error on <0 steps
					tnext = spanstep_value;

				if (r_turb_spancount > 1)
				{
					r_turb_sstep = (snext - r_turb_s) / (r_turb_spancount - 1);
					r_turb_tstep = (tnext - r_turb_t) / (r_turb_spancount - 1);
				}
			}

			r_turb_s = r_turb_s & ((CYCLE<<SHIFT16XYZ)-1);
			r_turb_t = r_turb_t & ((CYCLE<<SHIFT16XYZ)-1);

			r_turb_pdest = D_DrawTurbulentSpan (r_turb_pdest, r_turb_pbase,
							    r_turb_s, r_turb_t,
							    r_turb_sstep, r_turb_tstep,
							    r_turb_spancount,
							    r_turb_turb);

			r_turb_s = snext;
			r_turb_t = tnext;

		} while (count > 0);

#ifdef YQ2_OPENFPGA
		if (r_turb_scratch)
		{
			D_EmitTurbScratchRow(r_turb_fbdest, r_turb_scratch,
				pspan->count);
		}
#endif

	} while ((pspan = pspan->pnext) != NULL);
}

//====================
/*
=============
NonTurbulentPow2 - this is for drawing scrolling textures. they're warping water textures
	but the turbulence is automatically 0.
=============
*/
void
NonTurbulentPow2 (espan_t *pspan, float d_ziorigin, float d_zistepu, float d_zistepv)
{
	float spancountminus1;
	float sdivzpow2stepu, tdivzpow2stepu, zipow2stepu;
	pixel_t	*r_turb_pbase;
	int	*r_turb_turb;
	int	spanstep_shift, spanstep_value;
#ifdef YQ2_OPENFPGA
	const qboolean turb_gpu = D_TurbGPUEnabled();
#endif

	spanstep_shift = D_DrawSpanGetStep(d_zistepu, d_zistepv);
	spanstep_value = (1 << spanstep_shift);

	r_turb_turb = blanktable;

	r_turb_pbase = (unsigned char *)cacheblock;

	sdivzpow2stepu = d_sdivzstepu * spanstep_value;
	tdivzpow2stepu = d_tdivzstepu * spanstep_value;
	zipow2stepu = d_zistepu * spanstep_value;

	do
	{
		int count, r_turb_s, r_turb_t;
		float sdivz, tdivz, zi, z, dv, du;
		pixel_t	*r_turb_pdest;
#ifdef YQ2_OPENFPGA
		pixel_t	*r_turb_fbdest = NULL;
		byte	*r_turb_scratch = NULL;
#endif

		r_turb_pdest = d_viewbuffer + (vid_buffer_width * pspan->v) + pspan->u;

#ifdef YQ2_OPENFPGA
		if (turb_gpu && pspan->count > 0)
		{
			/* warp into a cached scratch row; the GPU streams it to
			 * the framebuffer afterwards */
			r_turb_fbdest = r_turb_pdest;
			r_turb_scratch = D_AllocTurbScratchRow();
			r_turb_pdest = (pixel_t *)r_turb_scratch;
		}
#endif

		count = pspan->count;

		// calculate the initial s/z, t/z, 1/z, s, and t and clamp
		du = (float)pspan->u;
		dv = (float)pspan->v;

		sdivz = d_sdivzorigin + dv*d_sdivzstepv + du*d_sdivzstepu;
		tdivz = d_tdivzorigin + dv*d_tdivzstepv + du*d_tdivzstepu;
		zi = d_ziorigin + dv*d_zistepv + du*d_zistepu;
		z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point

		r_turb_s = (int)(sdivz * z) + sadjust;
		if (r_turb_s > bbextents)
			r_turb_s = bbextents;
		else if (r_turb_s < 0)
			r_turb_s = 0;

		r_turb_t = (int)(tdivz * z) + tadjust;
		if (r_turb_t > bbextentt)
			r_turb_t = bbextentt;
		else if (r_turb_t < 0)
			r_turb_t = 0;

		do
		{
			int snext, tnext;
			int r_turb_sstep, r_turb_tstep;
			int r_turb_spancount;

			r_turb_sstep = 0;	// keep compiler happy
			r_turb_tstep = 0;	// ditto

			// calculate s and t at the far end of the span
			if (count >= spanstep_value)
				r_turb_spancount = spanstep_value;
			else
				r_turb_spancount = count;

			count -= r_turb_spancount;

			if (count)
			{
				// calculate s/z, t/z, zi->fixed s and t at far end of span,
				// calculate s and t steps across span by shifting
				sdivz += sdivzpow2stepu;
				tdivz += tdivzpow2stepu;
				zi += zipow2stepu;
				z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point

				snext = (int)(sdivz * z) + sadjust;
				if (snext > bbextents)
					snext = bbextents;
				else if (snext < spanstep_value)
					// prevent round-off error on <0 steps from
					//  from causing overstepping & running off the
					//  edge of the texture
					snext = spanstep_value;

				tnext = (int)(tdivz * z) + tadjust;
				if (tnext > bbextentt)
					tnext = bbextentt;
				else if (tnext < spanstep_value)
					// guard against round-off error on <0 steps
					tnext = spanstep_value;

				r_turb_sstep = (snext - r_turb_s) >> spanstep_shift;
				r_turb_tstep = (tnext - r_turb_t) >> spanstep_shift;
			}
			else
			{
				// calculate s/z, t/z, zi->fixed s and t at last pixel in span (so
				// can't step off polygon), clamp, calculate s and t steps across
				// span by division, biasing steps low so we don't run off the
				// texture
				spancountminus1 = (float)(r_turb_spancount - 1);
				sdivz += d_sdivzstepu * spancountminus1;
				tdivz += d_tdivzstepu * spancountminus1;
				zi += d_zistepu * spancountminus1;
				z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point
				snext = (int)(sdivz * z) + sadjust;
				if (snext > bbextents)
					snext = bbextents;
				else if (snext < spanstep_value)
					// prevent round-off error on <0 steps from
					//  from causing overstepping & running off the
					//  edge of the texture
					snext = spanstep_value;

				tnext = (int)(tdivz * z) + tadjust;
				if (tnext > bbextentt)
					tnext = bbextentt;
				else if (tnext < spanstep_value)
					// guard against round-off error on <0 steps
					tnext = spanstep_value;

				if (r_turb_spancount > 1)
				{
					r_turb_sstep = (snext - r_turb_s) / (r_turb_spancount - 1);
					r_turb_tstep = (tnext - r_turb_t) / (r_turb_spancount - 1);
				}
			}

			r_turb_s = r_turb_s & ((CYCLE<<SHIFT16XYZ)-1);
			r_turb_t = r_turb_t & ((CYCLE<<SHIFT16XYZ)-1);

			r_turb_pdest = D_DrawTurbulentSpan (r_turb_pdest, r_turb_pbase,
							    r_turb_s, r_turb_t,
							    r_turb_sstep, r_turb_tstep,
							    r_turb_spancount,
							    r_turb_turb);

			r_turb_s = snext;
			r_turb_t = tnext;

		} while (count > 0);

#ifdef YQ2_OPENFPGA
		if (r_turb_scratch)
		{
			D_EmitTurbScratchRow(r_turb_fbdest, r_turb_scratch,
				pspan->count);
		}
#endif

	} while ((pspan = pspan->pnext) != NULL);
}

//====================

// Enable custom filtering
extern cvar_t	*sw_texture_filtering;
static const int filtering_kernel[2][2][2] = {
	{
		{0x1 << (SHIFT16XYZ-2), 0x0},
		{0xC << (SHIFT16XYZ-4), 0x1 << (SHIFT16XYZ-1)}
	},
	{
		{0x1 << (SHIFT16XYZ-1), 0xC << (SHIFT16XYZ-4)},
		{0x0, 0x1 << (SHIFT16XYZ-2)}
	}
};

/*
=============
D_DrawSpan
=============
*/
static pixel_t *
D_DrawSpan(pixel_t *pdest, const pixel_t *pbase, int s, int t, int sstep, int tstep, int spancount)
{
	const pixel_t *tdest_max = pdest + spancount;

	// horisontal span (span in same row)
	if (((t + tstep * spancount) >> SHIFT16XYZ) == (t >> SHIFT16XYZ))
	{
		// position in texture
		const pixel_t *tbase = pbase + (t >> SHIFT16XYZ) * cachewidth;

		do
		{
			*pdest++ = *(tbase + (s >> SHIFT16XYZ));
			s += sstep;
		} while (pdest < tdest_max);
	}
	// vertical span (span in same column)
	else if (((s + sstep * spancount) >> SHIFT16XYZ) == (s >> SHIFT16XYZ))
	{
		// position in texture
		const pixel_t *tbase = pbase + (s >> SHIFT16XYZ);
		// strength-reduce the per-pixel (t>>16)*cachewidth multiply into an
		// additive row offset: split tstep into its integer (whole-row) and
		// fractional parts, add the precomputed whole-row stride each pixel,
		// and add one more cachewidth whenever the fraction carries a row.
		int	row_off = (t >> SHIFT16XYZ) * cachewidth;
		int	tstep_off = (tstep >> SHIFT16XYZ) * cachewidth;
		int	tfrac = t & (SHIFT16XYZ_MULT - 1);
		int	tstep_frac = tstep & (SHIFT16XYZ_MULT - 1);

		do
		{
			*pdest++ = *(tbase + row_off);
			row_off += tstep_off;
			tfrac += tstep_frac;
			if (tfrac >= SHIFT16XYZ_MULT)
			{
				tfrac -= SHIFT16XYZ_MULT;
				row_off += cachewidth;
			}
		} while (pdest < tdest_max);
	}
	// diagonal span
	else
	{
		// same row-offset strength reduction as the vertical path; the
		// (s>>16) term is a plain shift (no multiply) so it stays per-pixel.
		int	row_off = (t >> SHIFT16XYZ) * cachewidth;
		int	tstep_off = (tstep >> SHIFT16XYZ) * cachewidth;
		int	tfrac = t & (SHIFT16XYZ_MULT - 1);
		int	tstep_frac = tstep & (SHIFT16XYZ_MULT - 1);

		do
		{
			*pdest++ = *(pbase + (s >> SHIFT16XYZ) + row_off);
			s += sstep;
			row_off += tstep_off;
			tfrac += tstep_frac;
			if (tfrac >= SHIFT16XYZ_MULT)
			{
				tfrac -= SHIFT16XYZ_MULT;
				row_off += cachewidth;
			}
		} while (pdest < tdest_max);
	}

	return pdest;
}

/*
=============
D_DrawSpanFiltered
=============
*/
static pixel_t *
D_DrawSpanFiltered(pixel_t *pdest, pixel_t *pbase, int s, int t, int sstep, int tstep, int spancount,
	   const espan_t *pspan)
{
	do
	{
		int idiths = s;
		int iditht = t;

		int X = (pspan->u + spancount) & 1;
		int Y = (pspan->v)&1;

		//Using the kernel
		idiths += filtering_kernel[X][Y][0];
		iditht += filtering_kernel[X][Y][1];

		idiths = idiths >> SHIFT16XYZ;
		idiths = idiths ? idiths -1 : idiths;


		iditht = iditht >> SHIFT16XYZ;
		iditht = iditht ? iditht -1 : iditht;


		*pdest++ = *(pbase + idiths + iditht * cachewidth);
		s += sstep;
		t += tstep;
	} while (--spancount > 0);

	return pdest;
}

/*
=============
D_DrawSpansPow2
=============
*/
void
D_DrawSpansPow2 (espan_t *pspan, float d_ziorigin, float d_zistepu, float d_zistepv)
{
	int 	spancount;
	pixel_t	*pbase;
	int	snext, tnext;
	float	spancountminus1;
	float	sdivzpow2stepu, tdivzpow2stepu, zipow2stepu;
	int	texture_filtering;
	int	use_filtered;
	int	spanstep_shift, spanstep_value;

#ifdef YQ2_OPENFPGA
	ofq2_skip_zspans = false;
	if (D_GPUSpansEnabled() &&
		D_DrawSpansGPU(pspan, d_ziorigin, d_zistepu, d_zistepv))
	{
		static qboolean announced;

		if (!announced)
		{
			announced = true;
			Com_Printf("openfpgaOS: GPU world span path active (z %s)\n",
				ofq2_skip_zspans ? "combined" : "cpu");
		}
		return;
	}
	{
		static qboolean warned_cpu;

		if (!warned_cpu)
		{
			warned_cpu = true;
			Com_Printf("openfpgaOS: world spans on CPU (param=%d q29=%d cvar=%d warp=%d)\n",
				OFQ2_Supports(OFQ2_CAP_PARAM_SPAN_LIST),
				OFQ2_Supports(OFQ2_CAP_PARAM_SPAN_LIST | OFQ2_CAP_Q29_SCALE),
				sw_gpu_param ? (int)sw_gpu_param->value : -1,
				d_viewbuffer != vid_buffer);
		}
	}
#endif

	spanstep_shift = D_DrawSpanGetStep(d_zistepu, d_zistepv);
	spanstep_value = (1 << spanstep_shift);

	pbase = (unsigned char *)cacheblock;

	texture_filtering = (int)sw_texture_filtering->value;
	// filter-vs-unfilter is invariant across every span (texture_filtering
	// is set once above; fastmoving is not touched here), so decide once.
	use_filtered = !((texture_filtering == 0) || fastmoving);
	sdivzpow2stepu = d_sdivzstepu * spanstep_value;
	tdivzpow2stepu = d_tdivzstepu * spanstep_value;
	zipow2stepu = d_zistepu * spanstep_value;

	do
	{
		pixel_t	*pdest;
		int	count, s, t;
		float	sdivz, tdivz, zi, z, du, dv;

		pdest = d_viewbuffer + (vid_buffer_width * pspan->v) + pspan->u;

		count = pspan->count;

		// calculate the initial s/z, t/z, 1/z, s, and t and clamp
		du = (float)pspan->u;
		dv = (float)pspan->v;

		sdivz = d_sdivzorigin + dv*d_sdivzstepv + du*d_sdivzstepu;
		tdivz = d_tdivzorigin + dv*d_tdivzstepv + du*d_tdivzstepu;
		zi = d_ziorigin + dv*d_zistepv + du*d_zistepu;
		z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point

		s = (int)(sdivz * z) + sadjust;
		if (s > bbextents)
			s = bbextents;
		else if (s < 0)
			s = 0;

		t = (int)(tdivz * z) + tadjust;
		if (t > bbextentt)
			t = bbextentt;
		else if (t < 0)
			t = 0;

		do
		{
			int	sstep, tstep;

			sstep = 0;	// keep compiler happy
			tstep = 0;	// ditto

			// calculate s and t at the far end of the span
			if (count >= spanstep_value)
				spancount = spanstep_value;
			else
				spancount = count;

			count -= spancount;

			if (count)
			{
				// calculate s/z, t/z, zi->fixed s and t at far end of span,
				// calculate s and t steps across span by shifting
				sdivz += sdivzpow2stepu;
				tdivz += tdivzpow2stepu;
				zi += zipow2stepu;
				z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point

				snext = (int)(sdivz * z) + sadjust;
				if (snext > bbextents)
					snext = bbextents;
				else if (snext < spanstep_value)
					// prevent round-off error on <0 steps from
					//  from causing overstepping & running off the
					//  edge of the texture
					snext = spanstep_value;

				tnext = (int)(tdivz * z) + tadjust;
				if (tnext > bbextentt)
					tnext = bbextentt;
				else if (tnext < spanstep_value)
					// guard against round-off error on <0 steps
					tnext = spanstep_value;

				sstep = (snext - s) >> spanstep_shift;
				tstep = (tnext - t) >> spanstep_shift;
			}
			else
			{
				// calculate s/z, t/z, zi->fixed s and t at last pixel in span (so
				// can't step off polygon), clamp, calculate s and t steps across
				// span by division, biasing steps low so we don't run off the
				// texture
				spancountminus1 = (float)(spancount - 1);
				sdivz += d_sdivzstepu * spancountminus1;
				tdivz += d_tdivzstepu * spancountminus1;
				zi += d_zistepu * spancountminus1;
				z = (float)SHIFT16XYZ_MULT / zi;	// prescale to 16.16 fixed-point
				snext = (int)(sdivz * z) + sadjust;
				if (snext > bbextents)
					snext = bbextents;
				else if (snext < spanstep_value)
					// prevent round-off error on <0 steps from
					//  from causing overstepping & running off the
					//  edge of the texture
					snext = spanstep_value;

				tnext = (int)(tdivz * z) + tadjust;
				if (tnext > bbextentt)
					tnext = bbextentt;
				else if (tnext < spanstep_value)
					// guard against round-off error on <0 steps
					tnext = spanstep_value;

				if (spancount > 1)
				{
					sstep = (snext - s) / (spancount - 1);
					tstep = (tnext - t) / (spancount - 1);
				}
			}

			// Drawing phrase (filter decision hoisted out of the loop)
			if (use_filtered)
			{
				pdest = D_DrawSpanFiltered(pdest, pbase, s, t, sstep, tstep,
						   spancount, pspan);
			}
			else
			{
				pdest = D_DrawSpan(pdest, pbase, s, t, sstep, tstep,
						   spancount);
			}
			s = snext;
			t = tnext;
		} while (count > 0);

	} while ((pspan = pspan->pnext) != NULL);
}

/*
=============
D_DrawZSpans
=============
*/
void
D_DrawZSpans (espan_t *pspan, float d_ziorigin, float d_zistepu, float d_zistepv)
{
	zvalue_t	izistep;
	int		safe_step;

	// FIXME: check for clamping/range problems
	// we count on FP exceptions being turned off to avoid range problems
	izistep = (int)(d_zistepu * 0x8000 * (float)SHIFT16XYZ_MULT);
	safe_step = D_DrawZSpanGetStepValue(izistep);

	do
	{
		int		count;
		zvalue_t	izi;
		zbuf_t		*pdest;
		float		zi;
		float		du, dv;

		if (!VID_CheckDamageZBuffer(pspan->u, pspan->v, pspan->count, 0))
		{
			continue;
		}

		// solid map walls damage
		VID_DamageZBuffer(pspan->u, pspan->v);
		VID_DamageZBuffer(pspan->u + pspan->count, pspan->v);

		pdest = d_pzbuffer + (vid_buffer_width * pspan->v) + pspan->u;

		count = pspan->count;

		// calculate the initial 1/z
		du = (float)pspan->u;
		dv = (float)pspan->v;

		zi = d_ziorigin + dv*d_zistepv + du*d_zistepu;
		// we count on FP exceptions being turned off to avoid range problems
		izi = (int)(zi * 0x8000 * (float)SHIFT16XYZ_MULT);

		if (safe_step > 1)
		{
			const zbuf_t *tdest_max = pdest + count;
			do
			{
				zbuf_t izi_shifted = izi >> SHIFT16XYZ;
				int	run = safe_step;

				if (pdest + run > tdest_max)
					run = (int)(tdest_max - pdest);

				// constant-z run: store two 16-bit z values per
				// 32-bit word, with a scalar head/tail to handle
				// odd alignment/length.  d_pzbuffer (zbuf_t) is a
				// contiguous 16-bit array, so the bytes written are
				// identical to a one-short-at-a-time fill.
				if (((uintptr_t)pdest & 2) && run > 0)
				{
					*pdest++ = izi_shifted;
					run--;
				}
				if (run >= 2)
				{
					uint32_t	zz = (uint32_t)(unsigned short)izi_shifted;
					uint32_t	*pdest32 = (uint32_t *)pdest;
					int		pairs = run >> 1;

					zz |= (zz << 16);
					do
					{
						*pdest32++ = zz;
					} while (--pairs > 0);
					pdest = (zbuf_t *)pdest32;
				}
				if (run & 1)
				{
					*pdest++ = izi_shifted;
				}
				izi += (izistep * safe_step);
			} while (pdest < tdest_max);
		}
		else
		{
			while (count > 0)
			{
				*pdest++ = izi >> SHIFT16XYZ;
				izi += izistep;
				count--;
			}
		}
	} while ((pspan = pspan->pnext) != NULL);
}
