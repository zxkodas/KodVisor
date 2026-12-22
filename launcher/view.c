#include "view.h"
#include "../ui/theme.h"

#include <stdio.h>
#include <string.h>

// In pixels of a normal screen.
#define NARROW 840 // below this width, the list goes below
#define PADDING 32
#define SMALL_PADDING 24 // of the list, and of everything in a narrow window
#define SIDE_WIDTH 436   // of the list, at most
#define SIDE_WIDTH_MIN 330
#define SIDE_TITLE_GAP 16
#define ROW_HEIGHT 108
#define ROW_GAP 6
#define ROW_PADDING 12
#define THUMB_WIDTH 112
#define THUMB_HEIGHT 84
#define NAME_HEIGHT 46
#define STATE_HEIGHT 24
#define START_WIDTH 184
#define EDIT_WIDTH 100
#define FOLDER_WIDTH 144
#define NEW_WIDTH 158
#define GAP 24
#define STACKED 440 // below this width, the buttons go below the name
#define MESSAGE_WIDTH 480

RECT view_box(int left, int top, int width, int height)
{
    return (RECT){left, top, left + width, top + height};
}

int view_padding(const Launcher *launcher, const Canvas *canvas)
{
    return draw_scale(canvas, launcher->is_narrow ? SMALL_PADDING : PADDING);
}

static RECT row_box(const Launcher *launcher, const Canvas *canvas, int number)
{
    int height = draw_scale(canvas, ROW_HEIGHT);
    return view_box(launcher->list.left,
                  launcher->list.top + number * (height + draw_scale(canvas, ROW_GAP)) - launcher->scroll,
                  launcher->list.right - launcher->list.left, height);
}

Field view_field_of(int item)
{
    for (int i = 0; i < FIELD_COUNT; i++) {
        if (view_item_of(i) == item) return i;
    }
    return FIELD_COUNT;
}

int view_item_of(Field field)
{
    static const int items[FIELD_COUNT] = {
        [FIELD_NAME] = ITEM_NAME, [FIELD_MEMORY] = ITEM_MEMORY, [FIELD_SIZE] = ITEM_SIZE,
        [FIELD_DISK] = ITEM_DISK, [FIELD_CD] = ITEM_CD, [FIELD_FLOPPY] = ITEM_FLOPPY
    };
    return items[field];
}

bool view_can_focus(const Launcher *launcher, int item)
{
    // A message covers the rest, so then only its button can be used.
    if (launcher->title && item != ITEM_OK && item != ITEM_YES) return false;
    if (item == ITEM_LIST) return launcher->count && !launcher->form.is_open;
    Field field = view_field_of(item);
    if (field != FIELD_COUNT) return !IsRectEmpty(&launcher->fields[field]);
    const Button *button = &launcher->buttons[item];
    return button->text && !button->is_disabled;
}

int view_item_at(const Launcher *launcher, const Canvas *canvas, int x, int y)
{
    POINT point = {x, y};
    for (int i = 0; i < ITEM_COUNT; i++) {
        if (launcher->buttons[i].text && view_can_focus(launcher, i)
            && PtInRect(&launcher->buttons[i].box, point)) return i;
    }
    if (launcher->title || launcher->form.is_open || !PtInRect(&launcher->list, point)) return NO_ITEM;
    for (int i = 0; i < launcher->count; i++) {
        RECT box = row_box(launcher, canvas, i);
        if (PtInRect(&box, point)) return FIRST_ROW + i;
    }
    return NO_ITEM;
}

// The name of the chosen machine, and below it or on its right, the buttons.
static bool is_stacked(const Launcher *launcher, const Canvas *canvas)
{
    int inside = launcher->panel.right - launcher->panel.left - 2 * view_padding(launcher, canvas);
    return inside < draw_scale(canvas, STACKED);
}

static int message_height(const Launcher *launcher, Canvas *canvas, int inside)
{
    return draw_lines_height(canvas, inside, launcher->message, FONT_NORMAL);
}

static RECT message_box(const Launcher *launcher, Canvas *canvas)
{
    int padding = draw_scale(canvas, SMALL_PADDING);
    int width = min(draw_scale(canvas, MESSAGE_WIDTH), canvas->width - 2 * padding);
    int height = 2 * padding + draw_scale(canvas, 40 + 20 + MAIN_BUTTON_HEIGHT)
               + message_height(launcher, canvas, width - 2 * padding);
    return view_box((canvas->width - width) / 2, max(0, (canvas->height - height) / 2), width, height);
}

static void place_message(Launcher *launcher, Canvas *canvas)
{
    RECT box = message_box(launcher, canvas);
    int padding = draw_scale(canvas, SMALL_PADDING), height = draw_scale(canvas, MAIN_BUTTON_HEIGHT);
    int width = draw_scale(canvas, launcher->asks ? 144 : 104);
    RECT place = view_box(box.right - padding - width, box.bottom - padding - height, width, height);
    launcher->buttons[launcher->asks ? ITEM_YES : ITEM_OK] = (Button){
        .box = place, .text = launcher->asks ? L"Remove" : L"OK", .is_main = true
    };
    if (!launcher->asks) return;
    int cancel = draw_scale(canvas, 104);
    launcher->buttons[ITEM_OK] = (Button){
        .box = view_box(place.left - draw_scale(canvas, 12) - cancel, place.top, cancel, height), .text = L"Cancel"
    };
}

static void place_chosen(Launcher *launcher, Canvas *canvas)
{
    if (!launcher->count) return;
    const Entry *entry = &launcher->entries[launcher->chosen];
    int padding = view_padding(launcher, canvas), width = draw_scale(canvas, START_WIDTH);
    int height = draw_scale(canvas, MAIN_BUTTON_HEIGHT);
    int left = is_stacked(launcher, canvas) ? launcher->panel.left + padding
                                            : launcher->panel.right - padding - width;
    int footer = draw_scale(canvas, NAME_HEIGHT + STATE_HEIGHT);
    int bottom = launcher->panel.bottom - padding;
    if (!is_stacked(launcher, canvas)) bottom -= (footer - height) / 2; // in the middle
    launcher->buttons[ITEM_START] = (Button){
        .box = view_box(left, bottom - height, width, height),
        .icon = entry->is_running ? NULL : ICON_PLAY,
        .text = entry->is_running ? L"Show window" : L"Start",
        .is_main = true, .is_disabled = !entry->is_running && entry->machine.problem
    };

    // The other button is on the left of Start. In a narrow window, that's the name's place.
    bool has_mistake = entry->machine.problem != NULL;
    int other = draw_scale(canvas, has_mistake ? FOLDER_WIDTH : EDIT_WIDTH), gap = draw_scale(canvas, 12);
    int other_height = draw_scale(canvas, BUTTON_HEIGHT);
    launcher->buttons[has_mistake ? ITEM_FOLDER : ITEM_EDIT] = (Button){
        .box = view_box(is_stacked(launcher, canvas) ? left + width + gap : left - gap - other,
                        bottom - (height + other_height) / 2, other, other_height),
        .icon = has_mistake ? ICON_FOLDER : ICON_EDIT, .text = has_mistake ? L"Open folder" : L"Edit",
        .is_disabled = !has_mistake && entry->is_running
    };
}

void view_place(Launcher *launcher, Canvas *canvas)
{
    memset(launcher->buttons, 0, sizeof(launcher->buttons));
    int width = canvas->width, height = canvas->height;
    launcher->is_narrow = width < draw_scale(canvas, NARROW);
    RECT side = {0, 0, width, height};
    launcher->panel = side;
    memset(launcher->fields, 0, sizeof(launcher->fields));
    if (launcher->is_narrow && launcher->form.is_open) {
        side.top = height; // the form needs the whole window
    } else if (launcher->is_narrow) {
        launcher->panel.bottom = side.top = height * 58 / 100;
    } else {
        int side_width = min(draw_scale(canvas, SIDE_WIDTH), width * 37 / 100);
        launcher->panel.right = side.left = width - max(side_width, draw_scale(canvas, SIDE_WIDTH_MIN));
    }

    int margin = draw_scale(canvas, SMALL_PADDING), button = draw_scale(canvas, BUTTON_HEIGHT);
    int new_width = draw_scale(canvas, NEW_WIDTH);
    int top = side.top + draw_scale(canvas, launcher->is_narrow ? 16 : PADDING);
    launcher->list = (RECT){side.left + margin, top + button + draw_scale(canvas, SIDE_TITLE_GAP),
                            side.right - margin, side.bottom};
    int rows = launcher->count * draw_scale(canvas, ROW_HEIGHT + ROW_GAP);
    launcher->max_scroll = max(0, rows + draw_scale(canvas, ROW_PADDING) - (launcher->list.bottom - launcher->list.top));
    launcher->scroll = max(0, min(launcher->scroll, launcher->max_scroll));

    launcher->buttons[ITEM_NEW] = (Button){
        .box = view_box(launcher->list.right - draw_scale(canvas, ROW_PADDING) - new_width, top, new_width, button),
        .icon = ICON_ADD, .text = L"New machine",
        .is_main = !launcher->count, .is_disabled = launcher->form.is_open
    };
    if (launcher->form.is_open) view_form_place(launcher, canvas);
    else place_chosen(launcher, canvas);
    if (launcher->title) place_message(launcher, canvas);
}

void view_show_chosen(Launcher *launcher, Canvas *canvas)
{
    if (!launcher->count) return;
    RECT box = row_box(launcher, canvas, launcher->chosen);
    int above = launcher->list.top - box.top;
    int below = box.bottom + draw_scale(canvas, ROW_PADDING) - launcher->list.bottom;
    if (above > 0) launcher->scroll -= above;
    else if (below > 0) launcher->scroll += below;
    view_place(launcher, canvas);
}

void view_draw_button(const Launcher *launcher, Canvas *canvas, int item)
{
    const Button *button = &launcher->buttons[item];
    if (!button->text) return;
    bool is_hot = launcher->hot == item;
    button_draw(canvas, button, (ButtonState){
        .is_hot = is_hot, .is_down = is_hot && launcher->down == item,
        .is_focused = launcher->shows_focus && launcher->focus == item
    });
}

// Filled if the machine is running, and hollow if it's off. The words say the same, for people who
// don't see the difference.
static void draw_state(Canvas *canvas, RECT place, const Entry *entry, const wchar_t *text)
{
    int size = draw_scale(canvas, 10);
    RECT mark = view_box(place.left, (place.top + place.bottom - size) / 2 + draw_scale(canvas, 1), size, size);
    if (entry->machine.problem && !entry->is_running) {
        draw_text(canvas, place, ICON_WARNING, FONT_ICON, THEME_TEXT, DT_LEFT);
        place.left += draw_scale(canvas, 7);
    } else if (entry->is_running) {
        draw_box(canvas, mark, size / 2, THEME_MAIN);
    } else {
        draw_ring(canvas, mark, size / 2, draw_scale(canvas, 2), THEME_QUIET);
    }
    place.left += size + draw_scale(canvas, 7);
    draw_text(canvas, place, text, FONT_NORMAL, THEME_QUIET, DT_LEFT);
}

static void draw_last_screen(Canvas *canvas, RECT box, const Entry *entry, Font font)
{
    draw_box(canvas, box, draw_scale(canvas, RADIUS_PICTURE), THEME_PICTURE);
    if (entry->picture.pixels) draw_picture(canvas, box, &entry->picture);
    else draw_text(canvas, box, L"No picture yet", font, THEME_QUIET, DT_CENTER);
}

static void draw_row(const Launcher *launcher, Canvas *canvas, int number)
{
    const Entry *entry = &launcher->entries[number];
    RECT box = row_box(launcher, canvas, number);
    if (box.bottom <= launcher->list.top || box.top >= launcher->list.bottom) return; // scrolled away
    bool is_chosen = number == launcher->chosen;
    int radius = draw_scale(canvas, RADIUS_PANEL), padding = draw_scale(canvas, ROW_PADDING);
    if (is_chosen || launcher->hot == FIRST_ROW + number) {
        draw_box(canvas, box, radius, is_chosen ? THEME_PANEL : THEME_HOVER);
    }
    if (is_chosen && launcher->shows_focus && launcher->focus == ITEM_LIST && !launcher->title) {
        draw_ring(canvas, box, radius, draw_scale(canvas, 2), THEME_TEXT);
    }

    RECT thumb = view_box(box.left + padding, box.top + padding, draw_scale(canvas, THUMB_WIDTH),
                        draw_scale(canvas, THUMB_HEIGHT));
    if (is_chosen) {
        RECT outside = thumb;
        int line = draw_scale(canvas, 3);
        InflateRect(&outside, line, line);
        draw_box(canvas, outside, draw_scale(canvas, RADIUS_PICTURE) + line, THEME_MAIN);
    }
    draw_last_screen(canvas, thumb, entry, FONT_SMALL);

    int left = thumb.right + draw_scale(canvas, 16), middle = (box.top + box.bottom) / 2;
    int line = draw_scale(canvas, 25);
    draw_text(canvas, (RECT){left, middle - line, box.right - padding, middle}, entry->machine.name,
              FONT_NAME, THEME_TEXT, DT_LEFT);
    draw_state(canvas, (RECT){left, middle, box.right - padding, middle + line}, entry,
               entry->is_running ? L"Running" : entry->machine.problem ? L"Has a mistake" : entry->used);
}

static void draw_side(const Launcher *launcher, Canvas *canvas)
{
    for (int i = 0; i < launcher->count; i++) draw_row(launcher, canvas, i);
    // The title comes later, because the machines scroll behind it.
    int side_top = launcher->is_narrow ? launcher->panel.bottom : 0;
    int margin = draw_scale(canvas, SMALL_PADDING), padding = draw_scale(canvas, ROW_PADDING);
    draw_box(canvas, (RECT){launcher->list.left - margin, side_top, canvas->width,
                            launcher->list.top - draw_scale(canvas, 4)}, 0, THEME_GROUND);
    int bottom = launcher->list.top - draw_scale(canvas, SIDE_TITLE_GAP);
    draw_text(canvas, (RECT){launcher->list.left + padding, bottom - draw_scale(canvas, BUTTON_HEIGHT),
                             launcher->list.right, bottom}, L"Machines", FONT_TITLE, THEME_TEXT, DT_LEFT);
    view_draw_button(launcher, canvas, ITEM_NEW);

    if (launcher->max_scroll) { // a thin line at the right shows which part this is
        int track = launcher->list.bottom - launcher->list.top;
        int size = track * track / (track + launcher->max_scroll), width = draw_scale(canvas, 4);
        draw_box(canvas, view_box(canvas->width - 2 * width,
                                launcher->list.top + (track - size) * launcher->scroll / launcher->max_scroll,
                                width, size), width / 2, THEME_BORDER);
    }
}

static void draw_chosen(const Launcher *launcher, Canvas *canvas)
{
    const Entry *entry = &launcher->entries[launcher->chosen];
    const wchar_t *problem = entry->machine.problem;
    int padding = view_padding(launcher, canvas), footer = draw_scale(canvas, NAME_HEIGHT + STATE_HEIGHT);
    bool stacked = is_stacked(launcher, canvas);
    RECT inside = launcher->panel;
    InflateRect(&inside, -padding, -padding);
    int top = inside.bottom - footer;
    if (stacked) top -= draw_scale(canvas, MAIN_BUTTON_HEIGHT + 12);

    RECT picture = {inside.left, inside.top, inside.right, top - draw_scale(canvas, launcher->is_narrow ? 12 : GAP)};
    draw_last_screen(canvas, picture, entry, FONT_NORMAL);

    int other = problem ? ITEM_FOLDER : ITEM_EDIT;
    int right = stacked ? inside.right : launcher->buttons[other].box.left - draw_scale(canvas, 16);
    int middle = top + draw_scale(canvas, NAME_HEIGHT);
    draw_text(canvas, (RECT){inside.left, top, right, middle}, entry->machine.name, FONT_LARGE, THEME_TEXT, DT_LEFT);
    wchar_t state[USED_ROOM + 10];
    swprintf(state, ARRAYSIZE(state), L"Off. %ls", entry->used);
    draw_state(canvas, (RECT){inside.left, middle, right, top + footer}, entry,
               entry->is_running ? L"Running" : problem ? problem : state);
    view_draw_button(launcher, canvas, ITEM_START);
    view_draw_button(launcher, canvas, other);
}

// There are no machines, so this says how to get one.
static void draw_empty(const Launcher *launcher, Canvas *canvas)
{
    static const wchar_t text[] = L"Press New machine to make the first one. To install a system on it, "
                                  L"you need the file of its CD, such as an .iso.";
    RECT inside = launcher->panel;
    int padding = view_padding(launcher, canvas), title = draw_scale(canvas, NAME_HEIGHT + 8);
    InflateRect(&inside, -padding, -padding);
    inside.right = min(inside.right, inside.left + draw_scale(canvas, MESSAGE_WIDTH));
    int height = title + draw_lines_height(canvas, inside.right - inside.left, text, FONT_NORMAL);
    inside.top = max(inside.top, (inside.top + inside.bottom - height) / 2);
    draw_text(canvas, view_box(inside.left, inside.top, inside.right - inside.left, title),
              L"No machines yet", FONT_LARGE, THEME_TEXT, DT_LEFT);
    inside.top += title;
    draw_lines(canvas, inside, text, FONT_NORMAL, THEME_QUIET, DT_LEFT);
}

static void draw_message(const Launcher *launcher, Canvas *canvas)
{
    draw_darken(canvas);
    RECT box = message_box(launcher, canvas);
    draw_panel(canvas, box, draw_scale(canvas, RADIUS_PANEL), draw_scale(canvas, 1), THEME_PANEL, THEME_BORDER);
    int padding = draw_scale(canvas, SMALL_PADDING), title = draw_scale(canvas, 30), icon = draw_scale(canvas, 28);
    InflateRect(&box, -padding, -padding);
    RECT line = {box.left, box.top, box.right, box.top + title};
    draw_text(canvas, line, ICON_WARNING, FONT_ICON, THEME_TEXT, DT_LEFT);
    line.left += icon;
    draw_text(canvas, line, launcher->title, FONT_TITLE, THEME_TEXT, DT_LEFT);
    box.top += draw_scale(canvas, 40);
    draw_lines(canvas, box, launcher->message, FONT_NORMAL, THEME_QUIET, DT_LEFT);
    view_draw_button(launcher, canvas, ITEM_YES);
    view_draw_button(launcher, canvas, ITEM_OK);
}

void view_draw(Launcher *launcher, Canvas *canvas)
{
    view_place(launcher, canvas);
    draw_box(canvas, view_box(0, 0, canvas->width, canvas->height), 0, THEME_GROUND);
    if (launcher->list.top < canvas->height) draw_side(launcher, canvas);
    draw_box(canvas, launcher->panel, 0, THEME_PANEL);
    if (launcher->form.is_open) view_form_draw(launcher, canvas);
    else if (launcher->count) draw_chosen(launcher, canvas);
    else draw_empty(launcher, canvas);
    if (launcher->title) draw_message(launcher, canvas);
}
