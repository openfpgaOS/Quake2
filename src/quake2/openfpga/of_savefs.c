/*
 * of_savefs.c -- Pocket save-subtree VFS for yquake2 (the hexen pattern).
 *
 * yquake2's save model is a directory tree: save/current/ holds server.ssv,
 * game.ssv, plus a <map>.sv2 (configstrings+portals, 137,216 bytes) and a
 * <map>.sav (entity dump, ~200-400 KB) for EVERY map visited in the unit;
 * committing a save wildcard-copies save/current/* into save/<slot>/
 * (SV_CopySaveGame). The Pocket kernel VFS is flat and basename-resolved:
 * there are no directories, Sys_FindFirst was a stub, and
 * save/save0/server.ssv vs save/save1/server.ssv collapse to the same
 * basename -- so per-level files were never committed and slots overwrote
 * each other.
 *
 * Fix: every path under the save/ subtree is served from an in-RAM file
 * tree (this file), so the engine's mkdir/copy/wildcard/workdir logic runs
 * unmodified. When SV_CopySaveGame finishes writing save/<slot>/, the slot
 * directory is packed into ONE archive -- raw-deflate via the miniz already
 * linked for pk3 support -- and written with the real fopen() to the slot
 * filename bound in the instance json (quake2.sav / quake2_N.sav, ids
 * 10-19, 256 KB NVRAM each). Loading a slot unpacks the archive back into
 * the RAM tree first. Compression is mandatory, not optional: one level's
 * .sv2 alone is 137,216 bytes raw and a single-map current/ tree is
 * ~450-500 KB -- both past halfway to the 0x40000 cap before a second map
 * is even visited. (The mostly-zero configstring/edict blocks deflate at
 * roughly 10-20x, so a full multi-map unit fits comfortably.)
 *
 * Gating: runtime, on the OS capability block. The app .elf is one binary
 * for both targets; of_get_caps()->platform_id == OF_PLATFORM_MISTER means
 * the kernel VFS is a real FatFs tree where the stock save model works
 * natively, so every hook reports "not handled" there and the engine stays
 * on the real filesystem. Any other platform (Pocket, sim) gets the RAM
 * tree. The OF_PC desktop shim build compiles this file but forces the
 * inactive path.
 *
 * Archive format (little-endian):
 *   u32 magic 'Q2SV'   u32 version   u32 nfiles
 *   u32 rawlen         u32 complen   u32 ssvlen
 *   u8  server_ssv[ssvlen]     uncompressed copy, so boot can list the
 *                              save menu without inflating 10 archives
 *   u8  deflate[complen]       raw deflate of: nfiles x
 *                              { char name[64]; u32 len; u8 data[len]; }
 *
 * Slot binding (dist/quake2/Assets/.../quake2.json):
 *   save0 (autosave) -> quake2.sav      (data slot 10, "Save 0")
 *   quick            -> quake2_1.sav    (data slot 11)
 *   save1..save8     -> quake2_2..quake2_9.sav (data slots 12-19)
 *   save9..save55 (menu pages 1-3) have no NVRAM slot: they live in the
 *   RAM tree for the session and a console notice says they don't persist.
 */

#include "../src/common/header/common.h"
#include "../src/common/header/glob.h"
#include "../src/common/unzip/miniz/miniz_tdef.h"
#include "../src/common/unzip/miniz/miniz_tinfl.h"

#include "of_caps.h"
#include "of_savefs.h"

#include <stdint.h>
#include <stdlib.h>
#include <string.h>

#define OFS_MAX_FILES  160          /* worst unit: ~2 files/map + stubs   */
#define OFS_DIR_MAX    24           /* "current"/"quick"/"saveNN"         */
#define OFS_NAME_MAX   64           /* matches archive name[64] field     */
#define OFS_SLOT_LIMIT 0x40000      /* per data.json size_maximum         */
#define OFS_HDR_SIZE   24
#define OFS_SSV_MAX    16384        /* sanity cap for the header ssv copy */
#define OFS_RAW_MAX    (8 * 1024 * 1024) /* sanity cap on unpacked size   */
#define OFS_MAGIC      0x56533251u  /* 'Q','2','S','V' little-endian      */
#define OFS_VERSION    1

typedef struct
{
	int used;
	char dir[OFS_DIR_MAX];
	char name[OFS_NAME_MAX];
	char *buf;                  /* malloc'd; open_memstream retargets it  */
	size_t size;
} ofs_entry_t;

static ofs_entry_t ofs_files[OFS_MAX_FILES];

/* NVRAM slot binding: save directory name -> instance-json filename. */
static const struct { const char *dir; const char *file; } ofs_slots[] =
{
	{ "save0", "quake2.sav"   },    /* autosave */
	{ "quick", "quake2_1.sav" },
	{ "save1", "quake2_2.sav" },
	{ "save2", "quake2_3.sav" },
	{ "save3", "quake2_4.sav" },
	{ "save4", "quake2_5.sav" },
	{ "save5", "quake2_6.sav" },
	{ "save6", "quake2_7.sav" },
	{ "save7", "quake2_8.sav" },
	{ "save8", "quake2_9.sav" },
};
#define OFS_NUM_SLOTS ((int)(sizeof(ofs_slots) / sizeof(ofs_slots[0])))

static struct
{
	int active;
	int idx;
	char dir[OFS_DIR_MAX];
	char pat[OFS_NAME_MAX];
	char prefix[MAX_OSPATH];    /* pattern text up to the last '/'        */
	char result[MAX_OSPATH];
} ofs_find;

static void ofs_preload_slots(void);

/* ── Gating ─────────────────────────────────────────────────────────── */

static int ofs_state; /* 0 = undecided, 1 = active (RAM tree), -1 = off */

static int
ofs_active(void)
{
	if (ofs_state == 0)
	{
#if defined(OF_PC)
		/* Desktop shim: real filesystem, real directories. */
		ofs_state = -1;
#else
		/* One app binary serves both targets; the OS caps block is the
		 * authoritative runtime discriminator. MiSTer's kernel VFS is a
		 * real FatFs tree (mkdir/opendir work, the stock save model is
		 * native); everything else (Pocket, sim) exposes the flat
		 * basename-resolved slot VFS this layer exists for. */
		const struct of_capabilities *caps = of_get_caps();

		if (caps && caps->magic == OF_CAPS_MAGIC &&
			caps->platform_id == OF_PLATFORM_MISTER)
		{
			ofs_state = -1;
		}
		else
		{
			ofs_state = 1;
		}
#endif

		if (ofs_state == 1)
		{
			ofs_preload_slots();
		}
	}

	return ofs_state == 1;
}

/* ── Path resolution ────────────────────────────────────────────────── */

/* Split a path on its LAST "save/" component: ".../save/<dir>[/<name>]".
 * Returns 1 on success. name may come back empty (directory form). */
static int
ofs_split(const char *path, char *dir, size_t dirsz, char *name, size_t namesz)
{
	const char *p, *seg = NULL, *slash;
	size_t dl;

	for (p = path; (p = strstr(p, "save/")) != NULL; p++)
	{
		if (p == path || p[-1] == '/')
		{
			seg = p + 5;
		}
	}

	if (!seg || !seg[0])
	{
		return 0;
	}

	slash = strchr(seg, '/');
	dl = slash ? (size_t)(slash - seg) : strlen(seg);

	if (dl == 0 || dl >= dirsz)
	{
		return 0;
	}

	memcpy(dir, seg, dl);
	dir[dl] = '\0';

	if (slash && slash[1])
	{
		if (strchr(slash + 1, '/'))
		{
			return 0; /* no nesting below save/<dir>/ */
		}

		if (strlen(slash + 1) >= namesz)
		{
			return 0;
		}

		strcpy(name, slash + 1);
	}
	else
	{
		name[0] = '\0';
	}

	return 1;
}

/* Full resolver: absolute/prefixed save-tree paths, plus bare filenames
 * ("game.ssv", "<map>.sav") resolved through the engine workdir -- which
 * sv_save.c points at .../save/current around the game module's
 * WriteGame/WriteLevel/ReadGame/ReadLevel calls (Sys_SetWorkDir on this
 * port only stores the string, so the redirection happens here). */
static int
ofs_resolve(const char *path, char *dir, size_t dirsz,
	char *name, size_t namesz)
{
	if (!path || !path[0])
	{
		return 0;
	}

	if (ofs_split(path, dir, dirsz, name, namesz))
	{
		return 1;
	}

	if (!strchr(path, '/'))
	{
		char wd[MAX_OSPATH];
		char wdname[OFS_NAME_MAX];

		Sys_GetWorkDir(wd, sizeof(wd));

		if (ofs_split(wd, dir, dirsz, wdname, sizeof(wdname)) &&
			wdname[0] == '\0')
		{
			if (strlen(path) >= namesz)
			{
				return 0;
			}

			strcpy(name, path);
			return 1;
		}
	}

	return 0;
}

/* ── RAM tree primitives ────────────────────────────────────────────── */

static ofs_entry_t *
ofs_lookup(const char *dir, const char *name)
{
	int i;

	for (i = 0; i < OFS_MAX_FILES; i++)
	{
		if (ofs_files[i].used &&
			!Q_stricmp(ofs_files[i].dir, dir) &&
			!Q_stricmp(ofs_files[i].name, name))
		{
			return &ofs_files[i];
		}
	}

	return NULL;
}

static ofs_entry_t *
ofs_create(const char *dir, const char *name)
{
	int i;
	ofs_entry_t *e = ofs_lookup(dir, name);

	if (e)
	{
		return e;
	}

	for (i = 0; i < OFS_MAX_FILES; i++)
	{
		if (!ofs_files[i].used)
		{
			e = &ofs_files[i];
			memset(e, 0, sizeof(*e));
			e->used = 1;
			Q_strlcpy(e->dir, dir, sizeof(e->dir));
			Q_strlcpy(e->name, name, sizeof(e->name));
			return e;
		}
	}

	Com_Printf("OF_SaveFS: file table full (%s/%s dropped)\n", dir, name);
	return NULL;
}

static void
ofs_drop(ofs_entry_t *e)
{
	free(e->buf);
	e->buf = NULL;
	e->size = 0;
	e->used = 0;
}

static void
ofs_set(const char *dir, const char *name, const void *data, size_t len)
{
	ofs_entry_t *e = ofs_create(dir, name);

	if (!e)
	{
		return;
	}

	free(e->buf);
	e->size = 0;
	e->buf = malloc(len ? len : 1);

	if (!e->buf)
	{
		e->used = 0;
		return;
	}

	if (len)
	{
		memcpy(e->buf, data, len);
	}

	e->size = len;
}

/* Remove every file in save/<dir>/; keep_ssv leaves the small server.ssv
 * stub resident so the save menu / load existence checks keep working
 * without re-reading the NVRAM archive. */
static void
ofs_drop_dir(const char *dir, int keep_ssv)
{
	int i;

	for (i = 0; i < OFS_MAX_FILES; i++)
	{
		if (ofs_files[i].used && !Q_stricmp(ofs_files[i].dir, dir))
		{
			if (keep_ssv && !Q_stricmp(ofs_files[i].name, "server.ssv"))
			{
				continue;
			}

			ofs_drop(&ofs_files[i]);
		}
	}
}

/* ── Archive helpers ────────────────────────────────────────────────── */

static const char *
ofs_slot_file(const char *dir)
{
	int i;

	for (i = 0; i < OFS_NUM_SLOTS; i++)
	{
		if (!Q_stricmp(ofs_slots[i].dir, dir))
		{
			return ofs_slots[i].file;
		}
	}

	return NULL;
}

static void
ofs_put32(unsigned char *p, uint32_t v)
{
	p[0] = (unsigned char)v;
	p[1] = (unsigned char)(v >> 8);
	p[2] = (unsigned char)(v >> 16);
	p[3] = (unsigned char)(v >> 24);
}

static uint32_t
ofs_get32(const unsigned char *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
		((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

/* The archive is packed and unpacked piece by piece: a unit's files come to
 * several MB, and beside the level there is no room for another copy. */
typedef struct
{
	unsigned char *buf;
	size_t size, max;
} ofs_packed_t;

static mz_bool
ofs_pack_put(const void *data, int len, void *user)
{
	ofs_packed_t *out = user;

	if ((size_t)len > out->max - out->size)
	{
		return MZ_FALSE; /* does not fit in the slot */
	}

	memcpy(out->buf + out->size, data, (size_t)len);
	out->size += (size_t)len;
	return MZ_TRUE;
}

/* Returns 1, 0 if the files do not fit in out, -1 without memory. */
static int
ofs_pack(const char *dir, ofs_packed_t *out)
{
	tdefl_compressor *pack = malloc(sizeof(*pack));
	int i, ok;

	if (!pack)
	{
		return -1;
	}

	ok = tdefl_init(pack, ofs_pack_put, out, TDEFL_DEFAULT_MAX_PROBES) ==
		TDEFL_STATUS_OKAY;

	for (i = 0; ok && i < OFS_MAX_FILES; i++)
	{
		const ofs_entry_t *e = &ofs_files[i];
		unsigned char head[OFS_NAME_MAX + 4];

		if (!e->used || Q_stricmp(e->dir, dir))
		{
			continue;
		}

		memset(head, 0, sizeof(head));
		Q_strlcpy((char *)head, e->name, OFS_NAME_MAX);
		ofs_put32(head + OFS_NAME_MAX, (uint32_t)e->size);
		ok = tdefl_compress_buffer(pack, head, sizeof(head),
				TDEFL_NO_FLUSH) == TDEFL_STATUS_OKAY;

		if (ok && e->size)
		{
			ok = tdefl_compress_buffer(pack, e->buf, e->size,
					TDEFL_NO_FLUSH) == TDEFL_STATUS_OKAY;
		}
	}

	ok = ok && tdefl_compress_buffer(pack, "", 0, TDEFL_FINISH) ==
		TDEFL_STATUS_DONE;
	free(pack);
	return ok;
}

/* Pack save/<dir>/ and write it to its NVRAM slot file. On overflow the
 * save is refused with a console message (Duke3D d3d_save clamp pattern)
 * and the RAM copy stays valid for the running session. */
static void
ofs_commit(const char *dir)
{
	const char *slotfile = ofs_slot_file(dir);
	ofs_entry_t *ssv;
	unsigned char hdr[OFS_HDR_SIZE];
	ofs_packed_t out;
	size_t rawlen, complen, ssvlen;
	uint32_t nfiles = 0;
	FILE *f;
	int i, ok;

	if (!slotfile)
	{
		Com_Printf("OF_SaveFS: '%s' has no Pocket save slot "
			"(save0-save8 + quick persist) -- kept in RAM for this "
			"session only.\n", dir);
		return;
	}

	rawlen = 0;

	for (i = 0; i < OFS_MAX_FILES; i++)
	{
		if (ofs_files[i].used && !Q_stricmp(ofs_files[i].dir, dir))
		{
			nfiles++;
			rawlen += OFS_NAME_MAX + 4 + ofs_files[i].size;
		}
	}

	if (!nfiles)
	{
		return;
	}

	ssv = ofs_lookup(dir, "server.ssv");
	ssvlen = (ssv && ssv->size <= OFS_SSV_MAX) ? ssv->size : 0;

	out.size = 0;
	out.max = OFS_SLOT_LIMIT - OFS_HDR_SIZE - ssvlen;
	out.buf = malloc(out.max);

	/* Raw deflate (no zlib header); 128 dictionary probes keeps the
	 * per-transition autosave commit fast on the 100 MHz core. */
	ok = out.buf ? ofs_pack(dir, &out) : -1;

	if (ok < 0)
	{
		free(out.buf);
		Com_Printf("OF_SaveFS: out of memory committing '%s'\n", dir);
		return;
	}

	if (!ok)
	{
		Com_Printf("OF_SaveFS: save '%s' too large for the 256 KB slot "
			"(%u bytes raw) -- NOT persisted (still loadable this "
			"session).\n", dir, (unsigned)rawlen);
		free(out.buf);
		return;
	}

	complen = out.size;

	ofs_put32(hdr + 0, OFS_MAGIC);
	ofs_put32(hdr + 4, OFS_VERSION);
	ofs_put32(hdr + 8, nfiles);
	ofs_put32(hdr + 12, (uint32_t)rawlen);
	ofs_put32(hdr + 16, (uint32_t)complen);
	ofs_put32(hdr + 20, (uint32_t)ssvlen);

	f = fopen(slotfile, "wb");

	if (!f)
	{
		Com_Printf("OF_SaveFS: can't open save slot '%s'\n", slotfile);
		free(out.buf);
		return;
	}

	ok = fwrite(hdr, 1, sizeof(hdr), f) == sizeof(hdr);
	ok = ok && (!ssvlen || fwrite(ssv->buf, 1, ssvlen, f) == ssvlen);
	ok = ok && fwrite(out.buf, 1, complen, f) == complen;
	fclose(f);

	if (!ok)
	{
		Com_Printf("OF_SaveFS: short write to save slot '%s'\n", slotfile);
	}
	else
	{
		Com_Printf("OF_SaveFS: '%s' -> %s (%u files, %u -> %u bytes)\n",
			dir, slotfile, (unsigned)nfiles, (unsigned)rawlen,
			(unsigned)(OFS_HDR_SIZE + ssvlen + complen));
	}

	free(out.buf);
}

/* Read + validate a slot archive header. Returns the open stream
 * positioned after the header, or NULL. */
static FILE *
ofs_open_archive(const char *slotfile, uint32_t *nfiles, uint32_t *rawlen,
	uint32_t *complen, uint32_t *ssvlen)
{
	unsigned char hdr[OFS_HDR_SIZE];
	FILE *f = fopen(slotfile, "rb");

	if (!f)
	{
		return NULL;
	}

	if (fread(hdr, 1, sizeof(hdr), f) != sizeof(hdr) ||
		ofs_get32(hdr + 0) != OFS_MAGIC ||
		ofs_get32(hdr + 4) != OFS_VERSION)
	{
		fclose(f);
		return NULL;
	}

	*nfiles = ofs_get32(hdr + 8);
	*rawlen = ofs_get32(hdr + 12);
	*complen = ofs_get32(hdr + 16);
	*ssvlen = ofs_get32(hdr + 20);

	if (*nfiles > OFS_MAX_FILES || *rawlen > OFS_RAW_MAX ||
		*complen > OFS_SLOT_LIMIT || *ssvlen > OFS_SSV_MAX)
	{
		fclose(f);
		return NULL;
	}

	return f;
}

/* Takes the unpacked archive as it comes: name, length, contents, next name.
 * Each file goes straight to its place. */
typedef struct
{
	const char *dir;
	unsigned char head[OFS_NAME_MAX + 4];
	size_t have;         /* of head                    */
	ofs_entry_t *file;   /* the one being filled       */
	size_t left;         /* of its contents            */
	uint32_t files, max; /* complete ones, announced   */
	int full;            /* no memory or no free entry */
} ofs_unpack_t;

static int
ofs_unpack_put(const void *data, int length, void *user)
{
	ofs_unpack_t *u = user;
	const unsigned char *p = data;
	size_t len = (size_t)length;

	while (len)
	{
		size_t n;

		if (u->files == u->max)
		{
			return 0; /* more than the header says */
		}

		if (u->have < sizeof(u->head))
		{
			n = sizeof(u->head) - u->have;
			n = (len < n) ? len : n;
			memcpy(u->head + u->have, p, n);
			u->have += n;
			p += n;
			len -= n;

			if (u->have < sizeof(u->head))
			{
				return 1;
			}

			u->head[OFS_NAME_MAX - 1] = '\0';
			u->left = ofs_get32(u->head + OFS_NAME_MAX);

			if (u->left > OFS_RAW_MAX)
			{
				return 0;
			}

			u->file = ofs_create(u->dir, (const char *)u->head);

			if (!u->file)
			{
				u->full = 1;
				return 0;
			}

			free(u->file->buf);
			u->file->size = 0;
			u->file->buf = malloc(u->left ? u->left : 1);

			if (!u->file->buf)
			{
				u->file->used = 0;
				u->full = 1;
				return 0;
			}
		}

		n = (len < u->left) ? len : u->left;
		memcpy(u->file->buf + u->file->size, p, n);
		u->file->size += n;
		u->left -= n;
		p += n;
		len -= n;

		if (!u->left)
		{
			u->files++;
			u->have = 0;
		}
	}

	return 1;
}

/* Fully unpack save/<dir>/ from its NVRAM archive into the RAM tree
 * (replacing whatever was resident). Quietly does nothing when there is
 * no archive -- the RAM copy, if any, is then the only truth. */
static void
ofs_ensure(const char *dir)
{
	const char *slotfile = ofs_slot_file(dir);
	uint32_t nfiles, rawlen, complen, ssvlen;
	unsigned char *comp;
	ofs_unpack_t u;
	size_t insize;
	FILE *f;

	if (!slotfile)
	{
		return;
	}

	f = ofs_open_archive(slotfile, &nfiles, &rawlen, &complen, &ssvlen);

	if (!f)
	{
		return;
	}

	if (fseek(f, (long)ssvlen, SEEK_CUR) != 0)
	{
		fclose(f);
		return;
	}

	comp = malloc(complen ? complen : 1);

	if (!comp || fread(comp, 1, complen, f) != complen)
	{
		Com_Printf("OF_SaveFS: failed reading save slot '%s'\n", slotfile);
		free(comp);
		fclose(f);
		return;
	}

	fclose(f);
	ofs_drop_dir(dir, 0);

	memset(&u, 0, sizeof(u));
	u.dir = dir;
	u.max = nfiles;
	insize = complen;

	if (nfiles && (!tinfl_decompress_mem_to_callback(comp, &insize,
			ofs_unpack_put, &u, 0) || (u.files != nfiles)))
	{
		Com_Printf("OF_SaveFS: %s '%s'\n", u.full ?
			"out of memory for save slot" : "corrupt save slot", slotfile);
		ofs_drop_dir(dir, 0);
	}

	free(comp);
}

/* Boot-time listing support: pull just the uncompressed server.ssv copy
 * out of each bound slot archive so the load/save menu (which reads
 * save/<dir>/server.ssv) and SV_Loadgame_f's existence probe work without
 * inflating every archive. */
static void
ofs_preload_slots(void)
{
	int i;

	for (i = 0; i < OFS_NUM_SLOTS; i++)
	{
		uint32_t nfiles, rawlen, complen, ssvlen;
		FILE *f = ofs_open_archive(ofs_slots[i].file, &nfiles, &rawlen,
				&complen, &ssvlen);
		unsigned char ssv[OFS_SSV_MAX];

		if (!f)
		{
			continue;
		}

		if (ssvlen && nfiles &&
			fread(ssv, 1, ssvlen, f) == ssvlen)
		{
			ofs_set(ofs_slots[i].dir, "server.ssv", ssv, ssvlen);
		}

		fclose(f);
	}
}

/* ── Public hooks ───────────────────────────────────────────────────── */

int
OF_SaveFS_Fopen(const char *path, const char *mode, FILE **out)
{
	char dir[OFS_DIR_MAX], name[OFS_NAME_MAX];
	ofs_entry_t *e;

	*out = NULL;

	if (!ofs_resolve(path, dir, sizeof(dir), name, sizeof(name)) ||
		!name[0])
	{
		return 0;
	}

	if (!ofs_active())
	{
		return 0;
	}

	if (mode[0] == 'w')
	{
		e = ofs_create(dir, name);

		if (!e)
		{
			return 1;
		}

		/* Growable write stream straight into the entry: musl's
		 * open_memstream retargets e->buf/e->size on every fflush and
		 * on fclose, so the plain fclose() the engine already does is
		 * the commit point -- no close hook needed. */
		free(e->buf);
		e->buf = NULL;
		e->size = 0;
		*out = open_memstream(&e->buf, &e->size);

		if (!*out)
		{
			e->used = 0;
		}

		return 1;
	}

	if (mode[0] == 'r' && !strchr(mode, '+'))
	{
		static unsigned char ofs_empty[1];

		e = ofs_lookup(dir, name);

		if (e)
		{
			*out = fmemopen(e->buf ? (void *)e->buf : (void *)ofs_empty,
					e->size, "rb");
		}

		return 1;
	}

	/* No save-path caller uses append or update modes. */
	Com_Printf("OF_SaveFS: unsupported mode '%s' for %s/%s\n",
		mode, dir, name);
	return 1;
}

int
OF_SaveFS_Mkdir(const char *path)
{
	char dir[OFS_DIR_MAX], name[OFS_NAME_MAX];

	if (!ofs_resolve(path, dir, sizeof(dir), name, sizeof(name)))
	{
		return 0;
	}

	/* Directories are implicit in the RAM tree. */
	return ofs_active();
}

int
OF_SaveFS_Remove(const char *path)
{
	char dir[OFS_DIR_MAX], name[OFS_NAME_MAX];
	ofs_entry_t *e;

	if (!ofs_resolve(path, dir, sizeof(dir), name, sizeof(name)) ||
		!name[0])
	{
		return 0;
	}

	if (!ofs_active())
	{
		return 0;
	}

	e = ofs_lookup(dir, name);

	if (e)
	{
		ofs_drop(e);
	}

	return 1;
}

/* Menu "delete savegame": drop the RAM directory and neutralize the NVRAM
 * archive (rewrite it as an empty valid archive -- the kernel VFS has no
 * unlink for nonvolatile slots). */
int
OF_SaveFS_RemoveDir(const char *path)
{
	char dir[OFS_DIR_MAX], name[OFS_NAME_MAX];
	const char *slotfile;

	if (!ofs_resolve(path, dir, sizeof(dir), name, sizeof(name)) ||
		name[0])
	{
		return 0;
	}

	if (!ofs_active())
	{
		return 0;
	}

	ofs_drop_dir(dir, 0);

	slotfile = ofs_slot_file(dir);

	if (slotfile)
	{
		unsigned char hdr[OFS_HDR_SIZE];
		FILE *f = fopen(slotfile, "wb");

		if (f)
		{
			memset(hdr, 0, sizeof(hdr));
			ofs_put32(hdr + 0, OFS_MAGIC);
			ofs_put32(hdr + 4, OFS_VERSION);
			fwrite(hdr, 1, sizeof(hdr), f);
			fclose(f);
		}
	}

	return 1;
}

char *
OF_SaveFS_FindFirst(const char *pattern)
{
	char dir[OFS_DIR_MAX], name[OFS_NAME_MAX];
	const char *slash;

	ofs_find.active = 0;

	if (!ofs_resolve(pattern, dir, sizeof(dir), name, sizeof(name)) ||
		!name[0])
	{
		return NULL;
	}

	if (!ofs_active())
	{
		return NULL;
	}

	Q_strlcpy(ofs_find.dir, dir, sizeof(ofs_find.dir));
	Q_strlcpy(ofs_find.pat, name, sizeof(ofs_find.pat));

	/* Callers (SV_CopySaveGame) do pointer arithmetic assuming results =
	 * <pattern-dir-part> + basename, so keep the caller's own prefix. */
	slash = strrchr(pattern, '/');

	if (slash && (size_t)(slash + 1 - pattern) < sizeof(ofs_find.prefix))
	{
		memcpy(ofs_find.prefix, pattern, slash + 1 - pattern);
		ofs_find.prefix[slash + 1 - pattern] = '\0';
	}
	else
	{
		ofs_find.prefix[0] = '\0';
	}

	ofs_find.idx = 0;
	ofs_find.active = 1;

	return OF_SaveFS_FindNext();
}

char *
OF_SaveFS_FindNext(void)
{
	if (!ofs_find.active)
	{
		return NULL;
	}

	while (ofs_find.idx < OFS_MAX_FILES)
	{
		ofs_entry_t *e = &ofs_files[ofs_find.idx++];

		if (e->used && !Q_stricmp(e->dir, ofs_find.dir) &&
			glob_match(ofs_find.pat, e->name))
		{
			snprintf(ofs_find.result, sizeof(ofs_find.result), "%s%s",
				ofs_find.prefix, e->name);
			return ofs_find.result;
		}
	}

	return NULL;
}

void
OF_SaveFS_FindClose(void)
{
	ofs_find.active = 0;
}

void
OF_SaveFS_CopyBegin(const char *src, const char *dst)
{
	(void)dst;

	if (!ofs_active())
	{
		return;
	}

	/* Loading (slot -> current): the wildcard copy must see every file
	 * of the slot, not just the resident server.ssv stub. */
	if (Q_stricmp(src, "current"))
	{
		ofs_ensure(src);
	}
}

void
OF_SaveFS_CopyDone(const char *src, const char *dst)
{
	if (!ofs_active())
	{
		return;
	}

	/* Saving (current -> slot): archive the freshly written slot dir to
	 * NVRAM, then evict its bulk (server.ssv stays for the menu). */
	if (Q_stricmp(dst, "current"))
	{
		ofs_commit(dst);
		ofs_drop_dir(dst, 1);
	}

	/* After a load, the hydrated slot bulk is no longer needed. */
	if (Q_stricmp(src, "current"))
	{
		ofs_drop_dir(src, 1);
	}
}
