// Our program inside the guest's BIOS. SeaBIOS starts it when the PC is ready, and before it looks
// for a system on the disks. It shows KodVisor's logo for a moment, and then SeaBIOS goes on.
// There's no Windows here, and no C library: only entry.asm and the functions of the BIOS.
#include "../ui/theme.h"
#include "keys.h"
#include "logo.h"
#include "order.h"
#include "pages.h"
#include "screen.h"

// The BIOS counts here how often its timer ticked since midnight: 18.2 times per second.
#define TICKS (*(volatile uint32_t *)0x46C)

static void draw_logo(void)
{
    for (int i = 0; i < sizeof(logo) / sizeof(*logo); i++) {
        const LogoPiece *piece = &logo[i];
        screen_fill(LOGO_LEFT + piece->left * LOGO_SCALE, LOGO_TOP + piece->top * LOGO_SCALE,
                    piece->width * LOGO_SCALE, piece->height * LOGO_SCALE, piece->color);
    }
}

// Waits for one of our keys, and returns it, or 0 if the time is over. At midnight the ticks start
// at 0 again. Then the difference is huge, and the wait ends early.
static int wait_for_key(uint32_t ticks)
{
    uint32_t start = TICKS;
    while (TICKS - start < ticks) {
        int key = keys_take();
        if (key == KEY_ESC || key == KEY_F2 || key == KEY_ENTER) return key;
    }
    return 0;
}

void setup_start(void)
{
    if (order_end_once()) return; // the user has just chosen, so don't ask again
    if (!screen_open(THEME_GROUND)) return;
    draw_logo();
    screen_center_text("KodVisor", 264, 3, THEME_TEXT);
    screen_center_text("F2  Setup      Esc  Choose the drive      Enter  Start now", 348, 1, THEME_QUIET);

    int key = wait_for_key(order_wait() * 182 / 10 + 1);
    if (key == KEY_F2 || key == KEY_ESC) {
        static Drives drives; // starts with zeros
        pc_find_drives(&drives);
        keys_forget();
        if (key == KEY_F2) pages_setup(&drives);
        else pages_start_once(&drives);
    }
    screen_close();
}
