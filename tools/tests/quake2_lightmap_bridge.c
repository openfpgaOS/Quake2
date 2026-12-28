/* Use the actual backend copy aliasing and RGB565 conversion in the
 * lightmap history regression; keep the unused mini-GL sections discarded. */
#include <assert.h>
#define OFGL_UpdateLightmapRect TestRendererUpdateLightmapRect
#define OFGL_UpdateLightmapSamples TestRendererUpdateLightmapSamples
#define OFGL_UpdateWorldPolyLight TestRendererUpdateWorldPolyLight
#define OFGL_SetWorldPolyLight TestRendererSetWorldPolyLight
#include "../../src/quake2/openfpga/of_gl1.c"
#undef OFGL_UpdateLightmapRect
#undef OFGL_UpdateLightmapSamples
#undef OFGL_UpdateWorldPolyLight
#undef OFGL_SetWorldPolyLight

/* The GPU lightmap copy needs the material shader and lightmap unit, which
 * this harness does not have: lighting stays per vertex. */
int OFQ2_Supports(uint32_t cap) { (void)cap; return 0; }
int OFQ2_FastUpload(uint32_t a, const void *p, uint32_t n, int f)
{ (void)a; (void)p; (void)n; (void)f; abort(); }
uint32_t OFQ2_SetFragmentControl(uint32_t c) { (void)c; abort(); }
int OFQ2_FastUploadRect(uint32_t a, uint32_t dp, const void *p, uint32_t sp, uint32_t w, uint32_t r)
{ (void)a; (void)dp; (void)p; (void)sp; (void)w; (void)r; abort(); }

/* The original updater writes to pages of its own, but the page numbers are the
 * same: its uploads must not make the others' polygons look at theirs again. */
int TestLightmapReference;

void TestLightmapUpload(int texnum, int x, int y, int w, int h,
    const void *pixels, uint16_t pages[][128 * 128])
{
    int block = ofgl_lm_index(texnum);
    assert(block >= 1 && block <= 3);
    ofgl_lm[block] = pages[block-1];
    uint32_t version = ofgl_lm_version[block];
    ofgl_lm_store(block,x,y,w,h,pixels);
    if (TestLightmapReference) ofgl_lm_version[block] = version;
}

void TestLightmapUploadStride(int texnum, int x, int y, int w, int h,
    const uint32_t *pixels, int stride, uint16_t pages[][128 * 128])
{
    int block = ofgl_lm_index(texnum);
    assert(block >= 1 && block <= 3);
    ofgl_lm[block] = pages[block-1];
    uint32_t version = ofgl_lm_version[block];
    TestRendererUpdateLightmapRect(texnum,x,y,w,h,pixels,stride);
    if (TestLightmapReference) ofgl_lm_version[block] = version;
}

void TestLightmapUploadSamples(int texnum, const uint32_t *pixels,
    const uint16_t *indices, int count, uint16_t pages[][128 * 128])
{
    int block = ofgl_lm_index(texnum);
    assert(block >= 1 && block <= 3);
    ofgl_lm[block] = pages[block-1];
    TestRendererUpdateLightmapSamples(texnum,pixels,indices,count);
}

/* A polygon with a backend record, lit straight into its commands. */
void TestLightmapSetPoly(ofgl_world_poly_t *poly, int texnum, const uint16_t *rgb,
    uint16_t pages[][128 * 128])
{
    int block = ofgl_lm_index(texnum);
    assert(block >= 1 && block <= 3);
    ofgl_lm[block] = pages[block-1];
    TestRendererSetWorldPolyLight(poly,texnum,rgb);
}

/* What a draw of it does: its commands have the colours of the page, and a
 * list made of them before is known to be old if they are new. */
void TestLightmapDrawPoly(ofgl_world_poly_t *poly, int texnum, uint16_t pages[][128 * 128],
    uint16_t seen[32], uint32_t *serial)
{
    int block = ofgl_lm_index(texnum), changed = 0;
    assert(block >= 1 && block <= 3 && poly->lm_home == block);
    ofgl_lm[block] = pages[block-1];
    ofgl_lm_active = 1; ofgl_lmu_draw = 0;
    ofgl_world_colours(poly);
    for (int i = 0; i < poly->count; i++)
    {
        uint16_t rgb = pages[block-1][poly->light_index[i]];
        assert(poly->words[i * 5 + 2] >> 16 == rgb);
        assert((poly->words[i * 5 + 2] & 65535) == (uint32_t)i + 7);	/* z is kept */
        changed |= seen[i] != rgb;
        seen[i] = rgb;
    }
    assert(!changed || *serial != poly->words_serial);
    *serial = poly->words_serial;
}
