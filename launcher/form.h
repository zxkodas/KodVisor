// The form for a new machine, or for changing one: what the user typed, whether it makes sense,
// and saving it. It knows nothing about the window. See view_form.c for that.
#ifndef FORM_H
#define FORM_H

#include "machines.h"

// The places where the user types.
typedef enum {
    FIELD_NAME,
    FIELD_MEMORY,
    FIELD_SIZE, // of a new disk
    FIELD_DISK, // or the file of an old one
    FIELD_CD,
    FIELD_FLOPPY,
    FIELD_COUNT
} Field;

typedef enum {
    DISK_NEW,
    DISK_FILE,
    DISK_NONE
} DiskKind;

typedef struct {
    bool is_open;
    bool is_new; // the machine doesn't exist yet
    DiskKind disk_kind;
    bool has_network;
    bool has_utc_clock;
    bool has_uefi;
    wchar_t texts[FIELD_COUNT][PATH_ROOM];
    const wchar_t *mistakes[FIELD_COUNT]; // or NULL
    SavedMachine machine; // as it is saved. It also has the folder
} Form;

void form_open_new(Form *form);
void form_open(Form *form, const SavedMachine *machine);
bool form_has_field(const Form *form, Field field); // the size and the file are never both there

// Looks for mistakes, and fills in "mistakes". Returns the first field with one, or FIELD_COUNT.
Field form_check(Form *form);

// Saves the machine, after form_check found nothing. This makes its folder and its disk if they
// are new. Returns NULL, or what went wrong. Then nothing has changed.
const wchar_t *form_save(Form *form, const wchar_t *home);

#endif
