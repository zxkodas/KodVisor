// The old 16-color graphics modes (EGA and VGA), like 640 x 480 with 4 bits per pixel. Windows
// setup and ReactOS start in one of them, before they have a driver for the card.
//
// The card has 4 pieces of memory, called "planes", at the same address. A pixel has one bit
// in each plane, and the 4 bits together are the number of its color. A guest that draws
// a letter or a line would have to change 4 bytes for every 8 pixels. To spare it that, the
// card does part of the work: when the guest writes one byte, the card can send it to several
// planes, mix it with the pixels already there, and change only some of the 8 pixels.
#include "vga.h"

#include <string.h>

// The settings that we use. "graphics" and "sequencer" are two groups, as in vga.c.
enum {
    SET_RESET = 0,        // a color that the card writes to all 8 pixels, for some planes
    ENABLE_SET_RESET = 1, // the planes that use it instead of the guest's byte
    COLOR_COMPARE = 2,    // a color that a read can look for
    ROTATE_FUNCTION = 3,  // bits 0-2: turns the guest's byte. Bits 3-4: how to mix it
    READ_PLANE = 4,
    WRITE_MODE = 5,    // bits 0-1: how a write works. Bit 3: how a read works. Bit 4: odd/even
    GRAPHICS_MISC = 6,    // bit 0: graphics. Bits 2-3: where the memory is
    COLOR_IGNORE = 7,     // the planes that a read doesn't look at
    BIT_MASK = 8,         // the pixels that a write may change
    SEQ_COLUMNS = 1,      // bit 3: each pixel is 2 wide
    SEQ_PLANES = 2,       // the planes that a write reaches
    SEQ_MEMORY = 4,       // bit 3: "chain 4", the 256-color mode
    CRTC_START = 12,
    CRTC_COLUMNS = 1,
    CRTC_LETTER = 9,      // bit 7: each line is drawn twice
    CRTC_HIGH_BITS = 7,
    CRTC_LINES = 18,
    CRTC_WIDTH = 19,
    ATTRIBUTE_MODE = 16,
    ATTRIBUTE_PLANES = 18, // the planes that count for the color
    ATTRIBUTE_SELECT = 20  // the highest bits of the color number
};

#define PLANE_SIZE 0x10000u

bool vga_is_planar(const Vga *vga)
{
    // We don't have the modes that give each plane every other byte (CGA) or that put 4 pixels
    // in a row (256 colors).
    return vga->graphics[GRAPHICS_MISC] & 1 && !(vga->sequencer[SEQ_MEMORY] & 8)
        && !(vga->graphics[WRITE_MODE] & 0x10);
}

static uint8_t rotate_right(uint8_t value, int count)
{
    return (uint8_t)((value >> count | value << (8 - count)) & 0xFF);
}

// Only the memory map with 64 KiB at 0xA0000, which the BIOS uses, is here. The bigger one
// (128 KiB) would use the same planes, and nothing needs more.
static bool is_in_memory(const Vga *vga, uint32_t offset)
{
    return offset < PLANE_SIZE && (vga->graphics[GRAPHICS_MISC] >> 2 & 3) <= 1;
}

void vga_planar_write(Vga *vga, uint32_t offset, uint8_t value)
{
    if (!is_in_memory(vga, offset)) return;
    const uint8_t *g = vga->graphics;
    int mode = g[WRITE_MODE] & 3;
    int function = g[ROTATE_FUNCTION] >> 3 & 3;
    uint8_t turned = rotate_right(value, g[ROTATE_FUNCTION] & 7);
    uint8_t mask = g[BIT_MASK];
    uint8_t data[4];

    for (int plane = 0; plane < 4; plane++) {
        uint8_t set = g[SET_RESET] >> plane & 1 ? 0xFF : 0;
        switch (mode) {
        case 0: data[plane] = g[ENABLE_SET_RESET] >> plane & 1 ? set : turned; break;
        case 1: data[plane] = vga->latches[plane]; break; // copies what the last read had
        case 2: data[plane] = value >> plane & 1 ? 0xFF : 0; break;
        default: data[plane] = set; break;
        }
        if (mode != 1) { // mix with the pixels that the last read had
            uint8_t old = vga->latches[plane];
            if (function == 1) data[plane] &= old;
            else if (function == 2) data[plane] |= old;
            else if (function == 3) data[plane] ^= old;
        }
    }
    if (mode == 3) mask &= turned; // here the guest's byte says which pixels to change
    if (mode == 1) mask = 0xFF;    // and here the pixels are the whole copy

    for (int plane = 0; plane < 4; plane++) {
        if (!(vga->sequencer[SEQ_PLANES] >> plane & 1)) continue;
        uint8_t *byte = &vga->planes[plane][offset];
        *byte = (uint8_t)((data[plane] & mask) | (vga->latches[plane] & ~mask));
    }
}

uint8_t vga_planar_read(Vga *vga, uint32_t offset)
{
    if (!is_in_memory(vga, offset)) return 0xFF;
    for (int plane = 0; plane < 4; plane++) vga->latches[plane] = vga->planes[plane][offset];
    const uint8_t *g = vga->graphics;
    if (!(g[WRITE_MODE] & 8)) return vga->latches[g[READ_PLANE] & 3];
    // The other way to read answers which of the 8 pixels have exactly the color that the
    // guest looks for. Planes that the guest ignores always match.
    uint8_t answer = 0xFF;
    for (int plane = 0; plane < 4; plane++) {
        if (!(g[COLOR_IGNORE] >> plane & 1)) continue;
        uint8_t wanted = g[COLOR_COMPARE] >> plane & 1 ? 0xFF : 0;
        answer &= (uint8_t)~(vga->latches[plane] ^ wanted);
    }
    return answer;
}

bool vga_draw_planar(const Vga *vga, VgaPicture *picture)
{
    const uint8_t *crtc = vga->crtc;
    int width = (crtc[CRTC_COLUMNS] + 1) * 8 * (vga->sequencer[SEQ_COLUMNS] & 8 ? 2 : 1);
    int lines = (crtc[CRTC_LINES] | (crtc[CRTC_HIGH_BITS] & 0x02) << 7
                                  | (crtc[CRTC_HIGH_BITS] & 0x40) << 3) + 1;
    int repeat = crtc[CRTC_LETTER] & 0x80 ? 2 : 1; // 200-line modes draw each line twice
    int height = lines / repeat;
    int pixel_width = vga->sequencer[SEQ_COLUMNS] & 8 ? 2 : 1;
    if (width > VGA_MAX_WIDTH) width = VGA_MAX_WIDTH;
    if (height > VGA_MAX_HEIGHT) height = VGA_MAX_HEIGHT;
    picture->width = width;
    picture->height = height;

    // The 16 colors go through the "palette" (the attribute settings), then through the 256
    // colors. The palette has 6 bits, and the 2 highest bits of the number come from elsewhere.
    uint8_t mode = vga->attribute[ATTRIBUTE_MODE], select = vga->attribute[ATTRIBUTE_SELECT];
    uint32_t colors[16];
    for (int i = 0; i < 16; i++) {
        uint8_t entry = vga->attribute[i] & 0x3F, number;
        if (mode & 0x80) number = (uint8_t)((entry & 0x0F) | (select & 0x0F) << 4);
        else number = (uint8_t)(entry | (select & 0x0C) << 4);
        colors[i] = vga_make_color(vga, number, 6);
    }
    uint8_t enabled = vga->attribute[ATTRIBUTE_PLANES] & 0x0F;

    uint32_t start = (uint32_t)crtc[CRTC_START] << 8 | crtc[CRTC_START + 1];
    uint32_t stride = (uint32_t)crtc[CRTC_WIDTH] * 2; // bytes from one row to the next
    for (int y = 0; y < height; y++) {
        uint32_t *pixel = picture->pixels + (size_t)y * width;
        for (int x = 0; x < width; x++) {
            uint32_t position = (start + y * stride + x / pixel_width / 8) % PLANE_SIZE;
            int bit = 7 - x / pixel_width % 8;
            int number = 0;
            for (int plane = 0; plane < 4; plane++) {
                number |= (vga->planes[plane][position] >> bit & 1) << plane;
            }
            pixel[x] = colors[number & enabled];
        }
    }
    return true;
}
