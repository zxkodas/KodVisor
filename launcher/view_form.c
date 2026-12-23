// Draws the form. Windows' own text fields lie on top of the boxes here: see fields.c.
#include "view.h"
#include "../ui/theme.h"

#include <stdio.h>

// In pixels of a normal screen.
#define TITLE_HEIGHT 48
#define LABEL_WIDTH 100
#define FIELD_HEIGHT 34
#define HINT_HEIGHT 18
#define ROW_MIN 54 // a field and its hint
#define ROW_MAX 70
#define ROWS 9
#define NUMBER_WIDTH 120
#define BROWSE_WIDTH 96
#define GAP 8
#define KIND_WIDTH 116

// Which row each field is in. The size and the file of the disk have the same one, below the three
// buttons for the kind of disk.
static const int rows[FIELD_COUNT] = {
    [FIELD_NAME] = 0, [FIELD_MEMORY] = 1, [FIELD_SIZE] = 3, [FIELD_DISK] = 3, [FIELD_CD] = 4, [FIELD_FLOPPY] = 5
};
#define KIND_ROW 2
#define NETWORK_ROW 6
#define CLOCK_ROW 7
#define START_ROW 8

static int browse_item(Field field)
{
    return field == FIELD_DISK ? ITEM_DISK_BROWSE : field == FIELD_CD ? ITEM_CD_BROWSE
         : field == FIELD_FLOPPY ? ITEM_FLOPPY_BROWSE : NO_ITEM;
}

static RECT form_box(const Launcher *launcher, const Canvas *canvas)
{
    RECT box = launcher->panel;
    int padding = view_padding(launcher, canvas);
    InflateRect(&box, -padding, -padding);
    return box;
}

static int row_top(const Launcher *launcher, const Canvas *canvas, int row)
{
    RECT box = form_box(launcher, canvas);
    int title = draw_scale(canvas, TITLE_HEIGHT);
    int height = (box.bottom - box.top - title - draw_scale(canvas, MAIN_BUTTON_HEIGHT)) / ROWS;
    height = max(draw_scale(canvas, ROW_MIN), min(height, draw_scale(canvas, ROW_MAX)));
    return box.top + title + row * height;
}

// Buttons next to each other, of which one is chosen. The first one is "item".
static void place_choice(Launcher *launcher, Canvas *canvas, int row, int item, const wchar_t *const *texts,
                         int count, int chosen)
{
    RECT box = form_box(launcher, canvas);
    int left = box.left + draw_scale(canvas, LABEL_WIDTH), gap = draw_scale(canvas, GAP);
    int width = min(draw_scale(canvas, KIND_WIDTH), (box.right - left - (count - 1) * gap) / count);
    for (int i = 0; i < count; i++) {
        launcher->buttons[item + i] = (Button){
            .box = view_box(left + i * (width + gap), row_top(launcher, canvas, row), width,
                            draw_scale(canvas, FIELD_HEIGHT)),
            .icon = i == chosen ? ICON_CHECK : NULL, .text = texts[i], .is_chosen = i == chosen
        };
    }
}

void view_form_place(Launcher *launcher, Canvas *canvas)
{
    const Form *form = &launcher->form;
    RECT box = form_box(launcher, canvas);
    int left = box.left + draw_scale(canvas, LABEL_WIDTH), height = draw_scale(canvas, FIELD_HEIGHT);
    int gap = draw_scale(canvas, GAP), browse = draw_scale(canvas, BROWSE_WIDTH);
    for (int i = 0; i < FIELD_COUNT; i++) {
        if (!form_has_field(form, i)) continue;
        int top = row_top(launcher, canvas, rows[i]), width = box.right - left, item = browse_item(i);
        if (i == FIELD_MEMORY || i == FIELD_SIZE) width = draw_scale(canvas, NUMBER_WIDTH);
        if (item != NO_ITEM) {
            launcher->buttons[item] = (Button){
                .box = view_box(box.right - browse, top, browse, height), .text = L"Browse..."
            };
            width -= browse + gap;
        }
        launcher->fields[i] = view_box(left, top, width, height);
    }

    static const wchar_t *const kinds[] = {L"New disk", L"A file", L"No disk"};
    static const wchar_t *const networks[] = {L"On", L"Off"}, *const clocks[] = {L"Your time", L"UTC"};
    static const wchar_t *const starts[] = {L"BIOS", L"UEFI"};
    place_choice(launcher, canvas, KIND_ROW, ITEM_DISK_NEW, kinds, ARRAYSIZE(kinds), form->disk_kind);
    place_choice(launcher, canvas, NETWORK_ROW, ITEM_NETWORK_ON, networks, ARRAYSIZE(networks), !form->has_network);
    place_choice(launcher, canvas, CLOCK_ROW, ITEM_CLOCK_LOCAL, clocks, ARRAYSIZE(clocks), form->has_utc_clock);
    place_choice(launcher, canvas, START_ROW, ITEM_START_BIOS, starts, ARRAYSIZE(starts), form->has_uefi);

    int main_height = draw_scale(canvas, MAIN_BUTTON_HEIGHT), low = draw_scale(canvas, BUTTON_HEIGHT);
    int save = draw_scale(canvas, 128), cancel = draw_scale(canvas, 96);
    launcher->buttons[ITEM_SAVE] = (Button){
        .box = view_box(box.right - save, box.bottom - main_height, save, main_height),
        .text = form->is_new ? L"Create" : L"Save", .is_main = true
    };
    int top = box.bottom - (main_height + low) / 2;
    launcher->buttons[ITEM_CANCEL] = (Button){
        .box = view_box(box.right - save - draw_scale(canvas, 12) - cancel, top, cancel, low), .text = L"Cancel"
    };
    if (form->is_new) return;
    launcher->buttons[ITEM_REMOVE] = (Button){ // alone on the left, so nobody presses it by mistake
        .box = view_box(box.left, top, draw_scale(canvas, 116), low), .icon = ICON_DELETE, .text = L"Remove"
    };
}

static void draw_field(const Launcher *launcher, Canvas *canvas, Field field)
{
    static const wchar_t *const hints[FIELD_COUNT] = {
        [FIELD_MEMORY] = L"In MB, from 64 to 2048",
        [FIELD_SIZE] = L"In MB. The file starts small, and grows when the machine uses it",
        [FIELD_CD] = L"Optional, such as an .iso file",
        [FIELD_FLOPPY] = L"Optional. The machine starts from it if there is one"
    };
    RECT box = launcher->fields[field];
    const wchar_t *mistake = launcher->form.mistakes[field];
    bool is_focused = launcher->focus == view_item_of(field);
    int radius = draw_scale(canvas, RADIUS_BUTTON);
    draw_box(canvas, box, radius, THEME_PICTURE);
    draw_ring(canvas, box, radius, draw_scale(canvas, is_focused || mistake ? 2 : 1),
              is_focused || mistake ? THEME_TEXT : THEME_BORDER);
    // Under a message, the real text field is hidden, so the text is here too.
    RECT text = box;
    InflateRect(&text, -draw_scale(canvas, 10), 0);
    draw_text(canvas, text, launcher->form.texts[field], FONT_NORMAL, THEME_TEXT, DT_LEFT);

    RECT hint = {box.left, box.bottom + draw_scale(canvas, 1), form_box(launcher, canvas).right, 0};
    hint.bottom = hint.top + draw_scale(canvas, HINT_HEIGHT);
    if (mistake) {
        draw_text(canvas, hint, ICON_WARNING, FONT_ICON, THEME_TEXT, DT_LEFT);
        hint.left += draw_scale(canvas, 22);
        draw_text(canvas, hint, mistake, FONT_BOLD, THEME_TEXT, DT_LEFT);
    } else if (hints[field]) {
        draw_text(canvas, hint, hints[field], FONT_SMALL, THEME_QUIET, DT_LEFT);
    }
}

// Below the buttons of a choice. "item" is the first one.
static void draw_choice_hint(const Launcher *launcher, Canvas *canvas, int item, const wchar_t *text)
{
    RECT button = launcher->buttons[item].box;
    RECT hint = {button.left, button.bottom + draw_scale(canvas, 1), form_box(launcher, canvas).right, 0};
    hint.bottom = hint.top + draw_scale(canvas, HINT_HEIGHT);
    draw_text(canvas, hint, text, FONT_SMALL, THEME_QUIET, DT_LEFT);
}

void view_form_draw(const Launcher *launcher, Canvas *canvas)
{
    static const wchar_t *const labels[ROWS] = {L"Name", L"Memory", L"Disk", NULL, L"CD", L"Floppy disk", L"Network", L"Clock",
                                                 L"Starts with"};
    const Form *form = &launcher->form;
    RECT box = form_box(launcher, canvas);
    wchar_t title[NAME_ROOM + 10];
    swprintf(title, ARRAYSIZE(title), L"Edit %ls", form->machine.name);
    draw_text(canvas, view_box(box.left, box.top, box.right - box.left, draw_scale(canvas, 34)),
              form->is_new ? L"New machine" : title, FONT_TITLE, THEME_TEXT, DT_LEFT);
    for (int i = 0; i < ROWS; i++) {
        if (!labels[i]) continue;
        draw_text(canvas, view_box(box.left, row_top(launcher, canvas, i), draw_scale(canvas, LABEL_WIDTH - GAP),
                                   draw_scale(canvas, FIELD_HEIGHT)), labels[i], FONT_NORMAL, THEME_QUIET, DT_LEFT);
    }
    for (int i = 0; i < FIELD_COUNT; i++) {
        if (form_has_field(form, i)) draw_field(launcher, canvas, i);
    }
    draw_choice_hint(launcher, canvas, ITEM_NETWORK_ON, L"Lets it use the internet and your home network");
    draw_choice_hint(launcher, canvas, ITEM_CLOCK_LOCAL, L"Your time for Windows and DOS, and UTC for Linux");
    draw_choice_hint(launcher, canvas, ITEM_START_BIOS, L"BIOS for older systems. Don't change it after installing one");
    for (int i = ITEM_DISK_NEW; i <= ITEM_REMOVE; i++) view_draw_button(launcher, canvas, i);
}
