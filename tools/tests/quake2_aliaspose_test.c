/* Models drawn straight from their packed frames (of_alias.h) against the
 * arrays of the general path. What the CPU projects is the same word for word.
 * On the geometry worker the triangles are the same, blended ones in the same
 * order, with their corners at most 1/256 unit away on each axis. Without
 * texture coordinates in the packets (OFQ2_CAP_BARE) every word is the same.
 *
 * Models that the general path leaves to the CPU can be on the worker too,
 * whole or in parts: then every triangle is there once, or on the CPU as the
 * general path draws it. Corners that both have are in the same place, and the
 * weapon keeps the order of the file. */
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main
#include <stddef.h>

enum { XYZ = 24, VERTS = 40, TRIS = 40 };
static uint32_t random_state = 99194853u;
static uint32_t random_value(void)
{
	random_state = random_state * 1664525u + 1013904223u;
	return random_state >> 8;
}
static float random_float(float lo, float hi)
{
	return lo + (hi - lo) * random_value() / 16777216.0f;
}

static float positions[XYZ][4];
static uint8_t rgba[VERTS][4];
static test_alias_vertex_t mesh[VERTS];
static int expansions;

/* R_ExpandAliasPose of gl1_mesh.c. */
static const float *expand(const of_alias_pose_t *pose)
{
	expansions++;
	for (int i = 0; i < pose->num_xyz; i++)
		for (int k = 0; k < 3; k++)
			positions[i][k] = pose->move[k] + pose->back[4 * i + k] * pose->backv[k] +
				pose->front[4 * i + k] * pose->frontv[k];
	for (int k = 0; k < VERTS; k++)
	{
		float l = pose->shadedots[pose->front[4 * mesh[k].xyz + 3]];
		for (int i = 0; i < 3; i++)
		{
			int idx = l * pose->shadelight[i] * 255;
			idx = idx < 0 ? 0 : idx > 255 ? 255 : idx;
			if (pose->minlight) idx = pose->minlight[idx];
			rgba[k][i] = pose->gamma[idx];
		}
		rgba[k][3] = pose->alpha;
	}
	return positions[0];
}

typedef struct { uint32_t corner[3][6], cull; } worker_triangle_t;

/* The triangles of all packets. */
static int packet_triangles(worker_triangle_t *out, int *corners)
{
	int n = 0;
	*corners = 0;
	for (int i = 0; i < npackets; i++)
	{
		const uint32_t *v = packets[i].words, *t = v + 6 * packets[i].nverts;
		assert(packets[i].nverts <= 32);
		for (unsigned k = 0; k < packets[i].nverts; k++) assert((v[6 * k] & 0xffffu) == k);
		*corners += (int)packets[i].nverts;
		for (unsigned k = 0; k < packets[i].ntris; k++, t += 2, n++)
		{
			assert(n < 64 && t[0] == 0x5b000001u);
			out[n].cull = t[1] >> 15;
			for (int c = 0; c < 3; c++)
			{
				unsigned slot = (t[1] >> (5 * c)) & 31;
				assert(slot < packets[i].nverts);
				memcpy(out[n].corner[c], v + 6 * slot, sizeof(out[n].corner[c]));
				out[n].corner[c][0] >>= 16;
			}
		}
	}
	return n;
}

static double moved;	/* sum of the differences and their number */
static long moves;

static int same_triangle(const worker_triangle_t *a, const worker_triangle_t *b)
{
	int ok = a->cull == b->cull;
	for (int c = 0; c < 3; c++)
	{
		const uint32_t *p = a->corner[c], *q = b->corner[c];
		ok &= p[0] == q[0] && p[4] == q[4] && p[5] == q[5];	/* colour, texture */
		for (int k = 1; k < 4; k++) ok &= p[k] - q[k] + 1u <= 2u;
	}
	for (int c = 0; ok && c < 3; c++) for (int k = 1; k < 4; k++, moves++)
		moved += (int32_t)(a->corner[c][k] - b->corner[c][k]);
	return ok;
}

typedef struct
{
	int draws, npackets, corners, ntriangles;
	int order[MAX_DRAWS], packet_order[64];	/* when they were drawn */
	worker_triangle_t triangles[64];
	int16_t x[MAX_DRAWS][3], y[MAX_DRAWS][3];
	int32_t s[MAX_DRAWS][3], t[MAX_DRAWS][3], zi[MAX_DRAWS][3], depth[MAX_DRAWS][3];
	uint16_t rgb[MAX_DRAWS][3];
	int alpha[MAX_DRAWS];
	ofq2_object_state_t object;
} record_t;

static void record(record_t *r)
{
	memset(r, 0, sizeof(*r));
	r->draws = draws; r->npackets = npackets;
	for (int i = 0; i < draws; i++)
	{
		memcpy(r->x[i], triangle_x[i], sizeof(r->x[i])); memcpy(r->y[i], triangle_y[i], sizeof(r->y[i]));
		memcpy(r->s[i], triangle_s[i], sizeof(r->s[i])); memcpy(r->t[i], triangle_t[i], sizeof(r->t[i]));
		memcpy(r->zi[i], triangle_zi[i], sizeof(r->zi[i]));
		memcpy(r->depth[i], triangle_depth[i], sizeof(r->depth[i]));
		memcpy(r->rgb[i], triangle_rgb[i], sizeof(r->rgb[i]));
		r->alpha[i] = alpha_seen[i];
		r->order[i] = triangle_order[i];
	}
	r->ntriangles = packet_triangles(r->triangles, &r->corners);
	for (int i = 0, n = 0; i < npackets; i++)
		for (unsigned k = 0; k < packets[i].ntris; k++) r->packet_order[n++] = packet_order[i][k];
	if (npackets) r->object = object_state;
	draws = npackets = sequence = 0;
}

/* ordered: the triangles keep the order of the file. */
static void compare(const record_t *a, const record_t *b, int ordered)
{
	int used[64] = {0};
	assert(a->draws == b->draws && a->ntriangles == b->ntriangles);
	assert(!memcmp(&a->x, &b->x, offsetof(record_t, object) - offsetof(record_t, x)));
	assert(!memcmp(&a->object, &b->object, sizeof(a->object)));
	for (int i = 0; i < a->ntriangles; i++)
	{
		int k = ordered ? i : 0;
		if (!ordered) while (k < b->ntriangles && (used[k] || !same_triangle(&a->triangles[i], &b->triangles[k]))) k++;
		assert(k < b->ntriangles && same_triangle(&a->triangles[i], &b->triangles[k]));
		used[k] = 1;
	}
}

/* Word for word the same draws, whatever the packets look like. */
static void identical(const record_t *a, const record_t *b)
{
	assert(a->draws == b->draws && a->npackets == b->npackets && a->corners == b->corners);
	assert(a->ntriangles == b->ntriangles && !memcmp(a->triangles, b->triangles, sizeof(a->triangles)));
	assert(!memcmp(&a->x, &b->x, sizeof(*a) - offsetof(record_t, x)));
}

/* ---- Models that the general path leaves to the CPU ---- */

static struct { long models, whole, weapons, worker, cpu, clipped, shared, sent; } parts;
typedef struct { float x, y, z; } camera_t;
static camera_t before_camera(const float p[3])
{
	const float *m = OFGL_MV;
	return (camera_t){m[0] * p[0] + m[4] * p[1] + m[8] * p[2] + m[12],
		-(m[1] * p[0] + m[5] * p[1] + m[9] * p[2] + m[13]), -(m[2] * p[0] + m[6] * p[1] + m[10] * p[2] + m[14])};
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

/* How far a place may be off, in 1/16 pixel: rounded to the nearest one, and a
 * position half a step of the worker's on each axis, 4 units from the eye. */
static float step_error;
static float tolerance(int x, int y)
{
	return 1.5f + 0.87f * step_error / 4 * (middle_x + abs(x - middle_x) + abs(y - middle_y));
}
static int near_value(double a, double b) { return fabs(a - b) <= 1 + fabs(b) / 32; }
/* The light of a corner: exact, or of one that a cut has made one step off,
 * where the last bit of its place decides how it is rounded. */
static int same_light(const record_t *a, int i, const record_t *b, int k, int c)
{
	const unsigned p = a->rgb[i][c], q = b->rgb[k][c];
	if (p == q) return 1;
	if (abs((int)(p >> 11) - (int)(q >> 11)) > 1 || abs((int)(p >> 5 & 63) - (int)(q >> 5 & 63)) > 1 ||
		abs((int)(p & 31) - (int)(q & 31)) > 1) return 0;
	for (int v = 0; v < VERTS; v++)
		if (a->s[i][c] == (int32_t)lrintf(mesh[v].s * ofgl_batch_tex->width * 65536) &&
			a->t[i][c] == (int32_t)lrintf(mesh[v].t * ofgl_batch_tex->height * 65536)) return 0;
	return 1;
}
static int same_place(const record_t *a, int i, const record_t *b, int k)
{
	int ok = a->alpha[i] == b->alpha[k];
	for (int c = 0; c < 3; c++)
	{
		const float t = tolerance(b->x[k][c], b->y[k][c]);
		ok &= abs(a->x[i][c] - b->x[k][c]) <= t && abs(a->y[i][c] - b->y[k][c]) <= t;
		ok &= a->s[i][c] == b->s[k][c] && a->t[i][c] == b->t[k][c] && same_light(a, i, b, k, c);
		ok &= near_value(a->zi[i][c], b->zi[k][c]) && near_value(a->depth[i][c], b->depth[k][c]);
	}
	return ok;
}
/* So thin that the other places of its corners decide what is seen of it. */
static int sliver(const record_t *r, int i)
{
	const double x1 = r->x[i][1] - r->x[i][0], y1 = r->y[i][1] - r->y[i][0],
		x2 = r->x[i][2] - r->x[i][0], y2 = r->y[i][2] - r->y[i][0];
	float t = 0;
	for (int c = 0; c < 3; c++) t = fmaxf(t, tolerance(r->x[i][c], r->y[i][c]));
	return fabs(x1 * y2 - x2 * y1) <= 2 * t * (fabs(x1) + fabs(y1) + fabs(x2) + fabs(y2));
}

/* positions[] and rgba[] are those of the pose. box: of the model, 8 corners. */
static void check_parts(const record_t *r, const unsigned short *indices, int count, const float box[8][3])
{
	static record_t one;
	const int weapon = ofgl_depth_scale == 16.0f, saved_wide = gpu_wide, saved_geometry = gpu_geometry;
	const float near = ofgl_pc_near, tw = ofgl_batch_tex->width, th = ofgl_batch_tex->height;
	int worker_used[64] = {0}, drawn[MAX_DRAWS] = {0}, first[TRIS], last[TRIS];
	int placed[XYZ] = {0}, place[XYZ][2], here_worker = 0, here_cpu = 0;
	uint32_t depth[XYZ];
	float max_st = 1, limit, far = 0, aside = 0;
	double fold = 1;

	assert(count / 3 <= TRIS);
	if (r->npackets)
	{
		const int32_t *z = r->object.matrix[2];
		fold = round(4194304.0 * (weapon ? 16 : 1) / sqrt((double)z[0] * z[0] + (double)z[1] * z[1] + (double)z[2] * z[2]));
		assert(weapon ? fold == 1 || fold == 2 || fold == 4 : fold == 1);
		assert(r->object.depth_256 == weapon && r->object.near_clip == (int)ceilf(near * (weapon ? 4096 : 256)));
	}
	step_error = 1 / (256 * (float)fold);
	for (const unsigned short *g = indices, *end = g + count; g < end; g += 3)
		if (g[0] != g[1] && g[1] != g[2] && g[0] != g[2]) for (int c = 0; c < 3; c++)
			max_st = fmaxf(max_st, fmaxf(fabsf(mesh[g[c]].s * tw), fabsf(mesh[g[c]].t * th)));
	for (int i = 0; i < TRIS; i++) first[i] = last[i] = -1;

	/* The worker's: which triangles of the file they are, and that it can do them. */
	object_state = r->object;
	for (int i = 0; i < count / 3; i++)
	{
		const unsigned short *g = indices + 3 * i;
		worker_triangle_t want;
		int k = 0;
		if (g[0] == g[1] || g[1] == g[2] || g[0] == g[2]) continue;
		want.cull = !ofgl_cull_on ? 0 : (ofgl_cull_face == GL_FRONT) == (ofgl_front_face == GL_CCW) ? 1 : 2;
		for (int c = 0; c < 3; c++)
		{
			const test_alias_vertex_t *m = &mesh[g[c]];
			want.corner[c][0] = ofgl_rgba_to_565(rgba[g[c]][0] | rgba[g[c]][1] << 8 | (uint32_t)rgba[g[c]][2] << 16);
			for (int j = 0; j < 3; j++)
				want.corner[c][1 + j] = (uint32_t)(int32_t)lrint(positions[m->xyz][j] * 256 * fold);
			want.corner[c][4] = (uint32_t)(int32_t)lrintf(m->s * tw * 65536);
			want.corner[c][5] = (uint32_t)(int32_t)lrintf(m->t * th * 65536);
		}
		while (k < r->ntriangles && (worker_used[k] || !same_triangle(&want, &r->triangles[k]))) k++;
		if (k == r->ntriangles) continue;
		worker_used[k] = 1; here_worker++;
		first[i] = last[i] = r->packet_order[k];
		float lo = 1e9f, hi = 0;
		for (int c = 0; c < 3; c++)
		{
			const int xyz = mesh[g[c]].xyz;
			const camera_t p = before_camera(positions[xyz]);
			int x, y; uint32_t d;
			project_wide(r->triangles[k].corner[c], &x, &y, &d);
			/* The weapon's camera space is 16 times as large. */
			assert(p.z >= (weapon ? near : 8) && p.z * (weapon ? 16 : 1) >= max_st / 32);
			assert(abs(x - middle_x) <= 16 * (ofgl_band_far + 1) && abs(y - middle_y) <= 16 * (ofgl_band_far + 1));
			const float sx = 16 * (ofgl_pc_xc + ofgl_pc_xs * p.x / p.z), sy = 16 * (ofgl_pc_yc + ofgl_pc_ys * p.y / p.z);
			assert(fabsf(x - sx) <= tolerance(x, y) && fabsf(y - sy) <= tolerance(x, y));
			assert(near_value(d, fmin(1073741824.0 * ofgl_depth_scale / p.z, 2147483520.0)));
			assert(!placed[xyz] || (place[xyz][0] == x && place[xyz][1] == y && depth[xyz] == d));
			placed[xyz] = 1; place[xyz][0] = x; place[xyz][1] = y; depth[xyz] = d;
			lo = fminf(lo, p.z); hi = fmaxf(hi, p.z);
		}
		assert((max_st + 1) * (max_st + 1) * hi <= 1.01f * OFGL_ALIAS_SPREAD * lo);
	}
	for (int k = 0; k < r->ntriangles; k++) assert(worker_used[k]);

	/* Up to here, seen from the eye, a triangle may be the CPU's. */
	for (int i = 0; i < 8; i++)
	{
		const camera_t p = before_camera(box[i]);
		far = fmaxf(far, p.z); aside = fmaxf(aside, fmaxf(fabsf(ofgl_pc_xs * p.x), fabsf(ofgl_pc_ys * p.y)));
	}
	limit = fmaxf(near, fmaxf(aside / ofgl_band_far, (max_st + 1) * (max_st + 1) * far / OFGL_ALIAS_SPREAD));
	if (!weapon) limit = fmaxf(limit, fmaxf(8, max_st / 32));

	/* The CPU's: as the general path draws them if its wide band is the same at
	 * any distance. */
	assert(ofgl_reach_near == ofgl_band_near);
	gpu_wide = gpu_geometry = 0; ofgl_reach_near = ofgl_band_far;
	for (int i = 0; i < count / 3; i++)
	{
		const unsigned short *g = indices + 3 * i;
		if (first[i] >= 0 || g[0] == g[1] || g[1] == g[2] || g[0] == g[2]) continue;
		float lo = 1e9f;
		for (int c = 0; c < 3; c++) lo = fminf(lo, before_camera(positions[mesh[g[c]].xyz]).z);
		assert(lo <= limit * 1.001f + 0.07f);
		OFGL_DrawAliasElements(&mesh[0].xyz, sizeof(mesh[0]), positions[0], g, 3);
		record(&one);
		assert(!one.npackets);
		for (int e = 0; e < one.draws; e++)
		{
			int d = 0;
			while (d < r->draws && (drawn[d] || !same_place(r, d, &one, e))) d++;
			if (d == r->draws) { assert(sliver(&one, e)); continue; }
			drawn[d] = 1; here_cpu++;
			if (!sliver(r, d))	/* of two that are the same and have no width one may be missing */
			{
				if (first[i] < 0) first[i] = r->order[d];
				assert(r->order[d] > last[i]);
				last[i] = r->order[d];
			}
			parts.clipped += one.draws > 1;
			/* Corners of the mesh that the worker has too. */
			for (int c = 0; c < 3; c++) for (int k = 0; k < 3; k++)
			{
				const test_alias_vertex_t *m = &mesh[g[k]];
				if (!placed[m->xyz] || r->s[d][c] != (int32_t)lrintf(m->s * tw * 65536) ||
					r->t[d][c] != (int32_t)lrintf(m->t * th * 65536) ||
					abs(r->x[d][c] - place[m->xyz][0]) > 32 || abs(r->y[d][c] - place[m->xyz][1]) > 32 ||
					!near_value(r->depth[d][c], depth[m->xyz])) continue;
				assert(r->x[d][c] == place[m->xyz][0] && r->y[d][c] == place[m->xyz][1]);
				assert((uint32_t)r->depth[d][c] == depth[m->xyz]);
				parts.shared++;
			}
		}
	}
	gpu_wide = saved_wide; gpu_geometry = saved_geometry; ofgl_reach_near = ofgl_band_near;
	for (int d = 0; d < r->draws; d++) assert(drawn[d] || sliver(r, d));
	/* Blending needs the order of the file, and so does the weapon. */
	if (ofgl_blend_on || weapon) for (int i = 0, now = -1; i < TRIS; i++)
	{
		if (first[i] < 0) continue;
		assert(first[i] > now);
		now = last[i];
	}
	if (ofgl_blend_on) assert(!r->draws || !r->ntriangles);
	parts.models++; parts.whole += !here_cpu; parts.weapons += weapon;
	parts.worker += here_worker; parts.cpu += here_cpu; parts.sent += r->corners;
}

/* The normals of a frame, each once. */
static unsigned list_normals(const uint8_t *frame, int count, uint8_t list[256])
{
	unsigned n = 0;
	for (int i = 0; i < count; i++)
	{
		unsigned k = 0;
		while (k < n && list[k] != frame[4 * i + 3]) k++;
		if (k == n) list[n++] = frame[4 * i + 3];
	}
	return n;
}

/* The light of the normals, as gl1_mesh.c reads it. */
static const float real_dots[16][256] = {
#include "../../src/quake2/src/client/refresh/constants/anormtab.h"
};

static int general, on_cpu;
/* What the new loops drew against the general path, which drew `expected`. */
static void judge(const record_t *actual, const record_t *expected, const of_alias_pose_t *pose, const void *plan,
	const unsigned short *indices, int count, const float mins[3], const float maxs[3], int ordered)
{
	if (expansions || expected->npackets) { compare(actual, expected, ordered); return; }
	if (!actual->npackets && actual->draws == expected->draws &&
		!memcmp(&actual->x, &expected->x, offsetof(record_t, object) - offsetof(record_t, x)))
	{
		on_cpu++;
		return;
	}
	/* The corners of every packet are sent once. */
	const ofgl_alias_set_t *set = ((const ofgl_alias_mesh_plan_t *)plan)->set[ordered || ofgl_depth_scale != 1.0f];
	assert(actual->npackets <= (int)set->npackets && actual->corners <= (int)set->nout);
	float box[8][3];
	for (int i = 0; i < 8; i++) for (int k = 0; k < 3; k++) box[i][k] = i >> k & 1 ? maxs[k] : mins[k];
	const int saved = expansions;
	expand(pose); expansions = saved;
	check_parts(actual, indices, count, box);
	memset(positions, 0xcd, sizeof(positions)); memset(rgba, 0xcd, sizeof(rgba));
}

/* What the corners of the draws before have left behind must not show. */
static void draw_pose(const of_alias_pose_t *pose, void **plan, const unsigned short *indices, int count)
{
	memset(ofgl_vmemo, 0xcd, sizeof(ofgl_vmemo));
	OFGL_DrawAliasPose(pose, plan, mesh, VERTS, indices, count);
}

int main(void)
{
	static record_t expected, actual, again;
	static uint16_t rgb565[2][3][256];
	long corners = 0, general_corners = 0;
	static float dots[256];
	static uint8_t minlight[256], gamma[256], front[4 * XYZ], back[4 * XYZ];
	unsigned short indices[3 * TRIS];
	int worker = 0, triangles = 0, mixed = 0, nothing = 0, packets_split = 0, others = 0;
	int bare = 0, dark = 0, still = 0;
	static uint8_t pixels[256 * 256 * 4];

	/* of_alias.h leaves the limits out for lights up to one half. */
	for (int i = 0; i < 16; i++) for (int k = 0; k < 256; k++)
		assert(real_dots[i][k] >= 0 && real_dots[i][k] <= 2);
	assert(RI_InitContext(NULL));
	ofgl_BindTexture(GL_TEXTURE_2D, 9);
	ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	/* A skin so large that the texture's precision limits the distance. */
	ofgl_BindTexture(GL_TEXTURE_2D, 10);
	ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 256, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	for (int i = 0; i < 256; i++)
	{
		dots[i] = random_float(0.0f, 2.0f);
		minlight[i] = i < 20 ? 20 : i;
		gamma[i] = (uint8_t)(255 - i * 199);
	}
	/* R_LightTables565 of gl1_light.c */
	for (int m = 0; m < 2; m++) for (int c = 0; c < 3; c++) for (int i = 0; i < 256; i++)
		rgb565[m][c][i] = ofgl_rgba_to_565((uint32_t)gamma[m ? minlight[i] : i] << (8 * c));
	for (int iteration = 0; iteration < 200000; iteration++)
	{
		const int odd = iteration % 23 == 0;	/* texture beyond its first repeat */
		const int texture = iteration / 2 % 4 == 1 ? 10 : 0;
		const int longish = texture && iteration & 1;	/* its long side along the view */
		of_alias_pose_t pose = {.front = front, .back = back, .shadedots = dots, .gamma = gamma,
			.num_xyz = XYZ - iteration % 5, .expand = expand, .mesh = mesh};
		float mins[3], maxs[3], distance = iteration % 3 == 0 ? random_float(-20, 60) :
			longish ? random_float(80, 200) : iteration % 3 == 1 ? random_float(40, 400) : random_float(200, 5000);
		void *plan = NULL;

		for (int i = 0; i < 4 * XYZ; i++) { front[i] = random_value(); back[i] = random_value(); }
		for (int i = 0; i < VERTS; i++)
		{
			mesh[i].xyz = random_value() % pose.num_xyz;
			mesh[i].s = (random_value() % 65) / 64.0f; mesh[i].t = (random_value() % 65) / 64.0f;
			if (odd) { mesh[i].s = random_float(-1, 3); mesh[i].t = random_float(-1, 3); }
		}
		const int count = 3 * (iteration % 8 == 0 ? TRIS : 14);	/* two packets or one */
		for (int i = 0; i < 3 * TRIS; i++) indices[i] = random_value() % VERTS;
		float lerp = iteration % 4 ? random_float(0, 1) : 0;
		for (int k = 0; k < 3; k++)
		{
			const int large = longish && k == 2;
			float size = iteration % 29 == 0 ? random_float(200, 1500) : large ? random_float(150, 240) :
				random_float(5, longish ? 10 : 80),
				scale = size / 255.0f;
			pose.frontv[k] = (1.0f - lerp) * scale; pose.backv[k] = lerp * scale;
			pose.move[k] = large ? random_float(-0.52f, -0.48f) * size : random_float(-size, 0);
			mins[k] = pose.move[k] - 0.125f; maxs[k] = pose.move[k] + size + 0.125f;
			pose.shadelight[k] = random_float(-0.25f, 1.5f);
		}
		if (iteration % 3 == 1) for (int k = 0; k < 3; k++) pose.shadelight[k] = random_float(0, 0.5f);
		if (iteration % 10 == 3) pose.back = front;	/* between two pictures of the same frame */
		pose.minlight = iteration & 1 ? minlight : NULL;
		pose.rgb565 = rgb565[iteration & 1];
		pose.alpha = iteration % 17 == 0 ? 0 : iteration % 5 == 0 ? 255 : random_value() & 255;

		ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
		if (iteration % 7 == 0) ofgl_Scalef(-1, 1, 1);	/* the left-handed weapon */
		float near = iteration & 2 ? 4 : 1;
		ofgl_Frustumf(-near, near, -0.75f * near, 0.75f * near, near, 4096);
		ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadIdentity();
		const float aside = longish ? 0.03f : 0.6f, swing = longish ? 5 : 180;
		ofgl_Translatef(random_float(-aside, aside) * distance, random_float(-aside, aside) * distance, -distance);
		ofgl_Rotatef(random_float(-swing, swing), 1, 0, 0);
		ofgl_Rotatef(random_float(-swing, swing), 0, 1, 0);
		ofgl_Rotatef(random_float(-180, 180), 0, 0, 1);
		view_size(iteration / 64 % 3);
		ofgl_active_tmu = ofgl_client_tmu = 0;
		ofgl_Enable(GL_TEXTURE_2D); ofgl_BindTexture(GL_TEXTURE_2D, texture);
		if (iteration & 4) ofgl_Enable(GL_BLEND); else ofgl_Disable(GL_BLEND);
		if (iteration & 8) ofgl_Enable(GL_CULL_FACE); else ofgl_Disable(GL_CULL_FACE);
		ofgl_CullFace(iteration & 16 ? GL_FRONT : GL_BACK);
		ofgl_DepthRangef(0, iteration % 6 == 0 ? 0.3f : 1);	/* the weapon's depth hack */
		ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
		ofgl_EnableClientState(GL_VERTEX_ARRAY);
		ofgl_EnableClientState(GL_TEXTURE_COORD_ARRAY);
		ofgl_EnableClientState(GL_COLOR_ARRAY);
		ofgl_VertexPointer(3, GL_FLOAT, 0, positions);
		ofgl_TexCoordPointer(2, GL_FLOAT, sizeof(mesh[0]), &mesh[0].s);
		ofgl_ColorPointer(4, GL_UNSIGNED_BYTE, 0, rgba);
		gpu_wide = iteration % 11 != 0; gpu_lists = 0;
		const int bounds = iteration % 13 != 0;
		draws = npackets = 0;

		OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
		OFGL_DrawAliasElements(&mesh[0].xyz, sizeof(mesh[0]), expand(&pose), indices, count);
		OFGL_SetDrawBounds(NULL, NULL);
		record(&expected);
		packets_split += expected.npackets > 1;
		memset(positions, 0xcd, sizeof(positions)); memset(rgba, 0xcd, sizeof(rgba));

		expansions = 0; gpu_lists = iteration / 3 & 1; list_packets = 0;
		ofgl_array_t saved = ofgl_va_vertex;
		/* Prepared while loading, for the order of this draw or the other one. */
		if (iteration % 5 < 2)
			OFGL_PrepareAliasPlan(&plan, mesh, VERTS, indices, count, iteration % 5 ^ (iteration % 6 == 0 || iteration & 4));
		OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
		draw_pose(&pose, &plan, indices, count);
		OFGL_SetDrawBounds(NULL, NULL);
		record(&actual);
		const int arrays = expansions != 0;
		assert(!memcmp(&saved, &ofgl_va_vertex, sizeof(saved)));
		judge(&actual, &expected, &pose, plan, indices, count, mins, maxs, iteration & 4);
		/* Packets with fewer triangles than the list has bring their own. */
		assert(gpu_lists && !expansions ? list_packets == actual.npackets || (list_packets < actual.npackets && !expected.npackets) :
			!list_packets);
		if (!(iteration & 4) && expected.npackets) { corners += actual.corners; general_corners += expected.corners; }

		/* The same without texture coordinates in the packets, and with the
		 * normals of the frame listed; then the same again, with another
		 * skin, and with the first one once more. */
		if (gpu_wide)
		{
			static record_t other, second;
			uint8_t listed[256];
			void *lists = NULL;
			const int saved_lists = gpu_lists;
			if (iteration & 1) { pose.normals = listed; pose.num_normals = list_normals(front, pose.num_xyz, listed); }
			expansions = 0; gpu_lists = gpu_bare = 1; list_packets = bare_packets = short_packets = 0;
			const int weapon = iteration % 6 == 0;
			if (iteration % 10 < 5)
				OFGL_PrepareAliasPlan(&lists, mesh, VERTS, indices, count, weapon || iteration & 4);
			for (int skin = 0; skin < (iteration % 7 ? 1 : 4); skin++)
			{
				const record_t *want = weapon ? &expected : &actual;
				if (skin) ofgl_BindTexture(GL_TEXTURE_2D, skin == 2 ? 9 : texture);
				if (skin == 2 && weapon)
				{
					static record_t skinned;
					gpu_bare = gpu_lists = 0;
					OFGL_DrawAliasElements(&mesh[0].xyz, sizeof(mesh[0]), expand(&pose), indices, count);
					expansions--;
					record(&skinned);
					gpu_bare = gpu_lists = 1; want = &skinned;
				}
				else if (skin == 2)
				{
					gpu_bare = 0; gpu_lists = saved_lists;	/* what this plan was made for */
					OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
					draw_pose(&pose, &plan, indices, count);
					record(&other);
					gpu_bare = gpu_lists = 1; want = &other;
				}
				OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
				const int before = bare_packets, normal = short_packets, general_before = expansions;
				draw_pose(&pose, &lists, indices, count);
				OFGL_SetDrawBounds(NULL, NULL);
				record(&second);
				if (expansions == general_before)
				{
					assert(bare_packets - before == second.npackets);
					assert(iteration % 29 == 0 || short_packets - normal == second.npackets);
				}
				/* The weapon's depth needs these packets. */
				if (weapon)
				{
					const int saved_expansions = expansions;
					expansions -= general_before;
					judge(&second, want, &pose, lists, indices, count, mins, maxs, iteration & 4);
					expansions = saved_expansions;
				}
				else identical(&second, want);
			}
			ofgl_BindTexture(GL_TEXTURE_2D, texture);
			OFGL_FreeAliasPlan(lists);
			bare += bare_packets != 0; still += bare_packets && pose.back == pose.front;
			dark += short_packets && iteration % 3 == 1;
			gpu_bare = 0; gpu_lists = saved_lists; expansions = 0;
			pose.normals = NULL; pose.num_normals = 0;
		}

		/* The plan kept with the mesh gives the same again. */
		if (iteration % 9 == 0)
		{
			OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
			draw_pose(&pose, &plan, indices, count);
			OFGL_SetDrawBounds(NULL, NULL);
			record(&again);
			identical(&again, &actual);
		}
		/* ... and serves the other blend mode, another skin or both. */
		if (iteration % 7 == 0)
		{
			static record_t other;
			const int blended = (iteration & 4 ? 1 : 0) ^ (iteration % 5 ? 1 : 0);
			if (blended) ofgl_Enable(GL_BLEND); else ofgl_Disable(GL_BLEND);
			if (iteration % 3) ofgl_BindTexture(GL_TEXTURE_2D, 9);
			gpu_lists = 0;
			OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
			OFGL_DrawAliasElements(&mesh[0].xyz, sizeof(mesh[0]), expand(&pose), indices, count);
			record(&other);
			expansions = 0; gpu_lists = iteration / 3 & 1;
			OFGL_SetDrawBounds(NULL, NULL);
			OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
			draw_pose(&pose, &plan, indices, count);
			OFGL_SetDrawBounds(NULL, NULL);
			record(&actual);
			judge(&actual, &other, &pose, plan, indices, count, mins, maxs, blended);
			others += other.npackets != 0;
		}
		general += arrays;
		worker += expected.npackets != 0; triangles += expected.draws != 0;
		mixed += expected.draws != 0 && !odd && !arrays;
		nothing += !expected.draws && !expected.npackets;
		OFGL_FreeAliasPlan(plan);
	}
	printf("%d on the worker, %d as triangles (%d of them by the new loops), %d through the general path, %d out of view; "
		"corners of opaque models on the worker %ld instead of %ld\n",
		worker, triangles, mixed, general, nothing, corners, general_corners);
	printf("%d models without texture coordinates in the packets, %d of them in dim light, %d between two pictures of a frame\n",
		bare, dark, still);
	printf("%ld models that the general path leaves to the CPU are on the worker (%ld of them whole, %ld weapons): "
		"%ld triangles there, %ld drawn by the CPU (%ld cut), %ld corners in the same place; %d on the CPU as before\n",
		parts.models, parts.whole, parts.weapons, parts.worker, parts.cpu, parts.clipped, parts.shared, on_cpu);
	assert(bare > 10000 && dark > 1000 && still > 1000);
	assert(parts.models > 10000 && parts.whole > 1000 && parts.weapons > 1000 && parts.worker > 100000 &&
		parts.cpu > 10000 && parts.clipped > 1000 && parts.shared > 10000 && on_cpu > 10000);
	assert(corners <= general_corners);
	assert(fabs(moved / moves) < 0.01);	/* rounded, not cut off */
	assert(worker > 10000 && mixed > 10000 && general > 1000 && nothing > 1000 && packets_split > 1000 && others > 1000);
	RI_ShutdownContext();
	puts("PASS: 200000 models from packed frames match the general path: triangles, order, clipping, culling, colours, alpha and depth hack");
	return 0;
}
