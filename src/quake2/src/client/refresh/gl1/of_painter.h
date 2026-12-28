/*
 * The world from far to near (a part of gl1_surf.c).
 *
 * The order of the walk backwards: every surface comes after all that it could
 * hide. That needs no depth test, and depth only in front of what is drawn
 * after the world (OFGL_TestedBegin). The images change more often than in
 * chains, which costs a state command each.
 */

extern float skyrotate, skymins[2][6], skymaxs[2][6];
void R_AliasVectors(const vec3_t angles, vec3_t forward, vec3_t right, vec3_t up);

/* Things that the world hides, by their number in the view */
static unsigned of_hidden_entities[(MAX_ENTITIES + 31) / 32];
static int of_shown_particles;	/* -1: not known */
static qboolean of_hidden;	/* these belong to the view */

void
R_ShowAll(void)
{
	of_hidden = false;
}

qboolean
R_EntityHidden(int number)
{
	return of_hidden && (of_hidden_entities[number >> 5] >> (number & 31) & 1);
}

/* The number of particles to draw. *tested: the renderer knows which of them. */
int
R_ParticlesShown(int count, int *tested)
{
	*tested = of_hidden && of_shown_particles >= 0;
	return *tested ? of_shown_particles : count;
}

/* A box in the world. Nonzero: hidden */
static int
R_TestedBounds(const vec3_t mins, const vec3_t maxs, float margin, qboolean always)
{
	vec3_t center, half[3] = {{0}};

	for (int i = 0; i < 3; i++)
	{
		center[i] = (mins[i] + maxs[i]) * 0.5f;
		half[i][i] = (maxs[i] - mins[i]) * 0.5f;
	}
	return OFGL_TestedBox(center, half, 3, margin, always);
}

static void
R_SurfaceBounds(const msurface_t *s, vec3_t mins, vec3_t maxs)
{
	VectorCopy(s->polys->verts[0], mins);
	VectorCopy(s->polys->verts[0], maxs);
	for (const glpoly_t *poly = s->polys; poly; poly = poly->next)
	{
		for (int i = 0; i < poly->numverts; i++)
		{
			for (int k = 0; k < 3; k++)
			{
				mins[k] = fminf(mins[k], poly->verts[i][k]);
				maxs[k] = fmaxf(maxs[k], poly->verts[i][k]);
			}
		}
	}
}

/* The middle of a model and half its sides; half[3]: its way */
static void
R_ModelBox(const entity_t *e, const model_t *model, vec3_t center, vec3_t half[4])
{
	const dmdl_t *mdl = (const dmdl_t *)model->extradata;
	const int number = e->frame >= 0 && e->frame < mdl->num_frames ? e->frame : 0;
	const int before = e->oldframe >= 0 && e->oldframe < mdl->num_frames ? e->oldframe : 0;
	const daliasframe_t *frame = (const daliasframe_t *)((const byte *)mdl + mdl->ofs_frames + number * mdl->framesize);
	const daliasframe_t *old = (const daliasframe_t *)((const byte *)mdl + mdl->ofs_frames + before * mdl->framesize);
	vec3_t angles, axis[3];

	VectorCopy(e->angles, angles);
	angles[YAW] = -angles[YAW];
	R_AliasVectors(angles, axis[0], axis[1], axis[2]);
	VectorCopy(e->origin, center);
	for (int i = 0; i < 3; i++)
	{
		const float a = frame->translate[i], b = a + frame->scale[i] * 255;
		const float c = old->translate[i], d = c + old->scale[i] * 255;
		const float lo = fminf(fminf(a, b), fminf(c, d)), hi = fmaxf(fmaxf(a, b), fmaxf(c, d));

		/* R_CullAliasModel's vectors, the other way round */
		const vec3_t to = {axis[0][i], -axis[1][i], axis[2][i]};

		VectorMA(center, (lo + hi) * 0.5f, to, center);
		VectorScale(to, (hi - lo) * 0.5f, half[i]);
	}
	/* on its way from where it was */
	VectorSubtract(e->oldorigin, e->origin, half[3]);
}

static int
R_TestedModel(const entity_t *e, const model_t *model, qboolean front)
{
	vec3_t center, half[4];

	R_ModelBox(e, model, center, half);
	const float margin = e->flags & (RF_SHELL_RED | RF_SHELL_GREEN | RF_SHELL_BLUE |
		RF_SHELL_DOUBLE | RF_SHELL_HALF_DAM) ? 4.25f : 0.25f;
	if (front)
	{
		float scale = 1;

		/* see R_ApplyGLBuffer */
		if (e->flags & RF_WEAPONMODEL)
		{
			if (r_gunfov->value >= 0)
			{
				scale = tanf(r_newrefdef.fov_y * (M_PI / 360)) / tanf(r_gunfov->value * (M_PI / 360));
			}
			if (gl_lefthand->value == 1)
			{
				scale = -scale;
			}
		}
		OFGL_TestedFront(center, (const float (*)[3])half, 4, margin, scale);
		return false;
	}
	return OFGL_TestedBox(center, (const float (*)[3])half, 4, margin, false);
}

static void R_BlendLater(void);

/* All that is drawn after the world and compares its depth with it. */
static void
R_ListTested(void)
{
	memset(of_hidden_entities, 0, sizeof(of_hidden_entities));
	of_hidden = true;

	for (int i = 0; r_drawentities->value && i < r_newrefdef.num_entities; i++)
	{
		const entity_t *e = &r_newrefdef.entities[i];
		const model_t *model = e->model;
		vec3_t mins, maxs;
		int hidden;

		if (e->flags & RF_BEAM)
		{
			for (int k = 0; k < 3; k++)
			{
				mins[k] = fminf(e->origin[k], e->oldorigin[k]);
				maxs[k] = fmaxf(e->origin[k], e->oldorigin[k]);
			}
			hidden = R_TestedBounds(mins, maxs, e->frame * 0.5f + 1, false);
		}
		else if (!model)
		{
			hidden = R_TestedBounds(e->origin, e->origin, 24, false);
		}
		else if (model->type == mod_alias)
		{
			/* These are 16 times as near as they seem: always in front of the world. */
			hidden = R_TestedModel(e, model, (e->flags & (RF_WEAPONMODEL | RF_DEPTHHACK)) != 0);
		}
		else if (model->type == mod_brush)
		{
			if (!model->nummodelsurfaces)
			{
				continue;
			}
			const qboolean rotated = e->angles[0] || e->angles[1] || e->angles[2];
			if (rotated)
			{
				hidden = R_TestedBounds(e->origin, e->origin, model->radius + 1, model->of_seethrough);
			}
			else
			{
				VectorAdd(e->origin, model->mins, mins);
				VectorAdd(e->origin, model->maxs, maxs);
				hidden = R_TestedBounds(mins, maxs, 0.25f - 1, model->of_seethrough);	/* they are 1 too large */
			}
			if (model->of_seethrough)
			{
				/* Drawing it puts its translucent surfaces on the list of
				 * those of the world. They are drawn where they were made. */
				if (rotated || e->origin[0] || e->origin[1] || e->origin[2])
				{
					R_TestedBounds(model->mins, model->maxs, 0.25f - 1, true);
				}
				continue;
			}
		}
		else
		{
			const dsprite_t *sprite = (const dsprite_t *)model->extradata;
			const dsprframe_t *frame = &sprite->frames[(unsigned)e->frame % sprite->numframes];

			hidden = R_TestedBounds(e->origin, e->origin, abs(frame->origin_x) + abs(frame->origin_y) +
				frame->width + frame->height, false);
		}
		if (hidden)
		{
			of_hidden_entities[i >> 5] |= 1u << (i & 31);
		}
	}

	of_shown_particles = r_newrefdef.num_particles <= 0 ? 0 :
		OFGL_TestedParticles(r_newrefdef.particles->origin, sizeof(*r_newrefdef.particles), r_newrefdef.num_particles,
			OFGL_FarToNear() > 1);

	R_BlendLater();
	for (msurface_t **s = &r_alpha_surfaces; *s; )
	{
		vec3_t mins, maxs;

		R_SurfaceBounds(*s, mins, maxs);
		if (R_TestedBounds(mins, maxs, 0.25f, false))
		{
			*s = (*s)->texturechain;
		}
		else
		{
			s = &(*s)->texturechain;
		}
	}
}

/* Translucent surfaces of the world, blended when their turn comes from far to
 * near. All that they show is there and what hides them comes later: they need
 * no depth test, and the world needs no depth for them. But things are drawn
 * after the world. One that is wholly behind a surface, and in no part of the
 * world still to come, is drawn right before it. For others the surface has to
 * wait on r_alpha_surfaces, and so have the nearer ones in front of it. */
enum { BLEND_THINGS = 160, BLEND_WAIT = 64, BLEND_HIDDEN = 0xffff };
#define BLEND_APART(surface, thing) (~((surface) - (thing)) & 0x80808080u)

/* Entities that are drawn before a surface of the list, in its order */
static struct { unsigned short entity, draw; } of_blend_first[BLEND_THINGS];
static int of_blend_firsts;

static unsigned short *of_blend_textures;	/* those of R_DrawWorldFarToNear, 0: not now */

/* Is a part of the box behind the surface? */
static float
R_BlendReach(const cplane_t *plane, const vec3_t extent)
{
	return fabsf(plane->normal[0]) * extent[0] + fabsf(plane->normal[1]) * extent[1] + fabsf(plane->normal[2]) * extent[2];
}

/* Is all of a box behind the surface and drawn over by nothing that it hides?
 * What comes after the surface is on the near side of its node or of one above
 * it: the box must not reach there. at: a point of the surface */
static qboolean
R_BlendEarly(unsigned surf, const vec3_t at, const vec3_t center, const vec3_t extent)
{
	const mnode_t *node = r_worldmodel->nodes;

	while (node->contents == CONTENTS_NODE)
	{
		const cplane_t *plane = node->plane;
		const float eye = DotProduct(r_origin, plane->normal) - plane->dist;
		const float box = DotProduct(center, plane->normal) - plane->dist;
		const float reach = R_BlendReach(plane, extent) + 0.1f;
		const qboolean own = surf - node->firstsurface < node->numsurfaces;
		const qboolean front = own ? eye >= 0 : DotProduct(at, plane->normal) - plane->dist >= 0;

		if (eye >= 0 ? box > -reach : box < reach)	/* not all of it is on the far side */
		{
			if (own || front != (eye >= 0) || (front ? box < reach : box > -reach))
			{
				return false;
			}
		}
		if (own)
		{
			return true;
		}
		node = node->children[!front];
	}
	return false;
}

static inline qboolean
R_BlendBehind(const msurface_t *s, const vec3_t center, const vec3_t extent)
{
	const float *n = s->plane->normal;

	return (DotProduct(center, n) - s->plane->dist) * (s->flags & SURF_PLANEBACK ? -1 : 1) <
		fabsf(n[0]) * extent[0] + fabsf(n[1]) * extent[1] + fabsf(n[2]) * extent[2];
}

static unsigned of_blend_spot[MAX_PARTICLES];

/* The places of the particles behind a surface's plane, into of_blend_spot */
static int
R_BlendSpots(const msurface_t *s)
{
	static const vec3_t small = {2, 2, 2};
	const float side = s->flags & SURF_PLANEBACK ? -1 : 1;
	const float x = s->plane->normal[0] * side, y = s->plane->normal[1] * side, z = s->plane->normal[2] * side;
	const float dist = s->plane->dist * side + R_BlendReach(s->plane, small);
	const particle_t *p = r_newrefdef.particles;
	int count = 0;

	for (int i = r_newrefdef.num_particles < MAX_PARTICLES ? r_newrefdef.num_particles : MAX_PARTICLES; i > 0; i--, p++)
	{
		if (p->origin[0] * x + p->origin[1] * y + p->origin[2] * z < dist)
		{
			count += OFGL_TestedPlace(p->origin, small, true, &of_blend_spot[count]);
		}
	}
	return count;
}

/* The middle and half the size of a surface */
static const float *
R_BlendBox(unsigned surf)
{
	static struct { const msurface_t *surf; float box[6]; } known[256];
	static int map;
	const msurface_t *s = &r_worldmodel->surfaces[surf];
	float *box = known[surf & 255].box;

	if (known[surf & 255].surf != s || map != registration_sequence)
	{
		vec3_t mins, maxs;

		if (map != registration_sequence)
		{
			map = registration_sequence;
			memset(known, 0, sizeof(known));
		}
		R_SurfaceBounds(s, mins, maxs);
		for (int i = 0; i < 3; i++)
		{
			box[i] = (mins[i] + maxs[i]) * 0.5f;
			box[i + 3] = (maxs[i] - mins[i]) * 0.5f + 0.25f;
		}
		known[surf & 255].surf = s;
	}
	return box;
}

static void
R_BlendLater(void)
{
	static struct { vec3_t center, extent; unsigned place; short number, early; } things[BLEND_THINGS];
	static struct { const msurface_t *surf; unsigned place; } waits[BLEND_WAIT];
	int count = 0, waiting = 0, spots = 0, back = 0;
	const cplane_t *plane = NULL;	/* of of_blend_spot */
	unsigned last = of_draw_count;
	qboolean all = false;	/* too much to look at */

	of_blend_firsts = 0;
	while (last && (of_draws[last - 1].world || !R_Translucent(of_draws[last - 1].surf)))
	{
		last--;
	}
	if (!last)
	{
		return;
	}
	for (int i = 0; r_drawentities->value && i < r_newrefdef.num_entities; i++)
	{
		const entity_t *e = &r_newrefdef.entities[i];
		const model_t *model = e->model;
		float *center, *extent;

		if ((e->flags & (RF_WEAPONMODEL | RF_DEPTHHACK)) || R_EntityHidden(i))
		{
			continue;	/* in front of all, or not to be seen */
		}
		if (count == BLEND_THINGS)
		{
			all = true;
			break;
		}
		center = things[count].center;
		extent = things[count].extent;
		if (model && model->type == mod_alias && !(e->flags & RF_BEAM))
		{
			vec3_t half[4];

			R_ModelBox(e, model, center, half);
			for (int k = 0; k < 3; k++)
			{
				extent[k] = fabsf(half[0][k]) + fabsf(half[1][k]) + fabsf(half[2][k]) + fabsf(half[3][k]) + 4.25f;
			}
		}
		else if (model && model->type == mod_brush && !(e->flags & RF_BEAM))
		{
			if (!model->nummodelsurfaces)
			{
				continue;
			}
			vec3_t axis[3] = {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}};

			if (e->angles[0] || e->angles[1] || e->angles[2])
			{
				/* see R_DrawBrushModel */
				AngleVectors((float *)e->angles, axis[0], axis[1], axis[2]);
				VectorNegate(axis[1], axis[1]);
			}
			VectorCopy(e->origin, center);
			VectorClear(extent);
			for (int j = 0; j < 3; j++)
			{
				const float middle = (model->mins[j] + model->maxs[j]) * 0.5f, half = (model->maxs[j] - model->mins[j]) * 0.5f;

				for (int k = 0; k < 3; k++)
				{
					center[k] += axis[j][k] * middle;
					extent[k] += fabsf(axis[j][k]) * half;
				}
			}
		}
		else
		{
			float size = 32;

			if (e->flags & RF_BEAM)
			{
				size = e->frame * 0.5f + 1;
			}
			else if (model)
			{
				const dsprite_t *sprite = (const dsprite_t *)model->extradata;
				const dsprframe_t *frame = &sprite->frames[(unsigned)e->frame % sprite->numframes];

				size = abs(frame->origin_x) + abs(frame->origin_y) + frame->width + frame->height;
			}
			for (int k = 0; k < 3; k++)
			{
				const float to = e->flags & RF_BEAM ? e->oldorigin[k] : e->origin[k];

				center[k] = (e->origin[k] + to) * 0.5f;
				extent[k] = fabsf(e->origin[k] - to) * 0.5f + size;
			}
		}
		things[count].number = i;
		/* -1: not before its time */
		things[count].early = model && !(e->flags & (RF_BEAM | RF_TRANSLUCENT)) &&
			(model->type == mod_alias || (model->type == mod_brush && !model->of_seethrough)) ? 0 : -1;
		count += OFGL_TestedPlace(center, extent, true, &things[count].place);
	}

	for (unsigned k = last; k--; )	/* the list goes from near to far */
	{
		msurface_t *s = &r_worldmodel->surfaces[of_draws[k].surf];
		const float *center, *extent;
		unsigned place, box;
		qboolean wait = all;

		if (of_draws[k].world || !R_Translucent(of_draws[k].surf))
		{
			continue;
		}
		center = R_BlendBox(of_draws[k].surf);
		extent = center + 3;
		if (!OFGL_TestedPlace(center, extent, false, &place))
		{
			continue;
		}
		{
			const vec3_t half[3] = {{extent[0], 0, 0}, {0, extent[1], 0}, {0, 0, extent[2]}};

			if (OFGL_TestedBox(center, half, 3, 0.25f, -1))
			{
				of_blend_textures[k] = BLEND_HIDDEN;
				continue;
			}
		}
		for (int i = 0; i < count && !wait; i++)
		{
			wait = things[i].early <= 0 && !BLEND_APART(place, things[i].place) &&
				R_BlendBehind(s, things[i].center, things[i].extent) &&
				(things[i].early < 0 || !R_BlendEarly(of_draws[k].surf, center, things[i].center, things[i].extent));
		}
		for (int i = 0; i < waiting && !wait; i++)
		{
			/* in front of one that waits; those of one plane do not hide each other */
			wait = waits[i].surf->plane != s->plane && !BLEND_APART(place, waits[i].place);
		}
		if (!wait && of_shown_particles && r_newrefdef.num_particles > 0)
		{
			if (s->plane != plane || (s->flags & SURF_PLANEBACK) != back)
			{
				plane = s->plane;
				back = s->flags & SURF_PLANEBACK;
				spots = R_BlendSpots(s);
			}
			for (int i = 0; i < spots && !wait; i++)
			{
				wait = !BLEND_APART(place, of_blend_spot[i]);
			}
		}
		if (!wait)
		{
			for (int i = 0; i < count; i++)
			{
				if (!things[i].early && !BLEND_APART(place, things[i].place) &&
					R_BlendBehind(s, things[i].center, things[i].extent))
				{
					things[i].early = 1;
					of_blend_first[of_blend_firsts].entity = things[i].number;
					of_blend_first[of_blend_firsts++].draw = k;
				}
			}
			continue;
		}
		of_blend_textures[k] = 0;
		if (waiting < BLEND_WAIT && OFGL_TestedPlace(center, extent, true, &box))
		{
			waits[waiting].surf = s;
			waits[waiting++].place = box;
		}
		else
		{
			all = true;
		}
	}
	for (unsigned k = 0; k < last; k++)
	{
		if (of_draws[k].world || !R_Translucent(of_draws[k].surf))
		{
			continue;
		}
		if (of_blend_textures[k] == BLEND_HIDDEN)
		{
			of_blend_textures[k] = 0;
		}
		else if (!of_blend_textures[k])
		{
			msurface_t *s = &r_worldmodel->surfaces[of_draws[k].surf];

			s->texturechain = r_alpha_surfaces;
			r_alpha_surfaces = s;
		}
	}
}

/* All of them wait: the world is drawn in another order. */
static void
R_BlendAllLater(void)
{
	for (unsigned k = 0; k < of_draw_count; k++)
	{
		if (!of_draws[k].world && R_Translucent(of_draws[k].surf))
		{
			msurface_t *s = &r_worldmodel->surfaces[of_draws[k].surf];

			s->texturechain = r_alpha_surfaces;
			r_alpha_surfaces = s;
		}
	}
}

/* As R_DrawAlphaSurfaces. tested: it can be behind the sky's box. */
static void
R_BlendInOrder(msurface_t *s, int texture, qboolean tested)
{
	c_brush_polys++;
	if (!tested)
	{
		glDisable(GL_DEPTH_TEST);
	}
	glEnable(GL_BLEND);
	R_TexEnv(GL_MODULATE);
	R_UpdateGLBuffer(buf_alpha, texture, 0, 0, s->texinfo->flags & SURF_TRANS33 ? 0.33f : 0.66f);
	if (s->flags & SURF_DRAWTURB)
	{
		R_EmitWaterPolys(s);
	}
	else
	{
		R_DrawGLPoly(s);
	}
	R_ApplyGLBuffer();
	R_TexEnv(GL_REPLACE);
	glColor4f(1, 1, 1, 1);
	glDisable(GL_BLEND);
	glEnable(GL_DEPTH_TEST);
}

static qboolean
R_DrawWorldFarToNear(const entity_t *currententity)
{
	const struct of_walk_s *walk = r_worldmodel->of_walk;
	const float wide = tanf(r_newrefdef.fov_x * (M_PI / 360)), high = tanf(r_newrefdef.fov_y * (M_PI / 360));
	qboolean sky = false, pages_apart, beyond;
	int page = -1, depth = OFGL_DEPTH_WORLD, first = 0;
	static unsigned short textures[1024];

	if (!OFGL_FarToNear() || !gl_config.multitexture || gl_showtris->value || gl_shadows->value ||
		gl1_flashblend->value || gl_showbbox->value || of_draw_count > sizeof(textures) / sizeof(textures[0]))
	{
		return false;
	}
	for (unsigned k = 0; k < of_draw_count; k++)
	{
		const unsigned surf = of_draws[k].surf;
		int number = walk ? walk->faces[surf].image : r_worldmodel->surfaces[surf].of_image;

		if (number < 0)
		{
			number = R_TextureAnimation(currententity, r_worldmodel->surfaces[surf].texinfo) - gltextures;
		}
		textures[k] = gltextures[number].registration_sequence ? gltextures[number].texnum : 0;
	}
	if (!OFGL_WorldMixed(textures, of_draw_count, 4))
	{
		return false;
	}

	/* No point of the sky's box is nearer than that */
	OFGL_TestedBegin(r_origin, vright, vup, vpn,
		(r_farsee->value ? 4096 : 2300) / sqrtf(1 + wide * wide + high * high),
		&of_draws->world, sizeof(*of_draws), of_draw_count);
	for (unsigned k = 0; k < of_draw_count; k++)
	{
		if (!of_draws[k].world && !R_Translucent(of_draws[k].surf))
		{
			const msurface_t *s = &r_worldmodel->surfaces[of_draws[k].surf];
			const float side = s->flags & SURF_PLANEBACK ? -1 : 1;
			vec3_t mins, maxs, center, extent, normal;

			R_SurfaceBounds(s, mins, maxs);
			for (int i = 0; i < 3; i++)
			{
				center[i] = (mins[i] + maxs[i]) * 0.5f;
				extent[i] = (maxs[i] - mins[i]) * 0.5f + 0.25f;
				normal[i] = s->plane->normal[i] * side;
			}
			OFGL_TestedSurface(k, center, extent, normal, s->plane->dist * side);
		}
	}
	of_blend_textures = textures;
	R_ListTested();
	for (int i = 0; i < 6; i++)
	{
		sky |= skyrotate || (skymins[0][i] < skymaxs[0][i] && skymins[1][i] < skymaxs[1][i]);
	}
	beyond = OFGL_TestedEnd(sky) != 0;

	/* The sky hides what is behind its box: then it needs its depth, and the
	 * surfaces behind it their test. */
	R_EnableMultitexture(false);
	OFGL_StrictDepth(true);
	OFGL_SolidDepth(beyond ? OFGL_DEPTH_WRITE : OFGL_DEPTH_NONE);
	R_DrawSkyBox();
	glColor4f(1, 1, 1, 1);
	OFGL_SolidDepth(OFGL_DEPTH_WORLD);
	pages_apart = OFGL_WorldPagesApart();

	for (unsigned k = of_draw_count; k--; )
	{
		const of_draw_t *draw = &of_draws[k];
		msurface_t *s;

		if (!textures[k])
		{
			continue;
		}
		if (!draw->world && R_Translucent(draw->surf))
		{
			R_ApplyGLBuffer();
			R_EnableMultitexture(false);
			for (; first < of_blend_firsts && of_blend_first[first].draw == k; first++)
			{
				const int number = of_blend_first[first].entity;
				entity_t *e = &r_newrefdef.entities[number];

				OFGL_StrictDepth(false);
				OFGL_SolidDepth(OFGL_DEPTH_GL);
				if (e->model->type == mod_alias)
				{
					R_DrawAliasModel(e, e->model);
				}
				else
				{
					R_DrawBrushModel(e, e->model);
				}
				of_hidden_entities[number >> 5] |= 1u << (number & 31);	/* done */
				R_EnableMultitexture(false);
				glColor4f(1, 1, 1, 1);
				gl_state.currenttextures[0] = gl_state.currenttextures[1] = -1;
				OFGL_StrictDepth(true);
				OFGL_SolidDepth(depth);
			}
			R_BlendInOrder(&r_worldmodel->surfaces[draw->surf], textures[k], beyond);
			continue;
		}
		const int need = draw->world ? OFGL_DEPTH_WORLD : OFGL_TestedNeeds(k);
		if (need != depth)
		{
			R_ApplyGLBuffer();
			OFGL_SolidDepth(depth = need);
		}
		if (draw->world)
		{
			if (page < 0 || pages_apart)
			{
				page = r_worldmodel->surfaces[draw->surf].lightmaptexturenum;
			}
			c_brush_polys++;
			R_BufferWorldMixed(textures[k], page, draw->world);
			continue;
		}
		s = &r_worldmodel->surfaces[draw->surf];
		if (s->flags & SURF_DRAWTURB)
		{
			R_UpdateGLBuffer(buf_singletex, textures[k], 0, s->flags, 1);
			R_RenderBrushPoly(s);
		}
		else
		{
			R_UpdateGLBuffer(buf_mtex, textures[k], s->lightmaptexturenum, 0, 1);
			R_RenderLightmappedPoly(s);
		}
	}
	R_ApplyGLBuffer();
	R_EnableMultitexture(false);
	OFGL_SolidDepth(OFGL_DEPTH_GL);
	OFGL_StrictDepth(false);
	return true;
}
