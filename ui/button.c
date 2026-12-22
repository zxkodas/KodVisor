#include "button.h"
#include "theme.h"

static uint32_t color_of(const Button *button, ButtonState state)
{
    if (button->is_disabled) return THEME_PANEL;
    if (button->is_quiet) return state.is_hot && !state.is_down ? THEME_BORDER : THEME_PANEL;
    if (state.is_down) return THEME_BUTTON_DOWN;
    return state.is_hot ? THEME_BUTTON_HOT : THEME_BUTTON;
}

void button_draw(Canvas *canvas, const Button *button, ButtonState state)
{
    int radius = draw_scale(canvas, RADIUS_BUTTON), line = draw_scale(canvas, 1);
    if (state.is_focused) {
        // A gap between the bright line and the button, so that it's easy to see on any color.
        RECT outside = button->box;
        int gap = draw_scale(canvas, 2);
        InflateRect(&outside, 2 * gap, 2 * gap);
        draw_panel(canvas, outside, radius + 2 * gap, gap, THEME_PANEL, THEME_TEXT);
    }
    uint32_t color = color_of(button, state);
    bool has_line = button->is_quiet || button->is_disabled;
    draw_panel(canvas, button->box, radius, line, color, has_line ? THEME_BORDER : color);

    uint32_t text_color = button->is_disabled ? THEME_QUIET : THEME_TEXT;
    RECT place = button->box;
    if (button->icon) {
        // Both together are in the middle.
        int icon = draw_text_width(canvas, button->icon, FONT_ICON) + draw_scale(canvas, 8);
        int text = draw_text_width(canvas, button->text, FONT_NORMAL);
        place.left += max(0, (place.right - place.left - icon - text) / 2);
        draw_text(canvas, place, button->icon, FONT_ICON, text_color, DT_LEFT);
        place.left += icon;
        draw_text(canvas, place, button->text, FONT_NORMAL, text_color, DT_LEFT);
        return;
    }
    draw_text(canvas, place, button->text, FONT_NORMAL, text_color, DT_CENTER);
}
