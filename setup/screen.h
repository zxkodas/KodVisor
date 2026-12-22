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

// Draws the text in the middle between left and right. "scale" makes its pixels bigger.
void screen_center_text(const char *text, int top, int scale, int color);

#endif
