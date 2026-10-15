/* Compare the map's dry-run size with the real subdivided water polygons. */
#include "../../src/quake2/src/client/refresh/gl1/gl1_model.c"
#include <assert.h>
#include <stdarg.h>
#include <stddef.h>

static int allocated_bytes, allocated_count;
static void *allocations[4096];

short LittleShort(short value) { return value; }
int LittleLong(int value) { return value; }
float LittleFloat(float value) { return value; }
void VectorScale(const vec3_t in, vec_t scale, vec3_t out)
{
	for (int i = 0; i < 3; i++) out[i] = in[i] * scale;
}
void *Hunk_Alloc(int bytes)
{
	assert(allocated_count < 4096);
	void *p = calloc(1, bytes);
	assert(p);
	allocations[allocated_count++] = p;
	allocated_bytes += (bytes + 31) & ~31;
	return p;
}
void Com_Error(int code, const char *fmt, ...)
{
	va_list args;
	va_start(args, fmt);
	vfprintf(stderr, fmt, args);
	va_end(args);
	(void)code;
	abort();
}

static void check_rectangle(float x0, float y0, float x1, float y1, int axis)
{
	struct {
		dvertex_t verts[4];
		dedge_t edges[4];
		int surfedges[4];
	} disk = {
		/* Cover reversed edges, including edge zero's second endpoint. */
		.edges = {{{1, 0}}, {{1, 2}}, {{3, 2}}, {{3, 0}}},
		.surfedges = {0, 1, -2, 3}
	};
	mvertex_t verts[4] = {0};
	medge_t edges[4] = {0};
	const float xy[4][2] = {{x0, y0}, {x1, y0}, {x1, y1}, {x0, y1}};
	for (int i = 0; i < 4; i++)
	{
		for (int j = 0; j < 2; j++)
		{
			disk.verts[i].point[(axis + j) % 3] = xy[i][j];
			verts[i].position[(axis + j) % 3] = xy[i][j];
			edges[i].v[j] = disk.edges[i].v[j];
		}
	}
	dheader_t header = {0};
	header.lumps[LUMP_VERTEXES] = (lump_t){offsetof(typeof(disk), verts), sizeof(disk.verts)};
	header.lumps[LUMP_EDGES] = (lump_t){offsetof(typeof(disk), edges), sizeof(disk.edges)};
	header.lumps[LUMP_SURFEDGES] = (lump_t){offsetof(typeof(disk), surfedges), sizeof(disk.surfedges)};
	dface_t face = {.firstedge = 0, .numedges = 4};
	int expected = calcWarpPolySize((const byte *)&disk, &header, &face);
	assert(allocated_count == 0); /* sizing must not allocate */
	mtexinfo_t texinfo = {.vecs = {{1, 0, 0, 0}, {0, 1, 0, 0}}};
	msurface_t surface = {.firstedge = 0, .numedges = 4, .texinfo = &texinfo};
	model_t model = {.vertexes = verts, .edges = edges, .surfedges = disk.surfedges};
	R_SubdivideSurface(&model, &surface);
	assert(allocated_bytes == expected);
	assert(allocated_count > 0);
	if (x0 == -256 && x1 == 256 && y0 == -128 && y1 == 128)
		assert(allocated_count == 32);
	for (glpoly_t *poly = surface.polys; poly; poly = poly->next)
	{
		assert(poly->numverts >= 5);
		assert(!memcmp(poly->verts[1], poly->verts[poly->numverts - 1], sizeof(poly->verts[0])));
	}
	for (int i = 0; i < allocated_count; i++) free(allocations[i]);
	allocated_count = allocated_bytes = 0;
}

int main(void)
{
	for (int axis = 0; axis < 3; axis++)
	{
		check_rectangle(-256, -128, 256, 128, axis);
		check_rectangle(0, 0, 4, 7, axis);
		check_rectangle(-8, -8, 8, 8, axis);
		check_rectangle(-301.5f, 41.25f, 947.75f, 513.5f, axis);
	}
	puts("PASS: exact water polygon hunk sizing");
	return 0;
}
