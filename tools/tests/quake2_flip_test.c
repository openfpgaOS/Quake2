/* Presentation by the GPU's own flips, with and without working ahead: the real
 * renderer against a model of the command queue, the GPU, the display and the
 * kernel's list of buffers. Time passes at random between the calls.
 *  - the GPU never draws into the picture on screen or into the one that waits
 *    for the vertical blank
 *  - the CPU writes pixels only when the GPU has nothing left to do
 *  - a command list keeps its words until the GPU has read it
 *  - the kernel never waits for a flip that is still in the software queue
 *  - no more than one picture is with the GPU besides the new one
 *  - every picture reaches the screen, in order.
 * Then the same functions with a clock and known loads (Orders): the way of
 * drawing that OFGL_FarToNear chooses has to be about as fast as the best one
 * of the three. */
#include "../../src/quake2/openfpga/of_gl1.c"
#define OFGL_SOURCE "../../src/quake2/openfpga/of_world.h"	/* included above */
/* The recording GPU of the renderer test gives way to the model below. */
#define OFQ2_Supports recording_Supports
#define OFQ2_QueueFrame recording_QueueFrame
#define OFQ2_QueueMark recording_QueueMark
#define OFQ2_RoomWaited recording_RoomWaited
#define OFQ2_QueueDrainTo recording_QueueDrainTo
#define of_video_acquire_next recording_acquire_next
#define of_video_buffer_addr recording_buffer_addr
#define of_video_wait_flip recording_wait_flip
#define OFQ2_FlipTo recording_FlipTo
#define OFQ2_FlipReached recording_FlipReached
#define OFQ2_DrawCommandList recording_DrawCommandList
#define OFQ2_Finish recording_Finish
#define OFQ2_Kick recording_Kick
#define OFQ2_KickNow recording_KickNow
#define OFQ2_BindFramebuffer recording_BindFramebuffer
#define OFQ2_ClearRect recording_ClearRect
#define OFQ2_DrawVertTriRGB recording_DrawVertTriRGB
#define OFQ2_DrawVertTriRGBPacked recording_DrawVertTriRGBPacked
#define OFQ2_VertTriCommit recording_VertTriCommit
#define OFQ2_DrawGeometryFan recording_DrawGeometryFan
#define OFQ2_SetFragmentControl recording_SetFragmentControl
#define main renderer_existing_main
#include "quake2_renderer_test.c"
#undef main
#undef OFQ2_Supports
#undef OFQ2_QueueFrame
#undef OFQ2_QueueMark
#undef OFQ2_RoomWaited
#undef OFQ2_QueueDrainTo
#undef of_video_acquire_next
#undef of_video_buffer_addr
#undef of_video_wait_flip
#undef OFQ2_FlipTo
#undef OFQ2_FlipReached
#undef OFQ2_DrawCommandList
#undef OFQ2_Finish
#undef OFQ2_Kick
#undef OFQ2_KickNow
#undef OFQ2_BindFramebuffer
#undef OFQ2_ClearRect
#undef OFQ2_DrawVertTriRGB
#undef OFQ2_DrawVertTriRGBPacked
#undef OFQ2_VertTriCommit
#undef OFQ2_DrawGeometryFan
#undef OFQ2_SetFragmentControl

enum { COMMANDS = 1 << 16, WATCHED = 320 * 24 };
typedef enum { GPU_DRAW, GPU_LIST, GPU_FLIP } kind_t;
typedef struct
{
	kind_t kind;
	int buffer;
	uint32_t flip, sum;
	const uint32_t *list;
	unsigned count;
} command_t;

static command_t commands[COMMANDS];
/* Commands written, moved from the software queue to the ring, executed */
static unsigned written, in_ring, executed;
static int target;				/* the draws' buffer */
static int on_screen, waiting = -1;		/* waiting: for the vertical blank */
static uint32_t flips, reached, shown, waiting_flip;
/* Chances per step of a vertical blank, a pump of the queue and a command */
static unsigned blanks, pumps, speed;
static int queued;				/* the software queue is on */
static int began_ahead, waits, cpu_writes, lists, streamed;
static uint32_t rng = 1;
static uint16_t before[3][WATCHED];
static int timed;				/* Orders: finished[] says when a flip is reached */
static uint32_t finished[4], started, gpu_us;
/* Orders: words that queue and ring hold, those of this picture and of the one
 * before with the GPU's time for them; how long the CPU waited for room */
enum { QUEUE = 49152 + 4096 };
static int words, last_words;
static uint32_t last_us, waited_us;

static unsigned
Random(unsigned n)
{
	rng ^= rng << 13; rng ^= rng >> 17; rng ^= rng << 5;
	return rng % n;
}

static uint16_t *
Buffer(int i)
{
	return i ? other_framebuffers[i - 1] : framebuffer;
}

static int
Index(const void *p)
{
	for (int i = 0; i < 3; i++)
	{
		if (p == Buffer(i)) return i;
	}
	return -1;
}

static uint32_t
Sum(const uint32_t *w, unsigned n)
{
	uint32_t sum = n;
	while (n--) sum = sum * 31u + *w++;
	return sum;
}

/* What the CPU drew itself since the last event */
static void
Watch(void)
{
	for (int i = 0; i < 3; i++)
	{
		if (!memcmp(before[i], Buffer(i), sizeof(before[i]))) continue;
		assert(executed == written && i != on_screen && i != waiting);
		memcpy(before[i], Buffer(i), sizeof(before[i]));
		cpu_writes++;
	}
}

static void
Blank(void)
{
	if (waiting < 0) return;
	Watch();
	assert(waiting_flip == shown + 1);	/* no picture is left out */
	on_screen = waiting; shown = waiting_flip; waiting = -1;
}

/* The next command of the ring; 0: none, or a flip that has to wait */
static int
Execute(void)
{
	if (executed == in_ring) return 0;
	Watch();
	const command_t *c = &commands[executed % COMMANDS];
	if (c->kind == GPU_FLIP)
	{
		if (waiting >= 0) return 0;
		assert(c->buffer != on_screen);
		waiting = c->buffer; waiting_flip = reached = c->flip;
	}
	else
	{
		assert(c->buffer != on_screen && c->buffer != waiting);
		if (c->kind == GPU_LIST) assert(Sum(c->list, c->count) == c->sum);
	}
	executed++;
	return 1;
}

static void
Pump(unsigned n)
{
	in_ring = written - in_ring > n ? in_ring + n : written;
}

static void
Time(unsigned steps)
{
	while (steps--)
	{
		unsigned r = Random(256);
		if (r < blanks) Blank();
		else if (r < blanks + pumps) Pump(1 + Random(16));
		else if (r < blanks + pumps + speed) Execute();
	}
}

static void
Write(kind_t kind, int buffer, uint32_t flip, const uint32_t *list, unsigned count)
{
	if (timed) return;
	Watch();
	assert(written - executed < COMMANDS && buffer >= 0 && buffer < 3);
	commands[written++ % COMMANDS] = (command_t){kind, buffer, flip,
		list ? Sum(list, count) : 0, list, count};
	if (!queued) in_ring = written;
}

/* The kernel's list of the buffers (video.c) */
static int k_display, k_ready = -1, k_kicked;
static void
Sync(void)
{
	k_display = on_screen;
	if (waiting >= 0) k_kicked = 1;
	if (k_ready >= 0 && (k_ready == on_screen || (k_kicked && waiting < 0)))
	{
		k_display = k_ready; k_ready = -1; k_kicked = 0;
	}
}
static int
Free(void)
{
	int i = 0;
	while (i == k_display || i == k_ready) i++;
	assert(i < 3);
	return i;
}
int
of_video_acquire_next(int index, uint32_t fence)
{
	if (timed)
	{
		if (index < 0) return 0;
		if ((int32_t)(finished[fence & 3] - now_us) > 0) now_us = finished[fence & 3];
		return (index + 1) % 3;
	}
	Sync();
	if (index < 0) return Free();
	waits += (int32_t)(reached - fence) < 0;
	while ((int32_t)(reached - fence) < 0)
	{
		/* Nothing pumps the software queue during this wait. */
		if (!Execute()) { assert(executed != in_ring); Blank(); }
	}
	Sync();
	k_ready = index; k_kicked = 1;
	Sync();
	return Free();
}
uint8_t *of_video_buffer_addr(int i) { return (uint8_t *)Buffer(i); }
void of_video_wait_flip(void) { while (waiting >= 0) Blank(); Sync(); }

int OFQ2_Supports(uint32_t cap)
{
	if (cap == OFQ2_CAP_FLIP || cap == OFQ2_CAP_INDEXED_FETCH) return 1;
	return recording_Supports(cap);
}
void OFQ2_QueueFrame(int drain)
{
	if (drain) in_ring = written;
	else began_ahead++;
}
uint32_t OFQ2_QueueMark(void) { return written; }
uint32_t OFQ2_RoomWaited(void)
{
	const uint32_t us = waited_us;
	waited_us = 0;
	return us;
}
void OFQ2_QueueDrainTo(uint32_t mark)
{
	assert((int32_t)(written - mark) >= 0);
	if ((int32_t)(mark - in_ring) > 0) in_ring = mark;
}
void OFQ2_Finish(void)
{
	in_ring = written;
	while (executed != written) if (!Execute()) Blank();
}
void OFQ2_Kick(void) { }
void OFQ2_KickNow(void) { }
uint32_t OFQ2_FlipTo(int index)
{
	if (timed)
	{
		/* The GPU starts when the first command comes and the last picture
		 * is done, and cannot finish before the CPU has written the last. */
		const uint32_t last = finished[flips & 3], from = (int32_t)(last - started) > 0 ? last : started;
		/* The CPU gets rid of the last word when no more than the queue holds
		 * is left, of this picture or of the one before as well. */
		const int over = words - QUEUE;
		const uint32_t room = over > 0 ? from + (uint32_t)((uint64_t)gpu_us * over / words) :
			last_words ? last - (uint32_t)((uint64_t)last_us * -over / last_words) : now_us;

		if ((int32_t)(room - now_us) > 0)
		{
			waited_us += room - now_us;
			now_us = room;
		}
		last_us = gpu_us; last_words = words;
		finished[++flips & 3] = (int32_t)(from + gpu_us - now_us) > 0 ? from + gpu_us : now_us;
		return flips;
	}
	/* One picture waits at most; ahead, one more is with the GPU. */
	if (ofgl_ahead_cv->value) assert(flips - reached <= 1);
	else assert(waiting < 0);
	Write(GPU_FLIP, index, ++flips, NULL, 0);
	return flips;
}
int OFQ2_FlipReached(uint32_t flip)
{
	if (timed) return (int32_t)(now_us - finished[flip & 3]) >= 0;
	Time(Random(4));
	return (int32_t)(reached - flip) >= 0;
}
void OFQ2_BindFramebuffer(uint8_t *fb, int stride) { (void)stride; target = Index(fb); }
void OFQ2_ClearRect(uint8_t *p, int stride, int w, int h, uint32_t c)
{
	(void)stride; (void)w; (void)h; (void)c;
	Write(GPU_DRAW, Index(p) >= 0 ? Index(p) : target, 0, NULL, 0);
}
int OFQ2_DrawVertTriRGB(const int16_t x[3], const int16_t y[3], const int32_t s[3],
	const int32_t t[3], const int32_t zi[3], const uint16_t rgb[3], const int32_t depth[3])
{
	(void)x; (void)y; (void)s; (void)t; (void)zi; (void)rgb; (void)depth;
	Write(GPU_DRAW, target, 0, NULL, 0);
	return 1;
}
int OFQ2_DrawVertTriRGBPacked(const uint32_t words[17])
{
	(void)words;
	Write(GPU_DRAW, target, 0, NULL, 0);
	return 1;
}
void OFQ2_VertTriCommit(void)
{
	assert(tri_open); tri_open = 0;
	Write(GPU_DRAW, target, 0, NULL, 0);
}
int OFQ2_DrawGeometryFan(const uint32_t *vertices, unsigned count, unsigned cull)
{
	(void)vertices; (void)count; (void)cull;
	Write(GPU_DRAW, target, 0, NULL, 0);
	streamed++;
	return 1;
}
int OFQ2_DrawCommandList(const uint32_t *words, unsigned count)
{
	Write(GPU_LIST, target, 0, words, count);
	lists++;
	return 1;
}
uint32_t OFQ2_SetFragmentControl(uint32_t c) { return c; }

enum { POLYS = 6, FRAMES = 300 };

static void
Run(int ahead)
{
	static float v[POLYS][4][7];
	void *storage[POLYS];
	ofgl_world_poly_t *polys[POLYS];
	uint32_t first = flips, presented = 0;

	written = in_ring = executed = 0;
	on_screen = 2; waiting = -1; k_ready = -1; k_kicked = 0;
	gpu_geometry = 1; gpu_fragment = Random(2);
	draw_buffer = 0;
	shown = reached = flips;
	assert(RI_InitContext(NULL) && ofgl_draw_index >= 0 && ofgl_ahead_cv->value == 1);
	ofgl_ahead_cv->value = ahead;
	for (int i = 0; i < 3; i++) memcpy(before[i], Buffer(i), sizeof(before[i]));
	for (int i = 0; i < POLYS; i++)
	{
		const float z = -32.0f - 16 * i;
		const float quad[4][7] = {{-4,-4,z,0,0,0,0}, {4,-4,z,1,0,0,0}, {4,4,z,1,1,0,0}, {-4,4,z,0,1,0,0}};
		memcpy(v[i], quad, sizeof(quad));
		setup_world_arrays(v[i][0]);
		storage[i] = malloc(OFGL_WorldPolyBytes(4));
		polys[i] = OFGL_BuildWorldPoly(storage[i], v[i][0], 4);
	}
	for (int frame = 0; frame < FRAMES; frame++)
	{
		Time(Random(40));
		if (ahead == 2) ofgl_ahead_cv->value = Random(2);	/* switched in the menu */
		if (frame && Random(19) == 0)	/* the first one holds a buffer from the start */
		{
			/* Nothing drawn: the picture on screen stays. */
			uint32_t old = flips;
			RI_EndFrame();
			assert(flips == old);
			continue;
		}
		if (Random(8))
		{
			/* The GPU fills with black only, other colours are the CPU's. */
			if (Random(12) == 0) ofgl_ClearColor(0.25f, Random(2) ? 0.5f : 0.75f, 0, 1);
			else ofgl_ClearColor(0, 0, 0, 1);
			ofgl_Clear(Random(3) ? GL_DEPTH_BUFFER_BIT : GL_DEPTH_BUFFER_BIT | GL_COLOR_BUFFER_BIT);
			Watch();
			OFGL_WorldFrame(Random(2));
			Watch();
			for (int batch = Random(3); batch >= 0; batch--)
			{
				ofgl_world_poly_t *list[POLYS];
				int n = 0;

				setup_world_arrays(v[0][0]);
				for (int i = 0; i < POLYS; i++)
				{
					if (Random(3) == 0) continue;
					if (Random(4) == 0)
					{
						/* as ofgl_world_colours() when a light changes */
						polys[i]->words[1 + 5 * Random(4)] ^= 0x10000u;
						polys[i]->words_serial++;
					}
					list[n++] = polys[i];
				}
				OFGL_DrawWorldPolys(list, n);
				Watch();
				Time(Random(20));
			}
		}
		for (int i = Random(4); i > 0; i--)
		{
			/* A piece of the status bar */
			ofgl_Disable(GL_TEXTURE_2D);
			ofgl_Color4f(Random(256) / 255.0f, Random(256) / 255.0f, 1, 1);
			int x = Random(300), y = Random(20);
			ofgl_blit_rect(x, y, x + 1 + Random(16), y + 1 + Random(4), 0, 0, 1, 1);
			ofgl_Enable(GL_TEXTURE_2D);
			Watch();
			Time(Random(4));
		}
		uint32_t old = flips;
		RI_EndFrame();
		Watch();
		assert(flips - old <= 1);
		presented += flips - old;
	}
	OFQ2_Finish();
	Blank();
	assert(shown == flips && flips - first == presented && presented > FRAMES / 2);
	for (int i = 0; i < POLYS; i++) free(storage[i]);
	RI_ShutdownContext();
}

/* Pictures 40 to 199 of a scene, in microseconds: the CPU works cpu + part, the
 * GPU gpu; from far to near more[0] for the CPU, saved[0] for the GPU, with the
 * exact way for particles more[1] and saved[1] on top. list: the words of a
 * picture each way. pause: once the system menu is open for 5 s. order:
 * ofgl_order; start: the way before the scene. Counts the pictures drawn each
 * way. */
static void
Play(int order, int start, int cpu, int gpu, const int more[2], const int saved[2], const int list[3], int uneven,
	int pause, int drawn[3], uint32_t *total)
{
	uint32_t from = 0;

	flips = 0; now_us = 123; started = 0;
	last_words = 0; last_us = waited_us = 0;
	memset(finished, 0, sizeof(finished));
	draw_buffer = 0;
	assert(RI_InitContext(NULL) && ofgl_draw_index >= 0 && ofgl_ahead_cv->value == 1);
	ofgl_order_cv->value = order;
	ofgl_far_to_near = start; ofgl_lag = 0;
	ofgl_vp_w = 640; ofgl_vp_h = 480;
	for (int frame = 0; frame < 200; frame++)
	{
		const int c = cpu + (uneven ? (int)Random(2 * uneven + 1) - uneven : 0), way = OFGL_FarToNear();

		assert(way >= 0 && way <= 2);
		/* A small picture is always drawn from near to far. */
		ofgl_vp_w = 320; ofgl_vp_h = 240;
		assert(OFGL_FarToNear() == (order == 2 ? 2 : order == 4));
		ofgl_vp_w = 640; ofgl_vp_h = 480;
		if (frame == 40) { from = now_us; memset(drawn, 0, 3 * sizeof(int)); }
		drawn[way]++;
		if (frame == 100) now_us += pause;
		now_us += c / 4;
		ofgl_Clear(GL_DEPTH_BUFFER_BIT);
		now_us += c / 20;
		OFGL_WorldFrame(1);
		now_us += c / 5;
		(void)ofgl_fb();
		started = now_us;
		now_us += c - c / 4 - c / 20 - c / 5 + (way ? more[0] : 0) + (way == 2 ? more[1] : 0);
		gpu_us = gpu - (way ? saved[0] : 0) - (way == 2 ? saved[1] : 0);
		words = list[way];
		RI_EndFrame();
	}
	*total = now_us - from - pause;
	ofgl_order_cv->value = 1;
	RI_ShutdownContext();
}

static void
Orders(void)
{
	static const int small[3] = {8000, 7000, 5000}, large[3] = {24000, 21500, 13000}, largest[3] = {40000, 36000, 24000};
	static const struct { int cpu, gpu, more[2], saved[2], uneven, pause, way, least; const int *list; } clear[] = {
		/* The GPU has far too much to do, the CPU has. */
		{12000, 30000, {1000, 1500}, {8000, 3000}, 0, 0, 2, 160},
		{30000, 20000, {1000, 1500}, {4000, 1000}, 0, 0, 0, 160},
		/* Balanced: going back would make the GPU the limit again. */
		{20000, 24000, {1000, 1500}, {4000, 1000}, 0, 0, 1, 160},
		{20000, 26000, {1000, 1500}, {8000, 1000}, 3000, 0, 1, 150},
		{20000, 33000, {1000, 2000}, {6000, 3000}, 0, 0, 2, 160},
		/* The GPU waits a little less than the exact way costs. */
		{20000, 28500, {1000, 2000}, {6000, 3000}, 0, 0, 1, 160},
		/* A system menu is forgotten after a few pictures. */
		{30000, 20000, {1000, 1500}, {4000, 1000}, 0, 5000000, 0, 150},
		{12000, 30000, {1000, 1500}, {8000, 3000}, 0, 5000000, 2, 150},
		{20000, 24000, {1000, 1500}, {4000, 1000}, 0, 5000000, 1, 140},
		/* The same with more commands than the queue holds: then the CPU
		 * waits while it draws. */
		{12000, 30000, {1000, 1500}, {8000, 3000}, 0, 0, 2, 160, large},
		{12000, 30000, {1000, 1500}, {8000, 3000}, 0, 0, 2, 160, largest},
		{30000, 20000, {1000, 1500}, {4000, 1000}, 0, 0, 0, 160, largest},
		{20000, 24000, {1000, 1500}, {4000, 1000}, 0, 0, 1, 160, large},
		{20000, 26000, {1000, 1500}, {8000, 1000}, 3000, 0, 1, 150, large},
		{20000, 33000, {1000, 2000}, {6000, 3000}, 0, 0, 2, 160, large},
		{20000, 28500, {1000, 2000}, {6000, 3000}, 0, 0, 1, 160, large}};
	uint32_t rule, fixed[3], sum = 0, best = 0;
	int drawn[3], scenes = 0;

	timed = 1; queued = 0; gpu_fragment = 1;
	for (int start = 0; start < 3; start++)
	{
		for (size_t i = 0; i < sizeof(clear) / sizeof(clear[0]); i++)
		{
			Play(1, start, clear[i].cpu, clear[i].gpu, clear[i].more, clear[i].saved, clear[i].list ? clear[i].list : small,
				clear[i].uneven, clear[i].pause, drawn, &rule);
			if (drawn[clear[i].way] < clear[i].least)
			{
				printf("FAILED: case %zu from way %d: %d %d %d pictures\n", i, start, drawn[0], drawn[1], drawn[2]);
				exit(1);
			}
		}
		/* The other settings do not ask. */
		static const int more[2] = {1000, 1500}, saved[2] = {8000, 3000};
		Play(2, start, 30000, 20000, more, saved, small, 0, 0, drawn, &rule); assert(drawn[2] == 160);
		Play(3, start, 12000, 30000, more, saved, large, 0, 0, drawn, &rule); assert(drawn[0] == 160);
		Play(4, start, 12000, 30000, more, saved, large, 0, 0, drawn, &rule); assert(drawn[1] == 160);
	}
	/* Slightly too much for the GPU: not worth the CPU's work */
	Play(1, 0, 20000, 20500, clear[0].more, clear[0].saved, small, 0, 0, drawn, &rule); assert(drawn[0] == 160);
	Play(1, 0, 20000, 20500, clear[0].more, clear[0].saved, large, 0, 0, drawn, &rule); assert(drawn[0] == 160);
	for (int i = 0; i < 400; i++)
	{
		const int cpu = 8000 + Random(30000), uneven = Random(cpu / 4);
		const int more[2] = {200 + Random(2300), 100 + Random(2400)}, saved[2] = {3000 + Random(7000), 200 + Random(2800)};
		const int gpu = saved[0] + saved[1] + 6000 + Random(28000), most = 6000 + Random(30000);
		const int list[3] = {most, most / 10 * 9, most / 10 * 6};
		const uint32_t seed = rng;

		Play(1, i % 3, cpu, gpu, more, saved, list, uneven, 0, drawn, &rule);
		uint32_t least = UINT32_MAX;
		for (int way = 0; way < 3; way++)
		{
			rng = seed;
			Play(way == 2 ? 2 : way ? 4 : 3, 0, cpu, gpu, more, saved, list, uneven, 0, drawn, &fixed[way]);
			if (fixed[way] < least) least = fixed[way];
		}
		/* At worst the CPU's extra work is for nothing, or it waits for a time
		 * that the rule leaves alone. */
		assert(rule <= least + least / 100 + 160 * 2500);
		sum += rule / 160; best += least / 160; scenes++;
	}
	assert(sum <= best + best / 50);
	printf("PASS: way of drawing in %d scenes: %u us a picture, the best fixed way each time: %u\n",
		scenes, sum / scenes, best / scenes);
	timed = 0;
}

int
main(void)
{
	static const unsigned rates[][3] = {	/* blanks, pumps, speed */
		{2, 20, 230}, {8, 8, 60}, {8, 40, 200}, {30, 4, 120}, {60, 60, 20}, {1, 1, 250}, {4, 0, 100}, {100, 30, 100}};
	int waits_of[2] = {0, 0}, ahead_of[2] = {0, 0}, writes = 0, all = 0;

	for (unsigned seed = 1; seed <= 6; seed++)
	for (unsigned r = 0; r < sizeof(rates) / sizeof(rates[0]); r++)
	for (queued = 0; queued < 2; queued++)
	for (int ahead = 0; ahead < 3; ahead++)
	{
		rng = seed * 7919u + r * 104729u + queued * 31u + 1;
		blanks = rates[r][0]; pumps = rates[r][1]; speed = rates[r][2];
		waits = began_ahead = cpu_writes = 0;
		Run(ahead);
		assert(ahead || !began_ahead);
		if (ahead < 2) { waits_of[ahead] += waits; ahead_of[ahead] += began_ahead; }
		writes += cpu_writes; all += FRAMES;
	}
	assert(ahead_of[1] > 1000 && writes > 1000 && lists > 1000 && streamed > 100 && waits_of[1] < waits_of[0]);
	printf("PASS: %d pictures in order on screen, %d of them begun ahead (waits of the kernel: %d, without: %d), "
		"%d command lists, %d streamed instead, %d pieces drawn by the CPU\n",
		all, ahead_of[1], waits_of[1], waits_of[0], lists, streamed, writes);
	Orders();
	return 0;
}
