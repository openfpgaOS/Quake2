#!/usr/bin/env python3
"""Prepare a Second Reality framebuffer candidate in an isolated source copy."""
import argparse
import difflib
from pathlib import Path


def transform(source):
    old_palette = """    /* Push palette to SDK */
    for (int i = 0; i < PaletteColorCount; i++)
        of_video_palette(i, convert_palette(Shim::palette[i]));"""
    new_palette = """    // A single-entry service uploads the entire hardware palette. Submit
    // all entries together so each frame needs just one palette commit.
    uint32_t palette[PaletteColorCount];
    for (int i = 0; i < PaletteColorCount; i++)
        palette[i] = convert_palette(Shim::palette[i]);
    of_video_palette_bulk(palette, PaletteColorCount);"""
    assert source.count(old_palette) == 1, 'Unexpected palette upload; source needs review'
    source = source.replace(old_palette, new_palette)
    old = '''    memset(fb, 0, OF_SCREEN_W * OF_SCREEN_H);

    if (srcW <= OF_SCREEN_W && srcH <= 200)'''
    new = '''    // Every active pixel is replaced below. Clear only the borders, so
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

    if (srcW <= OF_SCREEN_W && srcH <= 200)'''
    assert source.count(old) == 1, 'Unexpected framebuffer clear; source needs review'
    source = source.replace(old, new)
    old = '''        for (int y = 0; y < dispH; y++)
            memcpy(&fb[(y + offy) * OF_SCREEN_W], &src[y * srcW], dispW);'''
    new = '''        if (srcW == OF_SCREEN_W)
            memcpy(fb + offy * OF_SCREEN_W, src, dispH * OF_SCREEN_W);
        else
            for (int y = 0; y < dispH; y++)
                memcpy(&fb[(y + offy) * OF_SCREEN_W], &src[y * srcW], dispW);'''
    assert source.count(old) == 1, 'Unexpected framebuffer copy; source needs review'
    return source.replace(old, new)


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument('--source', type=Path, required=True)
    ap.add_argument('--output', type=Path, required=True)
    args = ap.parse_args()
    before = args.source.read_text()
    after = transform(before)
    args.output.mkdir(parents=True, exist_ok=False)
    (args.output / 'Graphics.cpp').write_text(after)
    path = 'src/secondreality/Graphics/Graphics.cpp'
    (args.output / 'secondreality.patch').write_text(''.join(difflib.unified_diff(
        before.splitlines(True), after.splitlines(True), fromfile='a/' + path, tofile='b/' + path)))


if __name__ == '__main__':
    main()
