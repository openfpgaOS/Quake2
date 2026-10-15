/* Positive image lookup cache: collisions, freed/reused slots and restarts. */
#include <assert.h>
#include "../../src/quake2/src/client/refresh/gl1/gl1_image.c"

static void set_image(int index, const char *name)
{
	memset(gltextures + index, 0, sizeof(gltextures[index]));
	strcpy(gltextures[index].name, name);
	gltextures[index].texnum = index + 1;
}

int main(void)
{
	char names[256][32];
	numgltextures = 256;
	for (int i = 0; i < numgltextures; i++)
	{
		snprintf(names[i], sizeof(names[i]), "pics/cache_%d.pcx", i);
		set_image(i, names[i]);
	}
	/* Four times as many names as cache slots forces collisions. */
	for (int pass = 0; pass < 3; pass++)
		for (int i = 0; i < numgltextures; i++)
			assert(R_FindExistingImage(names[i]) == gltextures + i);
	assert(!R_FindExistingImage("pics/missing.pcx"));
	assert(R_FindExistingImage(names[180]) == gltextures + 180);
	memset(gltextures + 180, 0, sizeof(gltextures[180]));
	assert(!R_FindExistingImage(names[180]));
	set_image(180, "pics/reused.pcx");
	assert(R_FindExistingImage("pics/reused.pcx") == gltextures + 180);
	assert(!R_FindExistingImage(names[180]));
	/* A shrink or renderer restart must not expose an old cached slot. */
	assert(R_FindExistingImage(names[250]) == gltextures + 250);
	numgltextures = 16;
	assert(!R_FindExistingImage(names[250]));
	numgltextures = 0;
	assert(!R_FindExistingImage(names[0]));
	set_image(0, "pics/restarted.pcx");
	numgltextures = 1;
	assert(R_FindExistingImage("pics/restarted.pcx") == gltextures);
	assert(!R_FindExistingImage(names[0]));
	/* Missing images are not cached: a later successful load is visible. */
	assert(!R_FindExistingImage("pics/later.pcx"));
	set_image(1, "pics/later.pcx");
	numgltextures = 2;
	assert(R_FindExistingImage("pics/later.pcx") == gltextures + 1);
	puts("PASS: image lookup collisions, reuse, restart and missing-image retry");
	return 0;
}
