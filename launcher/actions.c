#include "actions.h"
#include "fields.h"

#include <commdlg.h>
#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#pragma comment(lib, "comdlg32.lib") // the window for choosing a file
#pragma comment(lib, "shell32.lib")  // opens folders

// Shows it until the user closes it. "text" is copied if it isn't there already.
static void show_message(Launcher *launcher, const wchar_t *title, const wchar_t *text)
{
    if (text != launcher->message) wcsncpy_s(launcher->message, REMOVE_ROOM, text, _TRUNCATE);
    if (!launcher->title) launcher->old_focus = launcher->focus;
    launcher->title = title;
    launcher->focus = ITEM_OK;
    launcher->hot = launcher->down = NO_ITEM;
    launcher->asks = false;
}

static void close_message(Launcher *launcher)
{
    launcher->title = NULL;
    launcher->focus = launcher->old_focus;
    launcher->hot = launcher->down = NO_ITEM;
}

// Reads the picture again only if vm.exe has saved a new one.
static void update_picture(Entry *entry)
{
    wchar_t path[PATH_ROOM];
    WIN32_FILE_ATTRIBUTE_DATA file;
    if (!machine_full_path(entry->machine.folder, PICTURE_FILE, path)
        || !GetFileAttributesExW(path, GetFileExInfoStandard, &file)) {
        picture_free(&entry->picture);
        entry->picture_date = (FILETIME){0};
        return;
    }
    if (CompareFileTime(&file.ftLastWriteTime, &entry->picture_date) == 0) return;
    picture_free(&entry->picture);
    picture_load(path, &entry->picture); // if it's damaged, the launcher says "No picture yet"
    entry->picture_date = file.ftLastWriteTime;
}

// The VMs that we started stay with their machines, and the same machine stays chosen.
void actions_load(Launcher *launcher)
{
    static SavedMachine found[MACHINES_MAX];
    static Entry old[MACHINES_MAX];
    int old_count = launcher->count, old_chosen = launcher->chosen;
    memcpy(old, launcher->entries, sizeof(old));
    launcher->count = machines_list(launcher->home, found, MACHINES_MAX);
    launcher->chosen = max(0, min(old_chosen, launcher->count - 1)); // if the old one is gone
    SYSTEMTIME today;
    GetLocalTime(&today);
    for (int i = 0; i < launcher->count; i++) {
        Entry *entry = &launcher->entries[i];
        *entry = (Entry){.machine = found[i], .is_running = start_is_running(&found[i])};
        machine_used_text(found[i].last_used, &today, entry->used);
        for (int j = 0; j < old_count; j++) {
            if (_wcsicmp(old[j].machine.folder, found[i].folder) != 0) continue;
            if (j == old_chosen) launcher->chosen = i;
            entry->picture = old[j].picture;
            entry->picture_date = old[j].picture_date;
            old[j].picture = (Picture){0};
            if (!old[j].process) continue;
            entry->process = old[j].process;
            entry->is_running = true; // look_at_machines notices if it ended
            old[j].process = NULL;
        }
        update_picture(entry);
    }
    for (int i = 0; i < old_count; i++) {
        if (old[i].process) CloseHandle(old[i].process); // its folder is gone
        picture_free(&old[i].picture);
    }
    if (!launcher->count && !launcher->title && !launcher->form.is_open) launcher->focus = ITEM_NEW;
}

bool actions_look(Launcher *launcher)
{
    bool has_changed = false;
    for (int i = 0; i < launcher->count; i++) {
        Entry *entry = &launcher->entries[i];
        bool is_running;
        if (entry->process) {
            is_running = WaitForSingleObject(entry->process, 0) == WAIT_TIMEOUT;
            if (!is_running) {
                if (launcher->title) continue; // one message at a time. This one comes later
                DWORD code = 1;
                GetExitCodeProcess(entry->process, &code);
                CloseHandle(entry->process);
                entry->process = NULL;
                if (code != 0) {
                    start_explain_end(&entry->machine, code, launcher->message);
                    show_message(launcher, L"The machine stopped", launcher->message);
                }
            }
        } else {
            is_running = start_is_running(&entry->machine);
        }
        has_changed = has_changed || is_running != entry->is_running;
        entry->is_running = is_running;
    }
    if (has_changed) actions_load(launcher); // the date and the order changed too
    return has_changed;
}

// Starts the chosen machine, or shows its window if it's running.
static void use_machine(Launcher *launcher)
{
    if (!view_can_focus(launcher, ITEM_START)) return;
    Entry *entry = &launcher->entries[launcher->chosen];
    if (entry->is_running) {
        if (!start_show_window(&entry->machine)) {
            show_message(launcher, L"There is no window yet", L"The machine is still starting. Try again in a moment.");
        }
        return;
    }
    Programs programs;
    const wchar_t *problem = start_find_programs(&programs);
    if (!problem) problem = start_machine(&entry->machine, &programs, &entry->process);
    if (problem) show_message(launcher, L"The machine can't start", problem);
    else entry->is_running = true;
}

// Where the user can correct a machine.ini with a mistake.
static void open_folder(Launcher *launcher, HWND window)
{
    const wchar_t *folder = launcher->entries[launcher->chosen].machine.folder;
    // More than 32 means that it worked. The reason is from the time of 16-bit Windows.
    if ((INT_PTR)ShellExecuteW(window, L"open", folder, NULL, NULL, SW_SHOWNORMAL) <= 32) {
        show_message(launcher, L"The folder doesn't open", folder);
    }
}

// --- The form ---

static void open_form(Launcher *launcher, bool is_new)
{
    if (is_new) form_open_new(&launcher->form);
    else form_open(&launcher->form, &launcher->entries[launcher->chosen].machine);
    fields_write(&launcher->form);
    launcher->focus = ITEM_NAME;
}

static void close_form(Launcher *launcher)
{
    launcher->form.is_open = false;
    launcher->focus = launcher->count ? ITEM_LIST : ITEM_NEW;
}

static void save_form(Launcher *launcher)
{
    Form *form = &launcher->form;
    Field wrong = form_check(form);
    fields_write(form); // without the spaces and quotes that form_check removed
    if (wrong != FIELD_COUNT) {
        launcher->focus = view_item_of(wrong);
        return;
    }
    const wchar_t *problem = form_save(form, launcher->home);
    if (problem) {
        show_message(launcher, L"The machine can't be saved", problem);
        return;
    }
    actions_load(launcher);
    for (int i = 0; i < launcher->count; i++) {
        if (_wcsicmp(launcher->entries[i].machine.folder, form->machine.folder) == 0) launcher->chosen = i;
    }
    close_form(launcher);
}

// Windows' own window for choosing a file.
static void browse(Launcher *launcher, HWND window, Field field)
{
    wchar_t path[PATH_ROOM] = L"";
    OPENFILENAMEW question = {
        .lStructSize = sizeof(question), .hwndOwner = window, .lpstrFile = path, .nMaxFile = PATH_ROOM,
        // Pairs of a text and what it shows, with a 0 after each.
        .lpstrFilter = field == FIELD_CD ? L"CD images\0*.iso\0All files\0*.*\0"
                                         : L"Disk images\0*.img;*.ima;*.raw;*.vfd;*.flp\0All files\0*.*\0",
        .Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR
    };
    launcher->focus = view_item_of(field);
    if (!GetOpenFileNameW(&question)) return; // the user changed their mind
    wcscpy(launcher->form.texts[field], path);
    launcher->form.mistakes[field] = NULL;
    fields_write(&launcher->form);
}

static void ask_remove(Launcher *launcher)
{
    static wchar_t title[NAME_ROOM + 20];
    static wchar_t text[REMOVE_ROOM];
    const SavedMachine *machine = &launcher->form.machine;
    swprintf(title, ARRAYSIZE(title), L"Remove %ls?", machine->name);
    remove_describe(machine, text);
    show_message(launcher, title, text);
    launcher->asks = true; // and the focus is on Cancel
}

static void remove_chosen(Launcher *launcher, HWND window)
{
    close_message(launcher);
    const wchar_t *problem = remove_machine(window, &launcher->form.machine);
    actions_load(launcher);
    close_form(launcher);
    if (problem) show_message(launcher, L"The machine is still there", problem);
}

void actions_press(Launcher *launcher, HWND window, int item)
{
    if (!view_can_focus(launcher, item)) return;
    switch (item) {
    case ITEM_LIST: case ITEM_START: use_machine(launcher); break;
    case ITEM_EDIT: open_form(launcher, false); break;
    case ITEM_FOLDER: open_folder(launcher, window); break;
    case ITEM_NEW: open_form(launcher, true); break;
    case ITEM_DISK_NEW: case ITEM_DISK_FILE: case ITEM_DISK_NONE:
        launcher->form.disk_kind = item - ITEM_DISK_NEW;
        break;
    case ITEM_DISK_BROWSE: browse(launcher, window, FIELD_DISK); break;
    case ITEM_CD_BROWSE: browse(launcher, window, FIELD_CD); break;
    case ITEM_FLOPPY_BROWSE: browse(launcher, window, FIELD_FLOPPY); break;
    case ITEM_NETWORK_ON: case ITEM_NETWORK_OFF:
        launcher->form.has_network = item == ITEM_NETWORK_ON;
        break;
    case ITEM_CLOCK_LOCAL: case ITEM_CLOCK_UTC:
        launcher->form.has_utc_clock = item == ITEM_CLOCK_UTC;
        break;
    case ITEM_START_BIOS: case ITEM_START_UEFI:
        launcher->form.has_uefi = item == ITEM_START_UEFI;
        break;
    case ITEM_CANCEL: close_form(launcher); break;
    case ITEM_REMOVE: ask_remove(launcher); break;
    case ITEM_YES: remove_chosen(launcher, window); break;
    case ITEM_OK: close_message(launcher); break;
    default: save_form(launcher); break; // Save, and Enter in a text field
    }
}
