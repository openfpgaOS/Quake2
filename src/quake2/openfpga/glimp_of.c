/*
 * Minimal video platform bridge.  The renderer owns the framebuffer.
 */

#include "../src/client/vid/header/vid.h"
#include "../src/client/vid/header/ref.h"

#include <stddef.h>

float glimp_refreshRate = 60.0f;

static const char *display_indices[] = { "0", NULL };

const char **
GLimp_GetDisplayIndices(void)
{
	return display_indices;
}

int
GLimp_GetWindowDisplayIndex(void)
{
	return 0;
}

int
GLimp_GetNumVideoDisplays(void)
{
	return 1;
}

qboolean
GLimp_Init(void)
{
	Com_Printf("-------- openfpga video init --------\n");
	Com_Printf("Renderer: static ref_of\n");
	Com_Printf("-------------------------------------\n\n");
	return true;
}

void
GLimp_Shutdown(void)
{
	GLimp_ShutdownGraphics();
}

qboolean
GLimp_InitGraphics(int fullscreen, int *pwidth, int *pheight)
{
	(void)fullscreen;

	if (!pwidth || !pheight)
	{
		return false;
	}

	if (*pwidth <= 0)
	{
		*pwidth = 320;
	}
	if (*pheight <= 0)
	{
		*pheight = 240;
	}

	if (!re.InitContext((void *)1))
	{
		return false;
	}

	re.GetDrawableSize(pwidth, pheight);
	viddef.width = *pwidth;
	viddef.height = *pheight;
	return true;
}

void
GLimp_ShutdownGraphics(void)
{
	if (re.ShutdownContext)
	{
		re.ShutdownContext();
	}
}

void
GLimp_GrabInput(qboolean grab)
{
	(void)grab;
}

float
GLimp_GetRefreshRate(void)
{
	return glimp_refreshRate;
}

qboolean
GLimp_GetDesktopMode(int *pwidth, int *pheight)
{
	if (pwidth)
	{
		*pwidth = 320;
	}
	if (pheight)
	{
		*pheight = 240;
	}
	return true;
}

int
GLimp_GetFrameworkVersion(void)
{
	return 0;
}
