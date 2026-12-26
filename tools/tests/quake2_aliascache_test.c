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
	puts("PASS: cached alias topology, winding, UV seams, limits and release");
}
