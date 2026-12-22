// What the launcher's window shows: the chosen machine, large on the left, and the list of all of
// them on the right. Sometimes a message is over them. This part draws everything and knows where
// it is. main.c decides what happens.
#ifndef VIEW_H
#define VIEW_H

#include "../ui/button.h"
#include "machines.h"
#include "start.h"

// Everything that the user can press. Tab goes through them in this order.
enum {
    NO_ITEM = -1,
    ITEM_LIST, // the whole list. The arrows choose a machine there
    ITEM_START,
    ITEM_FOLDER,
    ITEM_OK, // closes the message
    ITEM_COUNT,
    FIRST_ROW = ITEM_COUNT // and then the machines in the list, only for the mouse
};

typedef struct {
    SavedMachine machine;
    HANDLE process; // the VM that we started, or NULL
    bool is_running;
    wchar_t used[USED_ROOM]; // when that was, in words
} Entry;

typedef struct {
    wchar_t home[PATH_ROOM]; // the folder with the machines
    Entry entries[MACHINES_MAX];
    int count, chosen; // "chosen" means nothing if there are no machines
    Button buttons[ITEM_COUNT]; // those without a text aren't there now
    int hot, down, focus; // items
    bool shows_focus; // only after the user pressed a key: with the mouse, it would only disturb
    const wchar_t *title; // of the message, or NULL if there is none
    wchar_t message[END_ROOM];
    int old_focus; // where the focus goes after the message
    // Where things are. view_place calculates it.
    bool is_narrow; // the list is below the chosen machine, instead of on its right
    RECT panel, list; // the chosen machine, and the part of the window where the list scrolls
    int scroll, max_scroll;
} Launcher;

bool view_can_focus(const Launcher *launcher, int item);
int view_item_at(const Launcher *launcher, const Canvas *canvas, int x, int y); // or NO_ITEM

void view_place(Launcher *launcher, Canvas *canvas); // calculates where everything is
void view_show_chosen(Launcher *launcher, Canvas *canvas); // scrolls the list to it
void view_draw(Launcher *launcher, Canvas *canvas);

#endif
