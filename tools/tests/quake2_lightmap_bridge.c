/* Use the actual backend copy aliasing and RGB565 conversion in the
 * lightmap history regression; keep the unused mini-GL sections discarded. */
#include <assert.h>
#define OFGL_UpdateLightmapRect TestRendererUpdateLightmapRect
#define OFGL_UpdateLightmapSamples TestRendererUpdateLightmapSamples
#define OFGL_UpdateWorldPolyLight TestRendererUpdateWorldPolyLight
#include "../../src/quake2/openfpga/of_gl1.c"
#undef OFGL_UpdateLightmapRect
#undef OFGL_UpdateLightmapSamples
#undef OFGL_UpdateWorldPolyLight

/* The GPU lightmap copy needs the material shader and lightmap unit, which
 * this harness does not have: lighting stays per vertex. */
int OFQ2_Supports(uint32_t cap) { (void)cap; return 0; }
int OFQ2_FastUpload(uint32_t a, const void *p, uint32_t n, int f)
{ (void)a; (void)p; (void)n; (void)f; abort(); }
uint32_t OFQ2_SetFragmentControl(uint32_t c) { (void)c; abort(); }
int OFQ2_FastUploadRect(uint32_t a, uint32_t dp, const void *p, uint32_t sp, uint32_t w, uint32_t r)
{ (void)a; (void)dp; (void)p; (void)sp; (void)w; (void)r; abort(); }

void TestLightmapUpload(int texnum, int x, int y, int w, int h,
    const void *pixels, uint16_t pages[][128 * 128])
{
    int block = ofgl_lm_index(texnum);
    assert(block >= 1 && block <= 3);
    ofgl_lm[block] = pages[block-1];
    ofgl_lm_store(block,x,y,w,h,pixels);
}

void TestLightmapUploadStride(int texnum, int x, int y, int w, int h,
    const uint32_t *pixels, int stride, uint16_t pages[][128 * 128])
{
    int block = ofgl_lm_index(texnum);
    assert(block >= 1 && block <= 3);
    ofgl_lm[block] = pages[block-1];
    TestRendererUpdateLightmapRect(texnum,x,y,w,h,pixels,stride);
}

void TestLightmapUploadSamples(int texnum, const uint32_t *pixels,
    const uint16_t *indices, int count, uint16_t pages[][128 * 128])
{
    int block = ofgl_lm_index(texnum);
    assert(block >= 1 && block <= 3);
    ofgl_lm[block] = pages[block-1];
    TestRendererUpdateLightmapSamples(texnum,pixels,indices,count);
}
