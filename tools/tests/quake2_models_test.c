/* Load a small BSP tree through the production loader with a stack budget. */
#include "../../src/quake2/src/client/refresh/ref_shared.h"
#include <assert.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>

short LittleShort(short value) { return value; }
int LittleLong(int value) { return value; }
void *Hunk_Alloc(int bytes)
{
	void *p = calloc(1, bytes);
	assert(p);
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

int main(void)
{
	dnode_t disk[2] = {
		{.planenum = 0, .children = {1, -1}, .mins = {-10, -20, -30},
		 .maxs = {10, 20, 30}, .firstface = 7, .numfaces = 3},
		{.planenum = 1, .children = {-2, -3}}
	};
	cplane_t planes[2] = {{0}};
	mleaf_t leafs[3] = {{.contents = CONTENTS_SOLID}, {0}, {0}};
	lump_t lump = {.fileofs = 0, .filelen = sizeof(disk)};
	mnode_t *nodes;
	int count;
	Mod_LoadNodes("test", planes, 2, leafs, 3, &nodes, &count,
		(const byte *)disk, &lump);
	assert(count == 2);
	assert(nodes[0].parent == NULL && nodes[1].parent == nodes);
	assert(nodes[0].children[0] == nodes + 1);
	assert(nodes[0].children[1] == (mnode_t *)(leafs + 0));
	assert(nodes[1].children[0] == (mnode_t *)(leafs + 1));
	assert(nodes[1].children[1] == (mnode_t *)(leafs + 2));
	assert(leafs[0].parent == nodes);
	assert(leafs[1].parent == nodes + 1 && leafs[2].parent == nodes + 1);
	assert(nodes[0].contents == CONTENTS_NODE);
	assert(nodes[0].plane == planes && nodes[1].plane == planes + 1);
	assert(nodes[0].minmaxs[0] == -10 && nodes[0].minmaxs[5] == 30);
	assert(nodes[0].firstsurface == 7 && nodes[0].numsurfaces == 3);
	free(nodes);
	puts("PASS: BSP node loading and stack budget");
	return 0;
}
