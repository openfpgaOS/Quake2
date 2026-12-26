/*
 * openfpgaOS system services for yquake2.
 */

#include "../src/common/header/common.h"

#include "of.h"
#include "of_savefs.h"

#include <dirent.h>
#include <errno.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

static char sys_home[MAX_OSPATH] = "./";
static char sys_cwd[MAX_OSPATH] = ".";

static const char *
basename_of(const char *path)
{
	const char *slash = strrchr(path, '/');
	return slash ? slash + 1 : path;
}

int
Sys_Milliseconds(void)
{
	curtime = (int)of_time_ms();
	return curtime;
}

long long
Sys_Microseconds(void)
{
	return (long long)of_time_us();
}

void
Sys_Nanosleep(int nanosec)
{
	if (nanosec <= 0)
	{
		return;
	}
	usleep((useconds_t)((nanosec + 999) / 1000));
}

void
Sys_Init(void)
{
	DIR *d;

	Com_Printf("OpenFPGAOS system initialized.\n");

	/* The kernel VFS exposes exactly the instance-json data slots,
	 * matched by basename. List them so a missing pak0.pak (or a stale
	 * instance json on the SD) is immediately visible in the boot log. */
	d = opendir("/");
	if (d)
	{
		struct dirent *e;

		Com_Printf("openfpgaOS data slot files:\n");
		while ((e = readdir(d)) != NULL)
		{
			struct stat sb;

			if (stat(e->d_name, &sb) == 0)
			{
				Com_Printf("  %s (%ld bytes)\n",
					e->d_name, (long)sb.st_size);
			}
			else
			{
				Com_Printf("  %s\n", e->d_name);
			}
		}
		closedir(d);
	}
	else
	{
		Com_Printf("openfpgaOS: opendir(/) failed\n");
	}
}

void
Sys_SetupFPU(void)
{
}

char *
Sys_ConsoleInput(void)
{
	return NULL;
}

void
Sys_ConsoleOutput(char *string)
{
	fputs(string, stdout);
	/* stdout is line-buffered; yquake2's loading-progress prints end
	 * in bare \r, so without a flush the entire client-registration
	 * phase is invisible on the debug console. */
	fflush(stdout);
}

void
Sys_Error(const char *error, ...)
{
	va_list argptr;

	/* fatal text must be readable on-device: bring the terminal back
	 * in front of whatever the renderer left on screen */
	of_video_set_display_mode(OF_DISPLAY_TERMINAL);

	va_start(argptr, error);
	vprintf(error, argptr);
	va_end(argptr);
	printf("\n");

	for (;;)
	{
		usleep(100000);
	}
}

/* Defined only by PGO training builds (openfpga/pgo_of.c): dump the profile
 * counters and exit. Every other build leaves the weak reference null. */
extern void ofq2_pgo_quit(void) __attribute__((weak));

void
Sys_Quit(void)
{
	printf("Sys_Quit\n");
	if (ofq2_pgo_quit)
	{
		ofq2_pgo_quit();
	}
	for (;;)
	{
		usleep(100000);
	}
}

char *
Sys_GetHomeDir(void)
{
	return sys_home;
}

void
Sys_Mkdir(const char *path)
{
	if (!path || !path[0])
	{
		return;
	}
	if (OF_SaveFS_Mkdir(path))
	{
		return;
	}
	mkdir(path, 0755);
}

qboolean
Sys_IsDir(const char *path)
{
	struct stat sb;

	if (!path || !path[0])
	{
		return false;
	}
	if (stat(path, &sb) == 0 && S_ISDIR(sb.st_mode))
	{
		return true;
	}

	return false;
}

qboolean
Sys_IsFile(const char *path)
{
	struct stat sb;

	if (!path || !path[0])
	{
		return false;
	}

	/* The kernel's stat() fills st_size only (st_mode stays 0), and
	 * the slot VFS contains nothing but regular files — a successful
	 * stat IS the regular-file test. Slot names resolve by basename,
	 * so retry without any search-path prefix. */
	if (stat(path, &sb) == 0)
	{
		return true;
	}
	return stat(basename_of(path), &sb) == 0;
}

void
Sys_Remove(const char *path)
{
	if (path)
	{
		if (OF_SaveFS_Remove(path))
		{
			return;
		}
		remove(path);
	}
}

int
Sys_Rename(const char *from, const char *to)
{
	return rename(from, to);
}

void
Sys_RemoveDir(const char *path)
{
	if (path)
	{
		if (OF_SaveFS_RemoveDir(path))
		{
			return;
		}
		rmdir(path);
	}
}

void *
Sys_GetProcAddress(void *handle, const char *sym)
{
	(void)handle;
	(void)sym;
	return NULL;
}

void
Sys_FreeLibrary(void *handle)
{
	(void)handle;
}

void *
Sys_LoadLibrary(const char *path, const char *sym, void **handle)
{
	(void)path;
	(void)sym;
	if (handle)
	{
		*handle = NULL;
	}
	return NULL;
}

void
Sys_GetWorkDir(char *buffer, size_t len)
{
	if (!buffer || len == 0)
	{
		return;
	}
	Q_strlcpy(buffer, sys_cwd, len);
}

qboolean
Sys_SetWorkDir(char *path)
{
	if (!path || !path[0])
	{
		return false;
	}
	Q_strlcpy(sys_cwd, path, sizeof(sys_cwd));
	return true;
}

qboolean
Sys_Realpath(const char *in, char *out, size_t size)
{
	if (!in || !out || size == 0)
	{
		return false;
	}
	Q_strlcpy(out, in, size);
	return true;
}

const char *
Sys_GetBinaryDir(void)
{
	return "";
}

char *
Sys_FindFirst(const char *path, unsigned musthave, unsigned canthave)
{
	(void)musthave;
	(void)canthave;
	/* Save-subtree patterns iterate the RAM tree; anything else keeps
	 * the historical stub behavior (NULL — the flat kernel VFS has no
	 * directory enumeration). */
	return OF_SaveFS_FindFirst(path);
}

char *
Sys_FindNext(unsigned musthave, unsigned canthave)
{
	(void)musthave;
	(void)canthave;
	return OF_SaveFS_FindNext();
}

void
Sys_FindClose(void)
{
	OF_SaveFS_FindClose();
}

const char *
SDL_GetCurrentAudioDriver(void)
{
	return "openfpga";
}
