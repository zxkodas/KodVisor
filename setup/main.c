// Our program inside the guest's BIOS. SeaBIOS starts it when the PC is ready, and before it looks
// for a system on the disks. It shows KodVisor's logo for a moment, and then SeaBIOS goes on.
// There's no Windows here, and no C library: only entry.asm and the functions of the BIOS.
#include "../ui/theme.h"
#include "bios.h"
#include "logo.h"
#include "screen.h"

#include <stdbool.h>

#define KEY_ESC 0x01 // scan codes
#define KEY_F2 0x3C

// The BIOS counts here how often its timer ticked since midnight: 18.2 times per second.
#define TICKS (*(volatile uint32_t *)0x46C)
#define WAIT_TICKS 37 // 2 seconds
#define REST_TIME 20000 // microseconds

// Returns the scan code of the next key, or 0 if there's none.
static int take_key(void)
{
    bios_registers.ax = 0x0100; // is there a key?
    bios_call(BIOS_KEYBOARD);
    if (bios_registers.flags & FLAG_ZERO) return 0;
    bios_registers.ax = 0;
    bios_call(BIOS_KEYBOARD);
    return bios_registers.ax >> 8;
}

// Lets the CPU sleep, so the VM doesn't keep the real one busy.
static void rest(void)
{
    bios_registers.ax = 0x8600;
    bios_registers.cx = 0; // the upper half of the time
    bios_registers.dx = REST_TIME;
    bios_call(BIOS_TIME);
}

static void draw_logo(void)
{
    for (int i = 0; i < sizeof(logo) / sizeof(*logo); i++) {
        const LogoPiece *piece = &logo[i];
        screen_fill(LOGO_LEFT + piece->left * LOGO_SCALE, LOGO_TOP + piece->top * LOGO_SCALE,
                    piece->width * LOGO_SCALE, piece->height * LOGO_SCALE, piece->color);
    }
}

void setup_start(void)
{
    if (!screen_open(THEME_GROUND)) return;
    draw_logo();
    screen_center_text("KodVisor", 264, 3, THEME_TEXT);
    screen_center_text("Press Esc to start now", 348, 1, THEME_QUIET);

    // Step B.7 gives F2 and Esc their own pages. Until then, both only end the wait. At midnight
    // the ticks start at 0 again. Then the difference is huge, and the wait ends early.
    uint32_t start = TICKS;
    while (TICKS - start < WAIT_TICKS) {
        int key = take_key();
        if (key == KEY_ESC || key == KEY_F2) break;
        rest();
    }
    screen_close();
}
