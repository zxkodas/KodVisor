// What the launcher's window shows: the chosen machine, large on the left, and the list of all of
// them on the right. Sometimes a message is over them. This part draws everything and knows where
// it is. While the user edits a machine, the form is on the left: see view_form.c. actions.c decides
// what happens.
#ifndef VIEW_H
#define VIEW_H

#include "../ui/button.h"
#include "form.h"
#include "remove.h"
#include "start.h"

// Everything that the user can press. Tab goes through them in this order.
enum {
    NO_ITEM = -1,
    ITEM_LIST, // the whole list. The arrows choose a machine there
    ITEM_START,
    ITEM_EDIT,
    ITEM_FOLDER, // instead of Edit, if the machine's file has a mistake
    ITEM_NEW,
    // The form.
    ITEM_NAME,
    ITEM_MEMORY,
    ITEM_DISK_NEW, // these three have the order of DiskKind
    ITEM_DISK_FILE,
    ITEM_DISK_NONE,
    ITEM_SIZE,
    ITEM_DISK,
    ITEM_DISK_BROWSE,
    ITEM_CD,
    ITEM_CD_BROWSE,
    ITEM_FLOPPY,
    ITEM_FLOPPY_BROWSE,
    ITEM_NETWORK_ON,
    ITEM_NETWORK_OFF,
    ITEM_CLOCK_LOCAL,
    ITEM_CLOCK_UTC,
    ITEM_START_BIOS,
    ITEM_START_UEFI,
    ITEM_SAVE,
    ITEM_CANCEL,
    ITEM_REMOVE,
    // A message.
    ITEM_YES, // only if it asks something
    ITEM_OK,  // closes the message
    ITEM_COUNT,
    FIRST_ROW = ITEM_COUNT // and then the machines in the list, only for the mouse
};

typedef struct {
    SavedMachine machine;
    Picture picture; // its last screen
    FILETIME picture_date;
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
    Form form;
    RECT fields[FIELD_COUNT]; // where the user types. Empty if it isn't there now
    const wchar_t *title; // of the message, or NULL if there is none
    wchar_t message[REMOVE_ROOM];
    bool asks; // the message is a question, about removing the machine
    int old_focus; // where the focus goes after the message
    // Where things are. view_place calculates it.
    bool is_narrow; // the list is below the chosen machine, instead of on its right
    RECT panel, list; // the chosen machine, and the part of the window where the list scrolls
    int scroll, max_scroll;
} Launcher;

bool view_can_focus(const Launcher *launcher, int item);
Field view_field_of(int item); // or FIELD_COUNT if the user can't type there
int view_item_of(Field field);
int view_item_at(const Launcher *launcher, const Canvas *canvas, int x, int y); // or NO_ITEM

void view_place(Launcher *launcher, Canvas *canvas); // calculates where everything is
void view_show_chosen(Launcher *launcher, Canvas *canvas); // scrolls the list to it
void view_draw(Launcher *launcher, Canvas *canvas);

// For the two parts of the view.
RECT view_box(int left, int top, int width, int height);
int view_padding(const Launcher *launcher, const Canvas *canvas); // of the part on the left
void view_draw_button(const Launcher *launcher, Canvas *canvas, int item);
void view_form_place(Launcher *launcher, Canvas *canvas); // in view_form.c
void view_form_draw(const Launcher *launcher, Canvas *canvas);

#endif
