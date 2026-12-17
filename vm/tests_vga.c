// Tests the graphics card alone: a known text must give the right letters, colors and pixels.
// The test plays the part of the guest. tests_window.c tests the window with a real BIOS.
#include "tests.h"
#include "vga.h"

#include <string.h>

#define BLINK 250000000ull // nanoseconds until the cursor changes
#define BLACK 0x000000
#define BLUE 0x0000AA
#define GRAY 0xAAAAAA
#define YELLOW 0xFFFF55

static Vga vga;
static VgaPicture picture;
static uint8_t text[VGA_TEXT_SIZE];

static void set(uint16_t port, uint8_t index, uint8_t value)
{
    vga_write(&vga, port, index);
    vga_write(&vga, port + 1, value);
}

static void set_attribute(uint8_t index, uint8_t value)
{
    vga_read(&vga, 0x3DA); // the next write is an index
    vga_write(&vga, 0x3C0, index);
    vga_write(&vga, 0x3C0, value);
}

static void set_color(uint8_t number, uint8_t red, uint8_t green, uint8_t blue)
{
    vga_write(&vga, 0x3C8, number);
    vga_write(&vga, 0x3C9, red);
    vga_write(&vga, 0x3C9, green);
    vga_write(&vga, 0x3C9, blue);
}

static void turn_on(void)
{
    vga_read(&vga, 0x3DA);
    vga_write(&vga, 0x3C0, 0x20);
}

static void put(int position, uint8_t letter, uint8_t color)
{
    text[position * 2] = letter;
    text[position * 2 + 1] = color;
}

// Prepares the card as a BIOS does: 80 columns and 25 rows, with letters of 9 x 16 pixels.
static void start_text_mode(void)
{
    vga_init(&vga, text);
    set(0x3D4, 1, 79);
    set(0x3D4, 7, 0x1F);
    set(0x3D4, 9, 0x4F);
    set(0x3D4, 10, 14); // the cursor is in lines 14 and 15
    set(0x3D4, 11, 15);
    set(0x3D4, 18, 0x8F);
    set(0x3D4, 19, 40);
    for (uint8_t i = 0; i < 16; i++) set_attribute(i, i);
    set_attribute(16, 4); // boxes repeat their last pixel
    set_attribute(6, 0x14); // the BIOS puts some colors at other numbers
    set_color(1, 0, 0, 42);
    set_color(7, 42, 42, 42);
    set_color(14, 63, 63, 21);
    set_color(0x14, 42, 21, 0);

    // The font. While its piece of memory isn't chosen, nothing may change.
    vga_write_memory(&vga, 'A' * 32, 0xFF);
    set(0x3C4, 2, 4);
    vga_write_memory(&vga, 'A' * 32 + 1, 0x81);  // in line 1, the first and last pixel
    vga_write_memory(&vga, 'A' * 32 + 15, 0x18); // in the last line, the two in the middle
    vga_write_memory(&vga, 0xC4 * 32 + 7, 0xFF); // a line of a box
    vga_write_memory(&vga, 'B' * 32 + 7, 0xFF);
    set(0x3C4, 2, 3);
    turn_on();
}

// Compares one line of one letter with a drawing of it: # is the front color.
static void check_line(int column, int row, int line, const char *drawing, uint32_t front,
                       uint32_t back)
{
    const uint32_t *pixel = picture.pixels + (row * 16 + line) * picture.width + column * 9;
    for (int i = 0; i < 9; i++) CHECK(pixel[i], drawing[i] == '#' ? front : back);
}

static void test_settings(void)
{
    set(0x3CE, 4, 2);
    CHECK(vga_read_memory(&vga, 'A' * 32), 0); // it wasn't chosen
    CHECK(vga_read_memory(&vga, 'A' * 32 + 1), 0x81);
    CHECK(vga_read_memory(&vga, VGA_SIZE - 1), 0xFF); // after the font there's nothing
    set(0x3CE, 4, 0);
    CHECK(vga_read_memory(&vga, 'A' * 32 + 1), 0xFF);

    vga_write(&vga, 0x3C7, 14);
    CHECK(vga_read(&vga, 0x3C9), 63);
    CHECK(vga_read(&vga, 0x3C9), 63);
    CHECK(vga_read(&vga, 0x3C9), 21);
    vga_read(&vga, 0x3DA);
    vga_write(&vga, 0x3C0, 6);
    CHECK(vga_read(&vga, 0x3C1), 0x14);
    turn_on();

    set(0x3D4, 17, 0x80); // the lock
    set(0x3D4, 1, 5);
    CHECK(vga_read(&vga, 0x3D5), 79);
    set(0x3D4, 17, 0);

    // Whoever waits for the ray of the screen must see it come and go.
    CHECK((vga_read(&vga, 0x3DA) ^ vga_read(&vga, 0x3DA)) & 8, 8);

    vga_write_mode(&vga, 0, 0);
    vga_write_mode(&vga, 1, 0xB0C5);
    CHECK(vga_read_mode(&vga, 1), 0xB0C5);
    vga_write_mode(&vga, 1, 0x1234); // no such version
    CHECK(vga_read_mode(&vga, 1), 0xB0C5);
}

static void test_picture(void)
{
    put(0, 'A', 0x07);
    put(81, 'A', 0x1E); // row 1, column 1: yellow on blue
    put(82, 0xC4, 0x07);
    put(83, 'B', 0x06);
    set(0x3D4, 14, 0); // the cursor is in row 24, column 79
    set(0x3D4, 15, 0);
    set(0x3D4, 14, 1999 >> 8);
    set(0x3D4, 15, 1999 & 255);
    put(1999, ' ', 0x07);

    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(picture.width, 720);
    CHECK(picture.height, 400);
    check_line(0, 0, 0, ".........", GRAY, BLACK);
    check_line(0, 0, 1, "#......#.", GRAY, BLACK);
    check_line(0, 0, 15, "...##....", GRAY, BLACK);
    check_line(1, 1, 1, "#......#.", YELLOW, BLUE);
    check_line(1, 1, 2, ".........", YELLOW, BLUE);
    check_line(2, 1, 7, "#########", GRAY, BLACK); // lines of boxes touch
    check_line(3, 1, 7, "########.", 0xAA5500, BLACK); // letters don't
    check_line(79, 24, 13, ".........", GRAY, BLACK);
    check_line(79, 24, 14, "#########", GRAY, BLACK);

    // The picture is only made again if something changed.
    CHECK(vga_draw(&vga, BLINK - 1, &picture), false);
    put(0, 'B', 0x07);
    CHECK(vga_draw(&vga, BLINK - 1, &picture), true);
    check_line(0, 0, 7, "########.", GRAY, BLACK);
    CHECK(vga_draw(&vga, BLINK, &picture), true);
    check_line(79, 24, 14, ".........", GRAY, BLACK); // the cursor blinks
}

static void test_modes(void)
{
    set_attribute(16, 0x0C); // now text can blink too
    turn_on();
    put(0, 'A', 0x9E);
    vga_draw(&vga, 0, &picture);
    check_line(0, 0, 1, "#......#.", YELLOW, BLUE);
    vga_draw(&vga, 2 * BLINK, &picture);
    check_line(0, 0, 1, ".........", YELLOW, BLUE);
    vga_draw(&vga, 4 * BLINK, &picture);
    check_line(0, 0, 1, "#......#.", YELLOW, BLUE);

    // The screen can start at another row. That's how text moves up quickly.
    set(0x3D4, 13, 80);
    vga_draw(&vga, 0, &picture);
    check_line(1, 0, 1, "#......#.", YELLOW, BLUE);

    // Near the end of the memory, the text goes on at its start.
    set(0x3D4, 12, (VGA_TEXT_SIZE / 2 - 1) >> 8);
    set(0x3D4, 13, (VGA_TEXT_SIZE / 2 - 1) & 255);
    vga_draw(&vga, 0, &picture);
    check_line(1, 0, 1, "#......#.", YELLOW, BLUE);

    set(0x3C4, 1, 1); // letters with 8 pixels
    vga_draw(&vga, 0, &picture);
    CHECK(picture.width, 640);

    // The biggest numbers that a guest can write must stay inside the picture.
    for (uint8_t i = 0; i < 32; i++) set(0x3D4, i, i == 17 ? 0 : 0xFF);
    vga_draw(&vga, 0, &picture);
    CHECK(picture.width, VGA_MAX_WIDTH);
    CHECK(picture.height, VGA_MAX_HEIGHT);

    // When the screen is off it's black, and keeps its size.
    vga_read(&vga, 0x3DA); // the next write is an index
    vga_write(&vga, 0x3C0, 0);
    text[0] = 'B';
    vga_draw(&vga, 0, &picture);
    CHECK(picture.width, VGA_MAX_WIDTH);
    int colored = 0;
    for (int i = 0; i < VGA_MAX_WIDTH * VGA_MAX_HEIGHT; i++) colored += picture.pixels[i] != 0;
    CHECK(colored, 0);
}

void test_vga(void)
{
    start_text_mode();
    test_settings();
    test_picture();
    test_modes();

    // Before the BIOS sets a mode, the window needs a size too.
    vga_init(&vga, text);
    memset(&picture, 0, sizeof(picture)); // "= {0}" needs a copy on the stack, and it is too big
    CHECK(vga_draw(&vga, 0, &picture), true);
    CHECK(picture.width, 720);
    CHECK(picture.height, 400);
}
