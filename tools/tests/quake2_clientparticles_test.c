/* CL_AddParticles of the port against the loop it replaces: the same particles
 * for the renderer, bit for bit, the same lists, the same one-picture ones. */
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "../../src/quake2/src/client/cl_particles.c"

enum { N = 300 };
static uint32_t random_state = 88172645u;
static uint32_t random_value(void)
{
	random_state ^= random_state << 13; random_state ^= random_state >> 17;
	random_state ^= random_state << 5; return random_state;
}
static float uniform(float lo, float hi) { return lo + (hi - lo) * (float)(random_value() >> 8) / 16777216.0f; }

client_state_t cl;
static particle_t list[MAX_PARTICLES];
static int used;
particle_t *V_ParticleList(int *room) { *room = MAX_PARTICLES - used; return list + used; }
void V_ParticlesAdded(int count) { assert(count >= 0 && count <= MAX_PARTICLES - used); used += count; }

static void add(const float *org, unsigned colour, float alpha)
{
	if (used >= MAX_PARTICLES) return;
	particle_t *p = &list[used++];
	memcpy(p->origin, org, sizeof(p->origin));
	p->color = colour; p->alpha = alpha;
}

/* The loop of the original client. */
static void reference(void)
{
	cparticle_t *p, *next, *active = NULL, *tail = NULL;
	for (p = active_particles; p; p = next)
	{
		float time, alpha, org[3];
		next = p->next;
		if (p->alphavel != INSTANT_PARTICLE)
		{
			time = (cl.time - p->time) * 0.001;
			alpha = p->alpha + time * p->alphavel;
			if (alpha <= 0)
			{
				p->next = free_particles;
				free_particles = p;
				continue;
			}
		}
		else
		{
			time = 0.0f;
			alpha = p->alpha;
		}
		p->next = NULL;
		if (!tail) active = tail = p;
		else { tail->next = p; tail = p; }
		if (alpha > 1.0f) alpha = 1;
		int colour = p->color;
		float time2 = time * time;
		for (int k = 0; k < 3; k++)
			org[k] = p->org[k] + p->vel[k] * time + p->accel[k] * time2;
		add(org, colour, alpha);
		if (p->alphavel == INSTANT_PARTICLE)
		{
			p->alphavel = 0.0;
			p->alpha = 0.0;
		}
	}
	active_particles = active;
}

int main(void)
{
	static cparticle_t first[N], second[N];
	static particle_t expected[MAX_PARTICLES];
	unsigned drawn = 0, faded = 0, once = 0;
	for (int iteration = 0; iteration < 20000; iteration++)
	{
		int n = random_value() % (N + 1), start = iteration % 50 == 0 ? MAX_PARTICLES - random_value() % 40 : random_value() % 3;
		cl.time = random_value() % 10000000;
		memset(particles, 0, N * sizeof(*particles));
		/* active ones in random places, the rest free */
		int place[N];
		for (int i = 0; i < N; i++) place[i] = i;
		for (int i = N - 1; i > 0; i--) { int j = random_value() % (i + 1), s = place[i]; place[i] = place[j]; place[j] = s; }
		active_particles = n ? &particles[place[0]] : NULL;
		free_particles = n < N ? &particles[place[n]] : NULL;
		for (int i = 0; i < N; i++)
		{
			cparticle_t *p = &particles[place[i]];
			p->next = i + 1 == n || i + 1 == N ? NULL : &particles[place[i + 1]];
			p->time = cl.time - (float)(random_value() % 3000);
			p->color = random_value() & 255;
			p->alpha = random_value() % 9 == 0 ? 1.0f : random_value() % 9 == 0 ? 0.0f : uniform(-0.1f, 2);
			p->alphavel = random_value() % 13 == 0 ? INSTANT_PARTICLE : random_value() % 7 == 0 ? 0.0f : uniform(-3, 0.5f);
			for (int k = 0; k < 3; k++)
			{
				p->org[k] = uniform(-4096, 4096); p->vel[k] = uniform(-300, 300);
				p->accel[k] = k == 2 ? -40 : random_value() % 4 ? 0 : uniform(-90, 90);
			}
		}
		memcpy(first, particles, sizeof(first));
		cparticle_t *active = active_particles, *spare = free_particles;

		used = start; memset(list, 0, sizeof(list));
		reference();
		int count = used;
		cparticle_t *active_after = active_particles, *spare_after = free_particles;
		memcpy(expected, list, sizeof(expected)); memcpy(second, particles, sizeof(second));

		memcpy(particles, first, sizeof(first)); active_particles = active; free_particles = spare;
		used = start; memset(list, 0, sizeof(list));
		CL_AddParticles();
		assert(used == count && active_particles == active_after && free_particles == spare_after);
		/* one place behind the last particle may hold a faded one */
		assert(!memcmp(list, expected, count * sizeof(*list)));
		assert(!memcmp(particles, second, sizeof(second)));
		drawn += count - start;
		for (int i = 0; i < n; i++) once += first[place[i]].alphavel == INSTANT_PARTICLE;
		faded += n - (count - start);
	}
	assert(drawn > 1000000 && faded > 100000 && once > 100000);
	printf("PASS: %u particles as in the original loop, %u faded out, %u for one picture\n", drawn, faded, once);
	return 0;
}
