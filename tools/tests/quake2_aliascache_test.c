/* Strip winding, cross-strip reuse, texture seams, limits and ownership. */
#include <assert.h>
#include "../../src/quake2/src/client/refresh/gl1/gl1_aliascache.c"

void OFGL_FreeAliasPlan(void *plan) { assert(!plan); }

static void vertex(int *dst, int xyz, float s, float t)
{
	memcpy(dst, &s, 4); memcpy(dst + 1, &t, 4); dst[2] = xyz;
}

int main(void)
{
	struct { dmdl_t header; int cmd[24]; } model = {0};
	dmdl_t *h = &model.header;
	h->num_xyz = 4; h->num_glcmds = 24;
	h->ofs_glcmds = (byte *)model.cmd - (byte *)h;
	int *c = model.cmd;
	c[0] = 4;
	for (int i = 0; i < 4; i++) vertex(c + 1 + 3 * i, i, i & 1, i >> 1);
	c[13] = -3;
	vertex(c + 14, 0, 0, 0); vertex(c + 17, 2, 0, 1); vertex(c + 20, 3, 1, 1);
	c[23] = 0;
	of_alias_mesh_t *mesh = R_BuildAliasMesh(h);
	assert(mesh && mesh->numverts == 4 && mesh->numindices == 9);
	const unsigned short expected[] = {0, 1, 2, 3, 2, 1, 0, 2, 3};
	assert(!memcmp(mesh->vertices + 4, expected, sizeof(expected)));
	for (int i = 0; i < 4; i++) assert(mesh->vertices[i].xyz == i);
	assert(alias_mesh_bytes == mesh->bytes);
	R_FreeAliasMesh(mesh); assert(alias_mesh_bytes == 0);
	/* Position zero with another UV must remain a separate vertex. */
	vertex(c + 14, 0, 0.125f, 0);
	mesh = R_BuildAliasMesh(h);
	assert(mesh && mesh->numverts == 5 && mesh->vertices[4].xyz == 0);
	assert(mesh->vertices[4].s == 0.125f);
	assert(((unsigned short *)(mesh->vertices + 5))[6] == 4);
	R_FreeAliasMesh(mesh);
	c[16] = 99; assert(!R_BuildAliasMesh(h)); c[16] = 0;
	h->num_glcmds = 22; assert(!R_BuildAliasMesh(h)); h->num_glcmds = 24;
	c[0] = (-2147483647 - 1); assert(!R_BuildAliasMesh(h)); c[0] = 4;
	c[23] = 1; assert(!R_BuildAliasMesh(h)); c[23] = 0;
	alias_mesh_bytes = ALIAS_MESH_BUDGET; assert(!R_BuildAliasMesh(h));
	alias_mesh_bytes = 0;
	assert(!R_BuildAliasMesh(NULL)); R_FreeAliasMesh(NULL);

	/* The normals of every frame, each once; without room the mesh alone. */
	enum { FRAMES = 40, XYZ = 300 };
	const int framesize = sizeof(daliasframe_t) + (XYZ - 1) * sizeof(dtrivertx_t);
	byte *large = calloc(1, sizeof(model) + FRAMES * framesize);
	dmdl_t *l = (dmdl_t *)large;
	memcpy(large, &model, sizeof(model));
	l->num_xyz = XYZ; l->num_frames = FRAMES; l->framesize = framesize; l->ofs_frames = sizeof(model);
	unsigned state = 12345;
	for (int f = 0; f < FRAMES; f++)
	{
		daliasframe_t *frame = (daliasframe_t *)(large + sizeof(model) + f * framesize);
		for (int i = 0; i < XYZ; i++)
		{
			state = state * 1664525u + 1013904223u;
			/* one normal, few, many, all of the table and beyond */
			frame->verts[i].lightnormalindex = (state >> 12) % (f == 0 ? 1 : f < 10 ? 7 : f < 20 ? 162 : 256);
		}
	}
	mesh = R_BuildAliasMesh(l);
	assert(mesh && mesh->normal_first && mesh->normal_first[0] == 0 && alias_normal_bytes == mesh->normal_bytes);
	for (int f = 0; f < FRAMES; f++)
	{
		const daliasframe_t *frame = (const daliasframe_t *)(large + sizeof(model) + f * framesize);
		int want[256] = {0}, got[256] = {0};
		for (int i = 0; i < XYZ; i++) want[frame->verts[i].lightnormalindex] = 1;
		for (unsigned k = mesh->normal_first[f]; k < mesh->normal_first[f + 1]; k++) got[mesh->normals[k]]++;
		assert(!memcmp(want, got, sizeof(want)));
	}
	assert(mesh->normal_bytes == (FRAMES + 1) * sizeof(unsigned) + mesh->normal_first[FRAMES]);
	R_FreeAliasMesh(mesh);
	assert(!alias_normal_bytes && !alias_mesh_bytes);
	alias_normal_bytes = ALIAS_NORMAL_BUDGET - 100;
	mesh = R_BuildAliasMesh(l);
	assert(mesh && !mesh->normal_first && !mesh->normals && alias_normal_bytes == ALIAS_NORMAL_BUDGET - 100);
	R_FreeAliasMesh(mesh); alias_normal_bytes = 0;
	const int unfit[3][2] = {{0, framesize}, {MAX_FRAMES + 1, framesize}, {FRAMES, framesize - 1}};
	for (int i = 0; i < 3; i++)
	{
		l->num_frames = unfit[i][0]; l->framesize = unfit[i][1];
		mesh = R_BuildAliasMesh(l);
		assert(mesh && !mesh->normal_first && !alias_normal_bytes);
		R_FreeAliasMesh(mesh);
	}
	free(large);
	puts("PASS: cached alias topology, winding, UV seams, normals of the frames, limits and release");
}
