/* The client's particles of the port against the list of the original: the same
 * particles for the renderer in the same order, bit for bit, except those that
 * no pixel of the view can show; the same ones that are drawn in one picture
 * only; and new ones as long as the original has a free one. Effects of all kinds
 * are made, at one place or all over the level, fly and fade out over many
 * pictures, also when no particle is free any more, while the view turns and the
 * storage has to close its gaps many times. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../src/quake2/src/client/cl_particles.c"

static uint32_t random_state = 88172645u;
static uint32_t random_value(void)
{
	random_state ^= random_state << 13; random_state ^= random_state >> 17;
	random_state ^= random_state << 5; return random_state;
}
static unsigned below(unsigned n) { return random_value() % n; }
static float uniform(float lo, float hi) { return lo + (hi - lo) * (float)(random_value() >> 8) / 16777216.0f; }

client_state_t cl;
vrect_t scr_vrect;
static cvar_t stereo;
cvar_t *gl1_stereo = &stereo;
static particle_t list[MAX_PARTICLES + 64];
static int used;
particle_t *V_ParticleList(int *room) { *room = MAX_PARTICLES - used; return list + used; }
void V_ParticlesAdded(int count) { assert(count >= 0 && count <= MAX_PARTICLES - used); used += count; }

/* The original: a list through the particles, the newest one first */
typedef struct listed_s { struct listed_s *next; float time, org[3], vel[3], accel[3], color, alpha, alphavel; } listed_t;
static listed_t listed[MAX_PARTICLES], *active, *spare;
static int num_spare;
static particle_t expected[MAX_PARTICLES];
static int num_expected;

static void reference_clear(void)
{
	active = NULL; spare = listed; num_spare = MAX_PARTICLES;
	for (int i = 0; i < MAX_PARTICLES; i++) listed[i].next = i + 1 < MAX_PARTICLES ? &listed[i + 1] : NULL;
}

static void reference(void)
{
	listed_t *p, *next, *kept = NULL, *tail = NULL;
	num_expected = 0;
	for (p = active; p; p = next)
	{
		float time, alpha;
		next = p->next;
		if (p->alphavel != INSTANT_PARTICLE)
		{
			time = (cl.time - p->time) * 0.001;
			alpha = p->alpha + time * p->alphavel;
			if (alpha <= 0)
			{
				p->next = spare; spare = p; num_spare++;
				continue;
			}
		}
		else
		{
			time = 0.0f;
			alpha = p->alpha;
		}
		p->next = NULL;
		if (!tail) kept = tail = p;
		else { tail->next = p; tail = p; }
		if (alpha > 1.0f) alpha = 1;
		int colour = p->color;
		float time2 = time * time;
		particle_t *o = &expected[num_expected++];
		for (int k = 0; k < 3; k++)
			o->origin[k] = p->org[k] + p->vel[k] * time + p->accel[k] * time2;
		o->color = colour; o->alpha = alpha;
		if (p->alphavel == INSTANT_PARTICLE)
		{
			p->alphavel = 0.0;
			p->alpha = 0.0;
		}
	}
	active = kept;
}

/* One effect of up to n particles. What they have in common depends on kind. */
static unsigned single, whole;
static float place[3];	/* where it all happens */
static int effect(unsigned n, unsigned kind, int near)
{
	const float accel_z = below(3) ? -40 : uniform(-90, 90), start = below(3) ? 1.0f : uniform(-0.1f, 1.8f);
	const int close = below(8) == 0;	/* before the eye */
	const float ahead = uniform(-5, 20), size = close ? uniform(0, 3) : below(3) ? 16 : uniform(0, 200);
	const float speed = close ? uniform(0, 5) : below(3) ? 20 : uniform(0, 300);
	const int once = kind == 5;
	float at[3];
	unsigned i;
	for (int k = 0; k < 3; k++)
		at[k] = close ? cl.refdef.vieworg[k] + cl.v_forward[k] * ahead : place[k] + uniform(-500, 500);
	for (i = 0; i < n; i++)
	{
		if (!cl_numfreeparticles) break;
		assert(spare);
		cparticle_t *p = CL_NewParticle();
		listed_t *r = spare; spare = r->next; r->next = active; active = r; num_spare--;
		p->time = kind == 4 ? cl.time - (float)below(3000) : cl.time;
		p->color = below(256);
		p->alpha = kind == 3 ? uniform(0, 1.2f) : start;
		p->alphavel = once || (kind == 6 && below(4) == 0) ? INSTANT_PARTICLE :
			below(300) == 0 ? 0.0f : below(300) == 0 ? uniform(0, 5) : -1.0f / uniform(0.2f, kind == 2 ? 3 : 0.8f);
		for (int k = 0; k < 3; k++)
		{
			p->org[k] = near ? at[k] + uniform(-size, size) : uniform(-4096, 4096);
			p->vel[k] = uniform(-speed, speed);
			p->accel[k] = kind == 1 ? uniform(-90, 90) : k == 2 ? accel_z : 0;
		}
		r->time = p->time; r->color = p->color; r->alpha = p->alpha; r->alphavel = p->alphavel;
		memcpy(r->org, p->org, sizeof(r->org)); memcpy(r->vel, p->vel, sizeof(r->vel)); memcpy(r->accel, p->accel, sizeof(r->accel));
		if (kind == 0) whole++;
		else single++;
	}
	assert(cl_numfreeparticles || !num_spare);
	return i < n;
}

/* A view like that of CL_CalcViewValues, somewhere near */
static void look(void)
{
	static const vrect_t sizes[] = {{0, 0, 320, 240}, {0, 0, 640, 480}, {0, 0, 400, 300}, {40, 30, 240, 180}, {0, 0, 320, 80}, {0, 0, 100, 240}};
	const float yaw = uniform(-3.1416f, 3.1416f), pitch = below(4) ? uniform(-0.5f, 0.5f) : uniform(-1.57f, 1.57f);
	const float roll = below(4) ? 0 : uniform(-0.5f, 0.5f);
	const float sy = sinf(yaw), cy = cosf(yaw), sp = sinf(pitch), cp = cosf(pitch), sr = sinf(roll), cr = cosf(roll);

	for (int k = 0; k < 3; k++) cl.refdef.vieworg[k] = place[k] + uniform(-600, 600);
	cl.v_forward[0] = cp * cy; cl.v_forward[1] = cp * sy; cl.v_forward[2] = -sp;
	cl.v_right[0] = -sr * sp * cy + cr * sy; cl.v_right[1] = -sr * sp * sy - cr * cy; cl.v_right[2] = -sr * cp;
	cl.v_up[0] = cr * sp * cy + sr * sy; cl.v_up[1] = cr * sp * sy - sr * cy; cl.v_up[2] = cr * cp;
	cl.refdef.fov_x = below(3) ? 90 : uniform(1, 179);
	scr_vrect = sizes[below(sizeof(sizes) / sizeof(*sizes))];
}

/* The renderer draws a triangle of three points: the particle, and one 1.5 *
 * scale above and to the right of it; it moves the eye by 1/16 before. */
static int in_view(const particle_t *p)
{
	const double side_x = tan(cl.refdef.fov_x * (M_PI / 360)), side_y = side_x * scr_vrect.height / scr_vrect.width;
	double x = 0, y = 0, z = 0;
	for (int k = 0; k < 3; k++)
	{
		const double d = p->origin[k] - (cl.refdef.vieworg[k] + 1.0 / 16);
		x += d * cl.v_right[k]; y += d * cl.v_up[k]; z += d * cl.v_forward[k];
	}
	const double size = 1.6 * (z < 20 ? 1 : 1 + z * 0.004);
	return z > 3.5 && fabs(x) < z * side_x + size && fabs(y) < z * side_y + size;
}

static unsigned long left_out, left_pictures, late;
static void compare(void)
{
	int at = 0, out = 0;
	for (int i = 0; i < num_expected; i++)
	{
		if (at < used && !memcmp(&list[at], &expected[i], sizeof(*list))) at++;
		else { assert(!in_view(&expected[i])); out++; }
	}
	assert(at == used && (!out || !stereo.value));
	left_out += out; left_pictures += out > 0;
	assert(cl_numfreeparticles <= num_spare && !cl_numfreeparticles == !num_spare);
	late += cl_numfreeparticles != num_spare;
}

int main(void)
{
	unsigned long drawn = 0, made = 0, full = 0, closed = 0, pictures = 0, back = 0;
	for (int run = 0; run < 400; run++)
	{
		const unsigned busy = run % 4;	/* how much happens: a little, a fight, all particles in use */
		cl.time = below(10000000); stereo.value = run % 16 == 5;
		for (int k = 0; k < 3; k++) place[k] = uniform(-3000, 3000);
		look();
		CL_ClearParticles(); reference_clear();
		assert(cl_numfreeparticles == MAX_PARTICLES);
		for (int picture = 0; picture < 200; picture++, pictures++)
		{
			const int past = below(20) == 0 ? 0 : below(30) == 0 ? -(int)below(below(2) ? 80 : 900) : (int)below(run % 3 ? 60 : 200);
			cl.time += past; back += past < 0;
			const int top = flying_top, before = num_spare;
			for (unsigned k = below(busy == 3 ? 12 : busy == 2 ? 6 : 3); k > 0; k--)
				full += effect(below(4) ? 1 + below(40) : 1 + below(busy == 3 ? 1500 : 300), below(3) ? 0 : below(7), below(5));
			made += before - num_spare;
			reference();
			if (below(4) == 0) look();
			used = 0; memset(list, 0x55, sizeof(list));
			CL_AddParticles();
			compare();
			if (below(8) == 0)
			{
				CL_CountFadedParticles();
				assert(cl_numfreeparticles == num_spare);
			}
			assert(!cl_numnewparticles);
			for (int i = used; i < MAX_PARTICLES + 64; i++) assert(list[i].color == 0x55555555);
			assert(flying_top <= 2 * MAX_PARTICLES);
			drawn += used; closed += flying_top < top && flying_newest >= 0;
		}
	}
	/* A list that is nearly full: nothing may be written behind its end, and
	 * the particles go on. In the game it is always empty here. */
	stereo.value = 1;
	for (int run = 0; run < 300; run++)
	{
		CL_ClearParticles(); reference_clear();
		effect(200, 0, 0); effect(1 + below(200), 1, 0);
		reference();
		const int start = used = MAX_PARTICLES - below(300);
		memset(list, 0x55, sizeof(list));
		CL_AddParticles();
		assert(cl_numfreeparticles == num_spare && used <= MAX_PARTICLES);
		for (int i = 0; i < MAX_PARTICLES + 64; i++) if (i < start || i >= used) assert(list[i].color == 0x55555555);
		cl.time += below(300);
		reference(); used = 0;
		CL_AddParticles();
		assert(used == num_expected && !memcmp(list, expected, used * sizeof(*list)));
	}
	/* Many small groups of which nearly nothing is left: they must not need more
	 * room than there is. */
	for (int run = 0; run < 20; run++)
	{
		CL_ClearParticles(); reference_clear();
		for (int picture = 0; num_spare; picture++)
		{
			while (cl_numfreeparticles)
			{
				const int n = FLYING_BOX_LEAST + below(3), last = below(n);
				effect(1, 1, 1);
				for (int i = 0; i < n && cl_numfreeparticles; i++)
				{
					cparticle_t *p = CL_NewParticle();
					listed_t *r = spare; spare = r->next; r->next = active; active = r; num_spare--;
					memset(p, 0, sizeof(*p));
					p->time = r->time = cl.time; p->alpha = r->alpha = 1;
					p->alphavel = r->alphavel = i == last ? -0.001f : -10;
					p->color = r->color = i;
					for (int k = 0; k < 3; k++)
					{
						p->org[k] = r->org[k] = place[k]; p->vel[k] = r->vel[k] = i;
						r->accel[k] = 0;
					}
				}
			}
			cl.time += 150;
			reference(); used = 0;
			CL_AddParticles();
			compare();
			assert(flying_top <= 2 * MAX_PARTICLES && picture < 100);
		}
	}
	assert(drawn > 20000000 && made > 5000000 && full > 1000 && closed > 100 && whole > single);
	assert(left_out > 20000000 && left_pictures > 20000 && late > 10000 && back > 500);
	printf("PASS: %lu pictures, %lu particles as in the original list, %lu left out of %lu pictures, %lu made, "
		"%lu effects cut short, gaps closed %lu times, %lu pictures with uncounted free ones\n",
		pictures, drawn, left_out, left_pictures, made, full, closed, late);
	return 0;
}
