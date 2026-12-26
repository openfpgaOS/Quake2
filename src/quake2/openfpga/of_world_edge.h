/* SPDX-License-Identifier: GPL-2.0-or-later
 * World polygons that the geometry worker cannot take: they cross the edge
 * of the view or come too near. Part of of_gl1.c.
 *
 * Each vertex gets float camera coordinates for clipping, and the screen
 * position and depth of the worker, bit for bit, so that an edge shared with
 * a polygon drawn by the worker has no gaps. */

/* 2^38 / cw for cw = 4096..1048576. The float quotient is off by a few units
 * at most, so the remainder fits in 32 bits and corrects it to the exact
 * integer. */
static inline uint32_t
ofgl_world_depth(int32_t cw)
{
	uint32_t depth = (uint32_t)(0x1p38f / (float)cw);
	int32_t rest = (int32_t)(0u - depth * (uint32_t)cw);
	while (rest < 0) { --depth; rest += cw; }
	while (rest >= cw) { ++depth; rest -= cw; }
	return depth;
}

/* Screen position and depth as the worker computes them. xy and z hold the
 * exact position in quarter units (a fractional corner has none; its bit in
 * p->exact is clear). A fully contained raw polygon's shared edge cannot
 * itself be clipped; intersections made by the clipper stay with
 * ofgl_project_cvert. Every GPU-eligible polygon is inside the viewport
 * margin; outside the 12.4 range the established CPU path remains. */
static inline __attribute__((always_inline)) int
ofgl_world_corner(uint32_t xy, uint32_t zw, int32_t cw_min, ofgl_cvert_t *v)
{
	const int32_t (*m)[4] = (const int32_t (*)[4])ofgl_world_object.matrix;
	if (!(v->z >= 16.0f && v->z <= 4096.0f)) return 0;
	const int32_t q0 = (int16_t)xy, q1 = (int32_t)xy >> 16, q2 = (int16_t)zw;
	/* Unsigned addition reproduces RTL wrapping without C overflow. */
#define OFGL_ROW(r) (int32_t)((uint32_t)(((int64_t)m[r][0] * q0 + (int64_t)m[r][1] * q1 + \
		(int64_t)m[r][2] * q2) >> 16) + (uint32_t)m[r][3])
	const int32_t cw = OFGL_ROW(2);
	if ((uint32_t)(cw - cw_min) > (uint32_t)(1048576 - cw_min)) return 0;
	const uint32_t depth = ofgl_world_depth(cw);
	const int32_t zi = (int32_t)(depth >> 6);
	const int32_t cx = OFGL_ROW(0), cy = OFGL_ROW(1);
#undef OFGL_ROW
	const int32_t rx = (int32_t)(((int64_t)cx * zi) >> 16);
	const int32_t ry = (int32_t)(((int64_t)cy * zi) >> 16);
	/* The scales of ofgl_world_prepare: 128 * rx >> 12 and 2048 * ry >> 16. */
	const int32_t px = ofgl_world_object.xcenter * 16 + (rx >> 5);
	const int32_t py = ofgl_world_object.ycenter - (ry >> 5);
	if ((uint32_t)(px + 32752) > 65504u || (uint32_t)(py + 32752) > 65504u) return 0;
	v->px = (int16_t)px;
	v->py = (int16_t)py;
	v->sx = (float)px * (1.0f / 16.0f);
	v->sy = (float)py * (1.0f / 16.0f);
	v->iw = 1.0f / v->z;
	v->depth = (int32_t)depth;
	v->projected_valid = 1;
	return 1;
}

static int32_t
ofgl_world_corner_min(void)
{
	return ofgl_world_object.near_clip > 4096 ? ofgl_world_object.near_clip : 4096;
}

/* The same for generic buffered world draws, which only have the floats. */
static int
ofgl_world_project_original(const float xyz[3], ofgl_cvert_t *v)
{
	int32_t q[3];
	for (int j = 0; j < 3; j++)
	{
		float f = xyz[j] * 4.0f;
		if (!ofgl_finite(f) || f < -32768.0f || f > 32767.0f) return 0;
		q[j] = (int32_t)f;
		if ((float)q[j] != f) return 0;
	}
	return ofgl_world_corner((uint16_t)q[0] | ((uint32_t)q[1] << 16), (uint16_t)q[2],
		ofgl_world_corner_min(), v);
}

static void __attribute__((noinline))
ofgl_world_edge(ofgl_world_poly_t *p, int inside, float tw, float th)
{
	ofgl_cvert_t verts[OFGL_WORLD_VERTS];
	uint16_t codes[OFGL_WORLD_VERTS];
	const int n = p->count;
	const float *mv = OFGL_MV;
	const float m0 = mv[0], m1 = mv[1], m2 = mv[2], m4 = mv[4], m5 = mv[5], m6 = mv[6],
		m8 = mv[8], m9 = mv[9], m10 = mv[10], m12 = mv[12], m13 = mv[13], m14 = mv[14];
	const float *v = p->verts;
	if (inside)
	{
		/* The inflated surface bounds already prove every vertex lies
		 * inside all clip planes. */
		for (int i = 0; i < n; i++, v += 7)
		{
			const float wx = v[0], wy = v[1], wz = v[2];
			float x = m0 * wx, y = m1 * wx, z = m2 * wx;
			x = x + m4 * wy; y = y + m5 * wy; z = z + m6 * wy;
			x = x + m8 * wz; y = y + m9 * wz; z = z + m10 * wz;
			verts[i].x = x + m12; verts[i].y = -(y + m13); verts[i].z = -(z + m14);
			verts[i].clipcode = verts[i].viewcode = 0;
			codes[i] = 0;
		}
	}
	else
	{
		const float xs = ofgl_pc_xs, ys = ofgl_pc_ys, near = ofgl_pc_near;
		const float left = ofgl_view_left, right = ofgl_view_right,
			top = ofgl_view_top, bottom = ofgl_view_bottom;
		uint32_t common = 0xffffu;
		for (int i = 0; i < n; i++, v += 7)
		{
			const float wx = v[0], wy = v[1], wz = v[2];
			float x = m0 * wx, y = m1 * wx, z = m2 * wx;
			x = x + m4 * wy; y = y + m5 * wy; z = z + m6 * wy;
			x = x + m8 * wz; y = y + m9 * wz; z = z + m10 * wz;
			x = x + m12; y = -(y + m13); z = -(z + m14);
			const float px = xs * x, py = ys * y;
			const float l = px + left * z, r = -px + right * z,
				t = py + top * z, b = -py + bottom * z;
			const float gx = OFGL_GUARD_X * z, gy = OFGL_GUARD_Y * z;
			const uint32_t code = (uint32_t)(z < near) |
				(uint32_t)(l + gx < 0.0f) << 1 | (uint32_t)(r + gx < 0.0f) << 2 |
				(uint32_t)(t + gy < 0.0f) << 3 | (uint32_t)(b + gy < 0.0f) << 4 |
				/* A one-pixel margin keeps the rejection conservative. */
				(uint32_t)(l + z < 0.0f) << 8 | (uint32_t)(r + z < 0.0f) << 9 |
				(uint32_t)(t + z < 0.0f) << 10 | (uint32_t)(b + z < 0.0f) << 11;
			verts[i].x = x; verts[i].y = y; verts[i].z = z;
			verts[i].clipcode = (uint8_t)code; verts[i].viewcode = (uint8_t)(code >> 8);
			codes[i] = (uint16_t)code;
			common &= code;
		}
		/* All vertices beyond one plane: no triangle of it is drawn. */
		if (common && p->dl_frame != ofgl_frame_id) return;
	}

	const uint8_t alpha = (ofgl_lm_active ||
		(ofgl_tex2d_enabled && ofgl_texenv_mode(0) == GL_REPLACE)) ? 255 :
		(uint8_t)(ofgl_cur_color[3] * 255.0f + 0.5f);
	const int32_t cw_min = ofgl_world_corner_min();
	uint32_t exact = ofgl_batch_world ? p->exact : 0u;
	const uint32_t *w = p->words;
	v = p->verts;
	for (int i = 0; i < n; i++, v += 7, w += 5, exact >>= 1)
	{
		ofgl_cvert_t *c = &verts[i];
		c->s = v[3] * tw;
		c->t = v[4] * th;
		c->rgb = (uint16_t)(w[2] >> 16);
		c->a = alpha;
		c->attrs_valid = 1;
		c->projected_valid = 0;
		if (exact & 1u) ofgl_world_corner(w[1], w[2], cw_min, c);
	}
	for (int i = 1; i + 1 < n; i++)
	{
		ofgl_cvert_t *a = &verts[0], *b = &verts[i], *c = &verts[i + 1];
		const uint32_t ca = codes[0], cb = codes[i], cc = codes[i + 1];
		if (ca & cb & cc) continue;
		if (!a->projected_valid) ofgl_project_cvert(a);
		if (!b->projected_valid) ofgl_project_cvert(b);
		if (!c->projected_valid) ofgl_project_cvert(c);
		if ((ca | cb | cc) & 0xffu)
		{
			if (ofgl_draw_enabled(OFGL_DRAW_CLIPPED)) ofgl_clipped_tri(a, b, c, tw, th);
		}
		else if (ofgl_front_visible(a, b, c))
			ofgl_emit_ctri(a, b, c, tw, th);
	}
	if (p->dl_frame == ofgl_frame_id)
	{
		/* Its dynamic-light pass reuses these projections. */
		if (ofgl_dl_pool_frame != ofgl_frame_id)
		{
			ofgl_dl_pool_frame = ofgl_frame_id;
			ofgl_dl_pool_used = 0;
		}
		if (ofgl_dl_pool_used + (unsigned)n <= OFGL_DL_POOL)
		{
			memcpy(ofgl_dl_pool + ofgl_dl_pool_used, verts, (size_t)n * sizeof(verts[0]));
			p->dl_verts = (uint16_t)ofgl_dl_pool_used;
			p->dl_inside = (uint8_t)inside;
			p->dl_verts_frame = ofgl_frame_id;
			ofgl_dl_pool_used += (unsigned)n;
		}
	}
}
