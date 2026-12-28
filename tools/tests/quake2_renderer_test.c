/* Exercise the real mini-GL with a recording GPU and a host framebuffer. */
#include <assert.h>
#include <stdio.h>
#include <stdarg.h>
#ifndef OFGL_SOURCE
#define OFGL_SOURCE "../../src/quake2/openfpga/of_gl1.c"
#endif
#include OFGL_SOURCE

static uint16_t framebuffer[320 * 240];
static uint16_t other_framebuffers[2][320 * 240];
static int draw_buffer, surface_calls;
static ofq2_tri_state_t state;
static int draws, finishes, fast_textures;
enum { MAX_DRAWS = 256 };
static unsigned alpha_seen[MAX_DRAWS];
static int16_t triangle_x[MAX_DRAWS][3], triangle_y[MAX_DRAWS][3];
static int32_t triangle_s[MAX_DRAWS][3], triangle_t[MAX_DRAWS][3], triangle_zi[MAX_DRAWS][3], triangle_depth[MAX_DRAWS][3];
static uint16_t triangle_rgb[MAX_DRAWS][3];
static unsigned now_ms;
static cvar_t vars[21];
static struct of_capabilities caps;
static of_video_mode_t reported_mode = {320, 240, 640, OF_VIDEO_MODE_RGB565, 0};
static int display_mode, check_mode_error, set_mode_error, missing_surface;
static int reject_color_mode, color_mode_calls;
static int gpu_init_ok = 1, gpu_rgb = 1;
static int gpu_geometry, gpu_wide, gpu_fragment, gpu_lists, gpu_bare, gpu_palette;
static int pending_menu_quad;

void R_ApplyGLBuffer(void)
{
	if (!pending_menu_quad) return;
	pending_menu_quad = 0;
	ofgl_Disable(GL_TEXTURE_2D);
	ofgl_Color4f(1, 1, 1, 1);
	ofgl_blit_rect(10, 10, 18, 18, 0, 0, 1, 1);
	ofgl_Enable(GL_TEXTURE_2D);
}

void Com_Printf(const char *fmt, ...) { (void)fmt; }
cvar_t *Cvar_Set(const char *n, const char *v) { (void)n; (void)v; return NULL; }
cvar_t *Cvar_Get(const char *name, const char *value, int flags)
{
	int i = !strcmp(name, "ofgl_bisect");
	if (!strcmp(name, "ofgl_world")) i = 2;
	if (!strcmp(name, "ofgl_geometry")) i = 3;
	if (!strcmp(name, "ofgl_alias")) i = 4;
	if (!strcmp(name, "ofgl_fragment")) i = 5;
	if (!strcmp(name, "ofgl_hud_gpu")) i = 6;
	if (!strcmp(name, "ofgl_world_fetch")) i = 7;
	if (!strcmp(name, "ofgl_async_flip")) i = 8;
	if (!strcmp(name, "ofgl_shader")) i = 9;
	if (!strcmp(name, "gl1_overbrightbits")) i = 10;
	if (!strcmp(name, "ofgl_gpudlights")) i = 11;
	if (!strcmp(name, "ofgl_shader_intensity")) i = 12;
	if (!strcmp(name, "gl1_intensity")) i = 13;
	if (!strcmp(name, "ofgl_clear")) i = 14;
	if (!strcmp(name, "ofgl_tint")) i = 15;
	if (!strcmp(name, "ofgl_order")) i = 16;
	if (!strcmp(name, "ofgl_ahead")) i = 17;
	if (!strcmp(name, "ofgl_palette")) i = 19;
	if (!strcmp(name, "ofgl_guard")) i = 18;
	if (!strcmp(name, "of_texfilter")) i = 20;
	vars[i].value = strtof(value, NULL);
	(void)flags;
	return &vars[i];
}
unsigned of_time_ms(void) { return now_ms; }
static unsigned now_us;
unsigned of_time_us(void) { return now_us; }
const struct of_capabilities *of_get_caps(void) { return &caps; }
void of_video_init(void) { }
uint8_t *of_video_surface(void)
{
	surface_calls++;
	if (missing_surface) return NULL;
	return (uint8_t *)(draw_buffer ? other_framebuffers[draw_buffer - 1] : framebuffer);
}
void of_video_flip(void)
{
	assert(!pending_menu_quad); /* text must reach the outgoing frame */
	draw_buffer = (draw_buffer + 1) % 3;
}
void of_video_wait_flip(void) { }
void of_video_set_display_mode(int mode) { display_mode = mode; }
void of_video_set_color_mode(int mode)
{
	color_mode_calls++;
	if (!reject_color_mode) reported_mode.color_mode = mode;
}
int of_video_check_mode(const of_video_mode_t *a, of_video_mode_t *b)
{
	assert(a->color_mode == OF_VIDEO_MODE_RGB565);
	*b = *a; b->stride = a->width * 2;
	return check_mode_error;
}
int of_video_set_mode(const of_video_mode_t *a)
{
	(void)a; display_mode = OF_DISPLAY_FRAMEBUFFER;
	return set_mode_error;
}
void of_video_get_mode(of_video_mode_t *out)
{
	*out = reported_mode;
}
int gladLoadGLES1Loader(GLADloadproc proc) { (void)proc; return 1; }
int OFQ2_Init(int stride) { (void)stride; return gpu_init_ok; }
int OFQ2_Supports(uint32_t cap)
{
	if (cap == OFQ2_CAP_GEOMETRY) return gpu_geometry;
	if (cap == OFQ2_CAP_WIDE) return gpu_wide;
	if (cap == OFQ2_CAP_FRAGMENT) return gpu_fragment;
	/* GPU-queued flips have no host model here: the renderer keeps the kernel
	 * flip these tests check. Command lists: only those of models have one. */
	if (cap == OFQ2_CAP_FLIP) return 0;
	if (cap == OFQ2_CAP_INDEXED_FETCH) return gpu_lists;
	if (cap == OFQ2_CAP_BARE) return gpu_bare;
	if (cap == OFQ2_CAP_PALETTE) return gpu_palette;
	/* No material shader or lightmap unit: per-vertex lighting, as on the
	 * release core. */
	if (cap & (OFQ2_CAP_SHADER | OFQ2_CAP_LIGHTMAP)) return 0;
	return cap == OFQ2_CAP_VERT_TRI_RGB ? gpu_rgb : 1;
}
void OFQ2_QueueFrame(int drain) { (void)drain; }
uint32_t OFQ2_QueueMark(void) { abort(); }
uint32_t OFQ2_RoomWaited(void) { return 0; }
void OFQ2_QueueDrainTo(uint32_t mark) { (void)mark; abort(); }
static int gpu_tint, tint_calls, tint_alpha;
static uint16_t tint_rgb;
int OFQ2_SetTint(uint16_t rgb, int alpha)
{
	tint_calls++; tint_rgb = rgb; tint_alpha = alpha;
	return gpu_tint;
}
int OFQ2_SetShader(const ofq2_shader_t *s) { (void)s; abort(); }
uint32_t OFQ2_FastAlloc(uint32_t n, uint16_t fill) { (void)n; (void)fill; abort(); }
int OFQ2_FastUpload(uint32_t a, const void *p, uint32_t n, int f) { (void)a; (void)p; (void)n; (void)f; abort(); }
int OFQ2_FastUploadRect(uint32_t a, uint32_t dp, const void *p, uint32_t sp, uint32_t w, uint32_t r)
{ (void)a; (void)dp; (void)p; (void)sp; (void)w; (void)r; abort(); }
int OFQ2_LightmapBind(uint32_t a, unsigned p, unsigned s) { (void)a; (void)p; (void)s; abort(); }
int OFQ2_LightmapFace(uint32_t f) { (void)f; abort(); }
void OFQ2_LightmapFaceListed(uint32_t f) { (void)f; abort(); }
uint32_t OFQ2_SetFragmentControl(uint32_t c) { (void)c; abort(); }
int of_video_acquire_next(int idx, uint32_t fence) { (void)idx; (void)fence; abort(); }
uint8_t *of_video_buffer_addr(int idx) { (void)idx; abort(); }
uint32_t OFQ2_FlipTo(int idx) { (void)idx; abort(); }
int OFQ2_FlipReached(uint32_t token) { (void)token; return 0; }
void OFQ2_NotifyFlipRetired(void) { }
void OFQ2_SetFragment2D(void) { }
void OFQ2_RestoreFragment(void) { }
uint32_t OFQ2_TexGeneration(void) { return 1; }
void Com_Error(int code, const char *fmt, ...) { (void)code; (void)fmt; abort(); }
int OFQ2_HasFastTexMem(void) { return fast_textures; }
static int filter_now = -1;
void OFQ2_TextureFilter(int on) { filter_now = on; }
void OFQ2_Finish(void) { finishes++; }
void OFQ2_Shutdown(void) { OFQ2_Finish(); }
void OFQ2_Kick(void) { }
void OFQ2_KickNow(void) { }
void OFQ2_BindFramebuffer(uint8_t *fb, int stride) { (void)fb; (void)stride; }
/* What was written back last: a list that the GPU reads must be among it. */
static struct { const char *first, *end; } cleaned[256];
static unsigned cleans;
void OFQ2_CacheClean(const void *p, uint32_t n)
{
	cleaned[cleans % 256].first = p;
	cleaned[cleans++ % 256].end = (const char *)p + n;
}
/* What the GPU holds: the texels of the last upload, and its two palettes. */
static struct { uint16_t texel[64 * 64]; uint32_t n; } uploaded;
static uint16_t gpu_colors[2][256];
static int gpu_room = 1, palettes_sent;
void OFQ2_TexCreate(ofq2_texture_t *t, const void *p, uint16_t w, uint16_t h, uint32_t n)
{
	memset(t, 0, sizeof(*t)); t->width = w; t->height = h;
	t->flags = fast_textures ? 1 : 0;
	t->src = (const void *)(uintptr_t)n;
	uploaded.n = n;
	if (n <= sizeof(uploaded.texel)) memcpy(uploaded.texel, p, n);
}
int OFQ2_TexCreateIndexed(ofq2_texture_t *t, const uint8_t *index, uint16_t w, uint16_t h, int palette)
{
	assert(gpu_palette && fast_textures && !((uintptr_t)index & 3) && (palette | 1) == 1);
	if (!gpu_room) return 0;
	OFQ2_TexCreate(t, index, w, h, (uint32_t)w * h);
	t->flags |= OFQ2_TEX_INDEXED | (palette ? OFQ2_TEX_SECOND : 0);
	return 1;
}
int OFQ2_TexPalette(int palette, const uint16_t *colors)
{
	assert(gpu_palette && (palette | 1) == 1);
	memcpy(gpu_colors[palette], colors, sizeof(gpu_colors[0])); palettes_sent++;
	return 1;
}
static int textures_freed;
void OFQ2_TexFree(ofq2_texture_t *t, uint32_t n)
{
	assert(t->width && n && n == (uintptr_t)t->src);	/* made, not freed before, and all of it */
	memset(t, 0, sizeof(*t)); textures_freed++;
}
uint32_t OFQ2_TexRoom(void) { return 16u << 20; }
void OFQ2_TexBindDomain(const ofq2_texture_t *t) { (void)t; }
void OFQ2_ClearRect(uint8_t *p, int stride, int w, int h, uint32_t c)
{
	for (int y = 0; y < h; y++) memset(p + y * stride, (int)(c & 0xffu), w);
}
static int in_memory(const uint32_t *list, unsigned words)
{
	int found = 0;
	for (int i = 0; i < 256; i++)
		found |= (const char *)list >= cleaned[i].first && (const char *)(list + words) <= cleaned[i].end;
	return found && !((uintptr_t)list & 63);
}
/* The texture coordinates in the vertex slots (0x6B). They stay for the
 * vertices without any (0x6A, 0x6C) that come later. */
static uint32_t slot_coords[32][2];
static unsigned slots_filled;
static const uint32_t *run_texcoords(const uint32_t *list, const uint32_t *end)
{
	unsigned words = list[0] & 0xffffffu;
	assert(list[0] >> 24 == 0x6b && words && !(words & 1) && words <= 64 && list + 1 + words <= end);
	memset(slot_coords, 0xcd, sizeof(slot_coords));
	memcpy(slot_coords, list + 1, words * sizeof(*list));
	slots_filled = words / 2;
	return list + 1 + words;
}
/* A world polygon from its list: the vertices of 0x59 or 0x5D, then its fan as
 * single triangles. (A lit list, which starts with 0x66, has no model here.) */
static uint32_t geometry_raw[32][5], geometry_fine[32][6];
static int geometry_draws, fine_draws;
static void run_world_list(const uint32_t *w, unsigned n)
{
	const unsigned size = w[0] >> 24 == 0x5d ? 6 : 5, count = (w[0] & 0xffffffu) / size;
	assert(gpu_lists && (size == 6 ? gpu_wide : w[0] >> 24 == 0x59));
	assert(count >= 3 && count <= 32 && (w[0] & 0xffffffu) == count * size);
	assert(n == 1 + count * size + 2 * (count - 2));
	for (unsigned i = 0; i < count; i++)
	{
		const uint32_t *v = w + 1 + i * size;
		assert((v[0] & 0xffffu) == i);
		memcpy(size == 6 ? geometry_fine[i] : geometry_raw[i], v, size * sizeof(*v));
	}
	for (unsigned i = 1; i + 1 < count; i++)
	{
		const uint32_t *t = w + 1 + count * size + 2 * (i - 1);
		assert(t[0] == 0x5b000001u && (t[1] & 0x7fffu) == (i << 5 | (i + 1) << 10) && t[1] >> 15 <= 2);
	}
	geometry_draws++; fine_draws += size == 6;
}
int OFQ2_DrawCommandList(const uint32_t *w, unsigned n)
{
	assert(n && n <= 1024);
	if (w[0] >> 24 != 0x6b)
	{
		assert(((uintptr_t)w & 63) == 8 && in_memory(w - 2, n + 2));
		run_world_list(w, n);
		return 1;
	}
	/* the texture coordinates of the particles */
	assert(gpu_bare && in_memory(w, n));
	assert(run_texcoords(w, w + n) == w + n);
	return 1;
}
static int tri_states, blend_alphas;
static int blend_alpha = -1, blend_known = -1;	/* the GPU's, and what the emitter takes it for */
int OFQ2_SetTriState(const ofq2_tri_state_t *s) { state = *s; tri_states++; return 1; }
int OFQ2_ChangeTriState(const ofq2_texture_t *tex, uint8_t z_mode, int16_t x0, int16_t x1, int16_t y0, int16_t y1)
{
	assert(tri_states && x0 < x1 && y0 < y1);
	state.tex_addr = tex->addr; state.tex_width = tex->width;
	state.tex_w_mask = (uint16_t)(tex->width - 1); state.tex_h_mask = (uint16_t)(tex->height - 1);
	state.z_mode = z_mode;
	state.clip_x0 = x0; state.clip_x1 = x1; state.clip_y0 = y0; state.clip_y1 = y1;
	tri_states++;
	return 1;
}
int OFQ2_SetBlendAlpha(int alpha)
{
	if (!gpu_fragment) return 0;
	assert(alpha > 0 && alpha < 255);
	if (blend_known != alpha) blend_alpha = blend_known = alpha;
	blend_alphas++;
	return 1;
}
/* Recorded 0x5D packets: vertex words, then {0x5B000001, slot word} pairs. */
static struct { unsigned nverts, ntris; uint32_t words[6 * 32 + 2 * OFQ2_WIDE_BATCH_TRIANGLES]; } packets[64];
static int npackets, packet_open, list_packets, bare_packets, short_packets;
/* The numbers of all triangles in the order of drawing. */
static int sequence, triangle_order[MAX_DRAWS], packet_order[64][OFQ2_WIDE_BATCH_TRIANGLES];
static void packet_done(void)
{
	for (unsigned i = 0; i < packets[npackets].ntris; i++) packet_order[npackets][i] = sequence++;
	packet_open = 0; npackets++;
}
/* The same with the triangles from a list in memory. */
uint32_t *OFQ2_WideListBegin(unsigned count)
{
	if (!gpu_wide || !gpu_lists) return NULL;
	assert(!packet_open && npackets < 64 && count >= 3 && count <= 32);
	packets[npackets].nverts = count; packets[npackets].ntris = 0;
	memset(packets[npackets].words, 0xcd, sizeof(packets[npackets].words));
	packet_open = 2;
	return packets[npackets].words;
}
/* The vertices without texture coordinates, which are the first in the list.
 * Recorded like 0x5D packets with single triangles. */
static uint32_t bare_words[4 * 32 + 64];
static int slots_packet = -1;
uint32_t *OFQ2_BareListBegin(unsigned count, unsigned vertex_words)
{
	if (!gpu_bare) return NULL;
	assert(gpu_wide && gpu_lists && (vertex_words == 2 || vertex_words == 4));
	assert(!packet_open && npackets < 64 && count >= 3 && count <= 32);
	packets[npackets].nverts = count; packets[npackets].ntris = 0;
	memset(packets[npackets].words, 0xcd, sizeof(packets[npackets].words));
	memset(bare_words, 0xcd, sizeof(bare_words));
	packet_open = 2 + (int)vertex_words;
	return bare_words;
}
static void bare_list(const uint32_t *list, unsigned words)
{
	const uint32_t *end = list + words, *b = bare_words;
	uint32_t *w = packets[npackets].words;
	unsigned n = packets[npackets].nverts, ntris;
	assert(words <= 1024 && in_memory(list, words));
	list = run_texcoords(list, end);
	assert(slots_filled == n);
	for (unsigned i = 0; i < n; i++, w += 6)
	{
		if (packet_open == 4)
		{
			w[0] = (b[1] & 0xffff0000u) | i;
			w[1] = (uint32_t)(int16_t)b[0]; w[2] = (uint32_t)(int16_t)(b[0] >> 16);
			w[3] = (uint32_t)(int16_t)b[1];
			b += 2;
		}
		else { memcpy(w, b, 4 * sizeof(*w)); b += 4; }
		memcpy(w + 4, slot_coords[i], sizeof(slot_coords[i]));
	}
	short_packets += packet_open == 4; bare_packets++; list_packets++;
	slots_packet = -1;
	if (list == end)
	{
		/* only the corners: OFQ2_DrawSlots brings the triangles */
		slots_packet = npackets;
		packet_done();
		return;
	}
	ntris = *list & 0xffffffu;
	assert(*list++ >> 24 == 0x5b && ntris && ntris <= 127 && list + ntris == end);
	for (packets[npackets].ntris = ntris; ntris; ntris--, w += 2) { w[0] = 0x5b000001u; w[1] = *list++; }
	packet_done();
}
/* CPU triangles in between leave the corners as they are. */
int OFQ2_DrawSlots(const uint32_t *list, unsigned count)
{
	assert(gpu_bare && !packet_open && slots_packet >= 0 && slots_packet == npackets - 1 && count && count <= 127);
	assert(packets[slots_packet].ntris + count <= OFQ2_WIDE_BATCH_TRIANGLES);
	uint32_t *w = packets[slots_packet].words + 6 * packets[slots_packet].nverts + 2 * packets[slots_packet].ntris;
	for (unsigned i = 0; i < count; i++, w += 2)
	{
		packet_order[slots_packet][packets[slots_packet].ntris++] = sequence++;
		w[0] = 0x5b000001u; w[1] = list[i];
	}
	return 1;
}
void OFQ2_WideListCommit(const uint32_t *list, unsigned words)
{
	if (packet_open > 2) { bare_list(list, words); return; }
	assert(packet_open == 2);
	assert(words && !(words & 1) && words <= 2 * OFQ2_WIDE_BATCH_TRIANGLES);
	assert(in_memory(list, words));
	packets[npackets].ntris = words / 2;
	memcpy(packets[npackets].words + 6 * packets[npackets].nverts, list, words * sizeof(*list));
	packet_done(); list_packets++;
}
uint32_t *OFQ2_WideBatchBegin(unsigned count, unsigned triangle_count)
{
	if (!gpu_wide) return NULL;
	assert(!packet_open && npackets < 64);
	assert(count >= 3 && count <= 32 && triangle_count && triangle_count <= OFQ2_WIDE_BATCH_TRIANGLES);
	packets[npackets].nverts = count; packets[npackets].ntris = triangle_count;
	memset(packets[npackets].words, 0xcd, sizeof(packets[npackets].words));
	packet_open = 1;
	return packets[npackets].words;
}
void OFQ2_WideBatchCommit(void) { assert(packet_open == 1); packet_done(); }
/* 0x5D vertices in the worker's slots, and behind them the 0x5B triangles that
 * name them and the 0x60 states between those. */
static uint32_t wide_claim[6 * 32 + 64], wide_slot[32][6], wide_triangle[64][3][6];
static int wide_open, wide_triangles, wide_bare;
static unsigned wide_alpha[64], wide_room;
uint32_t *OFQ2_WideVerticesBegin(unsigned max_count, unsigned max_words)
{
	assert(gpu_wide && !wide_open && max_count >= 3 && max_count <= 32 && max_words <= 64);
	wide_open = max_count; wide_room = max_words; wide_bare = 0;
	memset(wide_claim, 0xcd, sizeof(wide_claim));
	return wide_claim;
}
uint32_t *OFQ2_BareVerticesBegin(unsigned max_count, unsigned max_words)
{
	assert(gpu_bare);
	uint32_t *w = OFQ2_WideVerticesBegin(max_count, max_words);
	wide_bare = 1;
	return w;
}
void OFQ2_BlendAlphaWords(uint32_t w[4])
{
	w[0] = 0x60000003u; w[1] = 0x80u | 3u << 3 | 5u; w[2] = 0; w[3] = 0;
}
void OFQ2_BlendAlphaSent(int alpha) { assert(alpha == blend_alpha); blend_known = alpha; }
static void vertices_commit(unsigned count, unsigned words)
{
	const unsigned size = wide_bare ? 4 : 6;
	assert(wide_open && count && count <= (unsigned)wide_open && words && words <= wide_room);
	assert(!wide_bare || slots_filled >= count);
	for (unsigned i = 0; i < count; i++)
	{
		assert((wide_claim[size * i] & 0xffffu) == i);
		memcpy(wide_slot[i] + 4, slot_coords[i], sizeof(slot_coords[i]));
		memcpy(wide_slot[i], wide_claim + size * i, size * sizeof(uint32_t));
	}
	for (const uint32_t *w = wide_claim + size * count, *end = w + words; w < end;)
	{
		if (w[0] == (wide_bare ? 0x60000001u : 0x60000003u))
		{
			/* one word: the tint words stay, those of the usual command */
			assert(gpu_fragment && (w[1] & ~0xff00u) == (0x80u | 3u << 3 | 5u));
			assert(wide_bare ? blend_known > 0 : !w[2] && !w[3]);
			blend_alpha = (int)(w[1] >> 8);
			assert(blend_alpha > 0 && blend_alpha < 255);
			w += wide_bare ? 2 : 4;
			continue;
		}
		assert(w[0] == 0x5b000001u && wide_triangles < 64);
		for (int i = 0; i < 3; i++)
		{
			assert(((w[1] >> (5 * i)) & 31) < count);
			memcpy(wide_triangle[wide_triangles][i], wide_slot[(w[1] >> (5 * i)) & 31], sizeof(wide_slot[0]));
		}
		wide_alpha[wide_triangles++] = !(state.flags & OFQ2_EMIT_BLEND) ? 255 :
			gpu_fragment ? (unsigned)blend_alpha : state.const_alpha;
		w += 2;
	}
	wide_open = 0;
}
void OFQ2_WideVerticesCommit(unsigned count, unsigned words) { assert(!wide_bare); vertices_commit(count, words); }
void OFQ2_BareVerticesCommit(unsigned count, unsigned words) { assert(wide_bare); vertices_commit(count, words); }
static int geometry_uploads;
static int geometry_clip_draws, geometry_attempts, geometry_fail_at;
static int object_attempts, object_fail_at;
static uint32_t geometry_clip[32][8];
static uint32_t geometry_triangles[256][3][8];
static unsigned geometry_triangle_uploads[256];
static ofq2_object_state_t object_state;
int OFQ2_SetObjectState(const ofq2_object_state_t *s)
{
	if (++object_attempts == object_fail_at) return 0;
	assert(!s->depth_256 || gpu_bare);
	object_state = *s;
	return 1;
}
int OFQ2_DrawGeometryFan(const uint32_t *vertices, unsigned count, unsigned cull)
{
	assert(count >= 3 && count <= 32 && cull <= 2);
	for (unsigned i = 0; i < count; i++) assert(vertices[i * 5] == i);
	memcpy(geometry_raw, vertices, count * 5 * sizeof(uint32_t));
	geometry_draws++;
	return 1;
}
int OFQ2_DrawClipIndexed(const uint32_t *vertices, unsigned count, uint32_t triangle)
{
	assert(count <= 3);
	if (++geometry_attempts == geometry_fail_at) return 0;
	for (unsigned i = 0; i < count; i++)
	{
		assert(vertices[i * 8] < 32);
		memcpy(geometry_clip[vertices[i * 8]], vertices + i * 8, 8 * sizeof(uint32_t));
	}
	geometry_uploads += count;
	assert(geometry_clip_draws < 256);
	for (int i = 0; i < 3; i++)
		memcpy(geometry_triangles[geometry_clip_draws][i],
			geometry_clip[(triangle >> (i * 5)) & 31], 8 * sizeof(uint32_t));
	geometry_triangle_uploads[geometry_clip_draws++] = count;
	geometry_draws++;
	return 1;
}
int OFQ2_DrawVertTriRGB(const int16_t x[3], const int16_t y[3],
	const int32_t s[3], const int32_t t[3], const int32_t zi[3],
	const uint16_t rgb[3], const int32_t depth[3])
{
	assert(draws < MAX_DRAWS);
	slots_filled = 0;	/* nobody may rely on the vertex slots after this */
	memcpy(triangle_x[draws], x, sizeof(triangle_x[draws]));
	memcpy(triangle_y[draws], y, sizeof(triangle_y[draws]));
	memcpy(triangle_s[draws], s, sizeof(triangle_s[draws]));
	memcpy(triangle_t[draws], t, sizeof(triangle_t[draws]));
	memcpy(triangle_zi[draws], zi, sizeof(triangle_zi[draws]));
	memcpy(triangle_depth[draws], depth, sizeof(triangle_depth[draws]));
	memcpy(triangle_rgb[draws], rgb, sizeof(triangle_rgb[draws]));
	triangle_order[draws] = sequence++;
	alpha_seen[draws++] = !(state.flags & OFQ2_EMIT_BLEND) ? 255 :
		gpu_fragment ? (assert(state.const_alpha == 128), blend_alpha) : state.const_alpha;
	for (int i = 0; i < 3; i++) assert(zi[i] > 0 && depth[i] > 0);
	(void)x; (void)y; (void)s; (void)t; (void)rgb;
	return 1;
}

int OFQ2_DrawVertTriRGBPacked(const uint32_t words[17])
{
	int16_t x[3], y[3]; int32_t s[3], t[3], zi[3], depth[3]; uint16_t rgb[3];
	for (int i = 0; i < 3; i++)
	{
		x[i] = (int16_t)words[i]; y[i] = (int16_t)(words[i] >> 16);
		s[i] = (int32_t)words[3+i]; t[i] = (int32_t)words[6+i];
		zi[i] = (int32_t)words[9+i]; depth[i] = (int32_t)words[14+i];
	}
	rgb[0] = (uint16_t)words[12]; rgb[1] = (uint16_t)(words[12] >> 16); rgb[2] = (uint16_t)words[13];
	return OFQ2_DrawVertTriRGB(x,y,s,t,zi,rgb,depth);
}

/* The 18 words of a triangle written in place. */
static uint32_t tri_words[18];
static int tri_open;
int OFQ2_VertTriReady(void) { return 1; }
uint32_t *OFQ2_VertTriBegin(void)
{
	assert(!tri_open); tri_open = 1;
	memset(tri_words, 0xcd, sizeof(tri_words)); tri_words[0] = 0;
	return tri_words;
}
void OFQ2_VertTriCommit(void)
{
	assert(tri_open && tri_words[0] == 0); tri_open = 0;
	OFQ2_DrawVertTriRGBPacked(tri_words + 1);
}

static void test_video_modes(void)
{
	int calls = surface_calls;
	check_mode_error = -1;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	check_mode_error = 0; set_mode_error = -1;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	set_mode_error = 0; reject_color_mode = 1;
	reported_mode.color_mode = OF_VIDEO_MODE_8BIT;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	reject_color_mode = 0; reported_mode.color_mode = OF_VIDEO_MODE_RGB565;
	reported_mode.stride = 320;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	reported_mode.stride = 641;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	reported_mode.stride = 640; reported_mode.width = 640;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	reported_mode.width = 320;
	/* A bad mode must be rejected before any framebuffer access. */
	assert(surface_calls == calls);
	missing_surface = 1;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	missing_surface = 0;
	/* Compatibility with a runtime that sets resolution first. */
	reported_mode.color_mode = OF_VIDEO_MODE_8BIT;
	calls = color_mode_calls;
	assert(RI_InitContext(NULL) && color_mode_calls == calls + 1);
	assert(ofgl_fb_stride == 640);
	RI_ShutdownContext();
	gpu_init_ok = 0;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	gpu_init_ok = 1; gpu_rgb = 0;
	assert(!RI_InitContext(NULL) && display_mode == OF_DISPLAY_TERMINAL);
	assert(!ofgl_zbuf && !ofgl_gpu_ok);
	gpu_rgb = 1;
}

static void test_framebuffers(void)
{
	uint8_t *first = ofgl_fb();
	int calls = surface_calls;
	assert(ofgl_fb() == first && (uint8_t *)ofgl_fb16() == first);
	assert(surface_calls == calls);
	pending_menu_quad = 1;
	RI_EndFrame();
	uint8_t *second = ofgl_fb();
	assert(first != second && surface_calls == calls + 1);
	assert(((uint16_t *)first)[10 * 320 + 10] == 0xffff);
	assert(((uint16_t *)second)[10 * 320 + 10] == 0);
	RI_EndFrame();
	assert(ofgl_fb() != first && ofgl_fb() != second);
	RI_EndFrame();
	assert(ofgl_fb() == first && surface_calls == calls + 3);
}

static void test_particles(void)
{
	float xyz[9][3];
	uint8_t rgba[9][4];
	for (int i = 0; i < 9; i++)
	{
		xyz[i][0] = i % 3 == 1 ? 1 : -1;
		xyz[i][1] = i % 3 == 2 ? 1 : -1;
		xyz[i][2] = -8;
		memset(rgba[i], 255, 3);
		rgba[i][3] = i < 3 ? 0 : i < 6 ? 128 : 224;
	}
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	ofgl_Frustumf(-1, 1, -0.75f, 0.75f, 1, 4096);
	ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadIdentity();
	ofgl_Viewport(0, 0, 320, 240);
	ofgl_EnableClientState(GL_VERTEX_ARRAY);
	ofgl_EnableClientState(GL_COLOR_ARRAY);
	ofgl_VertexPointer(3, GL_FLOAT, 0, xyz);
	ofgl_ColorPointer(4, GL_UNSIGNED_BYTE, 0, rgba);
	ofgl_Disable(GL_TEXTURE_2D); ofgl_Enable(GL_BLEND);
	draws = 0;
	ofgl_DrawArrays(GL_TRIANGLES, 0, 9);
	assert(draws == 2 && alpha_seen[0] == 128 && alpha_seen[1] == 224);
	draws = 0;
	ofgl_DrawArrays(GL_TRIANGLES, 6, 3);
	assert(draws == 1 && alpha_seen[0] == 224);
	GLushort indices[] = {6, 7, 8, 3, 4, 5};
	draws = 0;
	ofgl_DrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
	assert(draws == 2 && alpha_seen[0] == 224 && alpha_seen[1] == 128);
	ofgl_DisableClientState(GL_VERTEX_ARRAY);
	ofgl_DisableClientState(GL_COLOR_ARRAY);
}

static void test_clip_colour(void)
{
	const ofgl_plane_t before = ofgl_cplane[0];
	ofgl_cvert_t in[3] = {
		{.x = -1, .z = -1, .rgb = 0xf800, .a = 0, .clipcode = 1},
		{.x = 1, .z = 1, .rgb = 0x001f, .a = 255},
		{.y = 1, .z = 1, .rgb = 0x001f, .a = 255}
	}, out[OFGL_CLIP_MAX];
	ofgl_cplane[0] = (ofgl_plane_t){0, 0, 1, 0};
	int n = ofgl_clip_plane(0, in, 3, out), clipped = 0;
	ofgl_cplane[0] = before;
	assert(n == 4);
	for (int i = 0; i < n; i++)
	{
		if (out[i].z == 0)
		{
			assert(out[i].rgb == 0x8010 && out[i].a == 128);
			clipped++;
		}
	}
	assert(clipped == 2);
}

static void test_close_triangles(void)
{
	const float screen[3][2] = {{-100, -400}, {50, 100}, {480, 600}};
	float xyz[3][3];
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	ofgl_Frustumf(-1, 1, -0.75f, 0.75f, 1, 4096);
	ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadIdentity();
	ofgl_Viewport(0, 0, 320, 240);
	ofgl_EnableClientState(GL_VERTEX_ARRAY);
	ofgl_DisableClientState(GL_COLOR_ARRAY);
	ofgl_Disable(GL_TEXTURE_2D); ofgl_Disable(GL_BLEND); ofgl_Disable(GL_CULL_FACE);
	ofgl_Color4f(1, 1, 1, 1);
	const float first_z[] = {8.0f, 0.5f, -2.0f, 0.0f};
	for (int near = 0; near < 4; near++)
	{
		for (int i = 0; i < 3; i++)
		{
			float z = i == 0 ? first_z[near] : 8.0f;
			xyz[i][0] = (screen[i][0] - 159.5f) * z / 160.0f;
			xyz[i][1] = -(screen[i][1] - 119.5f) * z / 160.0f;
			xyz[i][2] = -z;
		}
		ofgl_VertexPointer(3, GL_FLOAT, 0, xyz);
		draws = 0;
		ofgl_DrawArrays(GL_TRIANGLES, 0, 3);
		assert(draws > 0);
		for (int tri = 0; tri < draws; tri++)
		{
			int lo = triangle_y[tri][0], hi = lo;
			for (int i = 0; i < 3; i++)
			{
				int y = triangle_y[tri][i];
				if (y < lo) lo = y;
				if (y > hi) hi = y;
			}
			/* OS30's subpixel edge divider has a 13-bit denominator. */
			assert(hi - lo < 8192);
			assert(lo >= -128 * 16 && hi <= (240 + 128) * 16);
		}
	}
	ofgl_DisableClientState(GL_VERTEX_ARRAY);
}

static void test_winding_and_nonfinite(void)
{
	float xyz[3][3] = {{-1, -1, -8}, {1, -1, -8}, {-1, 1, -8}};
	GLushort indices[] = {0, 1, 2, 0, 2, 1};
	ofgl_EnableClientState(GL_VERTEX_ARRAY);
	ofgl_VertexPointer(3, GL_FLOAT, 0, xyz);
	ofgl_Enable(GL_CULL_FACE);
	for (int front = 0; front < 2; front++)
	{
		ofgl_FrontFace(front ? GL_CW : GL_CCW);
		for (int face = 0; face < 2; face++)
		{
			ofgl_CullFace(face ? GL_BACK : GL_FRONT);
			draws = 0;
			ofgl_DrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
			assert(draws == 1);
		}
	}
	ofgl_Disable(GL_CULL_FACE);
	draws = 0;
	ofgl_DrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
	assert(draws == 2);
	/* Invalid projections must never reach fixed-point conversion or the GPU. */
	const uint32_t invalid[] = {0x7fc00000u, 0x7f800000u, 0xff800000u};
	for (unsigned i = 0; i < sizeof(invalid) / sizeof(invalid[0]); i++)
	{
		memcpy(&xyz[0][0], &invalid[i], sizeof(float));
		draws = 0;
		ofgl_DrawArrays(GL_TRIANGLES, 0, 3);
		assert(draws == 0);
	}
	ofgl_FrontFace(GL_CCW); ofgl_CullFace(GL_FRONT);
	ofgl_DisableClientState(GL_VERTEX_ARRAY);
}

static void test_texture_lifetime(void)
{
	uint32_t pixels[32 * 32];
	GLuint id = 42;
	memset(pixels, 255, sizeof(pixels));
	ofgl_active_tmu = 0; ofgl_store_texture = 2;
	ofgl_BindTexture(GL_TEXTURE_2D, id);
	ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	unsigned bytes = ofgl_3d_tex_bytes;
	assert(bytes > 0);
	int before = finishes;
	ofgl_gpu_pending = 1;
	ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	assert(finishes > before && ofgl_3d_tex_bytes == bytes);
	ofgl_DeleteTextures(1, &id);
	assert(ofgl_3d_tex_bytes == 0 && !ofgl_tex[id].gtex_valid);
	fast_textures = 1;
	ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 32, 32, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	assert(!ofgl_tex[id].texels && ofgl_tex[id].gtex_valid);
	ofgl_DeleteTextures(1, &id);
	assert(!ofgl_tex[id].gtex_valid && ofgl_tex[id].w == 0);
	fast_textures = 0;
}

static void upload8(GLuint id, const uint8_t *index, const uint32_t *colors, int w, int h, int palette)
{
	ofgl_palette_cv->value = palette;
	ofgl_store_texture = 2;
	ofgl_BindTexture(GL_TEXTURE_2D, id);
	assert(OFGL_TexImage8(w, h, index, colors));
}

/* One byte a texel: with the palettes that the GPU has got, every texel is the
 * RGB565 one of the other way. Three sets of colours for two palettes. */
static void test_palette_textures(void)
{
	static uint8_t raw[64 * 64 + 8], *index;
	static uint16_t texel[64 * 64];
	static const int sizes[][2] = {{64, 64}, {32, 16}, {8, 64}, {4, 2}, {1, 1}, {2, 1}};
	uint32_t colors[3][256];
	int kept = ofgl_palette_cv->value, indexed = 0;
	ofgl_active_tmu = 0; fast_textures = gpu_palette = gpu_room = 1; palettes_sent = 0;
	srand(6);
	for (int s = 0; s < 3; s++)
	{
		for (int i = 0; i < 256; i++) colors[s][i] = 0xff000000u | (uint32_t)rand() << 1;
		colors[s][255] &= 0x00ffffffu;	/* transparent */
		colors[s][7] = 0xff000000u;		/* black, not to be taken for it */
	}
	for (int round = 0; round < 60; round++)
	{
		const int set = round % 2, w = sizes[round % 6][0], h = sizes[round % 6][1];
		index = raw + round % 5;	/* any alignment */
		for (int i = 0; i < w * h; i++) index[i] = (uint8_t)(i & 3 ? rand() : i & 4 ? 255 : 7);
		upload8(50, index, colors[set], w, h, 0);
		assert(uploaded.n == 2u * w * h && OFGL_TextureBytes(50) == uploaded.n && !(ofgl_tex[50].gtex.flags & OFQ2_TEX_FORMAT));
		memcpy(texel, uploaded.texel, uploaded.n);
		upload8(60 + round % 7, index, colors[set], w, h, 1);
		const ofgl_tex_t *t = &ofgl_tex[60 + round % 7];
		assert(uploaded.n == (uint32_t)w * h && OFGL_TextureBytes(60 + round % 7) == uploaded.n && !t->texels && t->gtex_valid && t->w == w && t->h == h);
		const uint16_t *palette = gpu_colors[t->gtex.flags & OFQ2_TEX_SECOND ? 1 : 0];
		assert(t->gtex.flags & OFQ2_TEX_INDEXED);
		for (int i = 0; i < w * h; i++) assert(palette[((const uint8_t *)uploaded.texel)[i]] == texel[i]);
		ofgl_setup_tri_state(&t->gtex, 255);	/* and the draws say so */
		assert(state.tex_format == (t->gtex.flags & OFQ2_TEX_FORMAT));
		ofgl_setup_tri_state(&ofgl_tex[50].gtex, 255);
		assert(!state.tex_format);
		indexed++;
	}
	assert(palettes_sent == 2 && ofgl_pal[0].users + ofgl_pal[1].users == 7 && ofgl_pal[0].users && ofgl_pal[1].users);
	/* A third set of colours has to wait until one palette is free. */
	index = raw;
	upload8(70, index, colors[2], 16, 16, 1);
	assert(uploaded.n == 512 && palettes_sent == 2 && !(ofgl_tex[70].gtex.flags & OFQ2_TEX_FORMAT));
	const int freed = ofgl_tex[60].gtex.flags & OFQ2_TEX_SECOND, other = freed ? 0 : 1;
	const uint16_t first = gpu_colors[other][3];
	for (GLuint id = 60; id < 67; id++) if ((ofgl_tex[id].gtex.flags & OFQ2_TEX_SECOND) == freed) ofgl_DeleteTextures(1, &id);
	assert(!ofgl_pal[!other].users && ofgl_pal[other].users);
	upload8(70, index, colors[2], 16, 16, 1);
	assert(uploaded.n == 256 && palettes_sent == 3 && ofgl_pal[!other].users == 1 && gpu_colors[other][3] == first);
	assert(gpu_colors[!other][3] == ofgl_texel565(colors[2][3]));
	upload8(70, index, colors[2], 16, 16, 1);	/* the same number again */
	assert(ofgl_pal[!other].users == 1);
	/* Another size, no room, no palette: as before. */
	for (int way = 0; way < 3; way++)
	{
		gpu_room = way != 1; gpu_palette = way != 2;
		const int w = way ? 16 : 24;
		upload8(71, index, colors[2], w, 16, 1);
		assert(uploaded.n == 2u * ofgl_tex[71].w * 16 && !(ofgl_tex[71].gtex.flags & OFQ2_TEX_FORMAT) && ofgl_pal[!other].users == 1);
	}
	gpu_palette = 1;
	for (GLuint id = 50; id < 72; id++) ofgl_DeleteTextures(1, &id);
	assert(!ofgl_pal[0].users && !ofgl_pal[1].users && indexed == 60);
	fast_textures = gpu_palette = 0; ofgl_palette_cv->value = (float)kept;
}

static void test_rejection_and_cache_collisions(void)
{
	float xyz[513][3] = {{0}};
	uint8_t rgba[513][4] = {{0}};
	const GLushort indices[] = {0, 256, 512};
	xyz[0][0] = -1; xyz[0][1] = -1; xyz[0][2] = -8;
	xyz[256][0] = 1; xyz[256][1] = -1; xyz[256][2] = -8;
	xyz[512][0] = -1; xyz[512][1] = 1; xyz[512][2] = -8;
	memset(rgba[0], 255, 4); memset(rgba[256], 255, 4); memset(rgba[512], 255, 4);
	ofgl_EnableClientState(GL_VERTEX_ARRAY);
	ofgl_EnableClientState(GL_COLOR_ARRAY);
	ofgl_Disable(GL_TEXTURE_2D);
	ofgl_VertexPointer(3, GL_FLOAT, 0, xyz);
	ofgl_ColorPointer(4, GL_UNSIGNED_BYTE, 0, rgba);
	draws = 0;
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(draws == 1);
	/* No attribute array may be touched for wholly invisible triangles. */
	/* Still inside the guard band, but wholly left of the visible viewport. */
	xyz[0][0] = xyz[512][0] = -10; xyz[256][0] = -9;
	ofgl_ColorPointer(4, GL_UNSIGNED_BYTE, 0, (void *)(uintptr_t)1);
	draws = 0;
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(draws == 0);
	ofgl_DisableClientState(GL_VERTEX_ARRAY);
	ofgl_DisableClientState(GL_COLOR_ARRAY);
}

static void setup_world_arrays(float *v)
{
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	ofgl_Frustumf(-1, 1, -0.75f, 0.75f, 1, 4096);
	ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadIdentity();
	ofgl_Viewport(0, 0, 320, 240);
	ofgl_active_tmu = ofgl_client_tmu = 0;
	ofgl_Enable(GL_TEXTURE_2D); ofgl_Disable(GL_BLEND); ofgl_Disable(GL_CULL_FACE);
	ofgl_DisableClientState(GL_COLOR_ARRAY);
	ofgl_EnableClientState(GL_VERTEX_ARRAY);
	ofgl_EnableClientState(GL_TEXTURE_COORD_ARRAY);
	ofgl_VertexPointer(3, GL_FLOAT, 7 * sizeof(float), v);
	ofgl_TexCoordPointer(2, GL_FLOAT, 7 * sizeof(float), v + 3);
	ofgl_BindTexture(GL_TEXTURE_2D, 0);
	ofgl_Color4f(1, 1, 1, 1);
	ofgl_depth_scale = 1;
}

/* Same integer equations as the geometry worker (including Y's subtraction). */
static void project_geometry(int32_t cx, int32_t cy, int32_t cw, int *x, int *y)
{
	int64_t zi = 0x100000000LL / cw;
	int64_t rx = ((int64_t)cx * zi) >> 16;
	int64_t ry = ((int64_t)cy * zi) >> 16;
	*x = object_state.xcenter * 16 + ((object_state.xscale * rx) >> 12);
	*y = object_state.ycenter - ((object_state.yscale * ry) >> 16);
}

static void reset_geometry_recording(void)
{
	fine_draws = 0;
	draws = geometry_draws = geometry_uploads = geometry_clip_draws = wide_triangles = 0;
	geometry_attempts = geometry_fail_at = object_attempts = object_fail_at = 0;
	memset(geometry_clip, 0, sizeof(geometry_clip));
}

static void check_geometry_triangle(int triangle, const float v[][7], const GLushort indices[3])
{
	assert(triangle < geometry_clip_draws);
	for (int i = 0; i < 3; i++)
	{
		const float *source = v[indices[i]];
		const uint32_t *w = geometry_triangles[triangle][i];
		int x, y;
		project_geometry((int32_t)w[1], (int32_t)w[2], (int32_t)w[3], &x, &y);
		assert(abs(x - (int)lrintf((159.5f - 160 * source[0] / source[2]) * 16)) <= 1);
		assert(abs(y - (int)lrintf((119.5f + 160 * source[1] / source[2]) * 16)) <= 1);
		assert((int32_t)w[3] == (int32_t)lrintf(-source[2] * 256));
		assert((int32_t)w[4] == (int32_t)lrintf(source[3] * 8 * 65536));
		assert((int32_t)w[5] == (int32_t)lrintf(source[4] * 8 * 65536));
		assert(w[6] == 0xffff);
		assert((int32_t)w[7] == (int32_t)lrintf(-1073741824.0f / source[2]));
	}
}

typedef struct
{
	int16_t x[3], y[3];
	int32_t s[3], t[3], zi[3], depth[3];
	uint16_t rgb[3];
} cpu_triangle_t;

static cpu_triangle_t recorded_cpu_triangle(int i)
{
	cpu_triangle_t result = {0};
	memcpy(result.x, triangle_x[i], sizeof(result.x));
	memcpy(result.y, triangle_y[i], sizeof(result.y));
	memcpy(result.s, triangle_s[i], sizeof(result.s));
	memcpy(result.t, triangle_t[i], sizeof(result.t));
	memcpy(result.zi, triangle_zi[i], sizeof(result.zi));
	memcpy(result.depth, triangle_depth[i], sizeof(result.depth));
	memcpy(result.rgb, triangle_rgb[i], sizeof(result.rgb));
	return result;
}

static void check_cpu_triangle(int i, const cpu_triangle_t *expected)
{
	cpu_triangle_t actual = recorded_cpu_triangle(i);
	assert(!memcmp(actual.x, expected->x, sizeof(actual.x)));
	assert(!memcmp(actual.y, expected->y, sizeof(actual.y)));
	assert(!memcmp(actual.s, expected->s, sizeof(actual.s)));
	assert(!memcmp(actual.t, expected->t, sizeof(actual.t)));
	assert(!memcmp(actual.zi, expected->zi, sizeof(actual.zi)));
	assert(!memcmp(actual.depth, expected->depth, sizeof(actual.depth)));
	assert(!memcmp(actual.rgb, expected->rgb, sizeof(actual.rgb)));
}

static void test_world_cache(void)
{
	float v[4][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0},
		{4,4,-32,1,1,0,0}, {-4,4,-32,0,1,0,0}};
	setup_world_arrays(v[0]);
	assert(!OFGL_WorldPolyBytes(2) && !OFGL_WorldPolyBytes(33));
	void *storage = malloc(OFGL_WorldPolyBytes(4));
	ofgl_world_poly_t *p = OFGL_BuildWorldPoly(storage, v[0], 4);
	assert(p && p->raw_ok);
	GLushort indices[] = {0,1,2,0,2,3};
	gpu_geometry = 0;
	draws = 0; ofgl_DrawElements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
	assert(draws == 2);
	int16_t x[2][3], y[2][3];
	memcpy(x, triangle_x, sizeof(x)); memcpy(y, triangle_y, sizeof(y));
	draws = 0; OFGL_DrawWorldPolys(&p, 1);
	assert(draws == 2 && !memcmp(x, triangle_x, sizeof(x)) && !memcmp(y, triangle_y, sizeof(y)));
	gpu_geometry = 1; draws = geometry_draws = 0;
	OFGL_DrawWorldPolys(&p, 1);
	assert(draws == 0 && geometry_draws == 1);
	for (int i = 0; i < 4; i++)
	{
		int32_t cam[3];
		int xyz[] = {(int16_t)geometry_raw[i][1], (int16_t)(geometry_raw[i][1] >> 16),
			(int16_t)geometry_raw[i][2]};
		for (int row = 0; row < 3; row++)
		{
			int64_t sum = 0;
			for (int j = 0; j < 3; j++) sum += (int64_t)object_state.matrix[row][j] * xyz[j];
			cam[row] = (sum >> 16) + object_state.matrix[row][3];
		}
		int px, py; project_geometry(cam[0], cam[1], cam[2], &px, &py);
		int expected_x = lrintf((159.5f + 160 * v[i][0] / 32) * 16);
		int expected_y = lrintf((119.5f - 160 * v[i][1] / 32) * 16);
		/* These exact inputs must agree at shared CPU/GPU edges. A reversed
		 * Y bias shifts 99.5 to 99.5625 pixels and skips a complete scanline. */
		assert(px == expected_x && py == expected_y);
	}
	/* Static colour caching must observe every dynamic lightmap upload. */
	ofgl_tex2d_on[1] = 1; ofgl_tex_bound[1] = OFGL_TEXNUM_LIGHTMAPS + 5;
	ofgl_va_texcoord_tmu[1].enabled = 1;
	ofgl_va_texcoord_tmu[1].ptr = (uint8_t *)&v[0][5];
	uint32_t light = 0xff0000ff;
	ofgl_lm_store(5, 0, 0, 1, 1, &light);
	OFGL_DrawWorldPolys(&p, 1); assert(geometry_raw[0][2] >> 16 == 0xf800);
	light = 0xff00ff00; ofgl_lm_store(5, 0, 0, 1, 1, &light);
	OFGL_DrawWorldPolys(&p, 1); assert(geometry_raw[0][2] >> 16 == 0x07e0);
	ofgl_tex2d_on[1] = 0;
	OFGL_DrawWorldPolys(&p, 1); assert(geometry_raw[0][2] >> 16 == 0xffff);
	/* Fractional positions and polygons crossing the near plane fall back. */
	v[0][0] = -4.1f; p = OFGL_BuildWorldPoly(storage, v[0], 4);
	assert(p->raw_ok == 2 && p->exact == 14 && p->fine == 1); draws = geometry_draws = 0;
	OFGL_DrawWorldPolys(&p, 1); assert(draws == 2 && geometry_draws == 0);
	/* the worker takes them as wide vertices, in the stream or from a list */
	gpu_wide = 1; draws = geometry_draws = 0;
	OFGL_DrawWorldPolys(&p, 1); assert(draws == 0 && geometry_draws == 0 && npackets == 1);
	assert(packets[0].nverts == 4 && packets[0].ntris == 2);
	assert((int32_t)packets[0].words[1] == lrintf(-4.1f * 256) && (int32_t)packets[0].words[7] == 4 * 256);
	gpu_lists = 1; npackets = fine_draws = 0;
	OFGL_DrawWorldPolys(&p, 1); assert(draws == 0 && geometry_draws == 1 && fine_draws == 1 && !npackets);
	assert(!memcmp(geometry_fine, packets[0].words, 4 * sizeof(geometry_fine[0])));
	assert(!memcmp(p->packet + 3 + 4 * 6, packets[0].words + 4 * 6, 4 * sizeof(uint32_t)));
	vars[7].value = 0; draws = geometry_draws = 0;	/* ofgl_world_fetch */
	OFGL_DrawWorldPolys(&p, 1); assert(draws == 0 && geometry_draws == 0 && npackets == 1);
	/* a list is made for one of the two forms */
	vars[7].value = 1; v[0][0] = -4; p = OFGL_BuildWorldPoly(storage, v[0], 4);
	assert(p->raw_ok == 1 && p->exact == 15 && !p->fine);
	for (int k = 0; k < 4; k++)
	{
		gpu_wide = !(k & 1); draws = geometry_draws = fine_draws = 0; ofgl_done_id = ofgl_frame_id;
		OFGL_DrawWorldPolys(&p, 1);
		assert(draws == 0 && geometry_draws == 1 && fine_draws == gpu_wide);
	}
	gpu_wide = gpu_lists = npackets = 0;
	/* out of reach for both forms */
	v[0][0] = -8192.1f; p = OFGL_BuildWorldPoly(storage, v[0], 4);
	assert(!p->raw_ok && p->exact == 14 && !p->fine);
	v[0][0] = -4.1f;
	v[0][2] = -0.5f; p = OFGL_BuildWorldPoly(storage, v[0], 4);
	draws = geometry_draws = 0; OFGL_DrawWorldPolys(&p, 1);
	assert(draws > 0 && geometry_draws == 0);
	free(storage); gpu_geometry = 0;
}

/* The generic indexed path stays disabled in normal submissions until its
 * shared-edge convention is qualified. Retain direct helper coverage for its
 * cache/fallback machinery without enabling it for actual renderer draws. */
static void draw_test_indexed_elements(GLenum mode, int count, GLenum type, const GLushort *indices)
{
	assert(mode == GL_TRIANGLES && type == GL_UNSIGNED_SHORT);
	const ofq2_texture_t *tex;
	float tw, th;
	if (!ofgl_begin3d(&tex, &tw, &th)) return;
	ofgl_indexed_geometry = gpu_geometry && !ofgl_blend_on;
	for (int i = 0; i + 3 <= count; i += 3)
		ofgl_tri3d(indices[i], indices[i + 1], indices[i + 2], tw, th);
	ofgl_end3d();
}

static void test_world_only_offload(void)
{
	float v[3][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0}, {0,4,-32,0,1,0,0}};
	GLushort indices[] = {0,1,2};
	setup_world_arrays(v[0]); reset_geometry_recording(); gpu_geometry = 1;
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(draws == 1 && geometry_draws == 0 && OFGL_AliasPositionsEnabled());
	gpu_geometry = 0;
}

static void test_indexed_geometry(void)
{
	float v[3][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0}, {0,4,-32,0,1,0,0}};
	GLushort twice[] = {0,1,2,0,1,2};
	setup_world_arrays(v[0]);
	gpu_geometry = 1; draws = geometry_draws = geometry_uploads = 0;
	draw_test_indexed_elements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, twice);
	assert(draws == 0 && geometry_draws == 2 && geometry_uploads == 3);
	for (int i = 0; i < 3; i++)
	{
		const uint32_t *w = geometry_clip[i];
		int x, y; project_geometry((int32_t)w[1], (int32_t)w[2], (int32_t)w[3], &x, &y);
		assert(x == (int)lrintf((159.5f + 160 * v[i][0] / 32) * 16));
		assert(y == (int)lrintf((119.5f - 160 * v[i][1] / 32) * 16));
		assert(w[7] == 33554432u);
	}
	/* A new draw must invalidate indices even if all array addresses repeat. */
	v[0][0] = -3; ofgl_depth_scale = 16;
	draw_test_indexed_elements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, twice);
	assert(geometry_uploads == 6 && geometry_clip[0][7] == 536870912u);
	/* Opaque-only caching preserves varying particle/beam alpha. */
	ofgl_Enable(GL_BLEND); draws = geometry_draws = 0;
	draw_test_indexed_elements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, twice);
	assert(draws == 1 && geometry_draws == 0);
	ofgl_Disable(GL_BLEND); ofgl_depth_scale = 1;
	/* Unsupported cores retain the complete CPU path. */
	gpu_geometry = 0; draws = 0;
	draw_test_indexed_elements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, twice);
	assert(draws == 1);
}

static void test_world_object_state_reuse(void)
{
	const float quad[4][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0},
		{4,4,-32,1,1,0,0}, {-4,4,-32,0,1,0,0}};
	float v[3][4][7];
	void *storage[3];
	ofgl_world_poly_t *polys[3];
	for (int n = 0; n < 3; n++)
	{
		memcpy(v[n], quad, sizeof(quad));
		for (int i = 0; i < 4; i++) v[n][i][0] += n * 2;
		/* The middle polygon is fully visible but cannot use packed raw
		 * positions. Its ordinary 0x4E commands preserve object state. */
		if (n == 1) v[n][0][0] += 0.1f;
		storage[n] = malloc(OFGL_WorldPolyBytes(4));
		assert(storage[n]);
		polys[n] = OFGL_BuildWorldPoly(storage[n], v[n][0], 4);
		assert(polys[n] && polys[n]->raw_ok == (n == 1 ? 2 : 1));
	}
	setup_world_arrays(v[0][0]); reset_geometry_recording(); gpu_geometry = 0;
	OFGL_DrawWorldPolys(polys + 1, 1);
	assert(draws == 2);
	cpu_triangle_t fallback[] = {recorded_cpu_triangle(0), recorded_cpu_triangle(1)};

	ofgl_world_poly_t *eligible[] = {polys[0], polys[2]};
	reset_geometry_recording(); gpu_geometry = 1;
	OFGL_DrawWorldPolys(eligible, 2);
	assert(geometry_draws == 2 && draws == 0 && object_attempts == 1);
	reset_geometry_recording();
	OFGL_DrawWorldPolys(polys, 3);
	assert(geometry_draws == 2 && draws == 2 && object_attempts == 1);
	check_cpu_triangle(0, &fallback[0]); check_cpu_triangle(1, &fallback[1]);

	/* Each subsequent batch rearms once, including identical state, a
	 * changed modelview and a changed projection for the next draw. */
	OFGL_DrawWorldPolys(polys, 3);
	assert(geometry_draws == 4 && draws == 4 && object_attempts == 2);
	ofq2_object_state_t previous = object_state;
	ofgl_Translatef(1, 0, 0);
	OFGL_DrawWorldPolys(polys, 3);
	assert(geometry_draws == 6 && draws == 6 && object_attempts == 3);
	assert(memcmp(&previous, &object_state, sizeof(previous)));
	previous = object_state;
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	ofgl_Frustumf(-0.75f, 0.75f, -0.5f, 0.5f, 1, 4096);
	ofgl_MatrixMode(GL_MODELVIEW);
	OFGL_DrawWorldPolys(polys, 3);
	assert(geometry_draws == 8 && draws == 8 && object_attempts == 4);
	assert(memcmp(&previous, &object_state, sizeof(previous)));

	/* A rejected state upload cannot mark the batch ready: a later eligible
	 * polygon must retry after both intervening CPU fallback polygons. */
	reset_geometry_recording(); object_fail_at = 1;
	OFGL_DrawWorldPolys(polys, 3);
	assert(geometry_draws == 1 && draws == 4 && object_attempts == 2);
	for (int n = 0; n < 3; n++) free(storage[n]);
	reset_geometry_recording(); gpu_geometry = 0;
}

static void test_geometry_slot_collisions(void)
{
	float v[65][7] = {{0}};
	const int source[] = {0, 32, 64};
	for (int k = 0; k < 3; k++)
	{
		v[source[k]][0] = k == 0 ? -4 : k == 1 ? 4 : 0;
		v[source[k]][1] = k == 2 ? 4 : -4;
		v[source[k]][2] = -32;
		v[source[k]][3] = k * 0.25f;
		v[source[k]][4] = k * 0.125f;
	}
	GLushort indices[] = {0,32,64,0,32,64};
	setup_world_arrays(v[0]); reset_geometry_recording(); gpu_geometry = 0;
	draw_test_indexed_elements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
	assert(draws == 2);
	cpu_triangle_t expected[] = {recorded_cpu_triangle(0), recorded_cpu_triangle(1)};
	reset_geometry_recording(); gpu_geometry = 1;
	draw_test_indexed_elements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, indices);
	/* The direct GPU cache must fall back before uploading two distinct
	 * vertices to the same hardware slot. */
	assert(draws == 2 && geometry_draws == 0 && geometry_uploads == 0);
	check_cpu_triangle(0, &expected[0]); check_cpu_triangle(1, &expected[1]);
	gpu_geometry = 0;
}

static void test_geometry_eviction(void)
{
	float v[67][7] = {{0}};
	GLushort indices[105];
	for (int i = 0; i < 67; i++)
	{
		v[i][0] = (i % 9) - 4;
		v[i][1] = (i / 9) - 4;
		v[i][2] = -32;
		v[i][3] = i * 0.0625f;
		v[i][4] = i * 0.03125f;
	}
	int count = 0;
	for (int i = 1; i < 67; i += 2)
	{
		indices[count++] = 0;
		indices[count++] = i;
		indices[count++] = i + 1;
	}
	/* Cross two cache turnovers, then revisit vertices that share slots
	 * with the preceding draw. Triangles containing 32 or 64 collide with
	 * anchor 0 within a single primitive and use the CPU fallback. */
	indices[count++] = 0; indices[count++] = 1; indices[count++] = 2;
	indices[count++] = 0; indices[count++] = 65; indices[count++] = 66;
	GLushort colliding[] = {0,31,32, 0,63,64};
	setup_world_arrays(v[0]); reset_geometry_recording(); gpu_geometry = 0;
	draw_test_indexed_elements(GL_TRIANGLES, 6, GL_UNSIGNED_SHORT, colliding);
	assert(draws == 2);
	cpu_triangle_t expected[] = {recorded_cpu_triangle(0), recorded_cpu_triangle(1)};
	reset_geometry_recording(); gpu_geometry = 1;
	draw_test_indexed_elements(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, indices);
	assert(draws == 2 && geometry_draws == 33 && geometry_uploads == 67);
	assert(geometry_triangle_uploads[31] == 2 && geometry_triangle_uploads[32] == 2);
	check_cpu_triangle(0, &expected[0]); check_cpu_triangle(1, &expected[1]);
	for (int i = 0, recorded = 0; i < 35; i++)
		if (i != 15 && i != 31) check_geometry_triangle(recorded++, v, indices + i * 3);
	gpu_geometry = 0;
}

static void test_geometry_partial_fallback(void)
{
	float v[5][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0},
		{0,4,-32,129,1,0,0}, {0,4,-32,0,1,0,0}, {1,0,-8,0,1,0,0}};
	GLushort indices[] = {0,1,2, 0,1,3, 0,3,4, 0,1,3};
	setup_world_arrays(v[0]); reset_geometry_recording(); gpu_geometry = 0;
	draw_test_indexed_elements(GL_TRIANGLES, 12, GL_UNSIGNED_SHORT, indices);
	assert(draws == 4);
	cpu_triangle_t expected[] = {recorded_cpu_triangle(0), recorded_cpu_triangle(2)};
	reset_geometry_recording(); gpu_geometry = 1;
	draw_test_indexed_elements(GL_TRIANGLES, 12, GL_UNSIGNED_SHORT, indices);
	/* Triangle 0 fails after packing two vertices. Triangle 2 reuses GPU
	 * vertices but contains an ineligible near vertex. Both must retain
	 * exact CPU projection/UV/depth values, and GPU reuse must remain valid. */
	assert(draws == 2 && geometry_draws == 2 && geometry_uploads == 3);
	check_cpu_triangle(0, &expected[0]); check_cpu_triangle(1, &expected[1]);
	check_geometry_triangle(0, v, indices + 3);
	check_geometry_triangle(1, v, indices + 9);
	assert(geometry_triangle_uploads[1] == 0);
	gpu_geometry = 0;
}

static void test_geometry_submission_failure(void)
{
	float v[5][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0},
		{0,4,-32,0,1,0,0}, {0,-2,-32,0.5f,0,0,0}, {4,4,-32,1,1,0,0}};
	GLushort indices[] = {0,1,2, 0,3,4, 0,1,2, 0,3,4};
	setup_world_arrays(v[0]); reset_geometry_recording(); gpu_geometry = 0;
	draw_test_indexed_elements(GL_TRIANGLES, 12, GL_UNSIGNED_SHORT, indices);
	assert(draws == 4);
	cpu_triangle_t expected[] = {recorded_cpu_triangle(0), recorded_cpu_triangle(1)};
	for (int failure = 0; failure < 3; failure++)
	{
		reset_geometry_recording(); gpu_geometry = 1;
		if (failure < 2) geometry_fail_at = failure + 1;
		else object_fail_at = 1;
		draw_test_indexed_elements(GL_TRIANGLES, 12, GL_UNSIGNED_SHORT, indices);
		/* Failed submission cannot publish slot ownership or spoil resident
		 * vertices. Later triangles retry missing uploads and reuse survivors. */
		int failed = failure == 1 ? 1 : 0;
		assert(draws == 1 && geometry_draws == 3 && geometry_uploads == 5);
		check_cpu_triangle(0, &expected[failed]);
		for (int source = 0, recorded = 0; source < 4; source++)
			if (source != failed) check_geometry_triangle(recorded++, v, indices + source * 3);
	}
	reset_geometry_recording(); gpu_geometry = 0;
}

static void test_projection_matrix_cache(void)
{
	const GLfloat frusta[][6] = {
		{-1.125f, 1.25f, -0.75f, 0.875f, 4, 4096},
		{-0.625f, 0.5f, -0.45f, 0.375f, 2, 2048},
		{-2.25f, 1.75f, -1.5f, 1.625f, 8, 8192}
	};
	const GLfloat orthos[][6] = {
		{0, 320, 240, 0, -1, 1},
		{-12.5f, 227.75f, -71.25f, 182.5f, -16, 8192},
		{0, 0, 240, 0, -1, 1}, /* invalid horizontal extent */
		{0, 320, 240, 240, -1, 1}, /* invalid vertical extent */
		{0, 320, 240, 0, 4, 4} /* invalid depth extent */
	};
	const unsigned order[] = {0,1,0,1,2,0,2,1,2,0};
	const ofgl_mat4 bases[] = {
		{1,0,0,0, 0,1,0,0, 0,0,1,0, 0,0,0,1},
		{0.75f,0.125f,0,0, -0.25f,1.5f,0.0625f,0,
			0.5f,0,0.875f,0, 17,-23,41,1}
	};
	/* Alternate world/weapon projections, evict each cache entry, and apply
	 * each hit to different matrices and matrix modes. The cached value must
	 * be the projection matrix, never the previous post-multiplied result. */
	for (unsigned i = 0; i < sizeof(order) / sizeof(*order); i++)
	{
		const GLfloat *a = frusta[order[i]], *base = bases[i & 1];
		ofgl_mat4 expected;
		ofgl_MatrixMode((i & 2) ? GL_MODELVIEW : GL_PROJECTION);
		ofgl_LoadMatrixf(base);
		ofgl_Frustum(a[0], a[1], a[2], a[3], a[4], a[5]);
		memcpy(expected, ofgl_top_matrix(), sizeof(expected));
		ofgl_LoadMatrixf(base); ofgl_obj_dirty = 0;
		ofgl_Frustumf(a[0], a[1], a[2], a[3], a[4], a[5]);
		assert(ofgl_obj_dirty && !memcmp(expected, ofgl_top_matrix(), sizeof(expected)));
	}
	for (unsigned i = 0; i < 20; i++)
	{
		const GLfloat *a = orthos[(i / 2) % 5], *base = bases[i & 1];
		ofgl_mat4 expected;
		ofgl_MatrixMode((i & 2) ? GL_MODELVIEW : GL_PROJECTION);
		ofgl_LoadMatrixf(base); ofgl_obj_dirty = 0;
		ofgl_Ortho(a[0], a[1], a[2], a[3], a[4], a[5]);
		int expected_dirty = ofgl_obj_dirty;
		memcpy(expected, ofgl_top_matrix(), sizeof(expected));
		ofgl_LoadMatrixf(base); ofgl_obj_dirty = 0;
		ofgl_Orthof(a[0], a[1], a[2], a[3], a[4], a[5]);
		assert(ofgl_obj_dirty == expected_dirty);
		assert(!memcmp(expected, ofgl_top_matrix(), sizeof(expected)));
	}
	ofgl_MatrixMode(GL_MODELVIEW);
}

static void check_bounded_draw(float v[3][7], const float mins[3], const float maxs[3], int inside)
{
	const GLushort indices[] = {0,1,2};
	for (int cap = 0; cap < 2; cap++)
	{
		cpu_triangle_t expected[32];
		uint32_t expected_gpu[3][8];
		gpu_geometry = cap; reset_geometry_recording();
		OFGL_SetDrawBounds(NULL, NULL);
		ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
		int cpu_count = draws, gpu_count = geometry_clip_draws, uploads = geometry_uploads;
		assert(gpu_count <= 1);
		for (int i = 0; i < cpu_count; i++) expected[i] = recorded_cpu_triangle(i);
		if (gpu_count) memcpy(expected_gpu, geometry_triangles[0], sizeof(expected_gpu));
		reset_geometry_recording(); OFGL_SetDrawBounds(mins, maxs);
		ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
		assert(!ofgl_draw_bounds_valid && ofgl_batch_inside == inside);
		assert(draws == cpu_count && geometry_clip_draws == gpu_count && geometry_uploads == uploads);
		for (int i = 0; i < cpu_count; i++) check_cpu_triangle(i, &expected[i]);
		if (gpu_count) assert(!memcmp(expected_gpu, geometry_triangles[0], sizeof(expected_gpu)));
	}
	(void)v;
	gpu_geometry = 0;
}

static void test_draw_bounds(void)
{
	float v[3][7] = {{-4,-4,-32,0,0,0,0}, {4,-4,-32,1,0,0,0}, {0,4,-32,0,1,0,0}};
	const float mins[] = {-4,-4,-32}, maxs[] = {4,4,-32};
	const GLushort indices[] = {0,1,2};
	setup_world_arrays(v[0]);
	check_bounded_draw(v, mins, maxs, 1);
	/* A completed bounded draw cannot disable clipping on the next draw. */
	v[2][2] = -0.5f;
	reset_geometry_recording();
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(!ofgl_batch_inside && !ofgl_draw_bounds_valid);
	assert(ofgl_vmemo[2].clipcode & 1);
	float near_maxs[] = {4,4,-0.5f};
	check_bounded_draw(v, mins, near_maxs, 0);
	assert(ofgl_vmemo[2].clipcode & 1);
	v[2][2] = -32; v[0][0] = -64;
	float crossing_mins[] = {-64,-4,-32};
	check_bounded_draw(v, crossing_mins, maxs, 0);
	assert(ofgl_vmemo[0].viewcode & 1);
	v[0][0] = -4;

	/* Invalid input cancels a previously valid hint. Bit-pattern NaNs also
	 * exercise the finite check used by the fast-math target build. */
	for (int invalid = 0; invalid < 6; invalid++)
	{
		float lo[3], hi[3];
		memcpy(lo, mins, sizeof(lo)); memcpy(hi, maxs, sizeof(hi));
		if (invalid < 3)
		{
			uint32_t bits = invalid == 0 ? 0x7fc00000u : invalid == 1 ? 0x7f800000u : 0xff800000u;
			memcpy(&hi[1], &bits, sizeof(bits));
		}
		else if (invalid == 3) lo[0] = hi[0] + 1;
		else if (invalid == 4) lo[0] = hi[0] = 3.0e38f; /* overflowing centre */
		OFGL_SetDrawBounds(mins, maxs); assert(ofgl_draw_bounds_valid);
		OFGL_SetDrawBounds(invalid == 5 ? NULL : lo, hi);
		assert(!ofgl_draw_bounds_valid && !ofgl_batch_inside);
		reset_geometry_recording();
		ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
		assert(!ofgl_batch_inside && draws == 1);
	}

	/* begin3d consumes the hint even when the current projection cannot
	 * render 3D, so restoring perspective cannot resurrect stale bounds. */
	OFGL_SetDrawBounds(mins, maxs);
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	reset_geometry_recording();
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(!ofgl_draw_bounds_valid && !ofgl_batch_inside && draws == 0);
	setup_world_arrays(v[0]); v[2][2] = -0.5f;
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(!ofgl_batch_inside && (ofgl_vmemo[2].clipcode & 1));
	v[2][2] = -32;

	/* Bounds are in model space: containment uses the transform and weapon
	 * projection installed at submission, including changes after the hint. */
	setup_world_arrays(v[0]); check_bounded_draw(v, mins, maxs, 1);
	OFGL_SetDrawBounds(mins, maxs);
	ofgl_Translatef(30, 0, 0);
	reset_geometry_recording();
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(!ofgl_batch_inside && (ofgl_vmemo[1].viewcode & 2));
	check_bounded_draw(v, mins, maxs, 0);
	setup_world_arrays(v[0]); check_bounded_draw(v, mins, maxs, 1);
	OFGL_SetDrawBounds(mins, maxs);
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	ofgl_Frustumf(-0.01f, 0.01f, -0.0075f, 0.0075f, 1, 4096);
	ofgl_MatrixMode(GL_MODELVIEW); ofgl_DepthRangef(0, 0.3f);
	reset_geometry_recording();
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(!ofgl_batch_inside && ofgl_vmemo[0].viewcode);
	check_bounded_draw(v, mins, maxs, 0);

	/* The one-pixel containment margin changes with the viewport scale.
	 * A box inside that margin at width 4 is outside it at width 320. */
	setup_world_arrays(v[0]);
	for (int i = 0; i < 3; i++) v[i][0] += 44;
	float edge_mins[] = {40,-4,-32}, edge_maxs[] = {48,4,-32};
	ofgl_Viewport(17, 23, 4, 120);
	check_bounded_draw(v, edge_mins, edge_maxs, 1);
	OFGL_SetDrawBounds(edge_mins, edge_maxs);
	ofgl_Viewport(0, 0, 320, 240);
	reset_geometry_recording();
	ofgl_DrawElements(GL_TRIANGLES, 3, GL_UNSIGNED_SHORT, indices);
	assert(!ofgl_batch_inside && (ofgl_vmemo[0].viewcode & 2));
	assert(draws == 0 && geometry_draws == 0);
	OFGL_SetDrawBounds(NULL, NULL);
}

static void test_hud_compositing(void)
{
	uint32_t pixels[] = {0xff0000ff, 0, 0xff00ff00, 0xffff0000};
	GLuint id = 43;
	for (int i = 0; i < 320 * 240; i++) framebuffer[i] = 0xffff;
	ofgl_active_tmu = ofgl_client_tmu = 0;
	ofgl_store_texture = 1;
	ofgl_Enable(GL_TEXTURE_2D);
	ofgl_EnableClientState(GL_TEXTURE_COORD_ARRAY);
	ofgl_BindTexture(GL_TEXTURE_2D, id);
	ofgl_TexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 2, 2, 0, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
	ofgl_Color4f(1, 1, 1, 1);
	int before = finishes;
	ofgl_gpu_pending = 1;
	ofgl_blit_rect(10, 10, 12, 12, 0, 0, 1, 1);
	assert(finishes == before + 1);
	assert(framebuffer[10 * 320 + 10] == 0xf800);
	assert(framebuffer[10 * 320 + 11] == 0xffff); /* transparent texel */
	assert(framebuffer[11 * 320 + 10] == 0x07e0);
	assert(framebuffer[11 * 320 + 11] == 0x001f);
	assert(framebuffer[10 * 320 + 9] == 0xffff);
	ofgl_Disable(GL_TEXTURE_2D);
	ofgl_Color4f(0, 0, 0, 0.5f);
	ofgl_blit_rect(0, 0, 1, 1, 0, 0, 0, 0);
	assert(framebuffer[0] == 0x7bef);
	ofgl_DeleteTextures(1, &id);
	ofgl_DisableClientState(GL_TEXTURE_COORD_ARRAY);
}


/* Alias meshes on the 0x5D worker: every triangle reaches the GPU once with
 * the exact packed vertex words, packets respect the 32 slots, and anything
 * the worker cannot take keeps the unchanged CPU path. */
typedef struct { int xyz; float s, t; } test_alias_vertex_t;

/* Same integer equations as the worker's 0x5D path. */
static void project_wide(const uint32_t *w, int *x, int *y, uint32_t *depth)
{
	int32_t cam[3];
	for (int r = 0; r < 3; r++)
	{
		int64_t sum = 0;
		for (int k = 0; k < 3; k++) sum += (int64_t)object_state.matrix[r][k] * (int32_t)w[1 + k];
		cam[r] = (int32_t)((uint32_t)(sum >> 22) + (uint32_t)object_state.matrix[r][3]);
	}
	int32_t cw = cam[2] < object_state.near_clip ? object_state.near_clip : cam[2];
	*depth = (uint32_t)((1ull << 38) / (uint32_t)cw);
	int64_t rx = ((int64_t)cam[0] * *depth) >> 22, ry = ((int64_t)cam[1] * *depth) >> 22;
	*x = object_state.xcenter * 16 + ((object_state.xscale * rx) >> 12);
	*y = object_state.ycenter - ((object_state.yscale * ry) >> 16);
	if (object_state.depth_256) *depth = *depth < 0x7fffff ? *depth << 8 : 0x7fffff00;
}

static int alias_cpu_draws(void) { return draws; }

static void draw_alias(const test_alias_vertex_t *mesh, const float (*pos)[4],
	const unsigned short *indices, int count, const float *mins, const float *maxs)
{
	draws = npackets = 0;
	OFGL_SetDrawBounds(mins, maxs);
	OFGL_DrawAliasElements(&mesh[0].xyz, sizeof(mesh[0]), pos[0], indices, count);
	OFGL_SetDrawBounds(NULL, NULL);
}

static void test_alias_worker(void)
{
	enum { N = 40 };
	static test_alias_vertex_t mesh[N];
	static float pos[N][4];
	static uint8_t rgba[N][4];
	static unsigned short indices[3 * (N - 2) + 3];
	for (int i = 0; i < N; i++)
	{
		/* A strip folded over a 40-unit-wide band: 38 triangles, 40
		 * vertices, so the 32-slot limit must split it. */
		mesh[i].xyz = N - 1 - i;	/* positions through the index map */
		pos[N - 1 - i][0] = -20 + i; pos[N - 1 - i][1] = (i & 1) ? 6 : -6;
		pos[N - 1 - i][2] = -64 - (i & 3);
		mesh[i].s = (i & 7) / 8.0f; mesh[i].t = (i & 1) * 0.5f;
		rgba[i][0] = (uint8_t)(i * 6); rgba[i][1] = 200; rgba[i][2] = 50; rgba[i][3] = 255;
	}
	int count = 0;
	for (int i = 0; i + 2 < N; i++)
	{
		indices[count++] = i; indices[count++] = i + 1; indices[count++] = i + 2;
	}
	indices[count++] = 5; indices[count++] = 5; indices[count++] = 6;	/* degenerate */
	const float mins[] = {-21, -7, -68}, maxs[] = {21, 7, -63};
	ofgl_MatrixMode(GL_PROJECTION); ofgl_LoadIdentity();
	ofgl_Frustumf(-1, 1, -0.75f, 0.75f, 1, 4096);
	ofgl_MatrixMode(GL_MODELVIEW); ofgl_LoadIdentity();
	ofgl_Viewport(0, 0, 320, 240);
	ofgl_active_tmu = ofgl_client_tmu = 0;
	ofgl_Enable(GL_TEXTURE_2D); ofgl_BindTexture(GL_TEXTURE_2D, 0);	/* 8x8 flat texture */
	ofgl_Disable(GL_BLEND); ofgl_Disable(GL_CULL_FACE);
	ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
	ofgl_EnableClientState(GL_VERTEX_ARRAY);
	ofgl_EnableClientState(GL_TEXTURE_COORD_ARRAY);
	ofgl_EnableClientState(GL_COLOR_ARRAY);
	ofgl_TexCoordPointer(2, GL_FLOAT, sizeof(mesh[0]), &mesh[0].s);
	ofgl_ColorPointer(4, GL_UNSIGNED_BYTE, 0, rgba);
	ofgl_depth_scale = 1;

	/* No 0x5D on the core: the CPU path, unchanged. */
	gpu_wide = 0;
	draw_alias(mesh, pos, indices, count, mins, maxs);
	int cpu = alias_cpu_draws();
	assert(cpu == N - 2 && npackets == 0);

	gpu_wide = 1;
	for (int pass = 0; pass < 2; pass++)	/* the second pass reuses the plan */
	{
		draw_alias(mesh, pos, indices, count, mins, maxs);
		assert(draws == 0 && npackets == 2);
		int seen[N - 2] = {0}, total = 0;
		for (int b = 0; b < npackets; b++)
		{
			const uint32_t *w = packets[b].words;
			assert(packets[b].nverts <= 32);
			for (unsigned k = 0; k < packets[b].nverts; k++) assert((w[6 * k] & 31) == k);
			const uint32_t *t = w + 6 * packets[b].nverts;
			for (unsigned k = 0; k < packets[b].ntris; k++, total++)
			{
				assert(t[2 * k] == 0x5b000001u && !(t[2 * k + 1] >> 15));
				unsigned slot[3] = {t[2 * k + 1] & 31, (t[2 * k + 1] >> 5) & 31, (t[2 * k + 1] >> 10) & 31};
				int first = -1;
				for (int c = 0; c < 3; c++)
				{
					assert(slot[c] < packets[b].nverts);
					const uint32_t *v = w + 6 * slot[c];
					/* Identify the source vertex by its packed s/t/rgb and
					 * position, then check every word against it. */
					int match = -1;
					for (int i = 0; i < N; i++)
					{
						const float *p = pos[mesh[i].xyz];
						if ((int32_t)v[1] == (int32_t)lrintf(p[0] * 256) &&
							(int32_t)v[2] == (int32_t)lrintf(p[1] * 256) &&
							(int32_t)v[3] == (int32_t)lrintf(p[2] * 256)) match = i;
					}
					assert(match >= 0);
					assert((int32_t)v[4] == (int32_t)lrintf(mesh[match].s * 8 * 65536));
					assert((int32_t)v[5] == (int32_t)lrintf(mesh[match].t * 8 * 65536));
					assert((v[0] >> 16) == ofgl_rgba_to_565(rgba[match][0] |
						(rgba[match][1] << 8) | (rgba[match][2] << 16)));
					if (c == 0) first = match;
					else assert(match == first + c);
					/* The worker's projection lands on the CPU's within a
					 * subpixel (the convention raw world surfaces use). */
					int x, y; uint32_t depth;
					project_wide(v, &x, &y, &depth);
					const float *p = pos[mesh[match].xyz];
					assert(abs(x - (int)lrintf((159.5f - 160 * p[0] / p[2]) * 16)) <= 1);
					assert(abs(y - (int)lrintf((119.5f + 160 * p[1] / p[2]) * 16)) <= 1);
					assert(llabs((long long)depth - llrintf(-1073741824.0f / p[2])) <= 2);
				}
				assert(first >= 0 && first < N - 2 && !seen[first]);
				seen[first] = 1;
			}
		}
		assert(total == N - 2);	/* every triangle once; the degenerate one dropped */
	}
	/* The same address with new indices gets a new plan, not a stale one. */
	unsigned short saved = indices[0];
	indices[0] = 3;	/* triangle {3,1,2} */
	draw_alias(mesh, pos, indices, count, mins, maxs);
	assert(npackets == 2 && draws == 0);
	unsigned first_tri = packets[0].words[6 * packets[0].nverts + 1];
	const uint32_t *v0 = packets[0].words + 6 * (first_tri & 31);
	assert((int32_t)v0[1] == (int32_t)lrintf(pos[mesh[3].xyz][0] * 256));
	indices[0] = saved;

	/* Clipping, the weapon depth hack, the cvar and mixed alpha stay CPU. */
	const float near_max[] = {21, 7, -0.5f};
	draw_alias(mesh, pos, indices, count, mins, near_max);
	assert(npackets == 0 && draws > 0);
	ofgl_depth_scale = 16;
	draw_alias(mesh, pos, indices, count, mins, maxs);
	assert(npackets == 0 && draws > 0);
	ofgl_depth_scale = 1;
	ofgl_alias_cv->value = 0;
	draw_alias(mesh, pos, indices, count, mins, maxs);
	assert(npackets == 0 && draws == cpu);
	ofgl_alias_cv->value = 1;
	ofgl_Enable(GL_BLEND);
	rgba[7][3] = 100;
	draw_alias(mesh, pos, indices, count, mins, maxs);
	assert(npackets == 0 && draws > 0);
	/* Uniform translucency: one surface state with that alpha, then packets. */
	for (int i = 0; i < N; i++) rgba[i][3] = 96;
	tri_states = 0;
	draw_alias(mesh, pos, indices, count, mins, maxs);
	assert(npackets == 2 && tri_states == 1 && (state.flags & OFQ2_EMIT_BLEND) &&
		state.const_alpha == 96);
	/* Fully transparent: nothing at all, as on the CPU path. */
	for (int i = 0; i < N; i++) rgba[i][3] = 0;
	draw_alias(mesh, pos, indices, count, mins, maxs);
	assert(npackets == 0 && draws == 0);
	ofgl_Disable(GL_BLEND);
	ofgl_DisableClientState(GL_COLOR_ARRAY);
	ofgl_TexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_REPLACE);
	ofgl_Enable(GL_TEXTURE_2D);
	gpu_wide = 0;
}

/* With the 0x60 fragment state a new alpha costs one 0x60, not a new 0x4A. */
static void test_fragment_blend(void)
{
	gpu_fragment = 1;
	RI_ShutdownContext();
	assert(RI_InitContext(NULL) && ofgl_fragment_blend);
	tri_states = blend_alphas = 0;
	test_particles();	/* checks the effective alphas 128 / 224 */
	/* Draw-to-draw state follows begin3d; within one draw only 0x60 moves. */
	assert(blend_alphas >= 2 && tri_states <= 3);
	/* Without the capability: the plain blend, alpha in the 0x4A state. */
	gpu_fragment = 0;
	RI_ShutdownContext();
	assert(RI_InitContext(NULL) && !ofgl_fragment_blend);
	blend_alphas = 0;
	test_particles();
	assert(blend_alphas == 0);
}

/* The full-screen colour flash as the GPU's constant tint: the colour and
 * the alpha of the rectangle that it replaces. */
static void test_screen_tint(void)
{
	unsigned r = 0x1234567;

	gpu_fragment = 1; gpu_tint = 1;
	RI_ShutdownContext();
	assert(RI_InitContext(NULL) && ofgl_fragment_blend && ofgl_tint_cv->value);
	for (int k = 0; k < 20000; k++)
	{
		float c[4];
		ofgl_cvert_t v;

		for (int i = 0; i < 4; i++)
		{
			r = r * 1664525u + 1013904223u;
			c[i] = (r >> 28) == 0 ? 0.0f : (r >> 28) == 1 ? 1.0f : (float)(r >> 12) / 1048576.0f;
		}
		if (c[3] < 0.002f) c[3] = 0.002f;
		memcpy(ofgl_cur_color, c, sizeof(c));
		memset(&ofgl_attrs, 0, sizeof(ofgl_attrs));
		ofgl_attrs.mode = OFGL_ATTR_CONSTANT_PENDING;
		ofgl_fetch_attrs(0, 0, 0, &v);
		tint_calls = 0;
		assert(OFGL_SetPolyBlend(c) == (v.a != 0) && tint_calls == 1);
		assert(tint_alpha == v.a && (!v.a || tint_rgb == v.rgb));
	}
	/* None, nonsense, switched off or no such GPU: the tint goes off and the
	 * caller draws its rectangle. */
	static const float bad[][4] = {{1, 1, 1, 0}, {1, 1, 1, -1}, {1, 1, 1, 2}, {1, 1, 1, NAN}};
	for (unsigned k = 0; k < sizeof(bad) / sizeof(bad[0]); k++)
	{
		tint_alpha = 99;
		assert(!OFGL_SetPolyBlend(bad[k]) && !tint_alpha);
	}
	static const float half[4] = {1, 0, 0, 0.5f};
	tint_alpha = 99;
	assert(!OFGL_SetPolyBlend(NULL) && !tint_alpha);
	ofgl_tint_cv->value = 0; tint_alpha = 99;
	assert(!OFGL_SetPolyBlend(half) && !tint_alpha);
	ofgl_tint_cv->value = 1;
	assert(OFGL_SetPolyBlend(half) && tint_alpha == 128);
	gpu_tint = 0;
	assert(!OFGL_SetPolyBlend(half));
	gpu_fragment = 0;
	RI_ShutdownContext();
	assert(RI_InitContext(NULL));
	tint_alpha = 99;
	assert(!OFGL_SetPolyBlend(half) && !tint_alpha);
}

int main(int argc, char **argv)
{
	test_video_modes();
	assert(RI_InitContext(NULL));
	if (argc == 2 && !strcmp(argv[1], "particles")) test_particles();
	else if (argc == 2 && !strcmp(argv[1], "clip")) test_clip_colour();
	else if (argc == 2 && !strcmp(argv[1], "textures")) { test_texture_lifetime(); test_palette_textures(); }
	else
	{
		assert(ofgl_bisect_cv->value == 0);
		assert(!RI_GetProcAddress("glPointParameterf"));
		assert(!RI_GetProcAddress("glPointParameterfvARB"));
		assert(!RI_GetProcAddress("glPointParameterfEXT"));
		for (now_ms = 0; now_ms < 40000; now_ms += 1000)
		{
			ofgl_bisect_tick(); assert(ofgl_draw_mask == 15);
		}
		/* The texture filter follows its setting at the end of every frame. */
		RI_EndFrame(); assert(filter_now == 1);
		vars[20].value = 0; RI_EndFrame(); assert(filter_now == 0);
		vars[20].value = 1; RI_EndFrame(); assert(filter_now == 1);
		test_framebuffers();
		test_particles(); test_clip_colour(); test_texture_lifetime(); test_palette_textures();
		test_close_triangles();
		test_winding_and_nonfinite();
		test_rejection_and_cache_collisions();
		test_world_cache(); test_world_only_offload(); test_indexed_geometry();
		test_world_object_state_reuse();
		test_geometry_slot_collisions(); test_geometry_eviction();
		test_geometry_partial_fallback(); test_geometry_submission_failure();
		test_projection_matrix_cache();
		test_draw_bounds();
		test_alias_worker();
		test_fragment_blend();
		test_screen_tint();
		test_hud_compositing();
	}
	ofgl_lm_page(0);
	RI_ShutdownContext();
	assert(!ofgl_zbuf && !ofgl_lm_bytes && !ofgl_flat_ready);
	assert(RI_InitContext(NULL));
	RI_ShutdownContext();
	puts("Quake2 renderer regressions passed");
	return 0;
}
