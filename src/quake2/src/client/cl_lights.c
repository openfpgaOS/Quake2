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
 * This file implements all client side lighting
 *
 * =======================================================================
 */

#include "header/client.h"

/* Dense arrays: the two walks over all styles read 2 KB per frame, not 256
 * records of 272 bytes. All three colours of a style are the same. */
static int cl_stylelength[MAX_LIGHTSTYLES];
static float cl_stylevalue[MAX_LIGHTSTYLES];
static float cl_stylesent[MAX_LIGHTSTYLES]; /* what the renderer has */
static float cl_stylemap[MAX_LIGHTSTYLES][MAX_QPATH];
int lastofs;
static qboolean cl_stylesnew = true; /* values the renderer has not got yet */

void
CL_ClearLightStyles(void)
{
	memset(cl_stylelength, 0, sizeof(cl_stylelength));
	memset(cl_stylevalue, 0, sizeof(cl_stylevalue));
	memset(cl_stylemap, 0, sizeof(cl_stylemap));
	lastofs = -1;
	cl_stylesnew = true;
}

void
CL_RunLightStyles(void)
{
	int ofs;
	int i;

	ofs = cl.time / 100;

	if (ofs == lastofs)
	{
		return;
	}

	lastofs = ofs;
	cl_stylesnew = true;

	for (i = 0; i < MAX_LIGHTSTYLES; i++)
	{
		int length = cl_stylelength[i];

		if (!length)
		{
			cl_stylevalue[i] = 1.0f;
		}
		else
		{
			cl_stylevalue[i] = cl_stylemap[i][length == 1 ? 0 : ofs % length];
		}
	}
}

void
CL_SetLightstyle(int i)
{
	char *s;
	int j, k;

	s = cl.configstrings[i + CS_LIGHTS];

	j = (int)strlen(s);
	cl_stylelength[i] = j;

	for (k = 0; k < j; k++)
	{
		cl_stylemap[i][k] = (float)(s[k] - 'a') / (float)('m' - 'a');
	}
}

void
CL_AddLightStyles(void)
{
	int i;

	/* the values only change every 100 ms */
	if (!cl_stylesnew)
	{
		return;
	}

	cl_stylesnew = false;

	for (i = 0; i < MAX_LIGHTSTYLES; i++)
	{
		float value = cl_stylevalue[i];

		if (value != cl_stylesent[i])
		{
			cl_stylesent[i] = value;
			V_AddLightStyle(i, value, value, value);
		}
	}
}

cdlight_t cl_dlights[MAX_DLIGHTS];
/* no light from here on was used since the last clear, they are all zero */
static int cl_dlights_end;
#define RAISE(mark, n) do { if ((mark) < (n)) (mark) = (n); } while (0)

void
CL_ClearDlights(void)
{
	memset(cl_dlights, 0, sizeof(cl_dlights));
	cl_dlights_end = 0;
}

cdlight_t *
CL_AllocDlight(int key)
{
	int i;
	cdlight_t *dl;

	/* first look for an exact key match */
	if (key)
	{
		dl = cl_dlights;

		for (i = 0; i < cl_dlights_end; i++, dl++)
		{
			if (dl->key == key)
			{
				return dl;
			}
		}
	}

	/* then look for anything else */
	dl = cl_dlights;

	for (i = 0; i < MAX_DLIGHTS; i++, dl++)
	{
		if (dl->die < cl.time)
		{
			RAISE(cl_dlights_end, i + 1);
			dl->key = key;
			return dl;
		}
	}

	dl = &cl_dlights[0];
	RAISE(cl_dlights_end, 1);
	dl->key = key;
	return dl;
}

void
CL_NewDlight(int key, float x, float y, float z, float radius, float time)
{
	cdlight_t *dl;

	dl = CL_AllocDlight(key);
	dl->origin[0] = x;
	dl->origin[1] = y;
	dl->origin[2] = z;
	dl->radius = radius;
	dl->die = cl.time + time;
}

void
CL_RunDLights(void)
{
	int i;
	cdlight_t *dl;

	dl = cl_dlights;

	for (i = 0; i < cl_dlights_end; i++, dl++)
	{
		if (!dl->radius)
		{
			continue;
		}

		/* Vanilla Quake II had just cl.time. This worked in 1997
		   when computers were slow and the game reached ~30 FPS
		   on beefy hardware. Nowadays with 1000 FPS the dlights
		   are often rendered just a fraction of a frame. Work
		   around that by adding 32 ms, e.g. each dlight is shown
		   for at least 32 ms. */
		if (dl->die < cl.time - 32)
		{
			dl->radius = 0;
			continue;
		}

		dl->radius -= cls.rframetime * dl->decay;

		if (dl->radius < 0)
		{
			dl->radius = 0;
		}
	}
}

void
CL_AddDLights(void)
{
	int i;
	cdlight_t *dl;

	dl = cl_dlights;

	for (i = 0; i < cl_dlights_end; i++, dl++)
	{
		if (!dl->radius)
		{
			continue;
		}

		V_AddLight(dl->origin, dl->radius, dl->color[0], dl->color[1], dl->color[2]);
	}
}

