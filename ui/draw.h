// Draws into a picture in memory, which then goes to a window in one piece. So the user never
// sees a half-finished window. The boxes are our own pixels, and Windows draws the letters.
#ifndef DRAW_H
#define DRAW_H

#include "picture.h"

#include <stdbool.h>
#include <stdint.h>
#include <windows.h>

typedef enum {
    FONT_NORMAL,
    FONT_SMALL,
    FONT_BOLD,
    FONT_MAIN,  // the button for the main action
    FONT_NAME,  // of a machine in the list
    FONT_TITLE,
    FONT_LARGE, // the name of the chosen machine
    FONT_ICON, // pictures instead of letters
    FONT_BIG_ICON,
    FONT_COUNT
} Font;

// Characters of the font Segoe MDL2 Assets, which is part of Windows.
#define ICON_PLAY L"\xE768"
#define ICON_FOLDER L"\xE838"
#define ICON_COMPUTER L"\xE7F4"
#define ICON_WARNING L"\xE7BA"
#define ICON_EDIT L"\xE70F"
#define ICON_ADD L"\xE710"
#define ICON_CHECK L"\xE73E"
#define ICON_DELETE L"\xE74D"
#define ICON_RESTART L"\xE72C"
#define ICON_KEYBOARD L"\xE765"
#define ICON_CAMERA L"\xE722"
#define ICON_PAUSE L"\xE769"
#define ICON_DISC L"\xE958"
#define ICON_FULL L"\xE740"
#define ICON_POWER L"\xE7E8"

typedef struct {
    uint32_t *pixels; // 0xRRGGBB, row after row
    int width, height;
    int dpi; // pixels per inch. 96 is a normal screen
    HDC dc;  // Windows draws letters through this
    HBITMAP bitmap;
    HGDIOBJ old_bitmap;
    HFONT fonts[FONT_COUNT];
} Canvas;

// Set everything to zeros first. "dpi" can't change later.
bool draw_create(Canvas *canvas, int dpi);
bool draw_resize(Canvas *canvas, int width, int height); // what was drawn is lost
void draw_destroy(Canvas *canvas);

int draw_scale(const Canvas *canvas, int size); // from a normal screen's pixels to this one's

// A filled box with round corners. The radius is 0 for sharp ones.
void draw_box(Canvas *canvas, RECT box, int radius, uint32_t color);
// The same with a line of this width around it, inside the box.
void draw_panel(Canvas *canvas, RECT box, int radius, int line, uint32_t color, uint32_t border);
void draw_darken(Canvas *canvas); // makes everything so far darker, behind a message

// Only the line, so that what is inside stays.
void draw_ring(Canvas *canvas, RECT box, int radius, int line, uint32_t color);

// Puts a picture in the middle of the box, as big as it fits, and keeps its shape.
void draw_picture(Canvas *canvas, RECT box, const Picture *picture);

// "format" says where the text goes in the box: DT_CENTER and so on, from Windows. Text that is
// too long for one line ends with "...".
void draw_text(Canvas *canvas, RECT box, const wchar_t *text, Font font, uint32_t color, UINT format);
int draw_text_width(Canvas *canvas, const wchar_t *text, Font font);
// Several lines, from the top of the box.
void draw_lines(Canvas *canvas, RECT box, const wchar_t *text, Font font, uint32_t color, UINT format);
int draw_lines_height(Canvas *canvas, int width, const wchar_t *text, Font font);

#endif
