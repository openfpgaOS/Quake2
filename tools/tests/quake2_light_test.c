/* Preserve the original light accumulation exactly, including truncation
 * near texel boundaries, while skipping rows and columns outside a light. */
#include <assert.h>
#include <stdint.h>
#include "../../src/quake2/src/client/refresh/gl1/gl1_light.c"

refdef_t r_newrefdef;

/* Unoptimized reference: every texel is evaluated independently. */
void
ReferenceAddDynamicLights(msurface_t *surf)
{
	int lnum;
	int sd, td;
	float fdist, frad, fminlight;
	vec3_t impact, local;
	int s, t;
	int i;
	int smax, tmax;
	mtexinfo_t *tex;
	dlight_t *dl;
	float *pfBL;
	float fsacc, ftacc;

	smax = (surf->extents[0] >> 4) + 1;
	tmax = (surf->extents[1] >> 4) + 1;
	tex = surf->texinfo;

	for (lnum = 0; lnum < r_newrefdef.num_dlights; lnum++)
	{
		if (!(surf->dlightbits & (1 << lnum)))
		{
			continue; /* not lit by this light */
		}

		dl = &r_newrefdef.dlights[lnum];
		frad = dl->intensity;
		fdist = DotProduct(dl->origin, surf->plane->normal) -
				surf->plane->dist;
		frad -= fabs(fdist);

		/* rad is now the highest intensity on the plane */
		fminlight = DLIGHT_CUTOFF;

		if (frad < fminlight)
		{
			continue;
		}

		fminlight = frad - fminlight;

		for (i = 0; i < 3; i++)
		{
			impact[i] = dl->origin[i] -
						surf->plane->normal[i] * fdist;
		}

		local[0] = DotProduct(impact,
				   tex->vecs[0]) + tex->vecs[0][3] - surf->texturemins[0];
		local[1] = DotProduct(impact,
				   tex->vecs[1]) + tex->vecs[1][3] - surf->texturemins[1];

		pfBL = s_blocklights;

		for (t = 0, ftacc = 0; t < tmax; t++, ftacc += 16)
		{
			td = local[1] - ftacc;

			if (td < 0)
			{
				td = -td;
			}

			for (s = 0, fsacc = 0; s < smax; s++, fsacc += 16, pfBL += 3)
			{
				sd = Q_ftol(local[0] - fsacc);

				if (sd < 0)
				{
					sd = -sd;
				}

				if (sd > td)
				{
					fdist = sd + (td >> 1);
				}
				else
				{
					fdist = td + (sd >> 1);
				}

				if (fdist < fminlight)
				{
					pfBL[0] += (frad - fdist) * dl->color[0];
					pfBL[1] += (frad - fdist) * dl->color[1];
					pfBL[2] += (frad - fdist) * dl->color[2];
				}
			}
		}
	}
}

static uint32_t random_state = 0x15719770u;
static uint32_t random_word(void)
{
	random_state ^= random_state << 13;
	random_state ^= random_state >> 17;
	random_state ^= random_state << 5;
	return random_state;
}

static float random_float(float lo, float hi)
{
	return lo + (hi - lo) * (float)(random_word() & 65535) / 65535.0f;
}

int main(void)
{
	static const int sizes[][2] = {
		{1, 1}, {17, 17}, {33, 26}, {34, 25}, {35, 24},
		{40, 20}, {867, 1}, {1, 867}, {7, 113}
	};
	static float initial[34 * 34 * 3], expected[34 * 34 * 3];
	msurface_t surf = {0};
	mtexinfo_t tex = {0};
	cplane_t plane = {0};
	dlight_t lights[8];
	surf.texinfo = &tex;
	surf.plane = &plane;
	r_newrefdef.dlights = lights;

	for (int trial = 0; trial < 5000; trial++)
	{
		int sx = sizes[trial % 9][0], sy = sizes[trial % 9][1];
		surf.extents[0] = (sx - 1) * 16;
		surf.extents[1] = (sy - 1) * 16;
		surf.texturemins[0] = (int)(random_word() % 128) - 64;
		surf.texturemins[1] = (int)(random_word() % 128) - 64;
		surf.dlightbits = random_word() & 255;
		memset(&plane, 0, sizeof(plane));
		plane.normal[trial % 3] = 1;
		plane.dist = random_float(-32, 32);
		memset(&tex, 0, sizeof(tex));
		tex.vecs[0][(trial + 1) % 3] = random_float(0.25f, 4);
		tex.vecs[1][(trial + 2) % 3] = random_float(0.25f, 4);
		tex.vecs[0][3] = random_float(-80, 80);
		tex.vecs[1][3] = random_float(-80, 80);
		r_newrefdef.num_dlights = random_word() % 9;
		for (int k = 0; k < 8; k++)
		{
			lights[k].intensity = random_float(0, 850);
			for (int axis = 0; axis < 3; axis++)
			{
				lights[k].origin[axis] = random_float(-150, 700);
				lights[k].color[axis] = random_float(-0.5f, 2);
			}
		}
		/* Exact cutoff and truncation transitions as well as broad randoms. */
		if (trial % 10 == 0)
		{
			lights[0].intensity = DLIGHT_CUTOFF + (trial % 64) * 0.5f;
			lights[0].origin[trial % 3] = plane.dist;
			surf.dlightbits |= 1;
			r_newrefdef.num_dlights = 1;
		}
		for (unsigned k = 0; k < sizeof(initial) / sizeof(*initial); k++)
			initial[k] = random_float(-10, 1024);
		memcpy(s_blocklights, initial, sizeof(initial));
		ReferenceAddDynamicLights(&surf);
		memcpy(expected, s_blocklights, sizeof(expected));
		memcpy(s_blocklights, initial, sizeof(initial));
		R_AddDynamicLights(&surf);
		assert(!memcmp(expected, s_blocklights, sizeof(expected)));
	}
	puts("PASS: exact dynamic lightmaps, cutoff/truncation boundaries, wide surfaces");
	return 0;
}
