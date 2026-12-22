// What the launcher's window shows: a card for each machine, and sometimes a message over them.
// It draws them and knows where they are. main.c decides what happens.
#ifndef CARDS_H
#define CARDS_H

#include "../ui/button.h"
#include "machines.h"
#include "start.h"

#define FOLDER_BUTTON 0 // the button at the top
#define FIRST_CARD 1    // and then the Start button of each card
#define NO_BUTTON (-1)

typedef struct {
    SavedMachine machine;
    HANDLE process; // the VM that we started, or NULL
    bool is_running;
} Card;

typedef struct {
    wchar_t home[PATH_ROOM]; // the folder with the machines
    Card cards[MACHINES_MAX];
    int count;
    Button buttons[FIRST_CARD + MACHINES_MAX];
    Button close_message;
    // Numbers of buttons. While there is a message, its button is number 0 and the only one.
    int hot, down, focus;
    bool shows_focus; // only after the user pressed a key: with the mouse, it would only disturb
    const wchar_t *title; // of the message, or NULL if there is none
    wchar_t message[END_ROOM];
    int old_focus; // where the focus goes after the message
    int columns, scroll, max_scroll;
} Launcher;

int cards_button_count(const Launcher *launcher);
const Button *cards_button(const Launcher *launcher, int number);
int cards_button_at(const Launcher *launcher, int x, int y); // or NO_BUTTON

void cards_place(Launcher *launcher, const Canvas *canvas); // calculates where everything is
void cards_show_focus(Launcher *launcher, const Canvas *canvas); // scrolls to the focused card
void cards_draw(Launcher *launcher, Canvas *canvas);

#endif
