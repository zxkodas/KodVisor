#include "pages.h"
#include "../ui/theme.h"
#include "keys.h"
#include "order.h"
#include "screen.h"

// Places are in letters: 80 columns and 25 rows, as in the BIOS's text screen.
#define LEFT 4
#define RIGHT 76
#define TAB_ROW 4
#define TAB_WIDTH 10
#define PANEL_TOP 6
#define PANEL_BOTTOM 22
#define FIRST_ROW 8
#define ROW_STEP 2
#define LABEL 7
#define VALUE 27
#define NOTE_ROW 20
#define HINT_ROW 23

#define WAIT_COUNT 4 // how many times there are to choose from

typedef enum { MAIN, BOOT, EXIT, PAGE_COUNT } Page;
enum { START_FIRST, WAIT, BOOT_ITEMS };   // on the page Boot
enum { SAVE, LEAVE, EXIT_ITEMS };         // on the page Exit

typedef struct {
    const Drives *drives;
    Page page;
    int item; // the chosen one on this page
    Drive first; // these two aren't saved yet
    int wait;
} Setup;

static const char *const drive_names[] = {"Nothing", "Floppy disk", "Hard disk", "CD drive"};

// There's no C library here, so we put texts together ourselves. These return the new end.
static char *add_text(char *end, const char *text)
{
    while (*text) *end++ = *text++;
    *end = 0;
    return end;
}

static char *add_number(char *end, uint32_t number, int min_digits)
{
    char digits[10];
    int count = 0;
    for (; number || count < min_digits; number /= 10) digits[count++] = (char)('0' + number % 10);
    while (count) *end++ = digits[--count]; // they came out backwards
    *end = 0;
    return end;
}

static void draw_frame(const char *title, const char *hint)
{
    screen_fill(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT, THEME_GROUND);
    screen_text(title, LEFT * LETTER_WIDTH, 16, 2, THEME_TEXT);
    screen_fill_letters(LEFT, PANEL_TOP, RIGHT - LEFT, PANEL_BOTTOM - PANEL_TOP, 0, THEME_PANEL);
    screen_put(hint, LEFT, HINT_ROW, THEME_QUIET);
}

static int row_of(int item)
{
    return FIRST_ROW + item * ROW_STEP;
}

// One line with something that the user can choose. The chosen one is orange. "value" may be NULL.
static void draw_item(int item, bool is_chosen, const char *label, const char *value)
{
    int row = row_of(item);
    screen_fill_letters(LABEL - 1, row, RIGHT - LEFT - 4, 1, 6, is_chosen ? THEME_MAIN : THEME_PANEL);
    int color = is_chosen ? THEME_MAIN_TEXT : THEME_TEXT;
    screen_put(label, LABEL, row, color);
    if (value) screen_put(value, VALUE, row, color);
}

static void draw_fact(int line, const char *label, const char *value)
{
    screen_put(label, LABEL, row_of(line), THEME_QUIET);
    screen_put(value, VALUE, row_of(line), THEME_TEXT);
}

// Only this line, because it changes every second.
static void draw_clock(const Clock *clock)
{
    char text[24], *end = text;
    end = add_number(end, clock->year, 4);
    end = add_text(end, "-");
    end = add_number(end, clock->month, 2);
    end = add_text(end, "-");
    end = add_number(end, clock->day, 2);
    end = add_text(end, "  ");
    end = add_number(end, clock->hour, 2);
    end = add_text(end, ":");
    end = add_number(end, clock->minute, 2);
    end = add_text(end, ":");
    add_number(end, clock->second, 2);
    screen_fill_letters(VALUE, row_of(1), sizeof(text), 1, 0, THEME_PANEL);
    draw_fact(1, "Date and time", text);
}

static void draw_main(const Drives *drives)
{
    static const char *const cables[] = {"First drive", "Second drive"};
    char text[40];
    add_text(add_number(text, pc_memory(), 1), " MB");
    draw_fact(0, "Memory", text);
    int line = 2; // the clock is before them
    for (int i = 0; i < CABLES; i++) {
        char *end = add_text(text, drive_names[drives->cables[i]]);
        if (drives->cables[i] == HARD_DISK) {
            add_text(add_number(add_text(end, ", "), drives->sizes[i], 1), " MB");
        }
        draw_fact(line++, cables[i], text);
    }
    if (drives->has[FLOPPY]) draw_fact(line, "Floppy disk", "Yes");
    screen_put("To change the memory or the drives, turn the PC off and use KodVisor.", LABEL - 1, NOTE_ROW, THEME_QUIET);
}

static void draw_boot(const Setup *setup)
{
    char text[64];
    add_text(add_number(text, setup->wait, 1), setup->wait == 1 ? " second" : " seconds");
    draw_item(START_FIRST, setup->item == START_FIRST, "Start first", drive_names[setup->first]);
    draw_item(WAIT, setup->item == WAIT, "Start screen waits", text);

    // What comes after the first one, if the PC has it.
    Drive order[DRIVE_KINDS];
    order_list(setup->first, order);
    char *end = add_text(text, "If it can't start, the PC tries: ");
    bool has_more = false;
    for (int i = 1; i < DRIVE_KINDS; i++) {
        if (!setup->drives->has[order[i]]) continue;
        if (has_more) end = add_text(end, ", ");
        end = add_text(end, drive_names[order[i]]);
        has_more = true;
    }
    if (has_more) screen_put(text, LABEL - 1, NOTE_ROW, THEME_QUIET);
}

static void draw_setup(const Setup *setup)
{
    static const char *const names[] = {"Main", "Boot", "Exit"};
    // The font of the BIOS has arrows at these numbers.
    static const char *const hints[] = {
        "\x1B \x1A  Page     Esc  Exit",
        "\x1B \x1A  Page     \x18 \x19  Choose     Enter  Change     Esc  Exit",
        "\x1B \x1A  Page     \x18 \x19  Choose     Enter  Do it"
    };
    draw_frame("KodVisor Setup", hints[setup->page]);
    for (int i = 0; i < PAGE_COUNT; i++) {
        bool is_open = i == (int)setup->page;
        int column = LEFT + i * (TAB_WIDTH + 1);
        screen_fill_letters(column, TAB_ROW, TAB_WIDTH, 1, 6, is_open ? THEME_MAIN : THEME_BUTTON);
        screen_put(names[i], column + 3, TAB_ROW, is_open ? THEME_MAIN_TEXT : THEME_TEXT);
    }
    if (setup->page == MAIN) draw_main(setup->drives);
    if (setup->page == BOOT) draw_boot(setup);
    if (setup->page == EXIT) {
        draw_item(SAVE, setup->item == SAVE, "Save and restart", 0);
        draw_item(LEAVE, setup->item == LEAVE, "Leave without saving", 0);
    }
}

// Enter on the page Boot goes to the next value, and after the last one to the first.
static void change_item(Setup *setup)
{
    if (setup->item == WAIT) {
        static const int waits[WAIT_COUNT] = {1, 2, 5, 10};
        int next = 0;
        while (next < WAIT_COUNT && waits[next] <= setup->wait) next++;
        setup->wait = waits[next % WAIT_COUNT];
        return;
    }
    for (int i = 0; i < DRIVE_KINDS; i++) { // at most once around, if the PC has no drives
        setup->first = setup->first == CD ? FLOPPY : setup->first + 1;
        if (setup->drives->has[setup->first]) break;
    }
}

static void open_page(Setup *setup, Page page)
{
    setup->page = page;
    setup->item = 0;
}

void pages_setup(const Drives *drives)
{
    static const int item_counts[] = {1, BOOT_ITEMS, EXIT_ITEMS};
    Setup setup;
    open_page(&setup, MAIN);
    setup.drives = drives;
    setup.first = order_first(drives);
    setup.wait = order_wait();
    draw_setup(&setup);
    int shown_second = -1;
    for (;;) {
        int key = keys_take();
        if (setup.page == MAIN) {
            Clock clock;
            pc_read_clock(&clock);
            if (clock.second != shown_second) draw_clock(&clock);
            shown_second = clock.second;
        }
        if (!key) continue;
        int count = item_counts[setup.page];
        if (key == KEY_LEFT) open_page(&setup, (setup.page + PAGE_COUNT - 1) % PAGE_COUNT);
        else if (key == KEY_RIGHT) open_page(&setup, (setup.page + 1) % PAGE_COUNT);
        else if (key == KEY_UP) setup.item = (setup.item + count - 1) % count;
        else if (key == KEY_DOWN) setup.item = (setup.item + 1) % count;
        else if (key == KEY_ESC) open_page(&setup, EXIT); // so one key can't lose the changes
        else if (key == KEY_ENTER && setup.page == BOOT) change_item(&setup);
        else if (key == KEY_ENTER && setup.page == EXIT) {
            if (setup.item == LEAVE) return;
            order_save_first(setup.first);
            order_save_wait(setup.wait);
            pc_restart();
        } else continue;
        draw_setup(&setup);
        shown_second = -1; // the clock isn't there now
    }
}

void pages_start_once(const Drives *drives)
{
    Drive found[DRIVE_KINDS];
    int count = 0, chosen = 0;
    for (Drive drive = FLOPPY; drive <= CD; drive++) {
        if (drives->has[drive]) found[count++] = drive;
    }
    draw_frame("Start this one time", count ? "\x18 \x19  Choose     Enter  Start     Esc  Start as always"
                                            : "Esc  Go on");
    if (!count) screen_put("This PC has no drives.", LABEL, FIRST_ROW, THEME_TEXT);
    for (;;) {
        for (int i = 0; i < count; i++) draw_item(i, i == chosen, drive_names[found[i]], 0);
        int key;
        while (!(key = keys_take())) {}
        if (key == KEY_ESC) return;
        if (!count) continue;
        if (key == KEY_UP) chosen = (chosen + count - 1) % count;
        if (key == KEY_DOWN) chosen = (chosen + 1) % count;
        if (key == KEY_ENTER) {
            order_start_once(found[chosen], drives);
            return;
        }
    }
}
