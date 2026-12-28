/* The depth of a world drawn from far to near (of_tested.h): random worlds,
 * boxes and particles against a picture in which every polygon has its depth.
 *
 * A slow GPU of its own looks at single pixels. Its 1 / z is wrong by what the
 * real one's can be, and its polygons are up to half a pixel beside ours. At
 * every pixel of a particle:
 *  - a particle that was left out is hidden
 *  - for the others, the depth was cleared or drawn, and hides them there if and
 *    only if the depth of all polygons does
 *  - the sky hides what is behind it.
 * The same for points in boxes that stand for models (OFGL_TestedBox), but with
 * polygons that are where ours are: a box has no margin for that. */
#include "../../src/quake2/openfpga/of_gl1.c"
#define OFGL_SOURCE "../../src/quake2/openfpga/of_world.h"	/* included above */
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main

enum { POLYS = 1000, CORNERS = 8, PARTICLES = 5000, BOXES = 12, POINTS = 60 };

typedef struct
{
	int corners;
	double least, most;		/* 1 / z of its farthest and its nearest corner */
	double edge[CORNERS][3];	/* on the screen, positive inside */
	double plane[3];		/* 1 / z = plane * (x, y, 1) */
	double shift[2], wrong;		/* of the GPU's picture of it */
	int mode, patches;
	ofgl_rect_t patch[OFGL_PATCHES];
} poly_t;

static uint32_t rng = 1;
static poly_t poly[POLYS];
static ofgl_world_poly_t *list[POLYS];
static void *storage[POLYS];
static float verts[POLYS][CORNERS * 7], particle[PARTICLES][3], eye[3], axis[3][3];
static int polys, particles, beyond, scene;
static const char *what;	/* is being looked at, and its number */
static int which;
static double to[2], sky_inv;	/* 1 / z of the sky, 0: there is none */
static double beside, edge;	/* so many pixels are the GPU's polygons beside ours; what they cover by less than that is nothing */
static long pixels, hidden_pixels, left_out, kept, boxes_hidden, boxes_kept, without, patched, behind_sky, given_up;

static double
Real(double a, double b)
{
	rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
	return a + (b - a) * (rng / 4294967296.0);
}

static int Int(int n) { return (int)Real(0, n); }
static int Least(int a, int b) { return a < b ? a : b; }

/* The depth buffer keeps 12 digits of 1 / z. */
static double
Code(double inv)
{
	int e;
	if (inv <= 0) return 0;
	const double m = frexp(inv, &e);
	return ldexp(floor(m * 4096), e - 12);
}

static void
View(const double p[3], double out[3])
{
	for (int k = 0; k < 3; k++)
		out[k] = (p[0] - eye[0]) * axis[k][0] + (p[1] - eye[1]) * axis[k][1] + (p[2] - eye[2]) * axis[k][2];
}

/* A convex polygon around `middle`, in the plane of u and v */
static void
Polygon(int n, const double middle[3], const double u[3], const double v[3], int corners)
{
	poly_t *p = &poly[n];
	double at[CORNERS][3], c[3], angle[CORNERS], turn = Real(0, 6.28);

	/* The first ones are square to u and v, as most of the game's are. */
	const int square = corners == 4 && Int(3);
	for (int i = 0; i < corners; i++)
	{
		angle[i] = square ? (i + 0.5) * M_PI / 2 : turn + (i + Real(0, 0.8)) * 2 * M_PI / corners;
		const double a = square ? (cos(angle[i]) > 0 ? 1 : -1) : cos(angle[i]), b = square ? (sin(angle[i]) > 0 ? 1 : -1) : sin(angle[i]);
		for (int k = 0; k < 3; k++) verts[n][7 * i + k] = (float)(middle[k] + a * u[k] + b * v[k]);
	}
	/* clockwise for the eye */
	double from[3], normal[3] = {u[1] * v[2] - u[2] * v[1], u[2] * v[0] - u[0] * v[2], u[0] * v[1] - u[1] * v[0]};
	for (int k = 0; k < 3; k++) from[k] = middle[k] - eye[k];
	double right_up[3] = {axis[0][1] * axis[1][2] - axis[0][2] * axis[1][1], axis[0][2] * axis[1][0] - axis[0][0] * axis[1][2],
		axis[0][0] * axis[1][1] - axis[0][1] * axis[1][0]};
	const double hand = right_up[0] * axis[2][0] + right_up[1] * axis[2][1] + right_up[2] * axis[2][2];
	if ((normal[0] * from[0] + normal[1] * from[1] + normal[2] * from[2]) * hand > 0)
		for (int i = 0; i < corners / 2; i++) for (int k = 0; k < 3; k++)
		{
			const float swap = verts[n][7 * i + k];
			verts[n][7 * i + k] = verts[n][7 * (corners - 1 - i) + k];
			verts[n][7 * (corners - 1 - i) + k] = swap;
		}
	p->corners = corners;
	double farthest = 0, nearest = 1e9;
	for (int i = 0; i < corners; i++)
	{
		const double w[3] = {verts[n][7 * i], verts[n][7 * i + 1], verts[n][7 * i + 2]};
		View(w, at[i]);
		farthest = fmax(farthest, at[i][2]); nearest = fmin(nearest, at[i][2]);
	}
	p->least = farthest > 0 ? 1 / farthest : 0; p->most = nearest > 0 ? 1 / nearest : 1e9;
	for (int i = 0, j = corners - 1; i < corners; j = i++)
	{
		p->edge[i][0] = at[j][2] * at[i][1] - at[j][1] * at[i][2];
		p->edge[i][1] = at[j][0] * at[i][2] - at[j][2] * at[i][0];
		p->edge[i][2] = at[j][1] * at[i][0] - at[j][0] * at[i][1];
	}
	/* The plane: q * at = 1 in the view gives 1 / z = q * (x, y, 1). */
	double a[3], b[3];
	View(middle, c);
	for (int k = 0; k < 3; k++) { a[k] = u[0] * axis[k][0] + u[1] * axis[k][1] + u[2] * axis[k][2]; b[k] = v[0] * axis[k][0] + v[1] * axis[k][1] + v[2] * axis[k][2]; }
	const double q[3] = {a[1] * b[2] - a[2] * b[1], a[2] * b[0] - a[0] * b[2], a[0] * b[1] - a[1] * b[0]};
	const double d = q[0] * c[0] + q[1] * c[1] + q[2] * c[2];
	for (int k = 0; k < 3; k++) p->plane[k] = fabs(d) > 1e-9 ? q[k] / d : 0;
	p->shift[0] = Real(-1, 1) / to[0]; p->shift[1] = Real(-1, 1) / to[1];
	p->wrong = Real(-3, 3) / 65536;
	list[n] = OFGL_BuildWorldPoly(storage[n], verts[n], corners);
	assert(list[n]);
}

/* 1 / z of polygon n at a point of the view, 0: it is not there. right: without
 * the GPU's errors. Beside the polygon it is that of its end. */
static double
Depth(int n, double x, double y, double *right)
{
	const poly_t *p = &poly[n];
	const double sx = x + p->shift[0] * beside, sy = y + p->shift[1] * beside;
	for (int i = 0; i < p->corners; i++) 
		if (p->edge[i][0] * sx + p->edge[i][1] * sy + p->edge[i][2] < edge * (fabs(p->edge[i][0]) + fabs(p->edge[i][1]))) return 0;
	const double inv = *right = fmin(fmax(p->plane[0] * x + p->plane[1] * y + p->plane[2], p->least), p->most);
	return inv > 0 && inv <= 1 / 4.0 ? Code(inv + p->wrong) : 0;
}

static void
Check(int right, const char *rule, int px, int py, double inv, double all, double some, int seen)
{
	if (right) return;
	printf("FAILED: %s: world %d, %s %d, pixel %d %d of %dx%d, 1 / z %.7f, all depth %.7f, ours %.7f, polygon %d of %d (%d corners, %s, side %d, close %d, mode %d, %d parts)\n",
		rule, scene, what, which, px, py, ofgl_vp_w, ofgl_vp_h, inv, all, some, seen, polys,
		seen < 0 ? 0 : poly[seen].corners, seen >= 0 && list[seen] ? "world" : "other", seen < 0 ? 0 : ofgl_facing[seen].side,
		seen < 0 ? 0 : ofgl_facing[seen].close, seen < 0 ? 0 : poly[seen].mode, seen < 0 ? 0 : poly[seen].patches);
	exit(1);
}

/* A thing with 1 / z = inv at a pixel: what the picture shows with all depth,
 * and with the depth that was asked for. shown: it is drawn. */
static void
Pixel(int px, int py, double inv, int shown, double tolerance, int first, int last)
{
	const double x = (px + 0.5 - ofgl_vp_w * 0.5) / to[0], y = (ofgl_vp_h * 0.5 - py - 0.5) / to[1];
	const ofgl_span_t *band = &ofgl_depth_span[py / OFGL_BAND_ROWS];
	const int cleared = !ofgl_depth_parts || (px >= band->x0 && px < band->x1);
	double all = sky_inv, some = beyond ? sky_inv : 0;
	int known = cleared || beyond, seen_all = -1, seen_some = -1;

	for (int n = last; n >= first; n--)
	{
		const poly_t *p = &poly[n];
		double right;
		const double at = Depth(n, x, y, &right);
		if (at == 0) continue;
		/* The order is right: only the sky can be in front of it. */
		const int behind = right < sky_inv;
		if (!behind) { all = at; seen_all = n; }
		if (p->mode == OFGL_DEPTH_GL)
		{
			Check(known, "tested against old depth", px, py, inv, all, some, n);
			if (behind) continue;
		}
		seen_some = n;
		int drawn = p->mode != OFGL_DEPTH_NONE;
		for (int i = 0; i < p->patches; i++)
		{
			const ofgl_rect_t *r = &p->patch[i];
			drawn |= px >= r->x0 && px < r->x1 && py >= r->y0 && py < r->y1;
		}
		if (drawn) { some = at; known = 1; }
	}
	Check(seen_all == seen_some, "behind the sky, but seen", px, py, inv, all, some, seen_some);
	if (tolerance > 0 && fabs(inv - all) < tolerance) return;
	const int visible = inv >= all;
	pixels++; hidden_pixels += !visible;
	if (!shown)
	{
		Check(!visible, "left out, but visible", px, py, inv, all, some, seen_all);
		return;
	}
	Check(known, "compared with old depth", px, py, inv, all, some, seen_all);
	Check((inv >= some) == visible, visible ? "hidden, but visible with all depth" : "visible, but hidden with all depth", px, py, inv, all, some, seen_all);
}

/* The depth of each polygon, in the order in which they are drawn */
static void
Modes(void)
{
	beyond = OFGL_TestedEnd(sky_inv > 0);
	for (int n = polys - 1; n >= 0; n--)
	{
		poly_t *p = &poly[n];
		p->patches = 0;
		p->mode = list[n] ? ofgl_tested_depth(list[n], p->patch, &p->patches) : OFGL_TestedNeeds(n);
		without += p->mode == OFGL_DEPTH_NONE && !p->patches; patched += p->patches > 0;
	}
	/* What the sky could hide without its depth */
	behind_sky += beyond;
}

static void
Begin(double sky)
{
	static ofgl_world_poly_t *given[POLYS];
	for (int n = 0; n < polys; n++) given[n] = list[n] ? (ofgl_world_poly_t *)((uintptr_t)list[n] | (n & 15)) : NULL;
	OFGL_TestedBegin(eye, axis[0], axis[1], axis[2], (float)sky, given, sizeof(given[0]), polys);
	for (int n = 0; n < polys; n++)
	{
		if (list[n]) continue;
		/* A surface with its box and its plane */
		const ofgl_world_poly_t *p = (const ofgl_world_poly_t *)(((uintptr_t)storage[n] + 63) & ~(uintptr_t)63);
		float normal[3] = {p->plane[0], p->plane[1], p->plane[2]}, d = p->plane[3];
		if (normal[0] * eye[0] + normal[1] * eye[1] + normal[2] * eye[2] < d) { for (int k = 0; k < 3; k++) normal[k] = -normal[k]; d = -d; }
		OFGL_TestedSurface(n, p->center, p->extent, normal, d);
	}
}

static void
Particles(int exact, double sky)
{
	static uint8_t shown[PARTICLES];
	beside = 0.45; edge = 0;
	Begin(sky);
	const int left = OFGL_TestedParticles(particle[0], sizeof(particle[0]), particles, exact);
	assert(left <= particles);
	memset(shown, left < 0, particles);
	for (int i = 0; i < left; i++)
	{
		assert(ofgl_shown[i].number >= 0 && ofgl_shown[i].number < particles && (!i || ofgl_shown[i].number > ofgl_shown[i - 1].number));
		shown[ofgl_shown[i].number] = 1;
	}
	given_up += left < 0;
	if (left < 0) assert(ofgl_tested.all);
	Modes();
	for (int i = 0; i < particles; i++)
	{
		const double w[3] = {particle[i][0], particle[i][1], particle[i][2]};
		double at[3];
		View(w, at);
		/* The near plane is at 4. */
		if (at[2] < 4.001) continue;
		if (exact) { left_out += !shown[i]; kept += shown[i]; }
		what = exact ? "particle (exact way)" : "particle"; which = i;
		if (shown[i] && left >= 0)
		{
			int k = 0;
			while (ofgl_shown[k].number != i) k++;
			assert(fabs(ofgl_shown[k].z - at[2]) < 0.01);
		}
		if (shown[i] && sky_inv > 0 && at[2] > 1.02 / sky_inv) assert(beyond);
		const double size = 1.5 * (at[2] < 20 ? 1 : 1 + 0.004 * at[2]);
		const double inv = Code(1 / at[2] + ((i * 7919) % 1000 - 500) * 0.006 / 65536);
		const double x0 = ofgl_vp_w * 0.5 + at[0] / at[2] * to[0], x1 = ofgl_vp_w * 0.5 + (at[0] + size) / at[2] * to[0];
		const double y1 = ofgl_vp_h * 0.5 - at[1] / at[2] * to[1], y0 = ofgl_vp_h * 0.5 - (at[1] + size) / at[2] * to[1];
		const int c0 = (int)fmax(ceil(x0 - 0.95), 0), c1 = (int)fmin(floor(x1 - 0.05), ofgl_vp_w - 1);
		const int r0 = (int)fmax(ceil(y0 - 0.95), 0), r1 = (int)fmin(floor(y1 - 0.05), ofgl_vp_h - 1);
		/* All pixels of a small one, a grid with the edges of a large one */
		for (int y = r0; y <= r1; y += y < r1 && r1 - r0 > 12 ? Least(r1 - y, (r1 - r0) / 8) : 1)
			for (int x = c0; x <= c1; x += x < c1 && c1 - c0 > 12 ? Least(c1 - x, (c1 - c0) / 8) : 1)
				Pixel(x, y, inv, shown[i], 0, 0, polys - 1);
	}
}

static void
Boxes(double sky, double depth)
{
	static float center[BOXES][3], half[BOXES][3][3], margin[BOXES];
	static int hidden[BOXES];
	const int count = 1 + Int(BOXES);
	beside = 0; edge = 0.00008;	/* see ofgl_tested_lines */
	Begin(sky);
	for (int i = 0; i < count; i++)
	{
		const double z = Real(6, depth), x = Real(-1.2, 1.2) * z * ofgl_tested.view.x1, y = Real(-1.2, 1.2) * z * ofgl_tested.view.y1;
		const double size = Int(3) ? Real(2, 40) : Real(20, 200);
		for (int k = 0; k < 3; k++)
		{
			center[i][k] = (float)(eye[k] + x * axis[0][k] + y * axis[1][k] + z * axis[2][k]);
			for (int j = 0; j < 3; j++) half[i][j][k] = (float)(Real(-0.5, 0.5) * size);
		}
		margin[i] = (float)Real(0.25, 4);
		hidden[i] = OFGL_TestedBox(center[i], half[i], 3, margin[i], 0);
	}
	Modes();
	for (int i = 0; i < count; i++)
	{
		boxes_hidden += hidden[i] != 0; boxes_kept += !hidden[i];
		what = "box"; which = i;
		for (int j = 0; j < POINTS; j++)
		{
			double w[3], at[3];
			const double a = Int(2) ? Real(-1, 1) : 2 * Int(2) - 1, b = Int(2) ? Real(-1, 1) : 2 * Int(2) - 1, c = Int(2) ? Real(-1, 1) : 2 * Int(2) - 1;
			for (int k = 0; k < 3; k++) w[k] = center[i][k] + a * half[i][0][k] + b * half[i][1][k] + c * half[i][2][k];
			View(w, at);
			if (at[2] < 4.001) continue;
			const int px = (int)floor(ofgl_vp_w * 0.5 + at[0] / at[2] * to[0]), py = (int)floor(ofgl_vp_h * 0.5 - at[1] / at[2] * to[1]);
			if (px < 0 || px >= ofgl_vp_w || py < 0 || py >= ofgl_vp_h) continue;
			/* A box has no margin for the errors of 1 / z: what is nearly as
			 * near as a polygon can lose or win against it. */
			const double inv = 1 / at[2];
			if (sky_inv > 0 && !hidden[i] && at[2] > 1.02 / sky_inv) assert(beyond);
			Pixel(px, py, inv, !hidden[i], 14.0 / 65536 + inv * (1 / 1000.0) + 0.6 * inv * inv, 0, polys - 1);
		}
	}
}

/* A world of layers along an axis of the world: what is in a nearer one is in
 * front, wherever the eye looks. */
static double
World(int count, int thin)
{
	const int along = Int(3), sign = Int(2) ? 1 : -1;
	const int brushing = !thin && !Int(4);
	double front = brushing ? 1 : Real(-2, 20), depth;
	const double small = thin || !Int(3) ? 1 : Int(2) ? 0.3 : 0.1;	/* in a sparse world most things are seen */
	polys = 0;
	for (int k = 0; k < 3; k++) eye[k] = (float)(Int(4) ? Int(4000) - 2000 : Real(-2000, 2000));

	/* The view: mostly along that axis */
	double f[3], u[3], r[3], length = 0, roll = Int(3) ? 0 : Real(-0.3, 0.3);
	for (int k = 0; k < 3; k++) f[k] = k == along ? sign : Int(4) ? Real(-0.7, 0.7) : 0;
	for (int k = 0; k < 3; k++) length += f[k] * f[k];
	for (int k = 0; k < 3; k++) f[k] /= sqrt(length);
	double top[3] = {0, 0, 0}; top[(along + 1) % 3] = cos(roll); top[(along + 2) % 3] = sin(roll);
	const double dot = f[0] * top[0] + f[1] * top[1] + f[2] * top[2];
	length = 0;
	for (int k = 0; k < 3; k++) { u[k] = top[k] - dot * f[k]; length += u[k] * u[k]; }
	for (int k = 0; k < 3; k++) u[k] /= sqrt(length);
	r[0] = f[1] * u[2] - f[2] * u[1]; r[1] = f[2] * u[0] - f[0] * u[2]; r[2] = f[0] * u[1] - f[1] * u[0];
	for (int k = 0; k < 3; k++) { axis[0][k] = (float)r[k]; axis[1][k] = (float)u[k]; axis[2][k] = (float)f[k]; }

	static const int sizes[3][2] = {{640, 480}, {400, 300}, {320, 240}};
	const int size = Int(3);
	const double wide = Real(0.7, 1.3), high = wide * 0.75;
	ofgl_vp_x = ofgl_vp_y = 0; ofgl_vp_w = ofgl_fb_width = sizes[size][0]; ofgl_vp_h = ofgl_fb_height = sizes[size][1];
	ofgl_quick_rows = 96;
	memset(ofgl_proj, 0, sizeof(ofgl_proj));
	ofgl_proj[0] = (float)(1 / wide); ofgl_proj[5] = (float)(1 / high);
	to[0] = ofgl_vp_w * 0.5 / wide; to[1] = ofgl_vp_h * 0.5 / high;
	float *mv = OFGL_MV;
	memset(mv, 0, 16 * sizeof(float)); mv[15] = 1;
	for (int k = 0; k < 3; k++)
	{
		mv[4 * k] = axis[0][k]; mv[4 * k + 1] = axis[1][k]; mv[4 * k + 2] = -axis[2][k];
		mv[12] -= axis[0][k] * eye[k]; mv[13] -= axis[1][k] * eye[k]; mv[14] += axis[2][k] * eye[k];
	}

	for (depth = fmax(front, 1); polys < count; polys++)
	{
		/* The near plane, at 4, cuts a hole into some of the first ones. */
		const int close = brushing && polys < 3;
		const double layer = thin ? Real(0.5, 6) : close || Int(4) ? Real(2, 120) : Real(0.1, 3), at = depth + layer * 0.5, reach = at * wide * 1.8 + 30;
		double middle[3], a[3] = {0}, b[3] = {0};
		const int s = (along + 1) % 3, t = (along + 2) % 3, kind = thin ? 2 : close ? 1 : Int(3);
		const double large = close ? 1.1 : (Int(3) ? 0.35 : 1.1) * small;
		/* around the point where the view meets the layer */
		for (int k = 0; k < 3; k++) middle[k] = eye[k] + f[k] / fabs(f[along]) * at + (k == along ? 0 : close ? Real(-6, 6) : Real(-1, 1) * reach * (large > 1 ? 0.3 : 0.7));
		if (kind == 0) { a[s] = Real(0.1 * small, large) * reach; b[t] = Real(0.1 * small, large) * reach; }	/* across */
		else if (kind == 1) { a[along] = layer * 0.499; b[Int(2) ? s : t] = Real(0.1 * small, large) * reach; }	/* a floor, a wall */
		else	/* askew */
		{
			const double turn = Real(0, 6.28), up = Real(0.1 * small, large) * reach, tilt = fmin(1, layer * 0.3 / up);
			a[s] = cos(turn) * up; a[t] = sin(turn) * up; a[along] = Real(-1, 1) * tilt * up;
			b[s] = -sin(turn) * up * (thin ? 0.02 : Real(0.1, 1)); b[t] = cos(turn) * up * (thin ? 0.02 : Real(0.1, 1)); b[along] = Real(-1, 1) * tilt * up;
		}
		Polygon(polys, middle, a, b, kind == 1 || Int(2) ? 4 : 3 + Int(CORNERS - 2));
		if (kind != 1 && !Int(12)) list[polys] = NULL;	/* OFGL_TestedSurface */
		depth += layer + Real(0.05, thin ? 0.5 : 10);
	}
	return depth;
}

static void
Scatter(int count, double depth)
{
	double middle[3] = {0}, spread = 0;
	for (particles = 0; particles < count; particles++)
	{
		if (!particles || !Int(60))	/* another cloud, often on a polygon */
		{
			const int n = Int(polys);
			const double z = Int(6) ? Real(4, depth) : Real(4, 30), x = Real(-1, 1) * z / ofgl_proj[0], y = Real(-1, 1) * z / ofgl_proj[5];
			for (int k = 0; k < 3; k++) middle[k] = Int(2) ? eye[k] + x * axis[0][k] + y * axis[1][k] + z * axis[2][k] :
				verts[n][k] + (verts[n][14 + k] - verts[n][k]) * Real(0, 1);
			spread = Int(3) ? Real(1, 25) : Real(20, 300);
		}
		for (int k = 0; k < 3; k++) particle[particles][k] = (float)(middle[k] + Real(-spread, spread));
	}
}

int
main(void)
{
	const int scenes = getenv("SCENES") ? atoi(getenv("SCENES")) : 1500;
	if (getenv("SEED")) rng = (uint32_t)atoi(getenv("SEED")) * 2654435761u + 1;
	for (int n = 0; n < POLYS; n++) storage[n] = calloc(1, OFGL_WorldPolyBytes(CORNERS));
	for (int i = 0; i < scenes; i++)
	{
		scene = i;
		const double depth = World(2 + Int(i % 8 ? 60 : 250), 0), sky = Int(3) ? 0 : Real(0.3, 1.3) * depth;
		/* The sky is a little farther away than what is said of it. */
		sky_inv = sky > 20 ? 1 / (sky * 1.001) : 0;
		Scatter(1 + Int(i % 5 ? 300 : 1500), depth * 1.2);
		Particles(0, sky > 20 ? sky : 1.0e6);
		Particles(1, sky > 20 ? sky : 1.0e6);
		Boxes(sky > 20 ? sky : 1.0e6, depth * 1.1);
	}
	assert(pixels > scenes * 2000L && hidden_pixels > pixels / 8 && left_out > kept / 8 && boxes_hidden > scenes && boxes_kept > scenes);
	assert(without > patched / 4 && patched > scenes && behind_sky > scenes / 10 && !given_up);
	printf("PASS: %d worlds, %ld pixels as with all depth, %ld of them hidden; particles %ld drawn, %ld left out; boxes %ld and %ld; polygons without depth %ld, with a part %ld\n",
		scenes, pixels, hidden_pixels, kept, left_out, boxes_kept, boxes_hidden, without, patched);

	/* No room: then all is drawn, with all depth. */
	sky_inv = 0;
	World(990, 1);
	Scatter(4000, 3000);
	Particles(1, 1.0e6); assert(given_up == 1);	/* polygons in cells */
	Scatter(PARTICLES, 500);
	Particles(0, 1.0e6); assert(given_up == 2);	/* particles */
	Particles(1, 1.0e6); assert(given_up == 3);
	for (int n = 0; n < POLYS; n++) free(storage[n]);
	printf("PASS: too many polygons or particles\n");
	return 0;
}
