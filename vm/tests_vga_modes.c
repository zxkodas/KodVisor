// Tests the high-resolution modes of the graphics card alone. The test plays the part of the
// guest: it chooses a mode and writes pixels. tests_kolibri.c does it with a real system.
#include "tests.h"
#include "vga.h"

#include <stdlib.h>
#include <string.h>

// The settings behind the two ports.
enum { VERSION, WIDTH, HEIGHT, DEPTH, SWITCH, BANK, ROW_WIDTH, ROW_COUNT, LEFT, TOP, MEMORY };

static Vga vga;
static VgaPicture picture;
static uint8_t text[VGA_TEXT_SIZE];
static uint8_t *pixels;

static void set(uint16_t setting, uint16_t value)
{
    vga_write_mode(&vga, 0, setting);
    vga_write_mode(&vga, 1, value);
}

static uint16_t get(uint16_t setting)
{
    vga_write_mode(&vga, 0, setting);
    return vga_read_mode(&vga, 1);
}

// Chooses a mode in the same order as the card's program.
static void start_mode(uint16_t width, uint16_t height, uint16_t depth, uint16_t switches)
{
    set(SWITCH, 0);
    set(DEPTH, depth);
    set(WIDTH, width);
    set(HEIGHT, height);
    set(SWITCH, switches);
}

static void set_color(uint8_t number, uint8_t red, uint8_t green, uint8_t blue)
{
    vga_write(&vga, 0x3C8, number);
    vga_write(&vga, 0x3C9, red);
    vga_write(&vga, 0x3C9, green);
    vga_write(&vga, 0x3C9, blue);
}

static uint32_t pixel_at(int x, int y)
{
    return picture.pixels[y * picture.width + x];
}

// What the card's program asks before it offers any mode.
static void test_questions(void)
{
    set(VERSION, 0xB0C5);
    CHECK(get(VERSION), 0xB0C5);
    set(VERSION, 0x1234); // no such version
    CHECK(get(VERSION), 0xB0C5);
    CHECK(get(MEMORY) * 0x10000, VGA_PIXELS_SIZE);
    set(MEMORY, 1); // can't be changed
    CHECK(get(MEMORY) * 0x10000, VGA_PIXELS_SIZE);
    set(SWITCH, 2); // "what is your biggest mode?"
    CHECK(get(WIDTH), VGA_MAX_WIDTH);
    CHECK(get(HEIGHT), VGA_MAX_HEIGHT);
    CHECK(get(DEPTH), 32);
    set(SWITCH, 0);
    CHECK(get(WIDTH), 0);
    CHECK(get(99), 0); // no such setting
    set(99, 5);
    vga_write_mode(&vga, 0, HEIGHT); // the third port is the same as the second
    vga_write_mode(&vga, 2, 480);
    CHECK(vga_read_mode(&vga, 1), 480);
    set(HEIGHT, 0);
}

static void test_depths(void)
{
    start_mode(800, 600, 32, 1);
    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(picture.width, 800);
    CHECK(picture.height, 600);
    CHECK(pixel_at(799, 599), 0);
    memcpy(pixels + (599 * 800 + 799) * 4, "\x33\x22\x11\xFF", 4); // blue comes first
    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(pixel_at(799, 599), 0x112233);
    CHECK(picture.changed_from == 599 && picture.changed_to == 600, true); // only the last row
    CHECK(vga_draw(&vga, 0, &picture), false); // nothing changed
    pixels[10 * 800 * 4] = pixels[20 * 800 * 4] = 1;
    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(picture.changed_from == 10 && picture.changed_to == 21, true); // and all between them
    pixels[800 * 600 * 4] = 1; // after the last row
    CHECK(vga_draw(&vga, 0, &picture), false);

    start_mode(640, 480, 24, 1);
    CHECK(pixels[800 * 600 * 4], 0); // a new mode starts with a black screen
    memcpy(pixels + (640 + 1) * 3, "\x33\x22\x11", 3);
    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(pixel_at(0, 1), 0);
    CHECK(pixel_at(1, 1), 0x112233);
    CHECK(pixel_at(2, 1), 0);

    // With 2 bytes, the biggest number of each color must still become 255.
    start_mode(640, 480, 16, 1);
    memcpy(pixels, "\x00\xF8" "\xE0\x07" "\x1F\x00" "\x10\x84", 8);
    vga_draw(&vga, 0, &picture);
    CHECK(pixel_at(0, 0), 0xFF0000);
    CHECK(pixel_at(1, 0), 0x00FF00);
    CHECK(pixel_at(2, 0), 0x0000FF);
    CHECK(pixel_at(3, 0), 0x848284);
    start_mode(640, 480, 15, 1);
    memcpy(pixels, "\x00\x7C" "\xE0\x03" "\x1F\x80", 6); // the highest bit means nothing
    vga_draw(&vga, 0, &picture);
    CHECK(pixel_at(0, 0), 0xFF0000);
    CHECK(pixel_at(1, 0), 0x00FF00);
    CHECK(pixel_at(2, 0), 0x0000FF);

    // With 1 byte, it's the number of a color. Normally those go from 0 to 63.
    start_mode(640, 480, 8, 1);
    pixels[5] = 200;
    set_color(200, 63, 0, 0xFF);
    vga_draw(&vga, 0, &picture);
    CHECK(pixel_at(5, 0), 0xFF00FF);
    start_mode(640, 480, 8, 0x21); // and now to 255
    pixels[5] = 200;
    set_color(200, 63, 0, 0xFF);
    vga_draw(&vga, 0, &picture);
    CHECK(pixel_at(5, 0), 0x3F00FF);

    start_mode(800, 600, 4, 1); // we don't have this one. It's black
    memset(pixels, 0xFF, 1000);
    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(picture.width, 800);
    CHECK(pixel_at(0, 0), 0);
}

// The screen can show a part of a bigger picture.
static void test_moving(void)
{
    start_mode(640, 480, 32, 1);
    CHECK(get(ROW_WIDTH), 640);
    set(ROW_WIDTH, 1000);
    CHECK(get(ROW_COUNT), VGA_PIXELS_SIZE / 4000);
    pixels[4000 * 500 + 4 * 7] = 0xAB;
    set(LEFT, 7);
    set(TOP, 499);
    vga_draw(&vga, 0, &picture);
    CHECK(pixel_at(0, 0), 0);
    CHECK(pixel_at(0, 1), 0x0000AB);

    start_mode(640, 480, 32, 0x81); // this bit keeps the pixels, but not the rest
    CHECK(get(LEFT) + get(TOP), 0);
    CHECK(pixels[4000 * 500 + 4 * 7], 0xAB);

    // 16-bit programs use a piece of 64 KiB at the old address.
    set(BANK, 3);
    vga_write_memory(&vga, 5, 0xCD);
    CHECK(pixels[3 * 0x10000 + 5], 0xCD);
    CHECK(vga_read_memory(&vga, 5), 0xCD);
    CHECK(vga_read_memory(&vga, 0x10000), 0xFF); // the next piece isn't there
    set(BANK, 0xFFFF); // far after the end
    vga_write_memory(&vga, 5, 0xCD);
    CHECK(vga_read_memory(&vga, 5), 0xFF);
    set(BANK, 0);

    // The biggest numbers that a guest can write must stay inside the memory and the picture.
    for (uint16_t depth = 8; depth <= 32; depth += 8) {
        start_mode(0xFFFF, 0xFFFF, depth, 1);
        memset(pixels, 0xFF, VGA_PIXELS_SIZE);
        set(TOP, 0xFFFF);
        set(LEFT, 0xFFFF);
        vga_draw(&vga, 0, &picture);
        CHECK(picture.width, VGA_MAX_WIDTH);
        CHECK(picture.height, VGA_MAX_HEIGHT);
        CHECK(pixel_at(0, 0), 0); // after the end of the memory it's black
        set(TOP, 0);
        vga_draw(&vga, 0, &picture);
    }
    start_mode(0, 0, 32, 1); // no size: the last picture stays
    CHECK(vga_draw(&vga, 0, &picture), false);
    CHECK(picture.width, VGA_MAX_WIDTH);
}

void test_vga_modes(void)
{
    pixels = calloc(1, VGA_PIXELS_SIZE); // AddressSanitizer notices if the card leaves it
    CHECK(pixels != NULL, true);
    if (!pixels) return;
    vga_init(&vga, text, pixels);
    test_questions();
    test_depths();
    test_moving();

    // Back to text, as when the PC restarts. The picture has to be a new one.
    start_mode(1024, 768, 32, 1);
    vga_draw(&vga, 0, &picture);
    set(SWITCH, 0);
    CHECK(vga_draw(&vga, 0, &picture), true);
    // The colors stay, but text only uses the lowest 6 bits of each one.
    start_mode(640, 480, 8, 0x21);
    set_color(0, 0, 0xFF, 0);
    set(SWITCH, 0);
    vga_write(&vga, 0x3C0, 0x20); // turns the screen on
    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(pixel_at(0, 0), 0x00FF00);

    start_mode(1024, 768, 32, 1);
    vga_init(&vga, text, pixels);
    CHECK(vga_has_pixels(&vga), false);
    CHECK(get(WIDTH), 0);
    free(pixels);
}
