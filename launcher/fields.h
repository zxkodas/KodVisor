// Where the user types in the form. These are Windows' own text fields, because they already know
// everything about marking, copying, and the keyboards of all languages. We only give them our
// colors, and draw the boxes around them.
#ifndef FIELDS_H
#define FIELDS_H

#include "view.h"

#define FIRST_FIELD_ID 100 // of Windows' text field for the first one. The tests use it

bool fields_create(HWND window, const Canvas *canvas); // hidden at first
void fields_place(const Launcher *launcher, Canvas *canvas); // after view_place
void fields_write(const Form *form); // from the form to the window
// Back to the form, after the user changed this field, and its mistake goes away. Returns false if
// nothing is new, as after fields_write.
bool fields_update(Form *form, Field field);
// Gives the keys to the field that has the launcher's focus, or to the window if none has it.
void fields_focus(HWND window, const Launcher *launcher);
bool fields_has(HWND window); // is it one of them?
HBRUSH fields_color(HDC dc);  // the answer to WM_CTLCOLOREDIT

#endif
