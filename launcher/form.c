#include "form.h"
#include "../vm/disk_file.h"

#include <stdio.h>
#include <string.h>

#define MIB (1024 * 1024)
#define DISK_MAX (2 * 1024 * 1024) // in MB. Old systems can't use more than 2 TB
#define DISK_NORMAL L"10240"

void form_open_new(Form *form)
{
    *form = (Form){.is_open = true, .is_new = true, .disk_kind = DISK_NEW, .has_network = true};
    swprintf(form->texts[FIELD_MEMORY], PATH_ROOM, L"%d", MEMORY_NORMAL);
    wcscpy(form->texts[FIELD_SIZE], DISK_NORMAL);
}

void form_open(Form *form, const SavedMachine *machine)
{
    form_open_new(form);
    form->is_new = false;
    form->machine = *machine;
    form->has_network = machine->has_network;
    form->has_utc_clock = machine->has_utc_clock;
    form->has_uefi = machine->has_uefi;
    form->disk_kind = *machine->disks[0] ? DISK_FILE : DISK_NONE;
    wcscpy(form->texts[FIELD_NAME], machine->name);
    if (machine->memory) swprintf(form->texts[FIELD_MEMORY], PATH_ROOM, L"%d", machine->memory);
    wcscpy(form->texts[FIELD_DISK], machine->disks[0]);
    wcscpy(form->texts[FIELD_CD], machine->cd);
    wcscpy(form->texts[FIELD_FLOPPY], machine->floppy);
}

bool form_has_field(const Form *form, Field field)
{
    if (field == FIELD_SIZE) return form->disk_kind == DISK_NEW;
    if (field == FIELD_DISK) return form->disk_kind == DISK_FILE;
    return true;
}

// Removes spaces at both ends, and the quotes that Windows' "Copy as path" puts around a path.
static void clean(wchar_t *text)
{
    size_t start = wcsspn(text, L" \t\""), length = wcslen(text);
    while (length > start && wcschr(L" \t\"", text[length - 1])) length--;
    memmove(text, text + start, (length - start) * sizeof(*text));
    text[length - start] = 0;
}

static const wchar_t *check_file(const Form *form, const wchar_t *path)
{
    wchar_t full[PATH_ROOM];
    if (form->is_new && !machine_path_is_full(path)) return L"Write the whole path, such as C:\\Discs\\file.iso";
    if (!machine_full_path(form->machine.folder, path, full)) return L"This path is too long";
    DWORD attributes = GetFileAttributesW(full);
    if (attributes == INVALID_FILE_ATTRIBUTES) return L"There is no such file";
    return attributes & FILE_ATTRIBUTE_DIRECTORY ? L"This is a folder, not a file" : NULL;
}

static const wchar_t *check_field(const Form *form, Field field)
{
    const wchar_t *text = form->texts[field];
    int number;
    switch (field) {
    case FIELD_NAME:
        if (!*text) return L"The machine needs a name";
        return wcslen(text) < NAME_ROOM ? NULL : L"This name is too long";
    case FIELD_MEMORY:
        return machine_read_number(text, MEMORY_MIN, MEMORY_MAX, &number) ? NULL : L"Write a number from 64 to 2048";
    case FIELD_SIZE:
        return machine_read_number(text, 1, DISK_MAX, &number) ? NULL : L"Write a number from 1 to 2097152";
    case FIELD_DISK:
        return *text ? check_file(form, text) : L"Choose the file of the disk";
    default: // the others can stay empty
        return *text ? check_file(form, text) : NULL;
    }
}

Field form_check(Form *form)
{
    Field first = FIELD_COUNT;
    for (int i = FIELD_COUNT - 1; i >= 0; i--) {
        // In a name, quotes can stay where they are.
        if (i != FIELD_NAME) clean(form->texts[i]);
        else form->texts[i][wcscspn(form->texts[i], L"\r\n")] = 0;
        form->mistakes[i] = form_has_field(form, i) ? check_field(form, i) : NULL;
        if (form->mistakes[i]) first = i;
    }
    return first;
}

// Makes a new disk in the machine's folder. Its full path goes to "path".
static bool make_disk(const Form *form, SavedMachine *machine, wchar_t *path)
{
    int size = 0;
    machine_read_number(form->texts[FIELD_SIZE], 1, DISK_MAX, &size);
    for (int number = 1; number < 1000; number++) { // the old disk stays, so find a free name
        if (number == 1) wcscpy(machine->disks[0], L"disk.img");
        else swprintf(machine->disks[0], PATH_ROOM, L"disk %d.img", number);
        if (!machine_full_path(machine->folder, machine->disks[0], path)) return false;
        if (GetFileAttributesW(path) != INVALID_FILE_ATTRIBUTES) continue;
        char bytes[3 * PATH_ROOM]; // the VM's functions want the path like this
        return WideCharToMultiByte(CP_ACP, 0, path, -1, bytes, sizeof(bytes), NULL, NULL)
            && !disk_file_create(bytes, (uint64_t)size * MIB);
    }
    return false;
}

const wchar_t *form_save(Form *form, const wchar_t *home)
{
    SavedMachine machine = form->machine; // with the second disk, which isn't in the form
    wchar_t disk[PATH_ROOM] = L"";
    wcscpy(machine.name, form->texts[FIELD_NAME]);
    machine_read_number(form->texts[FIELD_MEMORY], MEMORY_MIN, MEMORY_MAX, &machine.memory);
    machine.has_network = form->has_network;
    machine.has_utc_clock = form->has_utc_clock;
    machine.has_uefi = form->has_uefi;
    wcscpy(machine.cd, form->texts[FIELD_CD]);
    wcscpy(machine.floppy, form->texts[FIELD_FLOPPY]);
    wcscpy(machine.disks[0], form->disk_kind == DISK_FILE ? form->texts[FIELD_DISK] : L"");

    if (form->is_new && !machine_make_folder(home, machine.name, machine.folder)) {
        return L"Windows can't make a folder for the machine.";
    }
    const wchar_t *problem = NULL;
    bool has_new_disk = form->disk_kind == DISK_NEW;
    if (has_new_disk && !make_disk(form, &machine, disk)) {
        problem = L"The file for the disk can't be made. Maybe there is no room for it.";
        has_new_disk = false;
    } else if (!machine_write(&machine)) {
        problem = L"Windows can't write the machine's file.";
    }
    if (!problem) {
        form->machine = machine;
        return NULL;
    }
    // Take away what we made. A folder that isn't empty would stay.
    if (has_new_disk) DeleteFileW(disk);
    if (form->is_new) RemoveDirectoryW(machine.folder);
    return problem;
}
