/* Presentation-only fixture using the real SDK API and Graphics.cpp.
 * No effects/music or pacing: estimates this component, never complete FPS. */
#include "of.h"
#include "Graphics/Graphics.h"
namespace Shim {
    unsigned int palette[256], startpixel;
    unsigned char vram[640 * 960 + 1024];
}
int main()
{
    unsigned int state = 0x12345678u;
    for (unsigned int i = 0; i < sizeof(Shim::vram); ++i) {
        state ^= state << 13; state ^= state >> 17; state ^= state << 5;
        Shim::vram[i] = state & 3 ? (unsigned char)state : 0;
    }
    for (unsigned int i = 0; i < 256; ++i)
        Shim::palette[i] = (i << 16) | (i << 8) | i;
    Graphics graphics;
    graphics.Init(Graphics::WindowType::Fullscreen);
    const int widths[] = {320, 320, 640};
    const int heights[] = {200, 400, 350};
    for (int frame = 0; frame < 96; ++frame) {
        graphics.ChangeMode(widths[frame % 3], heights[frame % 3]);
        Shim::startpixel = (frame * 13) % 513;
        graphics.Update();
    }
    return 0;
}
