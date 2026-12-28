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
 * This file implements all generic particle stuff
 *
 * =======================================================================
 */

#include "header/client.h"

int cl_numfreeparticles;
int cl_numparticles = MAX_PARTICLES;

#ifdef YQ2_OPENFPGA
/* The particles in flight. They are drawn from the newest to the oldest, and in
 * this order they lie in the memory, from the top down: two in a cache line and
 * one behind the other, where the original has a list through records of a whole
 * line in any place. That was one miss of the data cache for every particle.
 *
 * What the particles of an effect have in common stands once in front of them:
 * their time, their acceleration and the alpha they begin with. A group of them
 * lies below its head, the oldest particle at the lowest place. When particles
 * of a group fade out, the older ones move up to the head.
 *
 * A group of some size has two more records above its head: a particle in the
 * middle of the group, that flies like the others, and how far they can be from
 * it. This tells of most groups behind or beside the view that nothing of them
 * can be seen, and that all of them have faded out, without a look at them. */
typedef struct
{
	vec3_t org;
	float alphavel;
	vec3_t vel;
	int color;
} flying_t;

typedef struct
{
	float time, alpha;
	vec3_t accel;
	int count;	/* particles below this head */
	int older;	/* the place of the next older head, -1 for none */
	byte once;	/* they are drawn in one picture only, as they are */
	byte box;	/* records above this head: 2 or none */
	byte unseen;	/* a picture has left them out */
	byte unused;
} flyinghead_t;

typedef union
{
	flying_t particle;
	flyinghead_t head;
} flyingcell_t;

/* Two records for every particle: those of a group are never more than this. */
static flyingcell_t flying[2 * MAX_PARTICLES] __attribute__((aligned(64)));
static int flying_top;			/* the cells above are free */
static int flying_newest = -1;	/* the place of the newest head */
static float flying_now;		/* the time of the last picture */
static int flying_unseen;		/* there may be faded ones among those left out */
#define FLYING_BOX_LEAST 4		/* particles in a new group with a box */

cparticle_t cl_newparticles[MAX_NEWPARTICLES];
int cl_numnewparticles;
#else
cparticle_t *active_particles;
unsigned short cl_freeparticles[MAX_PARTICLES];
cparticle_t particles[MAX_PARTICLES];
#endif

void
CL_ClearParticles(void)
{
	if (cl_numparticles == 0)
		return;

	cl_numfreeparticles = cl_numparticles;
#ifdef YQ2_OPENFPGA
	cl_numnewparticles = 0;
	flying_top = 0;
	flying_newest = -1;
	flying_unseen = 0;
#else
	int i;

	active_particles = NULL;

	/* the first particle on top */
	for (i = 0; i < cl_numparticles; i++)
	{
		cl_freeparticles[i] = cl_numparticles - 1 - i;
	}
#endif
}

void
CL_ParticleEffect(vec3_t org, vec3_t dir, int color, int count)
{
	int i, j;
	cparticle_t *p;
	float d;

	for (i = 0; i < count; i++)
	{
		if (!cl_numfreeparticles)
		{
			return;
		}

		p = CL_NewParticle();

		p->time = cl.time;
		p->color = color + (randk() & 7);
		d = randk() & 31;

		for (j = 0; j < 3; j++)
		{
			p->org[j] = org[j] + ((randk() & 7) - 4) + d * dir[j];
			p->vel[j] = crandk() * 20;
		}

		p->accel[0] = p->accel[1] = 0;
		p->accel[2] = -PARTICLE_GRAVITY + 0.2f;
		p->alpha = 1.0;

		p->alphavel = -1.0 / (0.5 + frandk() * 0.3);
	}
}

void
CL_ParticleEffect2(vec3_t org, vec3_t dir, int color, int count)
{
	int i, j;
	cparticle_t *p;
	float d;
	float time;

	time = (float)cl.time;

	for (i = 0; i < count; i++)
	{
		if (!cl_numfreeparticles)
		{
			return;
		}

		p = CL_NewParticle();

		p->time = time;
		p->color = color + (randk() & 7);

		d = randk() & 7;

		for (j = 0; j < 3; j++)
		{
			p->org[j] = org[j] + ((randk() & 7) - 4) + d * dir[j];
			p->vel[j] = crandk() * 20;
		}

		p->accel[0] = p->accel[1] = 0;
		p->accel[2] = -PARTICLE_GRAVITY;
		p->alpha = 1.0;

		p->alphavel = -1.0f / (0.5f + frandk() * 0.3f);
	}
}

void
CL_ParticleEffect3(vec3_t org, vec3_t dir, int color, int count)
{
	int i, j;
	cparticle_t *p;
	float d;
	float time;

	time = (float)cl.time;

	for (i = 0; i < count; i++)
	{
		if (!cl_numfreeparticles)
		{
			return;
		}

		p = CL_NewParticle();

		p->time = time;
		p->color = color;

		d = randk() & 7;

		for (j = 0; j < 3; j++)
		{
			p->org[j] = org[j] + ((randk() & 7) - 4) + d * dir[j];
			p->vel[j] = crandk() * 20;
		}

		p->accel[0] = p->accel[1] = 0;
		p->accel[2] = PARTICLE_GRAVITY;
		p->alpha = 1.0;

		p->alphavel = -1.0f / (0.5f + frandk() * 0.3f);
	}
}

#ifdef YQ2_OPENFPGA
/* The groups lie one above the other, but with gaps where particles have faded
 * out. When the top is reached they all move down. */
static void
CL_CloseFlyingGaps(void)
{
	int at = flying_newest, newer = -1, older = -1, top = 0;

	/* from the newest to the oldest: turn the links round */
	while (at >= 0)
	{
		flyinghead_t *head = &flying[at].head;
		const int next = head->older;

		head->older = newer;
		newer = at;
		at = next;
	}
	/* and back */
	for (at = newer; at >= 0; )
	{
		flyinghead_t head = flying[at].head;

		if (head.count < 3)
		{
			head.box = 0;	/* it would take too much room */
		}
		memmove(&flying[top], &flying[at - head.count], (head.count + 1 + head.box) * sizeof(*flying));
		top += head.count;
		at = head.older;
		head.older = older;
		flying[top].head = head;
		older = top;
		top += 1 + head.box;
	}
	flying_newest = older;
	flying_top = top;
}

static inline int
CL_SameFlight(const cparticle_t *a, const cparticle_t *b)
{
	typedef int __attribute__((may_alias)) bits_t;
	const bits_t *const x = (const bits_t *)a->accel, *const y = (const bits_t *)b->accel;

	return !((*(const bits_t *)&a->time ^ *(const bits_t *)&b->time) |
		(*(const bits_t *)&a->alpha ^ *(const bits_t *)&b->alpha) |
		(x[0] ^ y[0]) | (x[1] ^ y[1]) | (x[2] ^ y[2])) &&
		(a->alphavel == INSTANT_PARTICLE) == (b->alphavel == INSTANT_PARTICLE);
}

/* box[0]: the middle of the particles, with the alphavel of the last one to fade
 * out; box[1]: how far they are from it at most */
static void
CL_BoxFlight(const flying_t *p, int count, flying_t box[2])
{
	flying_t lo = *p, hi = *p;

	for (const flying_t *const end = p++ + count; p != end; p++)
	{
		for (int i = 0; i < 3; i++)
		{
			lo.org[i] = fminf(lo.org[i], p->org[i]); hi.org[i] = fmaxf(hi.org[i], p->org[i]);
			lo.vel[i] = fminf(lo.vel[i], p->vel[i]); hi.vel[i] = fmaxf(hi.vel[i], p->vel[i]);
		}
		hi.alphavel = fmaxf(hi.alphavel, p->alphavel);
	}
	for (int i = 0; i < 3; i++)
	{
		box[0].org[i] = (lo.org[i] + hi.org[i]) * 0.5f; box[1].org[i] = (hi.org[i] - lo.org[i]) * 0.5f;
		box[0].vel[i] = (lo.vel[i] + hi.vel[i]) * 0.5f; box[1].vel[i] = (hi.vel[i] - lo.vel[i]) * 0.5f;
	}
	box[0].alphavel = hi.alphavel; box[1].alphavel = 0.0f;
	box[0].color = box[1].color = 0;
}

void
CL_PackParticles(void)
{
	const cparticle_t *p = cl_newparticles, *const end = p + cl_numnewparticles;

	if (flying_top + 2 * cl_numnewparticles > (int)(sizeof(flying) / sizeof(*flying)))
	{
		CL_CloseFlyingGaps();
	}
	while (p != end)
	{
		const cparticle_t *const first = p;
		const int once = first->alphavel == INSTANT_PARTICLE;

		do
		{
			flying_t *const to = &flying[flying_top++].particle;

			VectorCopy(p->org, to->org);
			VectorCopy(p->vel, to->vel);
			to->alphavel = once ? 0.0f : p->alphavel;
			to->color = p->color;
			p++;
		} while (p != end && CL_SameFlight(p, first));

		flyingcell_t *const cell = &flying[flying_top];
		flyinghead_t *const head = &cell->head;
		const int count = p - first;

		head->time = first->time;
		head->alpha = first->alpha;
		VectorCopy(first->accel, head->accel);
		head->count = count;
		head->older = flying_newest;
		head->once = once;
		head->box = head->unseen = 0;
		flying_newest = flying_top++;
		if (count >= FLYING_BOX_LEAST && !once)
		{
			CL_BoxFlight(&cell[-count].particle, count, &cell[1].particle);
			/* What has faded out must stay so, as it is not always counted at once:
			 * none may become brighter. */
			if (cell[1].particle.alphavel <= 0.0f)
			{
				head->box = 2;
				flying_top += 2;
			}
		}
	}
	cl_numnewparticles = 0;
}

/* The particles that have faded out by the last picture in groups that it has
 * left out. They are counted when this matters: cl_numfreeparticles can be too
 * small, but it is not 0 while there are free ones. */
void
CL_CountFadedParticles(void)
{
	int *link = &flying_newest;

	if (!flying_unseen)
	{
		return;
	}
	flying_unseen = 0;
	while (*link >= 0)
	{
		flyinghead_t *const head = &flying[*link].head;
		const flying_t *p = &flying[*link].particle;
		flying_t *to = &flying[*link].particle;
		const float time = (flying_now - head->time) * 0.001;

		if (head->unseen)
		{
			for (int n = head->count; n > 0; n--)
			{
				p--;
				if (head->alpha + time * p->alphavel <= 0.0f)
				{
					cl_numfreeparticles++;
					head->count--;
				}
				else if (--to != p)
				{
					*to = *p;
				}
			}
			if (!head->count)
			{
				*link = head->older;
				continue;
			}
		}
		link = &head->older;
	}
}

/* The five sides that the view has near the eye, and room for a particle's size:
 * it is 1.5 + 0.006 * (its distance), and the eye moves by 1/16 after this. What
 * lies wholly beyond one of them is not in the picture. */
typedef struct
{
	vec3_t normal, size;
	float out;
} flyingside_t;

static int
CL_FlyingSides(flyingside_t side[5])
{
	const float fov = cl.refdef.fov_x;

	if (gl1_stereo->value || !(fov >= 1.0f && fov <= 179.0f) || scr_vrect.width <= 0 || scr_vrect.height <= 0)
	{
		return 0;
	}

	const float x = tanf(fov * (float)(M_PI / 360.0)), y = x * scr_vrect.height / scr_vrect.width;
	const float x_out = x * 1.02f + 0.01f, y_out = y * 1.02f + 0.01f;

	for (int i = 0; i < 3; i++)
	{
		const float ahead = cl.v_forward[i];

		side[0].normal[i] = -ahead;
		side[1].normal[i] = cl.v_right[i] - ahead * x_out;
		side[2].normal[i] = -cl.v_right[i] - ahead * x_out;
		side[3].normal[i] = cl.v_up[i] - ahead * y_out;
		side[4].normal[i] = -cl.v_up[i] - ahead * y_out;
	}
	for (int k = 0; k < 5; k++)
	{
		for (int i = 0; i < 3; i++)
		{
			side[k].size[i] = fabsf(side[k].normal[i]);
		}
		side[k].out = DotProduct(side[k].normal, cl.refdef.vieworg) + (k ? 4.0f : -1.0f);
	}
	return 1;
}

/* The same particles in the same order with the same expressions, but without
 * those groups that the view leaves out. */
void
CL_AddParticles(void)
{
	const float now = cl.time;
	int room, *link = &flying_newest;
	particle_t *const first = V_ParticleList(&room), *out = first, spill;
	flyingside_t side[5];

	CL_PackParticles();
	if (now < flying_now)
	{
		CL_CountFadedParticles();	/* they do not come back */
	}
	flying_now = now;

	const int sides = flying_newest >= 0 && CL_FlyingSides(side) ? 5 : 0;

	while (*link >= 0)
	{
		flyinghead_t *const head = &flying[*link].head;
		const flying_t *p = &flying[*link].particle;
		flying_t *to = &flying[*link].particle;
		const int count = head->count, once = head->once;
		const float time = once ? 0.0f : (now - head->time) * 0.001;
		const float time2 = time * time, start = head->alpha;
		const float ax = head->accel[0] * time2, ay = head->accel[1] * time2, az = head->accel[2] * time2;
		const float faded = once ? -1.0e30f : 0.0f;

		if (head->box)
		{
			const flying_t *const box = &flying[*link + 1].particle;
			const float t = fabsf(time);
			const float x = box->org[0] + box->vel[0] * time + ax, to_x = box[1].org[0] + box[1].vel[0] * t;
			const float y = box->org[1] + box->vel[1] * time + ay, to_y = box[1].org[1] + box[1].vel[1] * t;
			const float z = box->org[2] + box->vel[2] * time + az, to_z = box[1].org[2] + box[1].vel[2] * t;
			int k;

			if (time >= 0.0f && start + time * box->alphavel <= 0.0f)
			{
				/* all have faded out */
				cl_numfreeparticles += count;
				*link = head->older;
				continue;
			}
			for (k = 0; k < sides; k++)
			{
				const float *const normal = side[k].normal, *const size = side[k].size;

				if (normal[0] * x + normal[1] * y + normal[2] * z -
					(size[0] * to_x + size[1] * to_y + size[2] * to_z) > side[k].out)
				{
					break;
				}
			}
			if (k < sides)
			{
				head->unseen = flying_unseen = 1;
				link = &head->older;
				continue;
			}
		}

		const int step = out - first <= room - count;
		particle_t *o = step ? out : &spill;	/* there is always room */

		for (int n = count; n > 0; n--)
		{
			/* All loads before the first store, so that they can overlap */
			p--;
			const float px = p->org[0], py = p->org[1], pz = p->org[2], alphavel = p->alphavel;
			const float vx = p->vel[0], vy = p->vel[1], vz = p->vel[2];
			const int color = p->color;
			const float alpha = start + time * alphavel;
			const float x = px + vx * time + ax;
			const float y = py + vy * time + ay;
			const float z = pz + vz * time + az;

			if (alpha <= faded)
			{
				continue;
			}
			o->origin[0] = x; o->origin[1] = y; o->origin[2] = z;
			o->color = color;
			o->alpha = alpha > 1.0f ? 1.0f : alpha;
			o += step;
			if (__builtin_expect(--to != p, 0))
			{
				to->org[0] = px; to->org[1] = py; to->org[2] = pz; to->alphavel = alphavel;
				to->vel[0] = vx; to->vel[1] = vy; to->vel[2] = vz; to->color = color;
			}
		}
		if (step) out = o;

		const int left = &flying[*link].particle - to;

		if (left != count)
		{
			cl_numfreeparticles += count - left;
			if (!left)
			{
				*link = head->older;
				continue;
			}
			head->count = left;
		}
		if (once)
		{
			/* gone in the next picture */
			head->once = 0;
			head->alpha = 0.0f;
		}
		link = &head->older;
	}
	if (flying_newest < 0)
	{
		flying_top = 0;
	}
	if (!cl_numfreeparticles)
	{
		CL_CountFadedParticles();
	}
	V_ParticlesAdded((int)(out - first));
}
#else
void
CL_AddParticles(void)
{
	cparticle_t *p, *next;
	float alpha;
	float time, time2;
	vec3_t org;
	int color;
	cparticle_t **link;

	link = &active_particles;

	for (p = active_particles; p; p = next)
	{
		next = p->next;

		if (p->alphavel != INSTANT_PARTICLE)
		{
			time = (cl.time - p->time) * 0.001;
			alpha = p->alpha + time * p->alphavel;

			if (alpha <= 0)
			{
				/* faded out */
				cl_freeparticles[cl_numfreeparticles++] = p - particles;
				*link = next;
				continue;
			}
		}
		else
		{
			time = 0.0f;
			alpha = p->alpha;
		}

		/* The list is only written when a particle leaves it: a write here
		 * would send every particle back to memory each frame. */
		link = &p->next;

		if (alpha > 1.0f)
		{
			alpha = 1;
		}

		color = p->color;
		time2 = time * time;

		org[0] = p->org[0] + p->vel[0] * time + p->accel[0] * time2;
		org[1] = p->org[1] + p->vel[1] * time + p->accel[1] * time2;
		org[2] = p->org[2] + p->vel[2] * time + p->accel[2] * time2;

		V_AddParticle(org, color, alpha);

		if (p->alphavel == INSTANT_PARTICLE)
		{
			p->alphavel = 0.0;
			p->alpha = 0.0;
		}
	}
}

#endif

void
CL_GenericParticleEffect(vec3_t org, vec3_t dir, int color,
		int count, int numcolors, int dirspread, float alphavel)
{
	int i, j;
	cparticle_t *p;
	float d;
	float time;

	time = (float)cl.time;

	for (i = 0; i < count; i++)
	{
		if (!cl_numfreeparticles)
		{
			return;
		}

		p = CL_NewParticle();

		p->time = time;

		if (numcolors > 1)
		{
			p->color = color + (randk() & numcolors);
		}

		else
		{
			p->color = color;
		}

		d = (float)(randk() & dirspread);

		for (j = 0; j < 3; j++)
		{
			p->org[j] = org[j] + ((randk() & 7) - 4) + d * dir[j];
			p->vel[j] = crandk() * 20;
		}

		p->accel[0] = p->accel[1] = 0;
		p->accel[2] = -PARTICLE_GRAVITY;
		p->alpha = 1.0;

		p->alphavel = -1.0f / (0.5f + frandk() * alphavel);
	}
}

