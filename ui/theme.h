// The colors and sizes of KodVisor's own windows, all in one place.
#ifndef THEME_H
#define THEME_H

// 0xRRGGBB: two digits each for red, green and blue.
#define THEME_BACKGROUND 0x101218
#define THEME_PANEL 0x1A1D26
#define THEME_BORDER 0x2B3040
#define THEME_TEXT 0xE8EAF0
#define THEME_QUIET 0x9AA1B2 // for less important text
#define THEME_BUTTON 0x4460F0
#define THEME_BUTTON_HOT 0x5570F5 // while the mouse is over it
#define THEME_BUTTON_DOWN 0x3850D0
#define THEME_RUNNING 0x55FF55 // the light in our icon

// In pixels of a normal screen. On screens with smaller pixels, draw_scale makes them bigger.
#define RADIUS_PANEL 10 // how round the corners are
#define RADIUS_BUTTON 6
#define BUTTON_HEIGHT 34

#endif
