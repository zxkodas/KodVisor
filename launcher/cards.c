#include "cards.h"
#include "../ui/theme.h"

#include <stdio.h>

// In pixels of a normal screen.
#define HEADER 76
#define MARGIN 24
#define GAP 16
#define CARD_WIDTH 260 // at least
#define CARD_HEIGHT 216
#define PICTURE_HEIGHT 136
#define PADDING 14
#define START_WIDTH 92
#define FOLDER_WIDTH 132
#define MESSAGE_WIDTH 460

int cards_button_count(const Launcher *launcher)
{
    return launcher->title ? 1 : FIRST_CARD + launcher->count;
}

const Button *cards_button(const Launcher *launcher, int number)
{
    return launcher->title ? &launcher->close_message : &launcher->buttons[number];
}

int cards_button_at(const Launcher *launcher, int x, int y)
{
    for (int i = 0; i < cards_button_count(launcher); i++) {
        const Button *button = cards_button(launcher, i);
        if (PtInRect(&button->box, (POINT){x, y}) && !button->is_disabled) return i;
    }
    return NO_BUTTON;
}

static RECT box_of(int left, int top, int width, int height)
{
    return (RECT){left, top, left + width, top + height};
}

static RECT card_box(const Launcher *launcher, const Canvas *canvas, int number)
{
    int margin = draw_scale(canvas, MARGIN), gap = draw_scale(canvas, GAP);
    int height = draw_scale(canvas, CARD_HEIGHT);
    int width = (canvas->width - 2 * margin - (launcher->columns - 1) * gap) / launcher->columns;
    return box_of(margin + number % launcher->columns * (width + gap),
                  draw_scale(canvas, HEADER) + number / launcher->columns * (height + gap) - launcher->scroll,
                  width, height);
}

void cards_place(Launcher *launcher, const Canvas *canvas)
{
    int margin = draw_scale(canvas, MARGIN), gap = draw_scale(canvas, GAP);
    int header = draw_scale(canvas, HEADER), button_height = draw_scale(canvas, BUTTON_HEIGHT);
    int padding = draw_scale(canvas, PADDING);
    // The last card has no gap after it, so one gap more makes the division right.
    int columns = (canvas->width - 2 * margin + gap) / (draw_scale(canvas, CARD_WIDTH) + gap);
    launcher->columns = max(columns, 1);

    int rows = (launcher->count + launcher->columns - 1) / launcher->columns;
    int height = header + rows * (draw_scale(canvas, CARD_HEIGHT) + gap) - gap + margin;
    launcher->max_scroll = max(0, height - canvas->height);
    launcher->scroll = max(0, min(launcher->scroll, launcher->max_scroll));

    int folder_width = draw_scale(canvas, FOLDER_WIDTH);
    launcher->buttons[FOLDER_BUTTON] = (Button){
        .box = box_of(canvas->width - margin - folder_width, (header - button_height) / 2,
                      folder_width, button_height),
        .icon = ICON_FOLDER, .text = L"Open folder", .is_quiet = true
    };
    for (int i = 0; i < launcher->count; i++) {
        const Card *card = &launcher->cards[i];
        RECT box = card_box(launcher, canvas, i);
        int width = draw_scale(canvas, START_WIDTH);
        int bottom_height = box.bottom - box.top - draw_scale(canvas, PICTURE_HEIGHT);
        launcher->buttons[FIRST_CARD + i] = (Button){
            .box = box_of(box.right - padding - width,
                          box.bottom - (bottom_height + button_height) / 2, width, button_height),
            .icon = card->is_running ? NULL : ICON_PLAY,
            .text = card->is_running ? L"Running" : L"Start",
            .is_disabled = card->is_running || card->machine.problem
        };
    }
}

void cards_show_focus(Launcher *launcher, const Canvas *canvas)
{
    if (launcher->title || launcher->focus < FIRST_CARD) return;
    RECT box = card_box(launcher, canvas, launcher->focus - FIRST_CARD);
    int above = draw_scale(canvas, HEADER) - box.top;
    int below = box.bottom + draw_scale(canvas, MARGIN) - canvas->height;
    if (above > 0) launcher->scroll -= above;
    else if (below > 0) launcher->scroll += below;
    cards_place(launcher, canvas);
}

static void draw_button(const Launcher *launcher, Canvas *canvas, const Button *button, int number)
{
    bool is_hot = launcher->hot == number;
    button_draw(canvas, button, (ButtonState){
        .is_hot = is_hot, .is_down = is_hot && launcher->down == number,
        .is_focused = launcher->shows_focus && launcher->focus == number
    });
}

static void draw_card(const Launcher *launcher, Canvas *canvas, int number)
{
    const Card *card = &launcher->cards[number];
    RECT box = card_box(launcher, canvas, number);
    if (box.bottom <= 0 || box.top >= canvas->height) return; // scrolled away
    int line = draw_scale(canvas, 1), padding = draw_scale(canvas, PADDING);
    // A card with a mistake has no button that could show the focus, so the card does it.
    bool is_focused = card->machine.problem && launcher->shows_focus
                   && launcher->focus == FIRST_CARD + number;
    draw_panel(canvas, box, draw_scale(canvas, RADIUS_PANEL), line, THEME_PANEL,
               is_focused ? THEME_TEXT : THEME_BORDER);

    // The picture. A box with sharp corners covers its lower half, where it meets the text.
    RECT picture = box;
    InflateRect(&picture, -line, -line);
    picture.bottom = box.top + draw_scale(canvas, PICTURE_HEIGHT);
    draw_box(canvas, picture, draw_scale(canvas, RADIUS_PANEL) - line, THEME_BACKGROUND);
    RECT lower = picture;
    lower.top = (picture.top + picture.bottom) / 2;
    draw_box(canvas, lower, 0, THEME_BACKGROUND);
    draw_text(canvas, picture, ICON_COMPUTER, FONT_BIG_ICON,
              card->is_running ? THEME_TEXT : THEME_BORDER, DT_CENTER);

    const Button *start = &launcher->buttons[FIRST_CARD + number];
    int middle = (picture.bottom + box.bottom) / 2;
    int text_height = draw_scale(canvas, 22);
    RECT name = {box.left + padding, middle - text_height, start->box.left - padding, middle};
    RECT state = {name.left, middle, name.right, middle + text_height};
    if (card->machine.problem) { // it may be long, and there is nothing to start
        name.right = state.right = box.right - padding;
        draw_text(canvas, name, card->machine.name, FONT_BOLD, THEME_TEXT, DT_LEFT);
        draw_text(canvas, state, card->machine.problem, FONT_NORMAL, THEME_QUIET, DT_LEFT);
        return;
    }
    draw_text(canvas, name, card->machine.name, FONT_BOLD, THEME_TEXT, DT_LEFT);
    int light = draw_scale(canvas, 8);
    draw_box(canvas, box_of(state.left, middle + (text_height - light) / 2 + line, light, light),
             light / 2, card->is_running ? THEME_RUNNING : THEME_BORDER);
    state.left += light + draw_scale(canvas, 7);
    draw_text(canvas, state, card->is_running ? L"Running" : L"Off", FONT_NORMAL, THEME_QUIET, DT_LEFT);
    draw_button(launcher, canvas, start, FIRST_CARD + number);
}

// There are no machines, so this says how to get one.
static void draw_empty(const Launcher *launcher, Canvas *canvas)
{
    wchar_t text[PATH_ROOM + 300];
    swprintf(text, ARRAYSIZE(text),
             L"Each machine is a folder in %ls. Make one there, and put a text file in it "
             L"with the name machine.ini, like this:\n\n"
             L"name = FreeDOS\ndisk = C:\\path\\to\\disk.img", launcher->home);
    int width = min(draw_scale(canvas, MESSAGE_WIDTH), canvas->width - 2 * draw_scale(canvas, MARGIN));
    int icon = draw_scale(canvas, 80), title = draw_scale(canvas, 44);
    int height = icon + title + draw_lines_height(canvas, width, text, FONT_NORMAL);
    int top = max(draw_scale(canvas, HEADER), (canvas->height - height) / 2);
    int left = (canvas->width - width) / 2;
    draw_text(canvas, box_of(left, top, width, icon), ICON_COMPUTER, FONT_BIG_ICON, THEME_QUIET, DT_CENTER);
    draw_text(canvas, box_of(left, top + icon, width, title), L"No machines yet", FONT_TITLE, THEME_TEXT, DT_CENTER);
    draw_lines(canvas, box_of(left, top + icon + title, width, canvas->height), text, FONT_NORMAL,
               THEME_QUIET, DT_CENTER);
}

static void draw_header(const Launcher *launcher, Canvas *canvas)
{
    int margin = draw_scale(canvas, MARGIN), header = draw_scale(canvas, HEADER);
    draw_box(canvas, box_of(0, 0, canvas->width, header - draw_scale(canvas, 8)), 0, THEME_BACKGROUND);
    draw_text(canvas, box_of(margin, 0, canvas->width / 2, header), L"KodVisor", FONT_TITLE, THEME_TEXT, DT_LEFT);
    draw_button(launcher, canvas, &launcher->buttons[FOLDER_BUTTON], FOLDER_BUTTON);
}

static void draw_message(Launcher *launcher, Canvas *canvas)
{
    draw_darken(canvas);
    int padding = draw_scale(canvas, MARGIN), title = draw_scale(canvas, 30), gap = draw_scale(canvas, 10);
    int button_width = draw_scale(canvas, 88), button_height = draw_scale(canvas, BUTTON_HEIGHT);
    int width = min(draw_scale(canvas, MESSAGE_WIDTH), canvas->width - 2 * padding);
    int inside = width - 2 * padding;
    int text = draw_lines_height(canvas, inside, launcher->message, FONT_NORMAL);
    int height = 2 * padding + title + gap + text + 2 * gap + button_height;
    RECT box = box_of((canvas->width - width) / 2, max(0, (canvas->height - height) / 2), width, height);
    draw_panel(canvas, box, draw_scale(canvas, RADIUS_PANEL), draw_scale(canvas, 1), THEME_PANEL, THEME_BORDER);

    int left = box.left + padding, top = box.top + padding, icon = draw_scale(canvas, 26);
    draw_text(canvas, box_of(left, top, icon, title), ICON_WARNING, FONT_ICON, THEME_TEXT, DT_LEFT);
    draw_text(canvas, box_of(left + icon, top, inside - icon, title), launcher->title, FONT_BOLD, THEME_TEXT, DT_LEFT);
    draw_lines(canvas, box_of(left, top + title + gap, inside, text), launcher->message, FONT_NORMAL, THEME_QUIET, DT_LEFT);
    launcher->close_message = (Button){
        .box = box_of(box.right - padding - button_width, box.bottom - padding - button_height,
                      button_width, button_height),
        .text = L"OK"
    };
    draw_button(launcher, canvas, &launcher->close_message, 0);
}

void cards_draw(Launcher *launcher, Canvas *canvas)
{
    cards_place(launcher, canvas);
    draw_box(canvas, box_of(0, 0, canvas->width, canvas->height), 0, THEME_BACKGROUND);

    // Behind a message, no button may look as if the mouse or the keys could use it.
    int hot = launcher->hot, focus = launcher->focus;
    if (launcher->title) launcher->hot = launcher->focus = NO_BUTTON;
    for (int i = 0; i < launcher->count; i++) draw_card(launcher, canvas, i);
    if (!launcher->count) draw_empty(launcher, canvas);
    draw_header(launcher, canvas); // last, because cards scroll behind it
    launcher->hot = hot;
    launcher->focus = focus;
    if (launcher->max_scroll) { // a thin line at the right shows which part this is
        int track = canvas->height, size = track * track / (track + launcher->max_scroll);
        int width = draw_scale(canvas, 4);
        draw_box(canvas, box_of(canvas->width - 2 * width, (track - size) * launcher->scroll / launcher->max_scroll,
                                width, size), width / 2, THEME_BORDER);
    }
    if (launcher->title) draw_message(launcher, canvas);
}
