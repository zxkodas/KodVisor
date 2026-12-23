// The colors and sizes of KodVisor's own windows, all in one place.
#ifndef THEME_H
#define THEME_H

// 0xRRGGBB: two digits each for red, green and blue. Near-black in shades, and one other color.
#define THEME_GROUND 0x0E0E10 // behind everything
#define THEME_HOVER 0x151518  // a machine in the list while the mouse is over it
#define THEME_PANEL 0x18181B
#define THEME_BORDER 0x6B6B73
#define THEME_PICTURE 0x050506 // where a guest's screen goes
#define THEME_TEXT 0xF4F4F5
#define THEME_QUIET 0xB4B4BB // for less important text
#define THEME_BUTTON 0x27272A
#define THEME_BUTTON_HOT 0x323236 // while the mouse is over it
#define THEME_BUTTON_DOWN 0x1F1F22
// Orange, only for the main action, the chosen machine and active things.
#define THEME_MAIN 0xF0A030
#define THEME_MAIN_HOT 0xFFB54D
#define THEME_MAIN_DOWN 0xD98C1F
#define THEME_MAIN_TEXT 0x0E0E10 // on top of it

// In pixels of a normal screen. On screens with smaller pixels, draw_scale makes them bigger.
#define RADIUS_PANEL 8 // how round the corners are
#define RADIUS_BUTTON 6
#define RADIUS_PICTURE 4
#define BUTTON_HEIGHT 40
#define MAIN_BUTTON_HEIGHT 52
#define TOOLBAR_HEIGHT 56 // of a VM's window
#define STATUS_HEIGHT 36

#endif
