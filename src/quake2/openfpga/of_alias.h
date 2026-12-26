/* SPDX-License-Identifier: GPL-2.0-or-later
 * MD2 models from the two packed animation frames to GPU commands. Part of
 * of_gl1.c.
 *
 * The general path interpolates every vertex into a float array, writes a
 * colour array, reads both back per vertex with the texture coordinates,
 * converts, and copies each vertex once more into its packets. Here one loop
 * goes over the model's positions and one over the vertices of the packets
 * (models on the geometry worker), or one over the triangles (models that
 * need clipping, are nearer than 16 units, or carry the depth hack: the
 * weapon in the player's hands).
 *
 * The triangles are the same, word for word: every float expression has the
 * operands and the order of ofgl_fetch_position, ofgl_classify_cvert,
 * ofgl_project_cvert and ofgl_emit_ctri. What is left out is what cannot
 * matter here: tests for infinities (the pose has finite bounds), the clamp
 * of screen coordinates inside the guard band, and the rebase of texture
 * coordinates (`regular` below).
 *
 * On the worker three things differ from ofgl_alias_gpu: an opaque model's
 * triangles are grouped so that fewer corners are sent (of_alias_packets.h),
 * the triangles come from a command list that the GPU reads by itself, and
 * the positions are interpolated in fixed point, which can round to the other
 * neighbour (1/256 unit). */

#include "of_alias_packets.h"

typedef struct
{
	int regular;		/* no triangle lies beyond the first repeat of the skin */
	ofgl_alias_set_t *set[2];	/* packets of an opaque and of a blended draw */
} ofgl_alias_mesh_plan_t;

/* The positions of the present model. Larger ones take the general path. */
#define OFGL_ALIAS_XYZ 1024
#define OFGL_ALIAS_CORNERS 2048
typedef struct
{
	float sx, sy, iw;
	uint32_t xy;		/* screen y, x: 12.4 */
	int32_t depth;
	uint32_t code;		/* clipcode | viewcode << 8 */
	float x, y, z;
	uint32_t rgb;		/* rgb565 << 16 */
} ofgl_alias_point_t;
static union
{
	uint32_t rec[OFGL_ALIAS_XYZ][4];	/* geometry worker: rgb565 << 16, x, y, z */
	ofgl_alias_point_t point[OFGL_ALIAS_XYZ];
} ofgl_alias_now;
#define ofgl_alias_rec ofgl_alias_now.rec
#define ofgl_alias_point ofgl_alias_now.point
/* One vertex of the mesh: position and texture coordinates. */
typedef struct
{
	const ofgl_alias_point_t *p;
	uint32_t s, t;		/* texels, 16.16 */
	float mag;		/* largest of 1/z, s/z, t/z */
} ofgl_alias_corner_t;
static ofgl_alias_corner_t ofgl_alias_corner[OFGL_ALIAS_CORNERS];

static void
ofgl_alias_free_set(ofgl_alias_set_t *set)
{
	if (!set) return;
	for (int i = 0; i < 4; i++) free(set->memory[i]);
	free(set);
}

void
OFGL_FreeAliasPlan(void *slot)
{
	ofgl_alias_mesh_plan_t *plan = slot;
	if (!plan) return;
	OFGL_WorldStorageRelease();	/* the GPU may still have to read a list */
	ofgl_alias_free_set(plan->set[0]);
	ofgl_alias_free_set(plan->set[1]);
	free(plan);
}

static ofgl_alias_mesh_plan_t *
ofgl_alias_build_plan(const ofgl_alias_vertex_t *vertices, int numverts,
	const unsigned short *indices, int count)
{
	if (numverts < 3 || numverts > OFGL_ALIAS_CORNERS || count < 3) return NULL;
	ofgl_alias_mesh_plan_t *plan = calloc(1, sizeof(*plan));
	if (!plan) return NULL;
	/* ofgl_emit_ctri subtracts whole repeats of the texture, counted at the
	 * triangle's smallest coordinate. */
	plan->regular = 1;
	for (int i = 0; i < numverts; i++)
		if (!(vertices[i].s >= 0.0f && vertices[i].t >= 0.0f)) plan->regular = 0;
	for (int g = 0; g + 3 <= count; g += 3)
	{
		const ofgl_alias_vertex_t *a = &vertices[indices[g]], *b = &vertices[indices[g + 1]],
			*c = &vertices[indices[g + 2]];
		if (!((a->s < 1.0f || b->s < 1.0f || c->s < 1.0f) &&
			(a->t < 1.0f || b->t < 1.0f || c->t < 1.0f))) plan->regular = 0;
	}
	return plan;
}

/* The packets for this draw with the texture coordinates for its skin, or NULL. */
static ofgl_alias_set_t *
ofgl_alias_get_set(ofgl_alias_mesh_plan_t *plan, const ofgl_alias_vertex_t *vertices,
	int numverts, const unsigned short *indices, int count, float tw, float th)
{
	ofgl_alias_set_t *set = plan->set[ofgl_blend_on];
	uint32_t size = ((uint32_t)tw << 16) | (uint32_t)th;
	if (set && set->size == size) return set->max_st > 0.0f ? set : NULL;
	if (!set && !(set = plan->set[ofgl_blend_on] =
		ofgl_alias_make_set(indices, count, numverts, !ofgl_blend_on)))
		return NULL;
	float max_st = 1.0f;
	set->size = size;
	for (unsigned k = 0; k < set->nout; k++)
	{
		ofgl_alias_out_t *o = &set->out[k];
		const ofgl_alias_vertex_t *v = &vertices[set->vert[k]];
		float s = v->s * tw, t = v->t * th;
		float m = fmaxf(fabsf(s), fabsf(t));
		if (!ofgl_finite(m) || m > 32767.0f)
		{
			set->max_st = 0.0f;
			return NULL;
		}
		if (m > max_st) max_st = m;
		o->rec = (uint32_t)v->xyz * sizeof(ofgl_alias_rec[0]);
		o->s = (uint32_t)(int32_t)lrintf(s * 65536.0f);
		o->t = (uint32_t)(int32_t)lrintf(t * 65536.0f);
	}
	set->max_st = max_st;
	return set;
}

/* The triangles of all packets as commands. They never change, so the GPU
 * reads them from memory (0x65) and the queue carries three words a packet
 * instead of two a triangle. NULL: send them with the packet. */
static const uint32_t *
ofgl_alias_lists(ofgl_alias_set_t *set, unsigned cull)
{
	if (set->lists[cull]) return set->lists[cull];
	if (!OFQ2_Supports(OFQ2_CAP_INDEXED_FETCH)) return NULL;
	void *memory = malloc(set->list_words * sizeof(uint32_t) + 63);
	if (!memory) return NULL;
	uint32_t *lists = (uint32_t *)(((uintptr_t)memory + 63) & ~(uintptr_t)63);
	const uint16_t *d = set->tris;
	for (unsigned b = 0; b < set->npackets; b++)
	{
		uint32_t *w = lists + set->packets[b].list;
		for (unsigned k = 0; k < set->packets[b].ntris; k++, w += 2)
		{
			w[0] = 0x5b000001u;
			w[1] = *d++ | cull << 15;
		}
	}
	OFQ2_CacheClean(lists, set->list_words * sizeof(uint32_t));
	set->memory[cull] = memory;
	return set->lists[cull] = lists;
}

/* The colour of one of the 162 normals under the model's light, rgb565 << 16.
 * The limits 0 and 255 apply before the conversion, which gives the same
 * integers. Made once per draw: the low half names the draw it is for. */
static uint32_t ofgl_alias_colour[256];
static uint16_t ofgl_alias_draw;

static void
ofgl_alias_new_colours(void)
{
	if (++ofgl_alias_draw == 0)
	{
		memset(ofgl_alias_colour, 0, sizeof(ofgl_alias_colour));
		ofgl_alias_draw = 1;
	}
}

typedef struct
{
	const float *dots;
	const uint16_t *red, *green, *blue;
	float r, g, b;
	uint32_t draw;
} ofgl_alias_light_t;

static inline ofgl_alias_light_t
ofgl_alias_light(const of_alias_pose_t *pose)
{
	ofgl_alias_new_colours();
	return (ofgl_alias_light_t){pose->shadedots, pose->rgb565[0], pose->rgb565[1], pose->rgb565[2],
		pose->shadelight[0], pose->shadelight[1], pose->shadelight[2], ofgl_alias_draw};
}

static inline uint32_t
ofgl_alias_colour_of(const ofgl_alias_light_t *light, unsigned normal)
{
	uint32_t c = ofgl_alias_colour[normal] ^ light->draw;
	if (c & 0xffffu)
	{
		const float l = light->dots[normal];
		float r = l * light->r, g = l * light->g, b = l * light->b;
		r = r * 255.0f; g = g * 255.0f; b = b * 255.0f;
		r = fminf(fmaxf(r, 0.0f), 255.0f); g = fminf(fmaxf(g, 0.0f), 255.0f);
		b = fminf(fmaxf(b, 0.0f), 255.0f);
		c = (uint32_t)(light->red[(int)r] | light->green[(int)g] | light->blue[(int)b]) << 16;
		ofgl_alias_colour[normal] = c | light->draw;
	}
	return c;
}

/* Interpolated position k of the pose. */
#define OFGL_ALIAS_LERP(px, py, pz, f, b) \
	float px = (float)(b)[0] * bx, py = (float)(b)[1] * by, pz = (float)(b)[2] * bz; \
	{ float qx = (float)(f)[0] * fx, qy = (float)(f)[1] * fy, qz = (float)(f)[2] * fz; \
	px = mx + px; py = my + py; pz = mz + pz; \
	px = px + qx; py = py + qy; pz = pz + qz; }

/* Colour and position of every vertex of the pose for the worker: rgb565 << 16
 * and x, y, z in 24.8. size: no coordinate is larger. The sums keep up to 15
 * more bits (all that fit; most models are smaller than 255 units). */
static void
ofgl_alias_records(const of_alias_pose_t *pose, float size)
{
	const ofgl_alias_light_t light = ofgl_alias_light(pose);
	const uint8_t *restrict f = pose->front, *restrict b = pose->back;
	uint32_t *restrict w = ofgl_alias_rec[0], *const end = w + 4 * pose->num_xyz;
	for (; w != end; w += 4, f += 4) w[0] = ofgl_alias_colour_of(&light, f[3]);

	int bits = 15;
	for (float limit = 255.0f; size >= limit && bits > 0; limit = limit + limit) bits--;
	const float scale = (float)(256 << bits);
	const uint32_t half = (1u << bits) >> 1;
	const uint32_t mx = (uint32_t)(int32_t)lrintf(pose->move[0] * scale) + half,
		my = (uint32_t)(int32_t)lrintf(pose->move[1] * scale) + half,
		mz = (uint32_t)(int32_t)lrintf(pose->move[2] * scale) + half;
	const uint32_t fx = (uint32_t)(int32_t)lrintf(pose->frontv[0] * scale),
		fy = (uint32_t)(int32_t)lrintf(pose->frontv[1] * scale),
		fz = (uint32_t)(int32_t)lrintf(pose->frontv[2] * scale);
	const uint32_t bx = (uint32_t)(int32_t)lrintf(pose->backv[0] * scale),
		by = (uint32_t)(int32_t)lrintf(pose->backv[1] * scale),
		bz = (uint32_t)(int32_t)lrintf(pose->backv[2] * scale);
	f = pose->front;
	for (w = ofgl_alias_rec[0]; w != end; w += 4, f += 4, b += 4)
	{
		uint32_t x = f[0] * fx + b[0] * bx, y = f[1] * fy + b[1] * by, z = f[2] * fz + b[2] * bz;
		w[1] = (uint32_t)((int32_t)(x + mx) >> bits);
		w[2] = (uint32_t)((int32_t)(y + my) >> bits);
		w[3] = (uint32_t)((int32_t)(z + mz) >> bits);
	}
}

/* ofgl_alias_gpu: the same conditions and state. */
static int
ofgl_alias_pose_gpu(const of_alias_pose_t *pose, ofgl_alias_set_t *set)
{
	if (!ofgl_alias_cv || !ofgl_alias_cv->value || ofgl_batch_region < 1 ||
		!OFQ2_Supports(OFQ2_CAP_WIDE) || ofgl_depth_scale != 1.0f ||
		!ofgl_world_raw_matrix)
		return 0;
	float min_z, max_z;
	if (ofgl_box_bounds(ofgl_draw_center, ofgl_draw_extent, 0, &min_z, &max_z) < 1 ||
		!(min_z >= 16.0f && max_z <= 4096.0f))
		return 0;
	float size = 0.0f;
	for (int i = 0; i < 3; i++)
		size = fmaxf(size, fabsf(ofgl_draw_center[i]) + ofgl_draw_extent[i]);
	if (!(size < 4194304.0f)) return 0;
	if (min_z < set->max_st / 32.0f ||
		!ofgl_world_precision(ofgl_batch_region, set->max_st, min_z, max_z))
		return 0;
	if (ofgl_blend_on)
	{
		if (pose->alpha == 0) return 1;
		if (pose->alpha != ofgl_batch_alpha)
		{
			ofgl_setup_tri_state(ofgl_batch_tex, pose->alpha);
			ofgl_batch_alpha = pose->alpha;
		}
	}
	if (!OFQ2_SetObjectState(&ofgl_world_object))
		return 0;

	ofgl_alias_records(pose, size);

	const uint32_t cull = ofgl_cull_on ?
		((ofgl_cull_face == GL_FRONT) == (ofgl_front_face == GL_CCW) ? 1u : 2u) : 0u;
	const uint32_t *lists = ofgl_alias_lists(set, cull);
	const uint16_t *d = set->tris;
	const ofgl_alias_out_t *o = set->out;
	for (const ofgl_alias_packet_t *p = set->packets, *last = p + set->npackets; p != last; p++)
	{
		unsigned nverts = p->nverts;
		uint32_t *restrict w = lists ? OFQ2_WideListBegin(nverts) :
			OFQ2_WideBatchBegin(nverts, p->ntris);
		if (!w) return p != set->packets;
		for (unsigned k = 0; k < nverts; k++, w += 6, o++)
		{
			const uint32_t *r = (const uint32_t *)((const byte *)ofgl_alias_rec + o->rec);
			uint32_t w0 = r[0], x = r[1], y = r[2], z = r[3];
			w[0] = w0 | k; w[1] = x; w[2] = y; w[3] = z;
			w[4] = o->s; w[5] = o->t;
		}
		if (lists)
		{
			OFQ2_WideListCommit(lists + p->list, 2u * p->ntris);
			continue;
		}
		for (const uint16_t *end = d + p->ntris; d != end; w += 2)
		{
			w[0] = 0x5b000001u;
			w[1] = *d++ | cull << 15;
		}
		OFQ2_WideBatchCommit();
	}
	return 1;
}

/* A triangle that crosses the near plane or the guard band. */
static void __attribute__((noinline))
ofgl_alias_clipped(const ofgl_alias_vertex_t *vertices, const unsigned short *g, int alpha,
	float tw, float th)
{
	ofgl_cvert_t v[3];
	for (int k = 0; k < 3; k++)
	{
		const ofgl_alias_vertex_t *m = &vertices[g[k]];
		const ofgl_alias_point_t *p = &ofgl_alias_point[m->xyz];
		v[k].x = p->x; v[k].y = p->y; v[k].z = p->z;
		v[k].clipcode = (uint8_t)p->code; v[k].viewcode = (uint8_t)(p->code >> 8);
		ofgl_project_cvert(&v[k]);
		v[k].s = m->s * tw; v[k].t = m->t * th;
		v[k].rgb = (uint16_t)(p->rgb >> 16); v[k].a = (uint8_t)alpha;
		v[k].attrs_valid = 1;
	}
	ofgl_clipped_tri(&v[0], &v[1], &v[2], tw, th);
}

static void
ofgl_alias_pose_cpu(const of_alias_pose_t *pose, const ofgl_alias_vertex_t *vertices,
	int numverts, const unsigned short *indices, int count, float tw, float th)
{
	const int alpha = ofgl_blend_on ? pose->alpha : 255;
	const int inside = ofgl_batch_inside;
	const float *mv = OFGL_MV;
	const float xc = ofgl_pc_xc, yc = ofgl_pc_yc, xs = ofgl_pc_xs, ys = ofgl_pc_ys;
	const float near = ofgl_pc_near, left = ofgl_view_left, right = ofgl_view_right,
		top = ofgl_view_top, bottom = ofgl_view_bottom;
	const float depth_scale = 1073741824.0f * ofgl_depth_scale;
	const float m0 = mv[0], m1 = mv[1], m2 = mv[2], m4 = mv[4], m5 = mv[5], m6 = mv[6],
		m8 = mv[8], m9 = mv[9], m10 = mv[10], m12 = mv[12], m13 = mv[13], m14 = mv[14];
	const float mx = pose->move[0], my = pose->move[1], mz = pose->move[2];
	const float fx = pose->frontv[0], fy = pose->frontv[1], fz = pose->frontv[2];
	const float bx = pose->backv[0], by = pose->backv[1], bz = pose->backv[2];

	const ofgl_alias_light_t light = ofgl_alias_light(pose);
	const uint8_t *restrict f = pose->front, *restrict b = pose->back;
	for (ofgl_alias_point_t *p = ofgl_alias_point, *end = p + pose->num_xyz; p != end; p++, f += 4, b += 4)
	{
		OFGL_ALIAS_LERP(wx, wy, wz, f, b)
		float x = m0 * wx, y = m1 * wx, z = m2 * wx;
		x = x + m4 * wy; y = y + m5 * wy; z = z + m6 * wy;
		x = x + m8 * wz; y = y + m9 * wz; z = z + m10 * wz;
		x = x + m12; y = -(y + m13); z = -(z + m14);
		p->x = x; p->y = y; p->z = z;
		float px = xs * x, py = ys * y;
		uint32_t code = 0;
		if (!inside)
		{
			float l = px + left * z, r = -px + right * z, u = py + top * z, d = -py + bottom * z;
			float gx = OFGL_GUARD_X * z, gy = OFGL_GUARD_Y * z;
			code = (uint32_t)(z < near) | (uint32_t)(l + gx < 0.0f) << 1 | (uint32_t)(r + gx < 0.0f) << 2 |
				(uint32_t)(u + gy < 0.0f) << 3 | (uint32_t)(d + gy < 0.0f) << 4 |
				(uint32_t)(l + z < 0.0f) << 8 | (uint32_t)(r + z < 0.0f) << 9 |
				(uint32_t)(u + z < 0.0f) << 10 | (uint32_t)(d + z < 0.0f) << 11;
		}
		p->code = code;
		p->rgb = ofgl_alias_colour_of(&light, f[3]);
		/* A clipped triangle projects its corners again (ofgl_alias_clipped). */
		float iw = 1.0f / z;
		float sx = xc + px * iw, sy = yc + py * iw;
		p->iw = iw; p->sx = sx; p->sy = sy;
		if (code & 0xffu) continue;
		float depth = fmaxf(1.0f, fminf(iw * depth_scale, 2147483520.0f));
		p->xy = ((uint32_t)lrintf(sy * 16.0f) << 16) | (uint16_t)lrintf(sx * 16.0f);
		p->depth = (int32_t)lrintf(depth);
	}
	ofgl_alias_corner_t *restrict c = ofgl_alias_corner;
	for (const ofgl_alias_vertex_t *m = vertices, *end = m + numverts; m != end; m++, c++)
	{
		const ofgl_alias_point_t *p = &ofgl_alias_point[m->xyz];
		float s = m->s * tw, t = m->t * th, iw = p->iw;
		c->p = p;
		float ms = s * iw, mt = t * iw;
		c->s = (uint32_t)(int32_t)lrintf(s * 65536.0f);
		c->t = (uint32_t)(int32_t)lrintf(t * 65536.0f);
		c->mag = fmaxf(iw, fmaxf(ms, mt));
	}

	/* Which sign of the area faces the viewer; 0: both. */
	int ready = 0;
	const int face = !ofgl_cull_on ? 0 : (ofgl_cull_face == GL_FRONT) == (ofgl_front_face == GL_CCW) ? 1 : -1;
	for (const unsigned short *g = indices, *end = indices + count / 3 * 3; g != end; g += 3)
	{
		const ofgl_alias_corner_t *c0 = &ofgl_alias_corner[g[0]], *c1 = &ofgl_alias_corner[g[1]],
			*c2 = &ofgl_alias_corner[g[2]];
		const ofgl_alias_point_t *p0 = c0->p, *p1 = c1->p, *p2 = c2->p;
		const uint32_t k0 = p0->code, k1 = p1->code, k2 = p2->code;
		if (k0 & k1 & k2) continue;
		if ((k0 | k1 | k2) & 0xffu)
		{
			if (alpha && ofgl_draw_enabled(OFGL_DRAW_CLIPPED))
				ofgl_alias_clipped(vertices, g, alpha, tw, th);
			continue;
		}
		const float ax = p0->sx, ay = p0->sy;
		const float ex = p1->sx - ax, fy1 = p2->sy - ay, fx1 = p2->sx - ax, ey = p1->sy - ay;
		const float area = ex * fy1 - fx1 * ey;
		if (face > 0 ? !(area > 0.0f) : face < 0 ? !(area < 0.0f) : area == 0.0f) continue;
		if (alpha == 0) continue;
		if (alpha != ofgl_batch_alpha)
		{
			ofgl_setup_tri_state(ofgl_batch_tex, alpha);
			ofgl_batch_alpha = alpha;
		}
		if (!ready && !(ready = OFQ2_VertTriReady())) return;
		uint32_t *restrict w = OFQ2_VertTriBegin();
		float scale = OFGL_ZI_TARGET / fmaxf(fmaxf(c0->mag, c1->mag), c2->mag);
		w[1] = p0->xy; w[2] = p1->xy; w[3] = p2->xy;
		w[4] = c0->s; w[5] = c1->s; w[6] = c2->s;
		w[7] = c0->t; w[8] = c1->t; w[9] = c2->t;
		w[13] = p1->rgb | (p0->rgb >> 16);
		w[14] = p2->rgb >> 16;
		w[15] = (uint32_t)p0->depth; w[16] = (uint32_t)p1->depth; w[17] = (uint32_t)p2->depth;
		scale = 65536.0f * fmaxf(scale, 1.0f);
		w[10] = (uint32_t)(int32_t)lrintf(p0->iw * scale);
		w[11] = (uint32_t)(int32_t)lrintf(p1->iw * scale);
		w[12] = (uint32_t)(int32_t)lrintf(p2->iw * scale);
		OFQ2_VertTriCommit();
	}
}

/* Draw one model. *slot keeps the mesh's plan (OFGL_FreeAliasPlan). What the
 * loops here do not cover goes through the general path on the arrays that
 * pose->expand makes. */
void
OFGL_DrawAliasPose(const of_alias_pose_t *pose, void **slot, const void *mesh_vertices,
	int numverts, const unsigned short *indices, int count)
{
	const ofgl_alias_vertex_t *vertices = mesh_vertices;
	const ofq2_texture_t *tex;
	float tw, th;
	if (!ofgl_draw_enabled(OFGL_DRAW_INDEXED)) return;
	if (!*slot) *slot = ofgl_alias_build_plan(vertices, numverts, indices, count);
	ofgl_alias_mesh_plan_t *plan = *slot;
	if (!plan || pose->num_xyz > OFGL_ALIAS_XYZ || (ofgl_bisect_cv && ofgl_bisect_cv->value))
	{
		OFGL_DrawAliasElements(&vertices[0].xyz, sizeof(vertices[0]), pose->expand(pose), indices, count);
		return;
	}
	/* ofgl_begin3d wants a position array; nothing here reads it. */
	ofgl_array_t saved = ofgl_va_vertex;
	ofgl_va_vertex.ptr = pose->front;
	if (ofgl_begin3d(&tex, &tw, &th))
	{
		ofgl_alias_set_t *set = ofgl_attrs.mode == OFGL_ATTR_RGBA && ofgl_attrs.uv_ptr && plan->regular ?
			ofgl_alias_get_set(plan, vertices, numverts, indices, count, tw, th) : NULL;
		if (set)
		{
			if (!ofgl_alias_pose_gpu(pose, set))
				ofgl_alias_pose_cpu(pose, vertices, numverts, indices, count, tw, th);
		}
		else
		{
			ofgl_va_vertex.ptr = (const byte *)pose->expand(pose);
			ofgl_va_vertex.size = 3;
			ofgl_va_vertex.stride = 4 * sizeof(float);
			if (!ofgl_alias_gpu((const byte *)&vertices[0].xyz, sizeof(vertices[0]), indices, count, tw, th))
				for (int g = 0; g + 3 <= count; g += 3)
					ofgl_alias_tri(indices[g], indices[g + 1], indices[g + 2],
						(const byte *)&vertices[0].xyz, sizeof(vertices[0]), tw, th);
		}
		ofgl_end3d();
	}
	ofgl_va_vertex = saved;
}
