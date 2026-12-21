// Tests the 16-color mode (640 x 480, 4 bits per pixel) of the graphics card alone. The test
// plays the part of the guest: it sets the card as the BIOS does for mode 12h, and draws with
// the different ways to write.
#include "tests.h"
#include "vga.h"

#include <string.h>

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
    vga_read(&vga, 0x3DA);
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

// What the BIOS sets for mode 12h, except for the palette.
static void start_mode(void)
{
    vga_init(&vga, text, NULL);
    set(0x3C4, 2, 0x0F);          // writes reach all planes
    set(0x3C4, 4, 0x06);
    set(0x3CE, 5, 0);             // write mode 0, read mode 0
    set(0x3CE, 6, 0x05);          // graphics, 64 KiB at 0xA0000
    set(0x3CE, 8, 0xFF);
    set(0x3D4, 1, 79);
    set(0x3D4, 7, 0x3E);          // bit 8 of the number of lines
    set(0x3D4, 9, 0x40);
    set(0x3D4, 18, 0xDF);         // 479 = 0x1DF
    set(0x3D4, 19, 40);
    for (int i = 0; i < 16; i++) set_attribute((uint8_t)i, (uint8_t)i);
    set_attribute(18, 0x0F);
    vga_read(&vga, 0x3DA);
    vga_write(&vga, 0x3C0, 0x20); // the screen is on
    // Each color number i gets its own shade, so a wrong number shows.
    for (int i = 0; i < 16; i++) set_color((uint8_t)i, (uint8_t)(i * 4), (uint8_t)(63 - i * 4), 0);
}

static uint32_t color(int number)
{
    return vga_make_color(&vga, (uint8_t)number, 6);
}

static uint32_t pixel_at(int x, int y)
{
    return picture.pixels[y * picture.width + x];
}

static void draw(void)
{
    vga_draw(&vga, 0, &picture);
}

void test_vga_planar(void)
{
    start_mode();
    CHECK(vga_is_planar(&vga), true);
    draw();
    CHECK(picture.width, 640);
    CHECK(picture.height, 480);
    CHECK(pixel_at(0, 0), color(0));

    // Write mode 0 with the set/reset color: the 8 pixels of the byte get color 9.
    set(0x3CE, 0, 9);
    set(0x3CE, 1, 0x0F);
    vga_write_memory(&vga, 0, 0xFF);
    // With a bit mask, only some pixels change.
    set(0x3CE, 0, 5);
    set(0x3CE, 8, 0x80);
    vga_write_memory(&vga, 1, 0);
    draw();
    CHECK(pixel_at(0, 0), color(9));
    CHECK(pixel_at(7, 0), color(9));
    CHECK(pixel_at(8, 0), color(5)); // only the first of the next 8 pixels
    CHECK(pixel_at(9, 0), color(0));

    // The guest's byte as the pixels, without set/reset: planes 1 and 3, so color 10.
    set(0x3CE, 1, 0);
    set(0x3CE, 8, 0xFF);
    set(0x3C4, 2, 0x0A);
    vga_write_memory(&vga, 80, 0x81); // the second row starts 80 bytes later
    set(0x3C4, 2, 0x0F);
    draw();
    CHECK(pixel_at(0, 1), color(10));
    CHECK(pixel_at(1, 1), color(0));
    CHECK(pixel_at(7, 1), color(10));

    // Write mode 2: the low 4 bits of the byte are the color of the pixels that the mask picks.
    set(0x3CE, 5, 2);
    set(0x3CE, 8, 0x0F);
    vga_write_memory(&vga, 160, 0x0C);
    set(0x3CE, 8, 0xFF);
    draw();
    CHECK(pixel_at(3, 2), color(0)); // the mask 0x0F picks the 4 pixels on the right
    CHECK(pixel_at(4, 2), color(12));
    CHECK(pixel_at(7, 2), color(12));

    // Reading fills the latches, and write mode 1 copies all 4 planes with them.
    set(0x3CE, 5, 0);
    CHECK(vga_read_memory(&vga, 0), 0xFF); // plane 0 of the first byte: color 9 has bit 0
    set(0x3CE, 4, 1);
    CHECK(vga_read_memory(&vga, 0), 0x00); // plane 1: color 9 doesn't
    set(0x3CE, 5, 1);
    vga_write_memory(&vga, 240, 0);
    draw();
    CHECK(pixel_at(0, 3), color(9));

    // Read mode 1: which pixels have color 9? Only the first 8 pixels of the first row.
    set(0x3CE, 5, 8);
    set(0x3CE, 2, 9);
    set(0x3CE, 7, 0x0F);
    CHECK(vga_read_memory(&vga, 0), 0xFF);
    CHECK(vga_read_memory(&vga, 1), 0x00);

    // The XOR function flips pixels: writing color 9 over color 9 gives 0.
    set(0x3CE, 5, 0);
    set(0x3CE, 0, 9);
    set(0x3CE, 1, 0x0F);
    set(0x3CE, 3, 0x18);
    vga_read_memory(&vga, 0); // loads the latches
    vga_write_memory(&vga, 0, 0);
    draw();
    CHECK(pixel_at(0, 0), color(0));

    // The palette: the 16 colors can be other ones of the 256.
    set_attribute(0x20 | 3, 12); // bit 5 keeps the screen on, as real guests do
    set_color(12, 63, 0, 0);
    set(0x3CE, 3, 0);
    set(0x3CE, 0, 3);
    vga_write_memory(&vga, 320, 0);
    draw();
    CHECK(pixel_at(0, 4), 0xFF0000);

    // A guest that turns the screen off, or text mode, gets no pixels from us.
    set(0x3CE, 6, 0x0E);
    CHECK(vga_is_planar(&vga), false);
    CHECK(vga_read_memory(&vga, 0), 0xFF);
}
