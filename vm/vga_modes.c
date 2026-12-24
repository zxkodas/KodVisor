// The high-resolution modes of the graphics card. Here the guest draws each pixel in the card's
// memory. All we do is copy them to the picture, in the format that Windows wants.
//
// The guest chooses a mode with a few settings. It writes the number of one to the first port,
// and then uses the second port to change it, as with the rest of the card.
#include "vga.h"

#include <string.h>

enum {
    VERSION = 0,
    WIDTH = 1,  // of the screen, in pixels
    HEIGHT = 2,
    DEPTH = 3,  // how many bits each pixel has
    SWITCH = 4, // turns the mode on and off. See below
    BANK = 5,   // see vga_find_pixel_byte
    ROW_WIDTH = 6,  // how far each row is from the next one in memory, in pixels
    ROW_COUNT = 7,  // how many rows fit in the memory. The guest can only read it
    LEFT = 8,       // the pixel in the top left corner of the screen. A game can draw its next
    TOP = 9,        // picture below the first one, and then show it at once by changing TOP
    MEMORY = 10     // how much memory the card has, in banks. Also only to read
};

// The bits of SWITCH.
#define ON 0x01
#define ASK_FOR_LIMITS 0x02 // WIDTH, HEIGHT and DEPTH answer with the biggest possible numbers
#define COLORS_8BIT 0x20
#define KEEP_MEMORY 0x80    // otherwise, a new mode starts with a black screen

#define OLDEST_VERSION 0xB0C0
#define NEWEST_VERSION 0xB0C5
#define BANK_SIZE 0x10000u

bool vga_has_pixels(const Vga *vga)
{
    return vga->pixels && vga->mode[SWITCH] & ON;
}

bool vga_has_8bit_colors(const Vga *vga)
{
    return vga_has_pixels(vga) && vga->mode[SWITCH] & COLORS_8BIT;
}

// How many bytes each pixel has. Returns 0 if we don't have this mode.
static uint32_t bytes_per_pixel(const Vga *vga)
{
    switch (vga->mode[DEPTH]) {
    case 8: return 1;
    case 15: case 16: return 2;
    case 24: return 3;
    case 32: return 4;
    default: return 0; // 4 bits work like the old graphics modes, which we don't have yet
    }
}

static uint32_t bytes_per_row(const Vga *vga)
{
    // Guests may leave it at 0, or forget it when they change the mode.
    uint16_t width = vga->mode[WIDTH], row_width = vga->mode[ROW_WIDTH];
    return (row_width > width ? row_width : width) * bytes_per_pixel(vga);
}

void vga_write_mode(Vga *vga, uint16_t offset, uint16_t value)
{
    if (offset == 0) {
        vga->mode_index = value;
        return;
    }
    vga->changed = true;
    switch (vga->mode_index) {
    case VERSION: // the guest tries versions, and reads which one stays
        if (value >= OLDEST_VERSION && value <= NEWEST_VERSION) vga->mode[VERSION] = value;
        break;
    case SWITCH:
        if (value & ON && !(vga->mode[SWITCH] & ON)) { // a new mode starts
            vga->mode[ROW_WIDTH] = vga->mode[WIDTH];
            vga->mode[LEFT] = vga->mode[TOP] = vga->mode[BANK] = 0;
            if (vga->pixels && !(value & KEEP_MEMORY)) memset(vga->pixels, 0, VGA_PIXELS_SIZE);
        }
        vga->mode[SWITCH] = value;
        break;
    case WIDTH: case HEIGHT: case DEPTH: case BANK: case ROW_WIDTH: case LEFT: case TOP:
        // Any number is fine here. Drawing checks them all together, because the guest changes
        // them one by one, and they may not fit together in between.
        vga->mode[vga->mode_index] = value;
        break;
    }
}

uint16_t vga_read_mode(const Vga *vga, uint16_t offset)
{
    if (offset == 0) return vga->mode_index;
    bool limits = (vga->mode[SWITCH] & ASK_FOR_LIMITS) != 0;
    switch (vga->mode_index) {
    case VERSION: return vga->mode[VERSION] ? vga->mode[VERSION] : OLDEST_VERSION;
    case WIDTH: return limits ? VGA_MAX_WIDTH : vga->mode[WIDTH];
    case HEIGHT: return limits ? VGA_MAX_HEIGHT : vga->mode[HEIGHT];
    case DEPTH: return limits ? 32 : vga->mode[DEPTH];
    case ROW_COUNT: {
        uint32_t size = bytes_per_row(vga);
        uint32_t count = size ? VGA_PIXELS_SIZE / size : 0;
        return (uint16_t)(count > UINT16_MAX ? UINT16_MAX : count);
    }
    case MEMORY: return VGA_PIXELS_SIZE / BANK_SIZE;
    case SWITCH: case BANK: case ROW_WIDTH: case LEFT: case TOP: return vga->mode[vga->mode_index];
    default: return 0;
    }
}

// A 16-bit program can't reach the pixels, far after 1 MiB. It sees only a piece of 64 KiB, a
// "bank", at the old address of the card, and a setting says which one.
uint8_t *vga_find_pixel_byte(const Vga *vga, uint32_t offset)
{
    uint32_t position = vga->mode[BANK] * BANK_SIZE + offset;
    return offset < BANK_SIZE && position < VGA_PIXELS_SIZE ? vga->pixels + position : NULL;
}

// Makes a number with few bits as bright as one with 8 bits. The biggest one has to become 255,
// so the empty bits at the end get a copy of the first ones.
static uint32_t to_8bit(uint32_t value, int bits)
{
    value &= (1u << bits) - 1;
    return value << (8 - bits) | value >> (2 * bits - 8);
}

static uint32_t make_pixel(uint32_t red, uint32_t green, uint32_t blue)
{
    return red << 16 | green << 8 | blue;
}

uint32_t vga_make_color(const Vga *vga, uint8_t number, int bits)
{
    const uint8_t *color = vga->colors + number * 3;
    return make_pixel(to_8bit(color[0], bits), to_8bit(color[1], bits), to_8bit(color[2], bits));
}

// Translates one row of the guest's pixels.
static void read_row(const Vga *vga, const uint8_t *from, int width, uint32_t *to)
{
    switch (vga->mode[DEPTH]) {
    case 8: { // each byte is the number of one of the 256 colors
        int bits = vga_has_8bit_colors(vga) ? 8 : 6;
        for (int x = 0; x < width; x++) to[x] = vga_make_color(vga, from[x], bits);
        break;
    }
    case 15: case 16: { // red, green and blue share 2 bytes. With 16 bits, green has 6 of them
        int green = vga->mode[DEPTH] == 16 ? 6 : 5;
        for (int x = 0; x < width; x++) {
            uint32_t pixel = from[x * 2] | from[x * 2 + 1] << 8;
            to[x] = make_pixel(to_8bit(pixel >> (5 + green), 5), to_8bit(pixel >> 5, green),
                               to_8bit(pixel, 5));
        }
        break;
    }
    case 24:
        for (int x = 0; x < width; x++) {
            to[x] = make_pixel(from[x * 3 + 2], from[x * 3 + 1], from[x * 3]);
        }
        break;
    case 32: // like ours, but the guest may use the highest byte for something else
        memcpy(to, from, width * sizeof(*to));
        for (int x = 0; x < width; x++) to[x] &= 0xFFFFFF;
        break;
    }
}

bool vga_draw_pixels(const Vga *vga, VgaPicture *picture)
{
    int width = vga->mode[WIDTH], height = vga->mode[HEIGHT];
    if (width > VGA_MAX_WIDTH) width = VGA_MAX_WIDTH;
    if (height > VGA_MAX_HEIGHT) height = VGA_MAX_HEIGHT;
    if (width == 0 || height == 0) return false; // nothing to show. The old picture stays
    bool is_new = width != picture->width || height != picture->height;
    picture->width = width;
    picture->height = height;
    picture->changed_from = is_new ? 0 : height;
    picture->changed_to = is_new ? height : 0;

    uint32_t pixel_size = bytes_per_pixel(vga);
    uint64_t row_size = bytes_per_row(vga);
    uint64_t start = vga->mode[TOP] * row_size + vga->mode[LEFT] * pixel_size;
    for (int y = 0; y < height; y++, start += row_size) {
        uint32_t row[VGA_MAX_WIDTH] = {0}; // black, if it's after the end of the memory
        if (start + (uint64_t)width * pixel_size <= VGA_PIXELS_SIZE) {
            read_row(vga, vga->pixels + start, width, row);
        }
        // The guest changes its pixels without telling us, so we compare them, as with text.
        uint32_t *old = picture->pixels + (size_t)y * width;
        if (!is_new && memcmp(old, row, width * sizeof(*row)) == 0) continue;
        memcpy(old, row, width * sizeof(*row));
        if (y < picture->changed_from) picture->changed_from = y;
        if (y >= picture->changed_to) picture->changed_to = y + 1;
    }
    return picture->changed_to > 0;
}
