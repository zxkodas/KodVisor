// The graphics card, called VGA. It turns the guest's text into a picture. It's plain C and
// doesn't know about windows, so the tests can use it alone.
//
// In text mode, the guest doesn't draw. It writes letters in the card's memory, 2 bytes for
// each: its number, and its color. The card looks up the shape of each letter in a table,
// called font, and makes the picture. That was fast enough for the computers of 1987.
//
// The high-resolution modes are newer. In them, the guest draws every pixel itself, in a much
// bigger memory. They're in vga_modes.c.
#ifndef VGA_H
#define VGA_H

#include <stdbool.h>
#include <stdint.h>

// The card has many settings, each with a number. Most ports come in pairs: the guest writes
// the number of a setting to the first one, and then uses the second one to change it.
#define VGA_PORT 0x3C0
#define VGA_PORT_COUNT 0x20

// Two more ports, which only VMs have. Bochs, an old VM program, invented them to choose a mode
// with a high resolution. The card's program uses them. Real cards all have their own way.
#define VGA_MODE_PORT 0x1CE
#define VGA_MODE_PORT_COUNT 3 // the third one does the same as the second. A UEFI uses that one
#define VGA_MODE_SETTINGS 11 // the settings behind these ports. See vga_modes.c

// Where PCs have the card's memory. The text is in normal RAM, because the guest writes there
// all the time, and stopping it for each letter would be slow. Before the text is where the
// guest puts the font. We need to know about that, so it has to be a device.
#define VGA_ADDRESS 0xA0000
#define VGA_SIZE 0x18000
#define VGA_TEXT_ADDRESS 0xB8000
#define VGA_TEXT_SIZE 0x8000

// How much memory the card has for the pixels of the high-resolution modes. Where it is, far after
// the end of the RAM, is up to the BIOS: the card is on the PCI bus.
#define VGA_PIXELS_SIZE (16 * 1024 * 1024)

#define VGA_MAX_WIDTH 1280
#define VGA_MAX_HEIGHT 1024

typedef struct {
    const uint8_t *text; // VGA_TEXT_SIZE bytes of the guest's memory
    uint8_t *pixels;     // VGA_PIXELS_SIZE bytes, also memory that the guest can use directly
    uint8_t planes[4][0x10000]; // the 4 pieces of memory. In text mode, piece 2 has the font
    uint8_t latches[4];         // what the card last read, one byte from each piece
    uint8_t colors[256 * 3]; // red, green and blue, each from 0 to 63, or to 255
    uint16_t color_to_write; // positions in "colors"
    uint16_t color_to_read;

    // The settings. The card has four groups of them, which were separate chips once. The
    // names are the official ones. vga.c explains the settings that we use.
    uint8_t sequencer[8], sequencer_index;
    uint8_t graphics[16], graphics_index;
    uint8_t crtc[32], crtc_index;
    uint8_t attribute[32], attribute_index;
    bool attribute_has_index; // this group has one port for both things, which take turns
    uint8_t misc;
    uint8_t status;

    uint16_t mode_index; // for VGA_MODE_PORT
    uint16_t mode[VGA_MODE_SETTINGS];
    bool changed; // since the last picture
} Vga;

// A picture, with what we need to know whether a new one would be different.
typedef struct {
    int width, height;
    uint32_t pixels[VGA_MAX_WIDTH * VGA_MAX_HEIGHT]; // row by row, each 0x00RRGGBB
    uint8_t text[VGA_TEXT_SIZE]; // the text that is in the picture
    uint64_t blinks; // how often the cursor had changed
    // Which rows are different since the picture before: from this one up to the one before
    // "changed_to". If that is 0, it can be all of them.
    int changed_from, changed_to;
} VgaPicture;

// "pixels" is NULL if the PC has no memory for high-resolution modes. It must be full of zeros.
void vga_init(Vga *vga, const uint8_t *text, uint8_t *pixels);

void vga_write(Vga *vga, uint16_t port, uint8_t value);
uint8_t vga_read(Vga *vga, uint16_t port);

// "offset" is the port minus VGA_MODE_PORT. These ports have 2 bytes.
void vga_write_mode(Vga *vga, uint16_t offset, uint16_t value);
uint16_t vga_read_mode(const Vga *vga, uint16_t offset);

// "offset" is the address minus VGA_ADDRESS.
void vga_write_memory(Vga *vga, uint32_t offset, uint8_t value);
uint8_t vga_read_memory(Vga *vga, uint32_t offset); // reading fills the latches

// Makes the picture that a screen would show. "now" is in nanoseconds, for what blinks.
// Returns false if it would be the same as the one that "picture" already has. That one must
// start with zeros.
bool vga_draw(Vga *vga, uint64_t now, VgaPicture *picture);

// These two are for vga.c. Is the card in a high-resolution mode? And if it is, make its picture.
// This one returns false if the picture is the same as before.
bool vga_has_pixels(const Vga *vga);
bool vga_draw_pixels(const Vga *vga, VgaPicture *picture);

// With "8-bit colors", the guest writes colors from 0 to 255 instead of from 0 to 63.
bool vga_has_8bit_colors(const Vga *vga);

// Turns one of the 256 colors into a pixel. "bits" is how many bits its red, green and blue have.
uint32_t vga_make_color(const Vga *vga, uint8_t number, int bits);

// The old 16-color modes, which keep their pixels in the 4 pieces of memory. See vga_planar.c.
// The guest's memory access, and the picture, if the card is in such a mode.
bool vga_is_planar(const Vga *vga);
void vga_planar_write(Vga *vga, uint32_t offset, uint8_t value);
uint8_t vga_planar_read(Vga *vga, uint32_t offset);
bool vga_draw_planar(const Vga *vga, VgaPicture *picture);

// Where the guest's addresses from VGA_ADDRESS lead in a high-resolution mode. See vga_modes.c.
// Returns NULL if there's nothing.
uint8_t *vga_find_pixel_byte(const Vga *vga, uint32_t offset);

#endif
