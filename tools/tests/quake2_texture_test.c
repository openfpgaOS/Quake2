/* Real non-OF_PC texture manager and extracted Quake2 lifecycle functions.
 * Hardware leaves are recording mocks; no cached/uncached coherency emulation. */
#include <assert.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#define OF_GPU_H
#define OF_CACHE_H
#define OF_GPU_PALOOKUP_STRIDE 0x00004000u	/* of_gpu.h (skipped above) */
#include "of_caps.h"
#include "of_emit_q2.h"

static struct of_capabilities caps;
const struct of_capabilities *_of_caps_ptr = &caps;
static uint32_t GPU_PALOOKUP_BASE, GPU_STATUS;
typedef struct { uint32_t addr; uint16_t width, height; } of_gpu_texture_t;
static unsigned char fast_bytes[4096];
static char events[1024];
static unsigned event_count, route, finish_count, upload_count, clean_count;
static unsigned pending, expected_live_top;
static void event(char c) { assert(event_count + 1 < sizeof(events)); events[event_count++] = c; events[event_count] = 0; }
static void clear_events(void) { event_count = 0; events[0] = 0; }
static void of_gpu_finish(void);
static void _of_gpu_route_fast_tex(int enable)
{
    assert(!pending);
    route = enable != 0;
    event(enable ? 'T' : 'S');
}
static void _of_gpu_fast_tex_upload(uint32_t off, const uint32_t *src, uint32_t words)
{
    assert(off % 4 == 0 && off + words * 4 <= sizeof(fast_bytes));
    /* Explicit word reads preserve the actual leaf's source access size. */
    for (uint32_t i = 0; i < words; ++i) {
        uint32_t word = src[i];
        memcpy(fast_bytes + off + i * 4, &word, 4);
    }
    ++upload_count;
    event('U');
}
static void of_gpu_bind_texture(const of_gpu_texture_t *tex) { (void)tex; event('B'); }
static void of_cache_flush_range(void *src, uint32_t bytes) { (void)src; (void)bytes; }
#include "of_texture.h"

static uint32_t ofq2_caps, ofq2_tex_generation;
/* A short list, so that the test also fills it. */
#define OFQ2_TEX_HOLES 7
static struct { uint32_t at, end; } ofq2_tex_hole[OFQ2_TEX_HOLES];
static int ofq2_tex_holes;
static uint32_t tex_flushes, tex_flush_sink;
#define GPU_TEX_FLUSH (*(++tex_flushes, &tex_flush_sink))
static bool ofq2_ready, ofq2_pending;
static uint8_t *ofq2_bound_fb;
static int ofq2_bound_stride;
static ofq2_tri_state_t ofq2_tristate_cur;
static bool ofq2_tristate_valid, ofq2_tristate_dirty;
static ofq2_object_state_t ofq2_objstate_cur;
static bool ofq2_objstate_valid;
static bool ofq2_fragment_valid;
static uint32_t ofq2_fragment_control;
static bool ofq2_shader_used;
/* The software GPU queue's timer pump (of_emit_q2.c): not modelled here. */
static void ofq2_queue_timer_start(void) { }
static void ofq2_queue_timer_stop(void) { }
static uint32_t ofq2_clean_once_slots[4], ofq2_clean_once_hash[4], ofq2_clean_once_next;
#define OF_SVC_MAGIC 0x4f535643u
static struct { unsigned magic, count; void *video_acquire_next, *video_buffer_addr; } services;
#define OF_SVC (&services)

static void of_gpu_init(void) { pending = 0; event('I'); }
static void of_gpu_finish(void)
{
    if (pending) assert(_of_tex_fast_top == expected_live_top);
    pending = 0;
    ++finish_count;
    event('F');
}
static void of_gpu_shutdown(void) { assert(!pending); event('D'); }
void OFQ2_Finish(void) { of_gpu_finish(); ofq2_pending = false; }
void OFQ2_CacheClean(const void *src, uint32_t bytes)
{
    assert(src && bytes);
    ++clean_count;
    event('C');
}
#include "extracted_texture_functions.inc"

static void setup(uint32_t bytes, uint32_t version)
{
    memset(&caps, 0, sizeof(caps));
    caps.version = version;
    caps.tex_fast_size = bytes;
    caps.gpu_base = 0x40000000u;
    caps.hw_features = OF_HW_GPU_SPAN;
    route = 1; /* hardware soft reset deliberately leaves the route latched */
    pending = 0;
    clean_count = finish_count = upload_count = 0;
    clear_events();
    memset(fast_bytes, 0xa5, sizeof(fast_bytes));
    assert(OFQ2_Init(640));
    assert(ofq2_ready && ofq2_bound_stride == 640);
    assert(strcmp(events, version >= 3 && bytes ? "IS" : "I") == 0);
    if (version >= 3 && bytes) assert(route == 0 && _of_tex_bound == 0);
    clear_events();
}

static void test_exact_sizes(void)
{
    for (unsigned n = 1; n <= 65; ++n) {
        setup(4096, 4);
        unsigned char *src = malloc(n); /* exact allocation: ASan checks tails */
        assert(src);
        for (unsigned i = 0; i < n; ++i) src[i] = (unsigned char)(i * 37u + n);
        ofq2_texture_t t;
        OFQ2_TexCreate(&t, src, 1, 1, n);
        assert(clean_count == 1 && events[0] == 'C');
        assert((t.flags & _OF_TEX_FAST) && t.addr == 0);
        assert(memcmp(fast_bytes, src, n) == 0);
        for (unsigned i = n; i < (n + 3u) / 4u * 4u; ++i) assert(fast_bytes[i] == 0);
        assert(fast_bytes[(n + 3u) / 4u * 4u] == 0xa5);
        assert(_of_tex_fast_top == ((n + 15u) & ~15u));
        /* SDK 0.9.10 uploads whole words; the port pads odd tails. */
        assert(upload_count == 1);
        free(src);
    }
    puts("PASS: 65 exact source lengths, padded tails, alignment, one clean per create");
}

static void test_capacity_and_versions(void)
{
    unsigned char *src = malloc(45);
    memset(src, 0x35, 45);
    ofq2_texture_t a, b;
    setup(64, 4);
    OFQ2_TexCreate(&a, src, 1, 1, 45);
    assert(a.flags & _OF_TEX_FAST);
    assert(_of_tex_fast_top == 48 && of_texture_budget_free() == 16);
    unsigned uploads = upload_count;
    OFQ2_TexCreate(&b, src, 1, 1, 17);
    assert(!(b.flags & _OF_TEX_FAST) && upload_count == uploads);
    assert(_of_tex_fast_top == 48);
    assert(b.addr == (uint32_t)(uintptr_t)src);
    for (unsigned version = 2; version <= 4; ++version) {
        setup(version == 2 ? 4096 : 0, version);
        assert(!of_texture_has_fast_mem());
        OFQ2_TexCreate(&a, src, 1, 1, 45);
        assert(a.flags == 0 && upload_count == 0);
        clear_events();
        OFQ2_Shutdown();
        assert(strcmp(events, "FD") == 0); /* no fast-register write */
    }
    free(src);
    puts("PASS: bounded capacity fallback and caps v2/v3/v4 SDRAM-only lifecycle");
}

static void test_lifecycle_and_domains(void)
{
    unsigned char *src = malloc(17);
    memset(src, 0x91, 17);
    ofq2_texture_t a;
    setup(4096, 4);
    OFQ2_TexCreate(&a, src, 1, 1, 17);
    clear_events();
    OFQ2_TexBindDomain(&a);
    assert(strcmp(events, "FT") == 0 && route == 1);
    clear_events();
    OFQ2_TexBindDomain(&a);
    assert(event_count == 0); /* no per-draw fence for the common domain */
    expected_live_top = _of_tex_fast_top;
    pending = 1;
    unsigned generation = ofq2_tex_generation;
    OFQ2_TexReset();
    /* The port drains, then SDK 0.9.10's of_texture_reset drains again. */
    assert(strcmp(events, "FF") == 0);
    assert(_of_tex_fast_top == 0 && ofq2_tex_generation == generation + 1);
    /* New offsets may now overwrite old bytes; old handles are invalid. */
    OFQ2_TexCreate(&a, src, 1, 1, 17);
    assert(a.addr == 0);
    clear_events();
    OFQ2_TexBindDomain(&a);
    assert(strcmp(events, "FT") == 0); /* reset invalidates route/cache shadow */
    clear_events();
    expected_live_top = _of_tex_fast_top;
    pending = 1;
    OFQ2_TexInit();
    assert(strcmp(events, "FS") == 0);
    assert(route == 0 && _of_tex_fast_top == 0);
    OFQ2_TexCreate(&a, src, 1, 1, 17);
    OFQ2_TexBindDomain(&a);
    clear_events();
    expected_live_top = _of_tex_fast_top;
    pending = 1;
    OFQ2_Shutdown();
    assert(strcmp(events, "FSD") == 0);
    assert(!ofq2_ready && route == 0);
    clear_events();
    OFQ2_TexInit(); OFQ2_TexReset(); OFQ2_Shutdown();
    assert(event_count == 0); /* idle wrappers do not touch uninitialized GPU */
    free(src);
    puts("PASS: startup stale route, reset/reinit drain-before-reuse, shutdown route, stable binds");
}

/* Textures come and go in any order: every live one keeps its texels, all
 * memory is either live or free, and whatever is given back is used again. */
static void test_reuse(void)
{
    enum { LIVE = 40 };
    struct { ofq2_texture_t t; unsigned char *src; uint32_t bytes; } live[LIVE] = {0};
    unsigned random = 12345, reused = 0, full = 0, lost_runs = 0;
#define RANDOM(n) ((random = random * 1103515245u + 12345u) >> 16) % (n)
    for (int run = 0; run < 400; ++run) {
        uint32_t taken = 0, lost = 0;
        setup(4096, 4);
        assert(OFQ2_TexRoom() == 4096 && ofq2_tex_holes == 0);
        for (int step = 0; step < 300; ++step) {
            int i = RANDOM(LIVE);
            if (live[i].src) {
                uint32_t size = live[i].t.flags & _OF_TEX_FAST ? (live[i].bytes + 15u) & ~15u : 0;
                uint32_t before = OFQ2_TexRoom();
                OFQ2_TexFree(&live[i].t, live[i].bytes);
                assert(!size || (!live[i].t.flags && !live[i].t.addr));
                taken -= size;
                lost += before + size - OFQ2_TexRoom();     /* only a full list may lose any */
                assert(OFQ2_TexRoom() == before + size || (ofq2_tex_holes == OFQ2_TEX_HOLES && OFQ2_TexRoom() == before));
                free(live[i].src); live[i].src = NULL;
            } else {
                uint32_t n = 1 + RANDOM(run % 2 ? 60 : 600), flushes = tex_flushes, top = _of_tex_fast_top, most = 0;
                live[i].src = malloc(n); live[i].bytes = n;
                for (uint32_t k = 0; k < n; ++k) live[i].src[k] = (unsigned char)(k * 29u + step * 7u + i);
                for (int h = 0; h < ofq2_tex_holes; ++h)
                    if (ofq2_tex_hole[h].end - ofq2_tex_hole[h].at > most) most = ofq2_tex_hole[h].end - ofq2_tex_hole[h].at;
                OFQ2_TexCreate(&live[i].t, live[i].src, 1, 1, n);
                uint32_t size = (n + 15u) & ~15u;
                if (live[i].t.flags & _OF_TEX_FAST) taken += size;
                else { assert(most < size && top + size > 4096); ++full; }
                if (most >= size) { assert(_of_tex_fast_top == top && tex_flushes == flushes + 1); ++reused; }
                else assert(tex_flushes == flushes);
            }
            assert(OFQ2_TexRoom() + taken + lost == 4096);
            for (int h = 0; h < ofq2_tex_holes; ++h) {
                assert(ofq2_tex_hole[h].at < ofq2_tex_hole[h].end && ofq2_tex_hole[h].end < _of_tex_fast_top);
                assert(!h || ofq2_tex_hole[h - 1].end < ofq2_tex_hole[h].at);
            }
            for (int k = 0; k < LIVE; ++k)
                if (live[k].src && (live[k].t.flags & _OF_TEX_FAST)) assert(!memcmp(fast_bytes + live[k].t.addr, live[k].src, live[k].bytes));
        }
        const int all = run & 2;    /* or reset while there are textures and holes */
        for (int i = 0; i < LIVE; ++i)
            if (live[i].src) {
                if (all) OFQ2_TexFree(&live[i].t, live[i].bytes);
                free(live[i].src); live[i].src = NULL;
            }
        if (all) { if (OFQ2_TexRoom() != 4096) ++lost_runs; else assert(_of_tex_fast_top == 0 && ofq2_tex_holes == 0); }
        OFQ2_TexReset();
        assert(OFQ2_TexRoom() == 4096 && ofq2_tex_holes == 0);
    }
    assert(reused > 1000 && full > 1000);
    printf("PASS: 400 x 300 textures created and released, %u in memory that was used before, %u without room, %u runs with a full list\n", reused, full, lost_runs);
#undef RANDOM
}

int main(void)
{
    test_reuse();
    test_exact_sizes();
    test_capacity_and_versions();
    test_lifecycle_and_domains();
    return 0;
}
