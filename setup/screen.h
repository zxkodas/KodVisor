// Draws on the guest's screen, before any system starts.
#ifndef SCREEN_H
#define SCREEN_H

#include <stdbool.h>

// The size of the BIOS's text screen, so the VM's window doesn't jump to another size.
#define SCREEN_WIDTH 720
#define SCREEN_HEIGHT 400

#define LETTER_WIDTH 9 // with the space to the next one
#define LETTER_HEIGHT 16

// Turns the graphics on, with a screen of this color. Colors are 0xRRGGBB. Returns false if the
// card has no graphics.
bool screen_open(int color);

// Goes back to an empty text screen, as the BIOS had it.
void screen_close(void);

void screen_fill(int left, int top, int width, int height, int color);

// Draws the text with its top left corner there. "scale" makes its pixels bigger.
void screen_text(const char *text, int left, int top, int scale, int color);

// The same two, but the places are in letters, 80 x 25 of them. "extra" is how many pixels the
// rectangle is higher, above and below.
void screen_put(const char *text, int column, int row, int color);
void screen_fill_letters(int column, int row, int width, int height, int extra, int color);

// Draws the text in the middle between left and right.
void screen_center_text(const char *text, int top, int scale, int color);

#endif
