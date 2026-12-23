// A window of Windows that shows the guest's screen, with a toolbar above it and a status bar
// below. It has its own thread, because it has to answer the user even while the guest works.
#ifndef WINDOW_H
#define WINDOW_H

#include "../ui/button.h"
#include "keyboard_chip.h"
#include "vga.h"

#include <stdbool.h>

// What Windows calls these kinds of windows. The tests and the launcher look for them.
#define FRAME_CLASS L"VM window"   // the whole window, with the bars
#define WINDOW_CLASS L"VM screen" // the part inside it with the guest's screen, and nothing else

// A light in the status bar.
typedef struct {
    bool is_there; // the PC has this device
    uint32_t uses; // changes while the device works
} Light;

// The window calls these functions from its own thread. "context" is the one of window_create.
typedef struct {
    // Makes a new picture, many times per second. Returns false if nothing changed.
    bool (*draw)(void *context, VgaPicture *picture);
    // For each key. Returns false if there was no room for it. See keyboard_chip.h for the numbers.
    bool (*press)(void *context, uint16_t key, bool is_down);
    // The guest's mouse moves, or a button changes. See mouse_move.
    void (*move_mouse)(void *context, int x, int y, int wheel, uint8_t buttons);
    void (*look)(void *context, Light *disk, Light *cd);
    void (*restart)(void *context);
    void (*pause)(void *context, bool paused); // a restart also ends the pause
    // Puts this disc in the drive, or takes the old one out if "path" is NULL. Returns NULL, or what
    // went wrong. Then the old one is still there.
    const char *(*change_cd)(void *context, const char *path);
    // The PC's power button. The guest only shuts down if it hears it, and that takes it a while.
    bool (*hears_power_button)(void *context);
    void (*press_power_button)(void *context); // this also ends the pause
    // The user turns the PC off or closes the window, which stays open until window_destroy.
    void (*close)(void *context);
} WindowActions;

// The buttons of the toolbar. Those from TOOL_CANCEL on are only there while it asks something.
enum {
    TOOL_NONE = -1, TOOL_RESTART, TOOL_PAUSE, TOOL_KEYS, TOOL_SCREENSHOT, TOOL_CD, TOOL_FULL, TOOL_OFF,
    TOOL_CANCEL, TOOL_YES, TOOL_SHUT_DOWN, TOOL_CD_OUT, TOOL_CD_OTHER, TOOL_COUNT
};
typedef enum { ASKS_NOTHING, ASKS_OFF, ASKS_CD } Question;

typedef struct {
    // Set these before window_create, if you need them.
    const char *name; // of the machine, for the title, or NULL
    const wchar_t *screenshots; // the folder for them. NULL means the user's Pictures
    bool has_cd_drive;
    const char *cd_file; // the file of the disc in it, or NULL. Only the start of the program needs it

    void *context;
    WindowActions actions;
    bool held[2][128]; // the keys that are down now: normal ones, and those with KEY_EXTENDED
    VgaPicture picture; // what the window shows
    // The same for Ctrl and Alt, also if the guest had no room for them. So Ctrl+Alt always works.
    bool has_control, has_alt;
    // The mouse belongs to the guest after a click in the window, until Ctrl+Alt.
    bool has_mouse;
    bool holds_cursor; // and Windows lets us hide the cursor and keep it in the window
    int last_x, last_y; // where the cursor was, in the window
    int wheel;          // a part of a wheel step, which some mice have
    uint8_t buttons;    // those that the guest knows to be down

    // The bars. Both are in one picture, the status bar below the toolbar.
    Canvas bars;
    Button tools[TOOL_COUNT]; // those with an empty box aren't there now
    int hot, down, focus;     // buttons, or TOOL_NONE. "focus" is only for the question
    Question asks;            // what the toolbar asks now
    bool can_shut_down;       // the guest heard the power button when the question came
    bool is_paused;
    wchar_t cd_name[80];      // of the disc's file, without its folder. Empty if there's no disc
    struct {
        Light light;
        uint64_t used_at; // when "uses" last changed, in milliseconds
        bool is_on;
    } disk, cd;
    wchar_t notice[100]; // a message in the status bar, until this time
    uint64_t notice_end;

    // The size. See window_size.c.
    bool has_own_size; // the user chose it, so it doesn't follow the guest's screen
    bool is_full;      // full screen
    bool was_large;    // maximized or full screen, until it gets its normal size back
    bool shows_bars;   // in full screen, because the mouse is there
    WINDOWPLACEMENT old_place; // before full screen

    // These belong to Windows.
    HWND frame;  // the whole window
    HWND handle; // the guest's screen in it
    void *ready;  // signals that the window exists, or that it failed
    void *thread;
} Window;

// The struct is big, so don't keep it on the stack. It must start with zeros.
bool window_create(Window *window, void *context, const WindowActions *actions);
void window_destroy(Window *window); // also works if it was never created. The picture stays

#endif
