#include "remove.h"
#include "start.h"

#include <shellapi.h>
#include <stdio.h>
#include <string.h>
#pragma comment(lib, "shell32.lib")

#define FILES_SHOWN 6

static void add(wchar_t *text, const wchar_t *format, const wchar_t *part)
{
    size_t used = wcslen(text);
    _snwprintf_s(text + used, REMOVE_ROOM - used, _TRUNCATE, format, part); // cuts what doesn't fit
}

static bool is_inside(const wchar_t *folder, const wchar_t *path)
{
    size_t length = wcslen(folder);
    return _wcsnicmp(path, folder, length) == 0 && path[length] == L'\\';
}

void remove_describe(const SavedMachine *machine, wchar_t *text)
{
    text[0] = 0;
    add(text, L"This folder goes to the recycle bin:\n%ls\n\nIt has these files:\n", machine->folder);
    wchar_t path[PATH_ROOM];
    WIN32_FIND_DATAW found;
    HANDLE search = machine_full_path(machine->folder, L"*", path) ? FindFirstFileW(path, &found) : INVALID_HANDLE_VALUE;
    int count = 0;
    if (search != INVALID_HANDLE_VALUE) {
        do {
            if (wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0) continue;
            bool is_folder = found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
            if (count++ < FILES_SHOWN) add(text, is_folder ? L"%ls (a folder)\n" : L"%ls\n", found.cFileName);
        } while (FindNextFileW(search, &found));
        FindClose(search);
    }
    if (count > FILES_SHOWN) {
        wchar_t more[12];
        swprintf(more, ARRAYSIZE(more), L"%d", count - FILES_SHOWN);
        add(text, L"and %ls more\n", more);
    }

    const wchar_t *const files[] = {machine->disks[0], machine->disks[1], machine->cd, machine->floppy};
    bool is_first = true;
    for (int i = 0; i < ARRAYSIZE(files); i++) {
        if (!*files[i] || !machine_full_path(machine->folder, files[i], path)
            || is_inside(machine->folder, path)) continue;
        if (is_first) add(text, L"%ls", L"\nThese are somewhere else, and stay:\n");
        is_first = false;
        add(text, L"%ls\n", path);
    }
    text[wcslen(text) - 1] = 0; // the last line end
}

const wchar_t *remove_machine(HWND window, const SavedMachine *machine)
{
    if (start_is_running(machine)) return L"The machine is running. Close it first.";
    wchar_t path[PATH_ROOM + 1] = {0}; // this function wants two 0 at the end
    wcscpy(path, machine->folder);
    // ALLOWUNDO means the recycle bin. If something is too big for it, Windows would delete it
    // forever, and WANTNUKEWARNING makes it ask the user first.
    SHFILEOPSTRUCTW operation = {
        .hwnd = window, .wFunc = FO_DELETE, .pFrom = path,
        .fFlags = FOF_ALLOWUNDO | FOF_NOCONFIRMATION | FOF_WANTNUKEWARNING | FOF_SILENT | FOF_NOERRORUI
    };
    int result = SHFileOperationW(&operation);
    if (operation.fAnyOperationsAborted) return L"You stopped it, so some files may still be there.";
    return result ? L"Windows can't move the folder. Maybe another program uses a file in it." : NULL;
}
