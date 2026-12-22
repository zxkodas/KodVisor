#include "button.h"
#include "theme.h"

static uint32_t color_of(const Button *button, ButtonState state)
{
    if (state.is_down) return button->is_main ? THEME_MAIN_DOWN : THEME_BUTTON_DOWN;
    if (state.is_hot) return button->is_main ? THEME_MAIN_HOT : THEME_BUTTON_HOT;
    return button->is_main ? THEME_MAIN : THEME_BUTTON;
}

void button_draw(Canvas *canvas, const Button *button, ButtonState state)
{
    int radius = draw_scale(canvas, RADIUS_BUTTON);
    if (state.is_focused) {
        // With a gap between this line and the button, so that it's easy to see on any color.
        RECT outside = button->box;
        int gap = draw_scale(canvas, 2);
        InflateRect(&outside, 2 * gap, 2 * gap);
        draw_ring(canvas, outside, radius + 2 * gap, gap, THEME_TEXT);
    }
    uint32_t text_color = THEME_TEXT;
    if (button->is_disabled) { // only a line, so it doesn't look like something to press
        draw_ring(canvas, button->box, radius, draw_scale(canvas, 1), THEME_BORDER);
        text_color = THEME_QUIET;
    } else {
        draw_box(canvas, button->box, radius, color_of(button, state));
        if (button->is_main) text_color = THEME_MAIN_TEXT;
        if (button->is_chosen) draw_ring(canvas, button->box, radius, draw_scale(canvas, 2), THEME_MAIN);
    }

    Font font = button->is_main ? FONT_MAIN : FONT_BOLD;
    RECT place = button->box;
    if (button->icon) {
        // Both together are in the middle.
        int icon = draw_text_width(canvas, button->icon, FONT_ICON) + draw_scale(canvas, 9);
        int text = draw_text_width(canvas, button->text, font);
        place.left += max(0, (place.right - place.left - icon - text) / 2);
        draw_text(canvas, place, button->icon, FONT_ICON, text_color, DT_LEFT);
        place.left += icon;
        draw_text(canvas, place, button->text, font, text_color, DT_LEFT);
        return;
    }
    draw_text(canvas, place, button->text, font, text_color, DT_CENTER);
}
