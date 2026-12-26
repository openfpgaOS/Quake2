/* Models drawn straight from their packed frames (of_alias.h) against the
 * arrays of the general path. What the CPU projects is the same word for word.
 * On the geometry worker the triangles are the same, blended ones in the same
 * order, with their corners at most 1/256 unit away on each axis. */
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
	}
	r->ntriangles = packet_triangles(r->triangles, &r->corners);
	if (npackets) r->object = object_state;
	draws = npackets = 0;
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

int main(void)
{
	static record_t expected, actual;
	static uint16_t rgb565[2][3][256];
	long corners = 0, general_corners = 0;
	static float dots[256];
	static uint8_t minlight[256], gamma[256], front[4 * XYZ], back[4 * XYZ];
	unsigned short indices[3 * TRIS];
	int worker = 0, triangles = 0, general = 0, mixed = 0, nothing = 0, packets_split = 0, others = 0;
	static uint8_t pixels[16 * 32 * 4];

	assert(RI_InitContext(NULL));
	ofgl_BindTexture(GL_TEXTURE_2D, 9);
	ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 16, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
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
		of_alias_pose_t pose = {.front = front, .back = back, .shadedots = dots, .gamma = gamma,
			.num_xyz = XYZ - iteration % 5, .expand = expand, .mesh = mesh};
		float mins[3], maxs[3], distance = iteration % 3 == 0 ? random_float(-20, 60) :
			iteration % 3 == 1 ? random_float(40, 400) : random_float(200, 5000);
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
			float size = iteration % 29 == 0 ? random_float(200, 1500) : random_float(5, 80), scale = size / 255.0f;
			pose.frontv[k] = (1.0f - lerp) * scale; pose.backv[k] = lerp * scale;
			pose.move[k] = random_float(-size, 0);
			mins[k] = pose.move[k] - 0.125f; maxs[k] = pose.move[k] + size + 0.125f;
			pose.shadelight[k] = random_float(-0.25f, 1.5f);
		}
		pose.minlight = iteration & 1 ? minlight : NULL;
		pose.rgb565 = rgb565[iteration & 1];
		pose.alpha = iteration % 17 == 0 ? 0 : iteration % 5 == 0 ? 255 : random_value() & 255;

		ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
		if (iteration % 7 == 0) ofgl_Scalef(-1, 1, 1);	/* the left-handed weapon */
		float near = iteration & 2 ? 4 : 1;
		ofgl_Frustumf(-near, near, -0.75f * near, 0.75f * near, near, 4096);
		ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadIdentity();
		ofgl_Translatef(random_float(-0.6f, 0.6f) * distance, random_float(-0.5f, 0.5f) * distance, -distance);
		ofgl_Rotatef(random_float(-180, 180), 1, 0, 0);
		ofgl_Rotatef(random_float(-180, 180), 0, 1, 0);
		ofgl_Rotatef(random_float(-180, 180), 0, 0, 1);
		ofgl_Viewport(0, 0, 320, 240);
		ofgl_active_tmu = ofgl_client_tmu = 0;
		ofgl_Enable(GL_TEXTURE_2D); ofgl_BindTexture(GL_TEXTURE_2D, 0);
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
		OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
		OFGL_DrawAliasPose(&pose, &plan, mesh, VERTS, indices, count);
		OFGL_SetDrawBounds(NULL, NULL);
		record(&actual);
		assert(!memcmp(&saved, &ofgl_va_vertex, sizeof(saved)));
		compare(&actual, &expected, iteration & 4);
		assert(list_packets == (gpu_lists && !expansions ? actual.npackets : 0));
		if (!(iteration & 4)) { corners += actual.corners; general_corners += expected.corners; }

		/* The plan kept with the mesh gives the same again. */
		if (iteration % 9 == 0)
		{
			OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
			OFGL_DrawAliasPose(&pose, &plan, mesh, VERTS, indices, count);
			OFGL_SetDrawBounds(NULL, NULL);
			record(&actual);
			compare(&actual, &expected, iteration & 4);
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
			gpu_lists = iteration / 3 & 1;
			OFGL_SetDrawBounds(NULL, NULL);
			OFGL_SetDrawBounds(bounds ? mins : NULL, bounds ? maxs : NULL);
			OFGL_DrawAliasPose(&pose, &plan, mesh, VERTS, indices, count);
			OFGL_SetDrawBounds(NULL, NULL);
			record(&actual);
			compare(&actual, &other, blended);
			others += other.npackets != 0;
		}
		general += expansions != 0;
		worker += expected.npackets != 0; triangles += expected.draws != 0;
		mixed += expected.draws != 0 && !odd && !expansions;
		nothing += !expected.draws && !expected.npackets;
		OFGL_FreeAliasPlan(plan);
	}
	printf("%d on the worker, %d as triangles (%d of them by the new loops), %d through the general path, %d out of view; "
		"corners of opaque models on the worker %ld instead of %ld\n",
		worker, triangles, mixed, general, nothing, corners, general_corners);
	assert(corners <= general_corners);
	assert(fabs(moved / moves) < 0.01);	/* rounded, not cut off */
	assert(worker > 10000 && mixed > 10000 && general > 1000 && nothing > 1000 && packets_split > 1000 && others > 1000);
	RI_ShutdownContext();
	puts("PASS: 200000 models from packed frames match the general path: triangles, order, clipping, culling, colours, alpha and depth hack");
	return 0;
}
