/*
 * malloc-backed Hunk implementation for openfpgaOS.
 */

#include "../src/common/header/common.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

static byte *hunk_base;
static int hunk_max;
static int hunk_used;

void *
Hunk_Begin(int maxsize)
{
	const int align = 64;
	uintptr_t raw;
	byte *mem;

	/* Every loaded model OWNS its hunk until Mod_Free() calls
	 * Hunk_Free(mod->extradata) — hunks are simultaneously live, one
	 * per registered model. (An earlier revision freed the previous
	 * hunk here, which freed the world model's live data as soon as
	 * the first alias model loaded: use-after-free of the whole BSP,
	 * plus a later double-free from Mod_Free. Blank/garbage world and
	 * eventual allocator corruption.) */

	/* Hunk_Alloc rounds every allocation to a 32-byte cacheline, so a
	 * caller that sizes the hunk exactly (models.c passes the bare
	 * file length) needs headroom for the rounding — upstream's unix
	 * backend pads the same way (maxsize + sizeof(size_t) + 32). */
	hunk_max = maxsize + 64;

	mem = malloc((size_t)hunk_max + align + sizeof(void *));
	if (!mem)
	{
		Sys_Error("unable to allocate %d byte hunk", maxsize);
	}

	raw = (uintptr_t)(mem + sizeof(void *) + align - 1);
	hunk_base = (byte *)(raw & ~(uintptr_t)(align - 1));
	((void **)hunk_base)[-1] = mem;
	hunk_used = 0;
	memset(hunk_base, 0, (size_t)hunk_max);

	return hunk_base;
}

void *
Hunk_Alloc(int size)
{
	byte *buf;

	size = (size + 31) & ~31;
	if (hunk_used + size > hunk_max)
	{
		Sys_Error("%s: overflow %d > %d", __func__, hunk_used + size, hunk_max);
	}

	buf = hunk_base + hunk_used;
	hunk_used += size;
	return buf;
}

int
Hunk_End(void)
{
	return hunk_used;
}

void
Hunk_Free(void *base)
{
	if (!base)
	{
		return;
	}

	byte *aligned = base;
	void *raw = ((void **)aligned)[-1];
	free(raw);
	if (aligned == hunk_base)
	{
		hunk_base = NULL;
		hunk_max = 0;
		hunk_used = 0;
	}
}
