#include "vga.h"

#include <string.h>

// The ports.
enum {
    ATTRIBUTE = 0x3C0,
    ATTRIBUTE_READ = 0x3C1,
    MISC_WRITE = 0x3C2,
    SEQUENCER = 0x3C4, // the next port has the value. Also for GRAPHICS and CRTC
    COLOR_TO_READ = 0x3C7,
    COLOR_TO_WRITE = 0x3C8,
    COLOR = 0x3C9,
    MISC_READ = 0x3CC,
    GRAPHICS = 0x3CE,
    CRTC = 0x3D4,
    STATUS = 0x3DA
};

// The settings that we use, by group.
enum {
    SEQUENCER_SHAPE = 1,  // bit 0: letters are 8 pixels wide instead of 9
    SEQUENCER_WRITE = 2,  // which of the card's 4 pieces of memory the guest writes to
    GRAPHICS_READ = 4,    // and which one it reads
    GRAPHICS_MODE = 6,    // bit 0: the memory has pixels, not text
    CRTC_COLUMNS = 1,     // minus 1
    CRTC_HIGH_BITS = 7,   // of CRTC_LINES, among others
    CRTC_LETTER = 9,      // the height of a letter, minus 1
    CRTC_CURSOR_TOP = 10, // the cursor's first line inside the letter. Bit 5 hides it
    CRTC_CURSOR_BOTTOM = 11,
    CRTC_START = 12,  // the first letter on the screen. This and CRTC_CURSOR use 2 settings
    CRTC_CURSOR = 14, // the letter where the cursor is
    CRTC_LOCK = 17,   // bit 7 protects settings 0 to 7
    CRTC_LINES = 18,  // the height of the screen in pixels, minus 1
    CRTC_WIDTH = 19,  // how far each row is from the next one in memory, in pairs of letters
    ATTRIBUTE_MODE = 16
};

#define FONT_PIECE 2            // the piece of memory with the font
#define SCREEN_ON 0x20          // in the index of the attribute group
#define REPEAT_LAST_PIXEL 4     // in ATTRIBUTE_MODE, as the next one
#define TEXT_CAN_BLINK 8
#define CURSOR_HIDDEN 0x20
#define LETTER_ROOM 32          // bytes for each letter in the font, even if it's less high
#define LETTER_COUNT (VGA_TEXT_SIZE / 2)
#define BLINK_TIME 250000000ull // nanoseconds

// The registers behind VGA_MODE_PORT.
enum {
    MODE_VERSION = 0,
    MODE_MEMORY = 10 // how much memory the card has, in pieces of 64 KiB
};
#define OLDEST_VERSION 0xB0C0
#define NEWEST_VERSION 0xB0C5

void vga_init(Vga *vga, const uint8_t *text)
{
    *vga = (Vga){.text = text, .mode_version = OLDEST_VERSION, .changed = true};
}

void vga_write(Vga *vga, uint16_t port, uint8_t value)
{
    vga->changed = true;
    switch (port) {
    case ATTRIBUTE:
        if (vga->attribute_has_index) vga->attribute[vga->attribute_index % 32] = value;
        else vga->attribute_index = value;
        vga->attribute_has_index = !vga->attribute_has_index;
        break;
    case MISC_WRITE:
        vga->misc = value;
        break;
    case SEQUENCER:
        vga->sequencer_index = value % 8;
        break;
    case SEQUENCER + 1:
        vga->sequencer[vga->sequencer_index] = value;
        break;
    case GRAPHICS:
        vga->graphics_index = value % 16;
        break;
    case GRAPHICS + 1:
        vga->graphics[vga->graphics_index] = value;
        break;
    case CRTC:
        vga->crtc_index = value % 32;
        break;
    case CRTC + 1:
        // Old programs for older cards would change these to something that doesn't work.
        if (vga->crtc_index < 8 && vga->crtc[CRTC_LOCK] & 0x80) break;
        vga->crtc[vga->crtc_index] = value;
        break;
    case COLOR_TO_READ:
        vga->color_to_read = value * 3;
        break;
    case COLOR_TO_WRITE:
        vga->color_to_write = value * 3;
        break;
    case COLOR: // three times for each color: red, green and blue. Then comes the next color
        vga->colors[vga->color_to_write] = value & 63;
        vga->color_to_write = (vga->color_to_write + 1) % sizeof(vga->colors);
        break;
    }
}

uint8_t vga_read(Vga *vga, uint16_t port)
{
    switch (port) {
    case ATTRIBUTE: return vga->attribute_index;
    case ATTRIBUTE_READ: return vga->attribute[vga->attribute_index % 32];
    case MISC_READ: return vga->misc;
    case SEQUENCER: return vga->sequencer_index;
    case SEQUENCER + 1: return vga->sequencer[vga->sequencer_index];
    case GRAPHICS: return vga->graphics_index;
    case GRAPHICS + 1: return vga->graphics[vga->graphics_index];
    case CRTC: return vga->crtc_index;
    case CRTC + 1: return vga->crtc[vga->crtc_index];
    case COLOR_TO_WRITE: return (uint8_t)(vga->color_to_write / 3);
    case COLOR: {
        uint8_t value = vga->colors[vga->color_to_read];
        vga->color_to_read = (vga->color_to_read + 1) % sizeof(vga->colors);
        return value;
    }
    case STATUS:
        // Old screens drew with a ray that went down and jumped back up. These two bits say
        // whether it's on its way back. Guests wait for it, so it changes at each question.
        vga->status ^= 0x09;
        vga->attribute_has_index = false; // a side effect that guests count on
        return vga->status;
    default: return 0xFF;
    }
}

void vga_write_mode(Vga *vga, uint16_t offset, uint16_t value)
{
    if (offset == 0) {
        vga->mode_index = value;
    } else if (vga->mode_index == MODE_VERSION && value >= OLDEST_VERSION && value <= NEWEST_VERSION) {
        vga->mode_version = value; // the guest tries versions, and reads which one stays
    }
}

uint16_t vga_read_mode(const Vga *vga, uint16_t offset)
{
    if (offset == 0) return vga->mode_index;
    switch (vga->mode_index) {
    case MODE_VERSION: return vga->mode_version;
    case MODE_MEMORY: return 4; // 256 KiB, as a normal VGA. Too little for a high resolution
    default: return 0;
    }
}

// A VGA has 4 pieces of memory at the same address, and two settings choose which ones the
// guest uses. The text is in two of them, and the font in another. We only need the font.
void vga_write_memory(Vga *vga, uint32_t offset, uint8_t value)
{
    if (!(vga->sequencer[SEQUENCER_WRITE] & 1 << FONT_PIECE) || offset >= sizeof(vga->font)) return;
    vga->font[offset] = value;
    vga->changed = true;
}

uint8_t vga_read_memory(const Vga *vga, uint32_t offset)
{
    if ((vga->graphics[GRAPHICS_READ] & 3) != FONT_PIECE || offset >= sizeof(vga->font)) return 0xFF;
    return vga->font[offset];
}

// Text has 16 colors. Each one is a number in "attribute", which is one of the 256 "colors".
static uint32_t find_color(const Vga *vga, int number)
{
    const uint8_t *color = vga->colors + (vga->attribute[number] & 63) * 3;
    uint32_t pixel = 0;
    for (int i = 0; i < 3; i++) {
        // From 0 to 63, to 0 to 255. The second part makes 63 become 255 instead of 252.
        pixel = pixel << 8 | (color[i] << 2 | color[i] >> 4);
    }
    return pixel;
}

// Two settings that are one number.
static uint32_t crtc_pair(const Vga *vga, int index)
{
    return vga->crtc[index] << 8 | vga->crtc[index + 1];
}

static void draw_text(const Vga *vga, VgaPicture *picture)
{
    const uint8_t *crtc = vga->crtc;
    uint8_t mode = vga->attribute[ATTRIBUTE_MODE];
    int letter_width = vga->sequencer[SEQUENCER_SHAPE] & 1 ? 8 : 9;
    int letter_height = (crtc[CRTC_LETTER] & 31) + 1;
    int columns = crtc[CRTC_COLUMNS] + 1;
    if (columns > VGA_MAX_WIDTH / letter_width) columns = VGA_MAX_WIDTH / letter_width;
    // The number of lines has 10 bits. Two of them are in another setting, in bits 1 and 6.
    int lines = (crtc[CRTC_LINES] | (crtc[CRTC_HIGH_BITS] & 0x02) << 7
                                  | (crtc[CRTC_HIGH_BITS] & 0x40) << 3) + 1;
    picture->width = columns * letter_width;
    picture->height = lines;
    memset(picture->pixels, 0, sizeof(uint32_t) * picture->width * lines);

    uint32_t colors[16];
    for (int i = 0; i < 16; i++) colors[i] = find_color(vga, i);
    uint32_t start = crtc_pair(vga, CRTC_START);
    uint32_t cursor = crtc_pair(vga, CRTC_CURSOR);
    int cursor_top = crtc[CRTC_CURSOR_TOP] & 31, cursor_bottom = crtc[CRTC_CURSOR_BOTTOM] & 31;
    bool cursor_on = !(crtc[CRTC_CURSOR_TOP] & CURSOR_HIDDEN) && picture->blinks % 2 == 0;
    bool text_on = picture->blinks / 2 % 2 == 0; // text blinks more slowly than the cursor

    for (int y = 0; y < lines / letter_height * letter_height; y++) {
        uint32_t *pixel = picture->pixels + (size_t)y * picture->width;
        uint32_t row = start + y / letter_height * crtc[CRTC_WIDTH] * 2;
        int line = y % letter_height; // inside the letter
        for (int column = 0; column < columns; column++) {
            uint32_t position = row + column;
            const uint8_t *cell = picture->text + position % LETTER_COUNT * 2;
            uint8_t letter = cell[0], color = cell[1];
            // Each bit is a pixel, from left to right. The bit after the last one stays for
            // the 9th pixel, which isn't in the font. It's empty, so letters don't touch.
            int shape = vga->font[letter * LETTER_ROOM + line] << 1;
            // But the lines of boxes have to touch. They're letters 0xC0 to 0xDF.
            if (mode & REPEAT_LAST_PIXEL && letter >= 0xC0 && letter <= 0xDF) shape |= shape >> 1 & 1;
            if (mode & TEXT_CAN_BLINK) { // then the highest bit means that, and not a color
                if (color & 0x80 && !text_on) shape = 0;
                color &= 0x7F;
            }
            if (cursor_on && position == cursor && line >= cursor_top && line <= cursor_bottom) {
                shape = 0x1FF;
            }
            uint32_t front = colors[color & 15], back = colors[color >> 4];
            for (int bit = 8; bit > 8 - letter_width; bit--) {
                *pixel++ = shape >> bit & 1 ? front : back;
            }
        }
    }
}

bool vga_draw(Vga *vga, uint64_t now, VgaPicture *picture)
{
    uint64_t blinks = now / BLINK_TIME;
    // The guest can write text without us noticing, so we have to compare it.
    if (!vga->changed && blinks == picture->blinks && picture->width
        && memcmp(picture->text, vga->text, VGA_TEXT_SIZE) == 0) {
        return false;
    }
    vga->changed = false;
    picture->blinks = blinks;
    memcpy(picture->text, vga->text, VGA_TEXT_SIZE);

    // While the guest changes the mode, it turns the screen off, because the settings don't
    // fit together then. We also show black for graphics, which we can't draw yet.
    if (vga->attribute_index & SCREEN_ON && !(vga->graphics[GRAPHICS_MODE] & 1)) {
        draw_text(vga, picture);
        return true;
    }
    if (!picture->width) { // the first picture. This is the normal size for text
        picture->width = 720;
        picture->height = 400;
    }
    memset(picture->pixels, 0, sizeof(uint32_t) * picture->width * picture->height);
    return true;
}
