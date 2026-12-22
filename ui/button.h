// A button that we draw ourselves. The window decides where it is, and what happens on a click.
#ifndef BUTTON_H
#define BUTTON_H

#include "draw.h"

typedef struct {
    RECT box;
    const wchar_t *icon; // from draw.h, or NULL
    const wchar_t *text; // or NULL, if there is only the icon
    bool is_main;     // orange and with bigger letters. A window has only one
    bool is_chosen;   // one of several, of which only one counts
    bool is_flat;     // no box until the mouse is over it, for a row of buttons
    bool has_line;    // around it
    bool is_disabled; // it can't be used now
} Button;

// What the user does with it.
typedef struct {
    bool is_hot;     // the mouse is over it
    bool is_down;    // and its button is down
    bool is_focused; // Enter would press it. It gets a bright line around it
} ButtonState;

void button_draw(Canvas *canvas, const Button *button, ButtonState state);

#endif
