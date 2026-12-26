/*
 * Copyright (C) 1997-2001 Id Software, Inc.
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or (at
 * your option) any later version.
 *
 * This program is distributed in the hope that it will be useful, but
 * WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.
 *
 * See the GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, write to the Free Software
 * Foundation, Inc., 59 Temple Place - Suite 330, Boston, MA
 * 02111-1307, USA.
 *
 * =======================================================================
 *
 * Zone malloc. It's just a normal malloc with tags.
 *
 * =======================================================================
 */

#include "header/common.h"
#include <limits.h>
#include <stdint.h>

#define Z_MAGIC 0x1d1d

typedef struct zhead_s
{
	struct zhead_s *prev, *next;
	size_t size;
	unsigned short magic;
	unsigned short tag; /* for group free */
} zhead_t;

static zhead_t z_chain;
static size_t z_count, z_bytes;

void
Z_Init(void)
{
	memset(&z_chain, 0, sizeof(z_chain));

	z_chain.prev = &z_chain;
	z_chain.next = &z_chain;

	z_count = 0;
	z_bytes = 0;
}

void
Z_Free(void *ptr)
{
	zhead_t *z;

	if (!ptr)
	{
		return;
	}

	z = ((zhead_t *)ptr) - 1;

	if (z->magic != Z_MAGIC)
	{
		Com_Error(ERR_FATAL, "%s: not a valid memory block: %p", __func__, ptr);
		return;
	}

	z->prev->next = z->next;
	z->next->prev = z->prev;

	z_count--;
	z_bytes -= z->size;

	z->magic = 0; /* can avoid possible double free with check above */
	free(z);
}

void
Z_Stats_f(void)
{
	Com_Printf(YQ2_COM_PRIdS " bytes in " YQ2_COM_PRIdS " blocks\n",
		z_bytes, z_count);
}

void
Z_FreeTags(unsigned short tag)
{
	zhead_t *z, *next;

	for (z = z_chain.next; z != &z_chain; z = next)
	{
		next = z->next;

		if (z->tag == tag)
		{
			Z_Free((void *)(z + 1));
		}
	}
}

static void *
Z_NewBlock(size_t size, unsigned short tag, qboolean clear)
{
	zhead_t *z;

	if (!size || ((SIZE_MAX - size) < sizeof(zhead_t)))
	{
		Com_Error(ERR_FATAL, "%s: bad allocation size: " YQ2_COM_PRIdS,
			__func__, size);
		return NULL;
	}

	size = size + sizeof(zhead_t);
	z = clear ? calloc(1, size) : malloc(size);

	if (!z)
	{
		Com_Error(ERR_FATAL, "%s: failed to allocate " YQ2_COM_PRIdS " bytes",
			__func__, size);
		return NULL;
	}

	z_count++;
	z_bytes += size;
	z->magic = Z_MAGIC;
	z->tag = tag;
	z->size = size;

	z->next = z_chain.next;
	z->prev = &z_chain;
	z_chain.next->prev = z;
	z_chain.next = z;

	return (void *)(z + 1);
}

void *
Z_TagMalloc(size_t size, unsigned short tag)
{
	return Z_NewBlock(size, tag, true);
}

void *
Z_Malloc(size_t size)
{
	return Z_NewBlock(size, 0, true);
}

void *
Z_MallocUncleared(size_t size)
{
	return Z_NewBlock(size, 0, false);
}

void *
Z_TagRealloc(void *ptr, size_t size, unsigned short tag)
{
	zhead_t *z, *zr;

	if (!size || ((SIZE_MAX - size) < sizeof(zhead_t)))
	{
		Com_Error(ERR_FATAL, "%s: bad allocation size: " YQ2_COM_PRIdS,
			__func__, size);
		return NULL;
	}

	if (!ptr)
	{
		return Z_TagMalloc(size, tag);
	}

	z = (zhead_t *)ptr - 1;

	if (z->magic != Z_MAGIC)
	{
		Com_Error(ERR_FATAL, "%s: not a valid memory block: %p", __func__, ptr);
		return NULL;
	}

	size = size + sizeof(zhead_t);
	zr = realloc(z, size);

	if (!zr)
	{
		Com_Error(ERR_FATAL, "%s: failed to allocate " YQ2_COM_PRIdS " bytes",
			__func__, size);
		return NULL;
	}

	if (size > zr->size)
	{
		memset((byte *)zr + zr->size, 0, size - zr->size);
	}

	z_bytes -= zr->size;
	z_bytes += size;

	zr->tag = tag;
	zr->size = size;
	zr->prev->next = zr;
	zr->next->prev = zr;

	return zr + 1;
}

void *
Z_Realloc(void *ptr, size_t size)
{
	return Z_TagRealloc(ptr, size, 0);
}

size_t
Z_BlockSize(const void *ptr)
{
	const zhead_t *z;

	if (!ptr)
	{
		return 0;
	}

	z = (const zhead_t *)ptr - 1;

	if (z->magic != Z_MAGIC)
	{
		return 0;
	}

	return z->size - sizeof(*z);
}

/*
 * Safely test whether ptr looks like a live Z_Malloc block, WITHOUT faulting
 * on a wild pointer: reject NULL/misaligned/out-of-heap addresses before the
 * header dereference (a corrupted pointer is often a tiny int or a float
 * bit-pattern far outside the heap), then check the magic. Used to harden
 * linked-list walks (e.g. the cvar list) against heap corruption.
 */
qboolean
Z_BlockValid(const void *ptr)
{
	const zhead_t *z;
	uintptr_t a = (uintptr_t)ptr;

	if (!ptr || (a & (sizeof(void *) - 1)))
	{
		return false;
	}
#ifdef YQ2_OPENFPGA
	/* live heap blocks live in cached SDRAM (0x10000000..0x14000000) */
	if (a < 0x10000000u || a >= 0x14000000u)
	{
		return false;
	}
#else
	if (a < 0x10000u)
	{
		return false;
	}
#endif
	z = (const zhead_t *)ptr - 1;
	return z->magic == Z_MAGIC;
}

