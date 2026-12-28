/* The box test of world polygons and models (ofgl_box_bounds) against its plain
 * form: one plane after the other, sides that are known left out. The result
 * and the distances are the same, for every combination of known sides, in all
 * sizes of the video menu. And no corner of a box that may be drawn whole is one
 * that a neighbour would be cut at (ofgl_reach). */
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main

static uint32_t random_state = 88172645u;
static uint32_t random_value(void)
{
	random_state ^= random_state << 13; random_state ^= random_state >> 17;
	random_state ^= random_state << 5; return random_state;
}
static float uniform(float lo, float hi) { return lo + (hi - lo) * (float)(random_value() >> 8) / 16777216.0f; }

/* The wide guard band: pixels at z = 0 and the most of them. */
static const struct { int w, h; float near, far; } sizes[3] =
	{{320, 240, 515, 1700}, {400, 300, 480, 1640}, {640, 480, 375, 1400}};
static int size_now;

/* A polygon that fills the view and the band may cover 262,144 square pixels
 * per unit of its nearest distance, and positions end at 2,047 pixels. */
static void check_band(int w, int h, float near, float far)
{
	ofgl_set_guards(w, h);
	assert(ofgl_band_near == near && ofgl_band_far == far && ofgl_reach_near == near);
	assert(w + far <= 2040 && h + far <= 2040);
	for (float z = 16; z < 4096; z += 0.125f)
	{
		double band = fmin(near + 22.8 * z, far);
		assert((w + 2 * band) * (h + 2 * band) <= 262144 * (double)z);
	}
	/* What the CPU cuts: at most 511 15/16 pixels from top to bottom. */
	assert(h + 2 * ofgl_guard_y <= 510);
}

static int plain_bounds(const float center[3], const float extent[3], unsigned known, float *min_z, float *max_z)
{
	static const uint8_t side[5] = {0, 1, 2, 8, 4};
	int inside = 1;
	for (int i = 0; i < 5; i++)
	{
		if (known & side[i]) continue;
		const ofgl_world_plane_t *q = &ofgl_world_planes[i];
		float d = q->p.a * center[0] + q->p.b * center[1] + q->p.c * center[2] + q->p.e;
		float r = q->x * extent[0] + q->y * extent[1] + q->z * extent[2];
		if (d + r < 0.0f) return -1;
		if (i == 0)
		{
			*min_z = d - r + ofgl_pc_near;
			*max_z = d + r + ofgl_pc_near;
			if (d - r < 0.0f) inside = 0;
		}
		else if (d - r < 0.0f && inside)
		{
			float pixels = ofgl_world_guard[i > 2];
			if (gpu_wide && vars[18].value)
				pixels = fmaxf(pixels, fminf(sizes[size_now].near + 22.8f * *min_z, sizes[size_now].far));
			if (d - r + pixels * *min_z < 0.0f) inside = 0;
			else if (inside) inside = 2;
		}
	}
	return inside;
}

/* What the cutter and the general path say of the corners of a box. */
static unsigned corner_codes(const float center[3], const float extent[3])
{
	const float *m = OFGL_MV;
	unsigned codes = 0;
	for (int i = 0; i < 8; i++)
	{
		float v[3], gx, gy;
		ofgl_cvert_t c = {0};
		for (int k = 0; k < 3; k++) v[k] = center[k] + (i >> k & 1 ? extent[k] : -extent[k]);
		c.x = m[0] * v[0] + m[4] * v[1] + m[8] * v[2] + m[12];
		c.y = -(m[1] * v[0] + m[5] * v[1] + m[9] * v[2] + m[13]);
		c.z = -(m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14]);
		ofgl_reach(c.z, &gx, &gy);
		ofgl_classify_cvert(&c);
		assert((ofgl_corner_code(c.x, c.y, c.z, ofgl_pc_near, gx, gy) & 31u) == c.clipcode);
		codes |= c.clipcode;
	}
	return codes;
}

/* The planes of the present matrices, as at the begin of a draw. */
static void prepare(void)
{
	static float position[3];
	const ofq2_texture_t *tex;
	float tw, th;
	ofgl_active_tmu = ofgl_client_tmu = 0;
	ofgl_EnableClientState(GL_VERTEX_ARRAY);
	ofgl_VertexPointer(3, GL_FLOAT, 0, position);
	assert(ofgl_begin3d(&tex, &tw, &th));
	ofgl_world_prepare();
	ofgl_end3d();
}

int main(void)
{
	unsigned seen[16][4] = {{0}}, total = 0, wide_ones = 0, beyond = 0;

	assert(RI_InitContext(NULL));
	for (int i = 0; i < 3; i++) check_band(sizes[i].w, sizes[i].h, sizes[i].near, sizes[i].far);
	for (int view = 0; view < 4000; view++)
	{
		size_now = view / 4 % 3;
		const int w = sizes[size_now].w, h = sizes[size_now].h;
		ofgl_fb_width = w; ofgl_fb_height = h;
		ofgl_set_guards(w, h);
		gpu_wide = view >> 1 & 1;	/* the wide guard band */
		vars[18].value = view % 5 != 0;	/* ofgl_guard */
		float near = view % 3 ? 4 : 1;
		ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
		ofgl_Frustumf(-near, near, -0.75f * near, 0.75f * near, near, 4096);
		ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadIdentity();
		ofgl_Rotatef(uniform(-180, 180), 1, 0, 0);
		ofgl_Rotatef(uniform(-180, 180), 0, 1, 0);
		ofgl_Rotatef(uniform(-180, 180), 0, 0, 1);
		float eye[3] = {uniform(-3000, 3000), uniform(-3000, 3000), uniform(-3000, 3000)};
		ofgl_Translatef(-eye[0], -eye[1], -eye[2]);
		ofgl_Viewport(0, 0, w, h);
		prepare();
		for (int i = 0; i < 500; i++, total++)
		{
			float center[3], extent[3], a[2] = {-1, -1}, b[2] = {-1, -1};
			float away = i % 4 ? uniform(0, 300) : uniform(0, 4000), size = i % 3 ? uniform(0, 60) : uniform(0, 600);
			for (int k = 0; k < 3; k++)
			{
				center[k] = eye[k] + uniform(-1, 1) * away;
				extent[k] = 0.125f + uniform(0, 1) * size;
			}
			unsigned known = random_value() & 15u;
			int want = plain_bounds(center, extent, known, &a[0], &a[1]);
			int got = ofgl_box_bounds(center, extent, known, &b[0], &b[1]);
			assert(want == got);
			if (want >= 0) assert(!memcmp(a, b, sizeof(a)));
			seen[known][want + 1]++;
			want = ofgl_box_bounds(center, extent, 0, &a[0], &a[1]);
			if (want < 0) continue;
			const unsigned codes = corner_codes(center, extent);
			if (want) assert(!codes);
			else beyond += (codes & 30u) != 0;
			wide_ones += want == 2 && gpu_wide && vars[18].value;
		}
	}
	for (int k = 0; k < 16; k++)
		assert(seen[k][0] > 1000 && seen[k][1] > 1000 && seen[k][2] > 1000 && (k == 15 || seen[k][3] > 100));
	assert(wide_ones > 10000 && beyond > 10000);
	printf("PASS: %u boxes, all combinations of known sides, as with one plane at a time; %u in the wide band without a corner "
		"out of reach, %u others with one\n", total, wide_ones, beyond);
	RI_ShutdownContext();
	return 0;
}
