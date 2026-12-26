/* World polygons that the geometry worker does not take (of_world_edge.h)
 * against the general path on the same vertex arrays, word for word. */
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main

enum { SIDES = 9 };
static uint32_t random_state = 5520417u;
static uint32_t random_value(void)
{
	random_state = random_state * 1664525u + 1013904223u;
	return random_state >> 8;
}
static float random_float(float lo, float hi)
{
	return lo + (hi - lo) * random_value() / 16777216.0f;
}

typedef struct
{
	int draws;
	int16_t x[64][3], y[64][3];
	int32_t s[64][3], t[64][3], zi[64][3], depth[64][3];
	uint16_t rgb[64][3];
	int alpha[64];
} record_t;

static void record(record_t *r)
{
	memset(r, 0, sizeof(*r));
	r->draws = draws;
	for (int i = 0; i < draws; i++)
	{
		memcpy(r->x[i], triangle_x[i], sizeof(r->x[i])); memcpy(r->y[i], triangle_y[i], sizeof(r->y[i]));
		memcpy(r->s[i], triangle_s[i], sizeof(r->s[i])); memcpy(r->t[i], triangle_t[i], sizeof(r->t[i]));
		memcpy(r->zi[i], triangle_zi[i], sizeof(r->zi[i]));
		memcpy(r->depth[i], triangle_depth[i], sizeof(r->depth[i]));
		memcpy(r->rgb[i], triangle_rgb[i], sizeof(r->rgb[i]));
		r->alpha[i] = alpha_seen[i];
	}
}

int main(void)
{
	static record_t expected, actual;
	float verts[SIDES][7];
	int drawn = 0, clipped = 0, nothing = 0, worker = 0;

	assert(RI_InitContext(NULL));
	for (int iteration = 0; iteration < 200000; iteration++)
	{
		int n = 3 + random_value() % (SIDES - 2);
		float size = iteration % 3 ? random_float(16, 300) : random_float(200, 2000);
		float distance = iteration & 1 ? random_float(-0.5f, 1.5f) * size : random_float(10, 3000);
		float turn = random_float(0, 6.28f);

		/* A flat convex polygon on quarter units, as in a BSP; now and then
		 * with a fractional corner. */
		for (int i = 0; i < n; i++)
		{
			float a = turn + 6.2831853f * (i + random_float(0, 0.8f)) / n;
			verts[i][0] = roundf(4 * size * cosf(a)) * 0.25f;
			verts[i][1] = roundf(4 * size * sinf(a)) * 0.25f;
			verts[i][2] = roundf(4 * random_float(-1, 1)) * 0.25f;
			if (iteration % 5 == 0 && i % 3 == 1) verts[i][0] += 0.0625f;
			verts[i][3] = verts[i][0] / 64.0f; verts[i][4] = verts[i][1] / 64.0f;
			verts[i][5] = verts[i][6] = 0;
		}
		setup_world_arrays(verts[0]);
		ofgl_tex2d_on[1] = 0;
		ofgl_Translatef(random_float(-0.8f, 0.8f) * distance, random_float(-0.6f, 0.6f) * distance, -distance);
		ofgl_Rotatef(random_float(-90, 90), 1, 0, 0);
		ofgl_Rotatef(random_float(-90, 90), 0, 1, 0);
		ofgl_Rotatef(random_float(-180, 180), 0, 0, 1);
		ofgl_Color4f(random_float(0, 1), random_float(0, 1), random_float(0, 1), random_float(0, 1));
		if (iteration & 2) ofgl_Enable(GL_CULL_FACE); else ofgl_Disable(GL_CULL_FACE);
		ofgl_CullFace(iteration & 4 ? GL_FRONT : GL_BACK);
		if (iteration & 8) ofgl_Enable(GL_BLEND); else ofgl_Disable(GL_BLEND);

		ofgl_world_poly_t *p = OFGL_BuildWorldPoly(malloc(OFGL_WorldPolyBytes(n)), verts[0], n);
		gpu_geometry = 1; reset_geometry_recording();
		OFGL_DrawWorldPolys(&p, 1);
		record(&actual);
		const int raw = geometry_draws;
		reset_geometry_recording(); gpu_geometry = 1;
		OFGL_SetWorldDraw(1);
		ofgl_DrawArrays(GL_TRIANGLE_FAN, 0, n);
		OFGL_SetWorldDraw(0);
		record(&expected);
		if (raw) worker++;
		else
		{
			assert(actual.draws == expected.draws);
			assert(!memcmp(&actual, &expected, sizeof(actual)));
			drawn += actual.draws != 0; nothing += actual.draws == 0; clipped += actual.draws > n - 2;
		}
		free(p);
	}
	printf("%d polygons as triangles (%d with extra ones from clipping), %d out of view, %d on the worker\n",
		drawn, clipped, nothing, worker);
	assert(drawn > 10000 && clipped > 1000 && nothing > 1000);
	RI_ShutdownContext();
	puts("PASS: 200000 world polygons at the edge of the view exactly match the general path");
	return 0;
}
