/*
 * of_savefs.h -- Pocket save-subtree VFS for yquake2 (see of_savefs.c).
 *
 * All entry points are self-gating: on MiSTer (real FatFs save/ tree) and
 * on the OF_PC desktop shim they report "not handled" and the caller falls
 * through to the real filesystem, so only the Pocket's flat basename-
 * resolved slot VFS is rerouted.
 */

#ifndef OF_SAVEFS_H
#define OF_SAVEFS_H

#include <stdio.h>

/* Q_fopen hook: returns 1 if 'path' is inside the save/ subtree and was
 * handled (*out = stream over the RAM tree, or NULL on miss/error);
 * 0 = not a save-tree path, caller must use the real fopen. */
int OF_SaveFS_Fopen(const char *path, const char *mode, FILE **out);

/* Sys_* hooks -- each returns 1 if the path was a save-tree path and the
 * operation was absorbed by the RAM tree, 0 to fall through. */
int OF_SaveFS_Mkdir(const char *path);
int OF_SaveFS_Remove(const char *path);
int OF_SaveFS_RemoveDir(const char *path);

/* Save-tree wildcard enumeration (Sys_FindFirst/Next/Close). FindFirst
 * returns the first match (full path, static buffer) or NULL; it only
 * starts an iteration for save-tree patterns, so for anything else all
 * three behave exactly like the old stubs (NULL / NULL / no-op). */
char *OF_SaveFS_FindFirst(const char *pattern);
char *OF_SaveFS_FindNext(void);
void OF_SaveFS_FindClose(void);

/* SV_CopySaveGame(src, dst) brackets: Begin hydrates a slot directory
 * from its NVRAM archive so the engine's wildcard copy sees every file;
 * Done commits the freshly written slot directory to its NVRAM archive
 * and evicts slot bulk from RAM. No-ops on MiSTer / OF_PC. */
void OF_SaveFS_CopyBegin(const char *src, const char *dst);
void OF_SaveFS_CopyDone(const char *src, const char *dst);

#endif /* OF_SAVEFS_H */
