/* Actual capability discovery and geometry emitters with a bounded ring mock. */
#define main texture_original_main
#include "quake2_texture_test.c"
#undef main

static uint32_t ring_words[1024];
static unsigned reserved_words, committed_words, reservations, commits;
static void _gpu_stream_reserve_words(unsigned words)
{
    assert(!reserved_words && words <= 1024);
    reserved_words = words;
    ++reservations;
}
static uint32_t *_gpu_ring_claim(void) { assert(reserved_words); return ring_words; }
static void _gpu_ring_commit(unsigned words)
{
    assert(words == reserved_words);
    committed_words = words;
    reserved_words = 0;
    ++commits;
}
static unsigned ofq2_wide_claimed;
/* of_gpu_shader.h's cached 0x60 emitter, which ofq2_fragment_emit uses. */
static uint32_t sdk_fragment;
static bool sdk_fragment_valid;
static int of_gpu_set_fragment_state(uint32_t control)
{
    control &= 0xffffu & ~0x40u;
    if (sdk_fragment_valid && sdk_fragment == control) return 1;
    _gpu_stream_reserve_words(4);
    uint32_t *w = _gpu_ring_claim();
    w[0] = 0x60000003u; w[1] = control; w[2] = 0; w[3] = 0;
    _gpu_ring_commit(4);
    sdk_fragment = control;
    sdk_fragment_valid = true;
    return 1;
}
int OFQ2_SetShader(const ofq2_shader_t *shader) { (void)shader; return 0; }
#define OFQ2_FRAGMENT_2D (0x80u | (7u << 3) | 5u | (255u << 8))
static uint32_t ofq2_fragment_saved;
static bool ofq2_fragment_saved_valid, ofq2_fragment_plain;
#include "extracted_geometry_functions.inc"

static void reset_ring(void)
{
    memset(ring_words, 0xa5, sizeof(ring_words));
    reservations = commits = reserved_words = committed_words = 0;
    ofq2_pending = false;
}

static void test_capabilities(void)
{
    for (unsigned dependencies = 0; dependencies < 8; dependencies++)
    for (unsigned status = 0; status < 4; status++)
    {
        setup(0, 4);
        caps.hw_features = OF_HW_GPU_SPAN |
            ((dependencies & 1) ? OF_HW_GPU_VERT_TRI : 0) |
            ((dependencies & 2) ? OF_HW_GPU_VCOLOR : 0) |
            ((dependencies & 4) ? OF_HW_GPU_CLIP_LOAD : 0);
        GPU_STATUS = status << 10;
        assert(OFQ2_Init(640));
        assert(!!OFQ2_Supports(OFQ2_CAP_GEOMETRY) ==
            (dependencies == 7 && !!(status & 1)));
        assert(!!OFQ2_Supports(OFQ2_CAP_GEOMETRY_WORKER) ==
            (dependencies == 7 && status == 3));
        OFQ2_Shutdown();
        assert(!OFQ2_Supports(OFQ2_CAP_GEOMETRY_WORKER));
    }
}

/* Standard os30 (core 0.9.7) extensions: GPU_STATUS bit 14 (0x5D wide
 * vertices) needs the worker; bit 12 (0x60 fragment state) needs 0x4E. */
static void test_extension_capabilities(void)
{
    for (unsigned dependencies = 0; dependencies < 8; dependencies++)
    for (unsigned status = 0; status < 32; status++)
    {
        setup(0, 4);
        caps.hw_features = OF_HW_GPU_SPAN |
            ((dependencies & 1) ? OF_HW_GPU_VERT_TRI : 0) |
            ((dependencies & 2) ? OF_HW_GPU_VCOLOR : 0) |
            ((dependencies & 4) ? OF_HW_GPU_CLIP_LOAD : 0);
        /* bits 10, 11, 12, 14 and an unrelated 13 */
        GPU_STATUS = (status & 15u) << 10 | ((status & 16u) ? 1u << 14 : 0u);
        int worker = dependencies == 7 && (status & 3) == 3;
        assert(OFQ2_Init(640));
        assert(!!OFQ2_Supports(OFQ2_CAP_WIDE) == (worker && !!(status & 16)));
        assert(!!OFQ2_Supports(OFQ2_CAP_FRAGMENT) ==
            ((dependencies & 3) == 3 && !!(status & 4)));
        OFQ2_Shutdown();
        assert(!OFQ2_Supports(OFQ2_CAP_WIDE) && !OFQ2_Supports(OFQ2_CAP_FRAGMENT));
    }
}

static void test_wide_and_fragment_packets(void)
{
    ofq2_ready = ofq2_tristate_valid = ofq2_objstate_valid = true;
    ofq2_tristate_dirty = false;
    ofq2_caps = OFQ2_CAP_GEOMETRY | OFQ2_CAP_GEOMETRY_WORKER | OFQ2_CAP_WIDE;
    for (unsigned count = 3; count <= 32; count++)
    for (unsigned tris = 1; tris <= OFQ2_WIDE_BATCH_TRIANGLES; tris += 21)
    {
        reset_ring();
        uint32_t *w = OFQ2_WideBatchBegin(count, tris);
        assert(w == ring_words + 1 && ring_words[0] == (0x5d000000u | 6 * count));
        assert(reservations == 1 && !commits && !OFQ2_WideBatchBegin(3, 1));
        OFQ2_WideBatchCommit();
        assert(commits == 1 && committed_words == 1 + 6 * count + 2 * tris && ofq2_pending);
        OFQ2_WideBatchCommit();	/* no open packet: nothing */
        assert(commits == 1);
    }
    reset_ring();
    assert(!OFQ2_WideBatchBegin(2, 1) && !OFQ2_WideBatchBegin(33, 1));
    assert(!OFQ2_WideBatchBegin(3, 0) && !OFQ2_WideBatchBegin(3, OFQ2_WIDE_BATCH_TRIANGLES + 1));
    ofq2_tristate_dirty = true; assert(!OFQ2_WideBatchBegin(3, 1));
    ofq2_tristate_dirty = false; ofq2_objstate_valid = false; assert(!OFQ2_WideBatchBegin(3, 1));
    ofq2_objstate_valid = true; ofq2_caps = OFQ2_CAP_GEOMETRY | OFQ2_CAP_GEOMETRY_WORKER;
    assert(!OFQ2_WideBatchBegin(3, 1));
    assert(!reservations && !commits && !ofq2_pending);

    /* 0x60: extended pipeline, depth function 3, blend mode 5, alpha;
     * repeated alphas are shadowed. */
    ofq2_caps = OFQ2_CAP_FRAGMENT; ofq2_fragment_valid = false; sdk_fragment_valid = false;
    reset_ring();
    assert(OFQ2_SetBlendAlpha(77) && commits == 1 && committed_words == 4);
    assert(ring_words[0] == 0x60000003u && ring_words[1] == (0x80u | 3u << 3 | 5u | 77u << 8));
    assert(!ring_words[2] && !ring_words[3] && ofq2_pending);
    reset_ring();
    assert(OFQ2_SetBlendAlpha(77) && !reservations);
    assert(OFQ2_SetBlendAlpha(78) && commits == 1);
    assert(!OFQ2_SetBlendAlpha(-1) && !OFQ2_SetBlendAlpha(256));
    ofq2_caps = 0; reset_ring();
    assert(!OFQ2_SetBlendAlpha(78) && !reservations);
}

static void test_fan_packets(void)
{
    uint32_t vertices[32 * 5];
    for (unsigned i = 0; i < 32; i++) {
        vertices[i * 5] = i;
        for (unsigned j = 1; j < 5; j++) vertices[i * 5 + j] = 0x81230000 + i * 37 + j;
    }
    ofq2_ready = true;
    ofq2_tristate_valid = ofq2_objstate_valid = true;
    ofq2_tristate_dirty = false;
    for (unsigned worker = 0; worker < 2; worker++)
    for (unsigned count = 3; count <= 32; count++)
    for (unsigned cull = 0; cull <= 2; cull++)
    {
        ofq2_caps = OFQ2_CAP_GEOMETRY | (worker ? OFQ2_CAP_GEOMETRY_WORKER : 0);
        reset_ring();
        assert(OFQ2_DrawGeometryFan(vertices, count, cull));
        assert(reservations == 1 && commits == 1 && ofq2_pending);
        assert(committed_words == (worker ? 1 : (count + 2) / 3) + 5 * count + 2 * (count - 2));
        unsigned pos = 0, uploaded = 0;
        while (uploaded < count) {
            uint32_t header = ring_words[pos++];
            assert((header >> 24) == 0x59);
            unsigned words = header & 0xffffffu;
            assert(words && words % 5 == 0 && words <= (worker ? 160 : 15));
            assert(uploaded + words / 5 <= count);
            assert(!memcmp(ring_words + pos, vertices + uploaded * 5, words * sizeof(uint32_t)));
            pos += words; uploaded += words / 5;
        }
        for (unsigned i = 1; i + 1 < count; i++) {
            assert(ring_words[pos++] == 0x5b000001);
            assert(ring_words[pos++] == ((i << 5) | ((i + 1) << 10) | (cull << 15)));
        }
        assert(pos == committed_words && ring_words[pos] == 0xa5a5a5a5);
    }
    reset_ring();
    assert(!OFQ2_DrawGeometryFan(NULL, 3, 0));
    assert(!OFQ2_DrawGeometryFan(vertices, 2, 0));
    assert(!OFQ2_DrawGeometryFan(vertices, 33, 0));
    assert(!OFQ2_DrawGeometryFan(vertices, 3, 3));
    ofq2_tristate_dirty = true; assert(!OFQ2_DrawGeometryFan(vertices, 3, 0));
    ofq2_tristate_dirty = false; ofq2_objstate_valid = false;
    assert(!OFQ2_DrawGeometryFan(vertices, 3, 0));
    ofq2_objstate_valid = true; ofq2_caps = OFQ2_CAP_GEOMETRY_WORKER;
    assert(!OFQ2_DrawGeometryFan(vertices, 3, 0));
    assert(!reservations && !commits && !ofq2_pending);
}

static void test_clip_packets_unchanged(void)
{
    uint32_t vertices[24];
    for (unsigned i = 0; i < 24; i++) vertices[i] = 0x091f0000 + i;
    ofq2_ready = ofq2_tristate_valid = ofq2_objstate_valid = true;
    ofq2_tristate_dirty = false;
    ofq2_caps = OFQ2_CAP_GEOMETRY | OFQ2_CAP_GEOMETRY_WORKER;
    for (unsigned count = 0; count <= 3; count++) {
        reset_ring();
        assert(OFQ2_DrawClipIndexed(count ? vertices : NULL, count, 0x1337));
        unsigned pos = 0;
        for (unsigned i = 0; i < count; i++) {
            assert(ring_words[pos++] == 0x56000008);
            assert(!memcmp(ring_words + pos, vertices + i * 8, 8 * sizeof(uint32_t)));
            pos += 8;
        }
        assert(ring_words[pos++] == 0x5b000001 && ring_words[pos++] == 0x1337);
        assert(pos == committed_words && ring_words[pos] == 0xa5a5a5a5);
    }
}

static void test_fetch_and_2d_state(void)
{
    /* Status bits 16 and 17: fan fetch, then command-list fetch. */
    for (unsigned bits = 0; bits < 4; bits++)
    {
        setup(0, 4);
        caps.hw_features = OF_HW_GPU_SPAN | OF_HW_GPU_VERT_TRI | OF_HW_GPU_VCOLOR | OF_HW_GPU_CLIP_LOAD;
        GPU_STATUS = (1u << 10) | (1u << 11) | (1u << 14) | (bits << 16);
        assert(OFQ2_Init(640));
        assert(!!OFQ2_Supports(OFQ2_CAP_FETCH) == !!(bits & 1));
        assert(!!OFQ2_Supports(OFQ2_CAP_INDEXED_FETCH) == (bits == 3));
        OFQ2_Shutdown();
    }

    /* 0x65: three words naming the list's SDRAM address and length. */
    static uint32_t list[64] __attribute__((aligned(64)));
    ofq2_ready = ofq2_tristate_valid = true; ofq2_tristate_dirty = false;
    ofq2_caps = OFQ2_CAP_INDEXED_FETCH;
    reset_ring();
    assert(OFQ2_DrawCommandList(list, 25) && commits == 1 && committed_words == 3);
    assert(ring_words[0] == 0x65000002u && ring_words[1] == ((uint32_t)(uintptr_t)list & 0x03ffffffu));
    assert(ring_words[2] == 25 && ofq2_pending);
    reset_ring();
    assert(!OFQ2_DrawCommandList(list, 0) && !OFQ2_DrawCommandList(list, 1025));
    assert(!OFQ2_DrawCommandList((const uint32_t *)((uintptr_t)list + 2), 4));
    ofq2_tristate_dirty = true; assert(!OFQ2_DrawCommandList(list, 4));
    ofq2_tristate_dirty = false; ofq2_caps = 0; assert(!OFQ2_DrawCommandList(list, 4));
    assert(!reservations);

    /* 2D state, then the 3D pass's own state back; never armed = control 0. */
    ofq2_caps = OFQ2_CAP_FRAGMENT;
    ofq2_fragment_valid = false; ofq2_fragment_plain = false;
    sdk_fragment_valid = false; ofq2_fragment_control = 0;
    reset_ring();
    OFQ2_SetFragment2D();
    assert(commits == 1 && ring_words[1] == OFQ2_FRAGMENT_2D);
    reset_ring();
    OFQ2_SetFragment2D();			/* already in 2D: nothing */
    assert(!reservations);
    OFQ2_RestoreFragment();
    assert(commits == 1 && ring_words[1] == 0 && ofq2_fragment_control == 0);
    reset_ring();
    OFQ2_RestoreFragment();			/* not in 2D: nothing */
    assert(!reservations);
    assert(OFQ2_SetBlendAlpha(90));
    OFQ2_SetFragment2D();
    reset_ring();
    assert(OFQ2_SetBlendAlpha(90));		/* restores, then matches the shadow */
    assert(commits == 1 && ring_words[1] == (0x80u | 3u << 3 | 5u | 90u << 8));
    ofq2_caps = 0;
}

int main(void)
{
    test_capabilities();
    test_extension_capabilities();
    test_fan_packets();
    test_clip_packets_unchanged();
    test_wide_and_fragment_packets();
    test_fetch_and_2d_state();
    puts("PASS: real geometry capability dependencies; worker 3..32-vertex packet batching; inline three-vertex limit; fan ordering/culling/payloads; invalid state; unchanged clip uploads; os30 0x5D/0x60 discovery and packets; fetch bits, 0x65 lists, 2D fragment state and restore");
    return 0;
}
