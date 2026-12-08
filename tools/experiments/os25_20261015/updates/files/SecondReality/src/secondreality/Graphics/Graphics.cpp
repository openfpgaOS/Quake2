/*
 * Graphics.cpp — openfpgaOS backend for SecondReality++
 *
 * Replaces the OpenGL/D3D11 renderer with SDK framebuffer calls.
 * Converts indexed Shim::vram[] + palette to 320x240 output.
 */

#include "Graphics.h"
#include "shims.h"
#include "of.h"

static int g_srcW = 320;
static int g_srcH = 200;

bool Graphics::Init(WindowType)
{
    of_video_init();
    return true;
}

void Graphics::ChangeMode(int x, int y, float)
{
    g_srcW = x;
    g_srcH = y;
}

/* Convert Shim::palette entry to SDK 0x00RRGGBB format.
 * Shim format: (b << 2) | (g << 10) | (r << 18)
 * Each component is stored as value << 2 (6-bit VGA -> 8-bit). */
static uint32_t convert_palette(unsigned int p)
{
    uint8_t b = (p >>  0) & 0xFF;
    uint8_t g = (p >>  8) & 0xFF;
    uint8_t r = (p >> 16) & 0xFF;
    return ((uint32_t)r << 16) | ((uint32_t)g << 8) | b;
}

void Graphics::PrepareTextureForGPU()
{
    /* no-op — we do the conversion in Update() */
}

void Graphics::Update()
{
    // A single-entry service uploads the entire hardware palette. Submit
    // all entries together so each frame needs just one palette commit.
    uint32_t palette[PaletteColorCount];
    for (int i = 0; i < PaletteColorCount; i++)
        palette[i] = convert_palette(Shim::palette[i]);
    of_video_palette_bulk(palette, PaletteColorCount);

    uint8_t *fb = of_video_surface();
    const unsigned char *src = Shim::vram + Shim::startpixel;

    /* Map source to 320x240, no stretching.
     *
     * 320x200: center with 20px letterbox top/bottom
     * 320x400: display all 400 lines scaled to 200, then letterbox
     * 640xN:   downsample 2:1 wide, center vertically
     */
    int srcW = g_srcW;
    int srcH = g_srcH;
    int dispW = srcW > OF_SCREEN_W ? OF_SCREEN_W : srcW;
    int dispH;

    // Every active pixel is replaced below. Clear only the borders, so
    // triple-buffer reuse never depends on the previous contents of a page.
    if (srcW <= OF_SCREEN_W && srcH <= 200)
        dispH = srcH;
    else if (srcW <= OF_SCREEN_W && srcH <= 400)
        dispH = srcH / 2;
    else
        dispH = srcH > OF_SCREEN_H ? OF_SCREEN_H : srcH;
    const int borderY = (OF_SCREEN_H - dispH) / 2;
    memset(fb, 0, borderY * OF_SCREEN_W);
    memset(fb + (borderY + dispH) * OF_SCREEN_W, 0,
           (OF_SCREEN_H - borderY - dispH) * OF_SCREEN_W);
    if (srcW < OF_SCREEN_W && srcH <= 400)
        for (int y = 0; y < dispH; ++y)
            memset(fb + (borderY + y) * OF_SCREEN_W + dispW, 0,
                   OF_SCREEN_W - dispW);

    if (srcW <= OF_SCREEN_W && srcH <= 200)
    {
        /* 320x200 → center vertically */
        dispH = srcH;
        int offy = (OF_SCREEN_H - dispH) / 2;
        if (srcW == OF_SCREEN_W)
            memcpy(fb + offy * OF_SCREEN_W, src, dispH * OF_SCREEN_W);
        else
            for (int y = 0; y < dispH; y++)
                memcpy(&fb[(y + offy) * OF_SCREEN_W], &src[y * srcW], dispW);
    }
    else if (srcW <= OF_SCREEN_W && srcH <= 400)
    {
        /* 320x400 → merge pairs of lines into 200 output lines.
         * For each pixel, take whichever of the two source lines
         * has content (non-zero). This preserves all font strokes
         * that would otherwise be lost to line-skipping. */
        dispH = srcH / 2;
        int offy = (OF_SCREEN_H - dispH) / 2;
        for (int y = 0; y < dispH; y++)
        {
            const unsigned char *row_e = &src[(y * 2) * srcW];
            const unsigned char *row_o = &src[(y * 2 + 1) * srcW];
            uint8_t *out = &fb[(y + offy) * OF_SCREEN_W];
            for (int x = 0; x < dispW; x++)
                out[x] = row_e[x] ? row_e[x] : row_o[x];
        }
    }
    else
    {
        /* 640xN → downsample 2:1 wide, scale height to fit */
        dispH = srcH;
        if (dispH > OF_SCREEN_H) dispH = OF_SCREEN_H;
        int offy = (OF_SCREEN_H - dispH) / 2;
        for (int y = 0; y < dispH; y++)
        {
            int sy = y * srcH / dispH;
            for (int x = 0; x < OF_SCREEN_W; x++)
                fb[(y + offy) * OF_SCREEN_W + x] = src[sy * srcW + x * 2];
        }
    }

    of_video_flush();
    of_video_flip();
    /* No of_video_sync() — triple buffering means flip never blocks.
     * The third buffer absorbs the new frame while the previous
     * one is still being scanned out. */
}

void Graphics::HandleMessages()
{
    of_input_poll();
}

bool Graphics::WantsToQuit()
{
    of_input_poll();
    return of_btn_pressed(OF_BTN_SELECT);
}

void Graphics::Close()
{
}
