#include "screen.h"
#include "bios.h"

#include <intrin.h>

// The graphics card's settings for its high-resolution modes, as in vm/vga_modes.c. We write them
// ourselves, because the BIOS has no mode with exactly this size.
#define MODE_NUMBER_PORT 0x1CE
#define MODE_VALUE_PORT 0x1CF
enum { WIDTH = 1, HEIGHT = 2, DEPTH = 3, SWITCH = 4 };
#define ON_WITH_ALL_PIXELS 0x41 // on, and the pixels are together at one address

#define ANY_BIG_MODE 0x112 // 640 x 480. We only ask it for the address
#define TEXT_MODE 3

static volatile uint32_t *pixels;
static const uint8_t *font; // 16 bytes for each letter, one for each row, one bit for each pixel

static void set_mode(uint16_t number, uint16_t value)
{
    __outword(MODE_NUMBER_PORT, number);
    __outword(MODE_VALUE_PORT, value);
}

// The BIOS chose where the card's pixels are in the memory, so ask it.
static bool find_pixels(void)
{
    static uint8_t details[256]; // about the mode
    uint32_t address = (uint32_t)details;
    bios_registers.ax = 0x4F01;
    bios_registers.cx = ANY_BIG_MODE;
    bios_registers.es = (uint16_t)(address >> 4);
    bios_registers.di = address & 15;
    bios_call(BIOS_SCREEN);
    pixels = *(uint32_t **)(details + 0x28);
    return bios_registers.ax == 0x004F && pixels;
}

static void find_font(void)
{
    bios_registers.ax = 0x1130;
    bios_registers.bx = 0x0600; // the one with 8 x 16 pixels
    bios_call(BIOS_SCREEN);
    font = BIOS_ADDRESS(bios_registers.es, bios_registers.bp);
}

bool screen_open(int color)
{
    if (!find_pixels()) return false;
    find_font();
    set_mode(SWITCH, 0);
    set_mode(WIDTH, SCREEN_WIDTH);
    set_mode(HEIGHT, SCREEN_HEIGHT);
    set_mode(DEPTH, 32);
    set_mode(SWITCH, ON_WITH_ALL_PIXELS);
    screen_fill(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, color);
    return true;
}

void screen_close(void)
{
    set_mode(SWITCH, 0);
    bios_registers.ax = TEXT_MODE; // this also clears the text
    bios_call(BIOS_SCREEN);
}

void screen_fill(int left, int top, int width, int height, int color)
{
    for (int y = top; y < top + height; y++) {
        for (int x = left; x < left + width; x++) pixels[y * SCREEN_WIDTH + x] = color;
    }
}

void screen_text(const char *text, int left, int top, int scale, int color)
{
    for (; *text; text++, left += LETTER_WIDTH * scale) {
        const uint8_t *shape = font + (uint8_t)*text * LETTER_HEIGHT;
        for (int y = 0; y < LETTER_HEIGHT; y++) {
            for (int x = 0; x < 8; x++) {
                if (shape[y] & 0x80 >> x) screen_fill(left + x * scale, top + y * scale, scale, scale, color);
            }
        }
    }
}

void screen_put(const char *text, int column, int row, int color)
{
    screen_text(text, column * LETTER_WIDTH, row * LETTER_HEIGHT, 1, color);
}

void screen_fill_letters(int column, int row, int width, int height, int extra, int color)
{
    screen_fill(column * LETTER_WIDTH, row * LETTER_HEIGHT - extra, width * LETTER_WIDTH,
                height * LETTER_HEIGHT + 2 * extra, color);
}

void screen_center_text(const char *text, int top, int scale, int color)
{
    int length = 0;
    while (text[length]) length++;
    screen_text(text, (SCREEN_WIDTH - (length * LETTER_WIDTH - 1) * scale) / 2, top, scale, color);
}
