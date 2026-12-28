/* World polygons that the geometry worker does not take as they are
 * (of_world_edge.h).
 *
 * Without wide vertices, and with them for blended or very large polygons: the
 * same as the general path on the same vertex arrays, word for word.
 *
 * With wide vertices they are cut for the worker. It gets the triangles of the
 * general path in the same order, with their corners at most half a step
 * (1/256 unit) away, the same light and the same texels. What it could not
 * draw exactly the CPU draws, in the same places. Both polygons at an edge have
 * the same corners on it, cut or drawn whole: no pixel is left between them. */
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main

enum { SIDES = 28 };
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
	int16_t x[256][3], y[256][3];
	int32_t s[256][3], t[256][3], zi[256][3], depth[256][3];
	uint16_t rgb[256][3];
	int alpha[256];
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

/* ---- With wide vertices ---- */

typedef struct
{
	int x[3], y[3], order, worker;
	uint32_t depth[3];
	double s[3], t[3];	/* texels */
	uint16_t rgb[3];
	int32_t at[3][3];	/* the worker's corners, 1/256 unit */
} seen_t;
static seen_t seen[512], other[512], reference[512];
static const float near_plane = 4, texture = 8;
static long packets_seen, two_packets, corners_seen;

static double area(const seen_t *a)
{
	return (double)(a->x[1] - a->x[0]) * (a->y[2] - a->y[0]) - (double)(a->x[2] - a->x[0]) * (a->y[1] - a->y[0]);
}
static int by_order(const void *a, const void *b) { return ((const seen_t *)a)->order - ((const seen_t *)b)->order; }

/* All triangles that are drawn, those of the worker as it makes them of its
 * packets, which it must be able to do: inside its 16 bits of 1/16 pixel, in
 * front of the near plane and with texture coordinates that stay exact. */
static int collect(seen_t *out)
{
	int n = 0;
	for (int i = 0; i < npackets; i++)
	{
		const uint32_t *v = packets[i].words, *t = v + 6 * packets[i].nverts;
		double lo = 1e9, hi = 0, reach = 0;
		int x[32], y[32]; uint32_t d[32];
		for (unsigned k = 0; k < packets[i].nverts; k++)
		{
			const uint32_t *w = v + 6 * k;
			assert((w[0] & 0xffffu) == k);
			project_wide(w, &x[k], &y[k], &d[k]);
			assert(abs(x[k]) <= 32767 && abs(y[k]) <= 32767);
			const double z = 1073741824.0 / d[k];
			lo = fmin(lo, z); hi = fmax(hi, z);
			reach = fmax(reach, fmax(fabs((int32_t)w[4] / 65536.0), fabs((int32_t)w[5] / 65536.0)));
		}
		corners_seen += packets[i].nverts;
		assert(lo >= near_plane + 0.02 && hi <= 4096.1);
		assert(lo * 1.001 >= reach / 32 && (reach + 1) * (reach + 1) * hi <= 262144 * 1.001 * lo);
		for (unsigned k = 0; k < packets[i].ntris; k++, t += 2)
		{
			const unsigned cull = t[1] >> 15;
			seen_t *o = &out[n];
			assert(t[0] == 0x5b000001u && n < 512);
			o->order = packet_order[i][k]; o->worker = 1;
			for (int c = 0; c < 3; c++)
			{
				const unsigned slot = t[1] >> (5 * c) & 31;
				assert(slot < packets[i].nverts);
				o->x[c] = x[slot]; o->y[c] = y[slot]; o->depth[c] = d[slot];
				o->s[c] = (int32_t)v[6 * slot + 4] / 65536.0; o->t[c] = (int32_t)v[6 * slot + 5] / 65536.0;
				o->rgb[c] = v[6 * slot] >> 16;
				memcpy(o->at[c], v + 6 * slot + 1, sizeof(o->at[c]));
			}
			assert(cull == (!ofgl_cull_on ? 0 : (ofgl_cull_face == GL_FRONT) == (ofgl_front_face == GL_CCW) ? 1 : 2));
			const double a = area(o);
			n += !(a == 0 || (cull == 1 && a < 0) || (cull == 2 && a > 0));
		}
	}
	packets_seen += npackets; two_packets += npackets > 1;
	for (int i = 0; i < draws; i++, n++)
	{
		seen_t *o = &out[n];
		assert(n < 512);
		o->order = triangle_order[i]; o->worker = 0;
		for (int c = 0; c < 3; c++)
		{
			o->x[c] = triangle_x[i][c]; o->y[c] = triangle_y[i][c]; o->depth[c] = triangle_depth[i][c];
			o->s[c] = triangle_s[i][c] / 65536.0; o->t[c] = triangle_t[i][c] / 65536.0;
			o->rgb[c] = triangle_rgb[i][c];
		}
		assert(alpha_seen[i] == 255);
	}
	qsort(out, n, sizeof(*out), by_order);
	return n;
}

/* The sizes of the video menu; the projection's centre and half the width in
 * 1/16 pixel. */
static int middle_x, middle_y;
static void view_size(int mode)
{
	static const int sizes[3][2] = {{320, 240}, {400, 300}, {640, 480}};
	const int w = sizes[mode][0], h = sizes[mode][1];
	ofgl_fb_width = w; ofgl_fb_height = h;
	ofgl_set_guards(w, h);
	ofgl_Viewport(0, 0, w, h);
	middle_x = 8 * w; middle_y = 8 * h;
}

/* How far a place may be off, in 1/16 pixel. In steps of 1/256 unit: a position
 * half a step on each axis, the translation half a step, the sum cut off to a
 * whole one. At the near plane, where that is the most. */
static double tolerance(int x, int y)
{
	const double step = 1 / 256.0 / near_plane, off = 0.87 + 0.5 + 1;
	return 1.5 + step * off * (middle_x + abs(x - middle_x) + abs(y - middle_y));
}
static int thin(const seen_t *a)
{
	double t = 0, around = 0;
	for (int c = 0; c < 3; c++)
	{
		t = fmax(t, tolerance(a->x[c], a->y[c]));
		around += abs(a->x[c] - a->x[(c + 1) % 3]) + abs(a->y[c] - a->y[(c + 1) % 3]);
	}
	return fabs(area(a)) <= 2 * t * around;
}
static int channel(uint16_t a, uint16_t b, int shift, int mask) { return abs((a >> shift & mask) - (b >> shift & mask)); }

/* The same triangle. The texture may be some whole repeats further. */
static int same_triangle(const seen_t *a, const seen_t *b)
{
	const double bs = round((a->s[0] - b->s[0]) / texture) * texture, bt = round((a->t[0] - b->t[0]) / texture) * texture;
	for (int c = 0; c < 3; c++)
	{
		const double e = tolerance(b->x[c], b->y[c]);
		if (abs(a->x[c] - b->x[c]) > e || abs(a->y[c] - b->y[c]) > e) return 0;
		if (fabs(a->s[c] - b->s[c] - bs) > 0.06 || fabs(a->t[c] - b->t[c] - bt) > 0.06) return 0;
		if (fabs((double)a->depth[c] - b->depth[c]) > 2 + b->depth[c] / 500.0) return 0;
		if (channel(a->rgb[c], b->rgb[c], 11, 31) > 1 || channel(a->rgb[c], b->rgb[c], 5, 63) > 1 ||
			channel(a->rgb[c], b->rgb[c], 0, 31) > 1) return 0;
	}
	return 1;
}

/* All of it beyond one side of the view, which one of the ways may have noticed
 * before the other. */
static int unseen(const seen_t *a)
{
	int all = 15;
	for (int c = 0; c < 3; c++)
		all &= (a->x[c] < -16) | (a->x[c] > 2 * middle_x + 16) << 1 | (a->y[c] < -16) << 2 | (a->y[c] > 2 * middle_y + 16) << 3;
	return all != 0;
}

static long triangles_seen, thin_ones, originals, unseen_ones;
/* Both lists have the same triangles in the same order; only thin ones and
 * those out of view may be missing on one side. */
static void compare(const seen_t *a, int na, const seen_t *b, int nb)
{
	int i = 0, k = 0;
	while (i < na || k < nb)
	{
		if (i < na && k < nb && same_triangle(&a[i], &b[k])) { i++; k++; triangles_seen++; continue; }
		if (k < nb && unseen(&b[k])) { k++; unseen_ones++; continue; }
		if (i < na && unseen(&a[i])) { i++; unseen_ones++; continue; }
		thin_ones++;
		if (k < nb && thin(&b[k])) k++;
		else { assert(i < na && thin(&a[i])); i++; }
	}
}

/* The corners that the polygon had before are in the packets as they were. */
static void check_originals(const seen_t *a, int n, const float (*v)[7], int sides, const ofgl_world_poly_t *p)
{
	for (int i = 0; i < n; i++) for (int c = 0; c < 3 && a[i].worker; c++) for (int k = 0; k < sides; k++)
	{
		if (a[i].at[c][0] != lrintf(v[k][0] * 256) || a[i].at[c][1] != lrintf(v[k][1] * 256) ||
			a[i].at[c][2] != lrintf(v[k][2] * 256)) continue;
		const double s = (a[i].s[c] - v[k][3] * texture) / texture, t = (a[i].t[c] - v[k][4] * texture) / texture;
		if (a[i].rgb[c] != p->words[5 * k + 2] >> 16) continue;	/* a new one beside it */
		assert(fabs(s - round(s)) < 1e-4 && fabs(t - round(t)) < 1e-4);
		originals++;
	}
}

/* The packets' corners on the edge from a to b, sorted. Close beside its ends
 * can also be those of another edge. */
static int on_edge(const float a[3], const float b[3], int32_t out[64][3])
{
	int n = 0;
	double e[3], len = 0;
	for (int k = 0; k < 3; k++) { e[k] = b[k] - a[k]; len += e[k] * e[k]; }
	for (int i = 0; i < npackets; i++) for (unsigned j = 0; j < packets[i].nverts; j++)
	{
		const int32_t *q = (const int32_t *)packets[i].words + 6 * j + 1;
		double f = 0, off = 0;
		int known = 0, beside[2] = {0};
		for (int k = 0; k < 3; k++) f += (q[k] / 256.0 - a[k]) * e[k] / len;
		for (int k = 0; k < 3; k++) off += pow(q[k] / 256.0 - a[k] - f * e[k], 2);
		if (off > 0.0001 || f < -0.001 || f > 1.001) continue;
		for (int k = 0; k < 3; k++)
		{
			beside[0] = (int)fmax(beside[0], fabs(q[k] - rint(a[k] * 256)));
			beside[1] = (int)fmax(beside[1], fabs(q[k] - rint(b[k] * 256)));
		}
		if ((beside[0] && beside[0] < 8) || (beside[1] && beside[1] < 8)) continue;
		for (int k = 0; k < n; k++) known |= !memcmp(out[k], q, sizeof(out[k]));
		if (!known) { assert(n < 64); memcpy(out[n++], q, sizeof(out[0])); }
	}
	for (int i = 1; i < n; i++) for (int k = i; k > 0 && memcmp(out[k - 1], out[k], sizeof(out[0])) > 0; k--)
	{
		int32_t swap[3];
		memcpy(swap, out[k], sizeof(swap)); memcpy(out[k], out[k - 1], sizeof(swap)); memcpy(out[k - 1], swap, sizeof(swap));
	}
	return n;
}

/* Whether a part of the edge is in the view. */
static int visible(const float a[3], const float b[3])
{
	const float *m = OFGL_MV;
	double p[2][3], from = 0, to = 1;
	for (int i = 0; i < 2; i++)
	{
		const float *v = i ? b : a;
		for (int k = 0; k < 3; k++)
			p[i][k] = (k ? -1 : 1) * ((double)m[k] * v[0] + m[4 + k] * v[1] + m[8 + k] * v[2] + m[12 + k]);
	}
	for (int k = 0; k < 5; k++)
	{
		double d[2];
		for (int i = 0; i < 2; i++)
			d[i] = !k ? p[i][2] - near_plane - 0.04 : k < 3 ? p[i][2] + (k == 1 ? 1 : -1) * p[i][0] :
				0.75 * p[i][2] + (k == 3 ? 1 : -1) * p[i][1];
		if (d[0] < 0 && d[1] < 0) return 0;
		if (d[0] < 0) from = fmax(from, d[0] / (d[0] - d[1]));
		if (d[1] < 0) to = fmin(to, d[0] / (d[0] - d[1]));
	}
	return to - from > 0.0001;
}

static void draw(ofgl_world_poly_t **p, const float *v, int n)
{
	*p = OFGL_BuildWorldPoly(malloc(OFGL_WorldPolyBytes(n)), v, n);
	reset_geometry_recording(); npackets = sequence = 0;
	OFGL_DrawWorldPolys(p, 1);
}
static void frustum(float near)
{
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	ofgl_Frustumf(-near, near, -0.75f * near, 0.75f * near, near, 4096);
	ofgl_MatrixMode(GL_MODELVIEW);
}

/* A flat convex polygon on quarter units, as in a BSP; now and then with a
 * fractional corner. */
static void polygon(float (*v)[7], int n, float size, int fractions)
{
	const float turn = random_float(0, 6.28f);
	for (int i = 0; i < n; i++)
	{
		float a = turn + 6.2831853f * (i + random_float(0, 0.8f)) / n;
		v[i][0] = roundf(4 * size * cosf(a)) * 0.25f;
		v[i][1] = roundf(4 * size * sinf(a)) * 0.25f;
		v[i][2] = roundf(4 * random_float(-1, 1)) * 0.25f;
		if (fractions && i % 3 == 1) v[i][0] += 0.0625f;
		v[i][3] = v[i][0] / 64.0f; v[i][4] = v[i][1] / 64.0f;
		v[i][5] = random_float(0, 0.99f); v[i][6] = random_float(0, 0.99f);
	}
}

int main(void)
{
	static record_t expected, actual;
	static uint32_t page[OFGL_LM_DIM * OFGL_LM_DIM];
	static float verts[SIDES][7], beside[SIDES][7], steep[SIDES][7];
	int drawn = 0, clipped = 0, nothing = 0, worker = 0, fine = 0;
	int cut = 0, near_cut = 0, both = 0, whole = 0, by_cpu = 0, shared = 0, uncut = 0, single = 0, lit = 0, equal = 0;

	assert(RI_InitContext(NULL));
	for (int i = 0; i < OFGL_LM_DIM * OFGL_LM_DIM; i++) page[i] = 0xff000000u | random_value();
	ofgl_lm_store(5, 0, 0, OFGL_LM_DIM, OFGL_LM_DIM, page);
	for (int iteration = 0; iteration < 200000; iteration++)
	{
		const int wide = iteration >> 4 & 1, blend = iteration & 8, light = wide && iteration & 32;
		int n = 3 + random_value() % (wide && iteration % 7 == 0 ? SIDES - 2 : 7);
		float size = iteration % 3 ? random_float(16, 300) : random_float(200, 2000);
		float distance = iteration & 1 ? random_float(-0.5f, 1.5f) * size : random_float(10, 3000);

		polygon(verts, n, size, iteration % 5 == 0);
		setup_world_arrays(verts[0]);
		view_size(iteration / 64 % 3);
		if (wide) frustum(near_plane);
		ofgl_tex2d_on[1] = light != 0; ofgl_tex_bound[1] = OFGL_TEXNUM_LIGHTMAPS + 5;
		ofgl_va_texcoord_tmu[1].enabled = 1; ofgl_va_texcoord_tmu[1].size = 2;
		ofgl_va_texcoord_tmu[1].stride = sizeof(verts[0]); ofgl_va_texcoord_tmu[1].ptr = (uint8_t *)&verts[0][5];
		ofgl_Translatef(random_float(-0.8f, 0.8f) * distance, random_float(-0.6f, 0.6f) * distance, -distance);
		ofgl_Rotatef(random_float(-90, 90), 1, 0, 0);
		ofgl_Rotatef(random_float(-90, 90), 0, 1, 0);
		ofgl_Rotatef(random_float(-180, 180), 0, 0, 1);
		ofgl_Color4f(random_float(0, 1), random_float(0, 1), random_float(0, 1), random_float(0, 1));
		if (iteration & 2) ofgl_Enable(GL_CULL_FACE); else ofgl_Disable(GL_CULL_FACE);
		ofgl_CullFace(iteration & 4 ? GL_FRONT : GL_BACK);
		if (blend) ofgl_Enable(GL_BLEND); else ofgl_Disable(GL_BLEND);

		ofgl_world_poly_t *p;
		gpu_wide = gpu_lists = wide;
		gpu_geometry = 1;
		draw(&p, verts[0], n);
		const int raw = geometry_draws;
		fine += fine_draws;
		if (raw) { worker++; free(p); continue; }
		if (!wide || blend || n > OFGL_CUT_VERTS)
		{
			assert(!npackets);
			record(&actual);
			reset_geometry_recording(); gpu_geometry = 1;
			OFGL_SetWorldDraw(1);
			ofgl_DrawArrays(GL_TRIANGLE_FAN, 0, n);
			OFGL_SetWorldDraw(0);
			record(&expected);
			assert(actual.draws == expected.draws);
			assert(!memcmp(&actual, &expected, sizeof(actual)));
			drawn += actual.draws != 0; nothing += actual.draws == 0; clipped += actual.draws > n - 2;
			free(p);
			continue;
		}

		/* Cut for the worker. The general path with the same near plane. */
		const int count = collect(seen);
		int by_near = 0, by_side = 0;
		check_originals(seen, count, (const float (*)[7])verts, n, p);
		for (int i = 0; i < n; i++)
		{
			const float *m = OFGL_MV, *v = verts[i];
			const float z = -(m[2] * v[0] + m[6] * v[1] + m[10] * v[2] + m[14]);
			by_near |= z < near_plane;
		}
		for (int i = 0; i < count; i++) for (int c = 0; c < 3; c++)
			by_side |= abs(seen[i].x[c] - middle_x) > 16 * 600 || abs(seen[i].y[c] - middle_y) > 16 * 600;
		for (int i = 0; i < count; i++) by_cpu += !seen[i].worker;
		if (count) { cut++; near_cut += by_near; both += by_near && by_side; lit += light != 0; } else whole++;
		int32_t corners[2][64][3];
		const int ours = on_edge(verts[0], verts[1], corners[0]);
		const int all_worker = !draws;

		gpu_lists = gpu_geometry = 0;	/* but the wide guard band */
		frustum(near_plane + 0.03125f);
		reset_geometry_recording(); npackets = sequence = 0;
		ofgl_DrawArrays(GL_TRIANGLE_FAN, 0, n);
		const int wanted = collect(reference);
		compare(seen, count, reference, wanted);
		frustum(near_plane);
		gpu_wide = gpu_lists = gpu_geometry = 1;
		free(p);

		/* With a texture so fine that the CPU has to draw most of it: the same
		 * places, whoever draws. */
		memcpy(steep, verts, sizeof(steep));
		for (int i = 0; i < n; i++) { steep[i][3] *= 40; steep[i][4] *= 40; }
		draw(&p, steep[0], n);
		if (p->raw_ok)
		{
			const int again = collect(other);
			assert(again == count);
			for (int i = 0; i < count; i++)
			{
				assert(!memcmp(seen[i].x, other[i].x, sizeof(other[i].x)) && !memcmp(seen[i].y, other[i].y, sizeof(other[i].y)));
				assert(!memcmp(seen[i].rgb, other[i].rgb, sizeof(other[i].rgb)));
				assert(!memcmp(seen[i].depth, other[i].depth, sizeof(other[i].depth)));
				equal += !other[i].worker;
			}
		}
		free(p);

		/* Its neighbour behind the edge between the first two corners, where no
		 * polygon is turned away unseen. */
		if (!all_worker || ofgl_cull_on) continue;
		const int m = 3 + random_value() % 6;
		polygon(beside, m, size, 0);
		const int at = random_value() % m;	/* the edge at any place of its fan */
		for (int k = 0; k < 3; k++)
		{
			beside[at][k] = verts[1][k]; beside[(at + 1) % m][k] = verts[0][k];
			beside[(at + 2) % m][k] = 2 * verts[0][k] - verts[2][k];
		}
		draw(&p, beside[0], m);
		if (!draws && visible(verts[0], verts[1]))
		{
			int theirs = 2;
			if (geometry_draws)	/* whole: the edge as it is */
			{
				for (int k = 0; k < 6; k++) corners[1][k / 3][k % 3] = (int32_t)lrintf(verts[k / 3][k % 3] * 256);
				if (memcmp(corners[1][0], corners[1][1], sizeof(corners[1][0])) > 0)
				{
					memcpy(corners[1][2], corners[1][0], sizeof(corners[1][0]));
					memmove(corners[1][0], corners[1][1], 2 * sizeof(corners[1][0]));
				}
				uncut++;
			}
			else theirs = on_edge(verts[0], verts[1], corners[1]);
			assert(ours >= 1 && ours == theirs && !memcmp(corners[0], corners[1], ours * sizeof(corners[0][0])));
			shared += ours;
			single += ours == 1;	/* what is seen of it is shorter than 1/256 unit */
		}
		free(p);
	}
	printf("%d polygons as triangles (%d with extra ones from clipping), %d out of view, %d on the worker (%d as wide vertices)\n",
		drawn, clipped, nothing, worker, fine);
	printf("%d cut for the worker (%d at the near plane, %d also far beside the view, %d lit), %d out of view: %ld triangles as in the general path, "
		"%ld thin ones, %ld out of view in one of them, %ld corners as they were, %ld corners in %ld packets (%ld polygons with several), %d triangles by the CPU\n",
		cut, near_cut, both, lit, whole, triangles_seen, thin_ones, unseen_ones, originals, corners_seen, packets_seen, two_packets, by_cpu);
	printf("%d triangles with a fine texture by the CPU in the same places, %d corners shared with a neighbour, %d neighbours drawn whole\n",
		equal, shared, uncut);
	fflush(stdout);
	assert(drawn > 10000 && clipped > 1000 && nothing > 1000 && fine > 1000);
	assert(cut > 10000 && near_cut > 3000 && both > 1000 && lit > 3000 && triangles_seen > 50000 && thin_ones < triangles_seen / 50);
	assert(originals > 10000 && two_packets > 100 && equal > 10000 && shared > 5000 && uncut > 500 && single < 10);
	RI_ShutdownContext();
	puts("PASS: 200000 world polygons at the edge of the view match the general path, exactly or cut for the worker");
	return 0;
}
