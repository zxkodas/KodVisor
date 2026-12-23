#include "machines.h"

#include <shlobj.h> // SHCreateDirectoryExW
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#pragma comment(lib, "shell32.lib")

#define FILE_ROOM 16384 // bytes. The longest possible file is smaller

static const wchar_t too_long[] = L"A line in machine.ini is too long";

bool machines_find_home(wchar_t *home)
{
    DWORD length = GetEnvironmentVariableW(L"KODVISOR_HOME", home, PATH_ROOM);
    if (length) return length < PATH_ROOM; // if it doesn't fit, Windows says how much it needs
    wchar_t user[PATH_ROOM];
    length = GetEnvironmentVariableW(L"USERPROFILE", user, PATH_ROOM);
    return length && length < PATH_ROOM && swprintf(home, PATH_ROOM, L"%ls\\KodVisor", user) > 0;
}

bool machine_path_is_full(const wchar_t *path)
{
    // "\\server\file", "\file" and "C:\file" don't start in the folder.
    return path[0] == L'\\' || path[0] == L'/' || (path[0] && path[1] == L':');
}

bool machine_full_path(const wchar_t *folder, const wchar_t *path, wchar_t *full)
{
    bool is_full = machine_path_is_full(path);
    wchar_t joined[2 * PATH_ROOM];
    swprintf(joined, 2 * PATH_ROOM, L"%ls%ls%ls", is_full ? L"" : folder, is_full ? L"" : L"\\", path);
    DWORD length = GetFullPathNameW(joined, PATH_ROOM, full, NULL); // also solves ".."
    return length && length < PATH_ROOM;
}

// Where a line with this key goes, and how much fits there. NULL if we don't know the key.
static wchar_t *find_place(SavedMachine *machine, const wchar_t *key, size_t *room)
{
    *room = PATH_ROOM;
    if (wcscmp(key, L"disk") == 0) return machine->disks[0];
    if (wcscmp(key, L"disk2") == 0) return machine->disks[1];
    if (wcscmp(key, L"cd") == 0) return machine->cd;
    if (wcscmp(key, L"floppy") == 0) return machine->floppy;
    *room = NAME_ROOM;
    return wcscmp(key, L"name") == 0 ? machine->name : NULL;
}

// Removes the spaces at both ends.
static wchar_t *trim(wchar_t *text)
{
    text += wcsspn(text, L" \t");
    size_t length = wcslen(text);
    while (length && wcschr(L" \t\r", text[length - 1])) length--;
    text[length] = 0;
    return text;
}

bool machine_read_number(const wchar_t *text, int min, int max, int *number)
{
    wchar_t *end;
    long value = wcstol(text, &end, 10);
    *number = (int)value;
    return end != text && !*end && value >= min && value <= max;
}

static void read_line(SavedMachine *machine, wchar_t *line)
{
    // Only the first "=" counts, so a name can have one too.
    wchar_t *value = wcschr(line, L'=');
    if (!value) return; // an empty line, or a note of the user
    *value++ = 0;
    size_t room;
    // Unknown keys are for a newer KodVisor, so they aren't a mistake.
    const wchar_t *key = trim(line);
    wchar_t *place = find_place(machine, key, &room);
    value = trim(value);
    if (wcscmp(key, L"memory") == 0 && *value
        && !machine_read_number(value, MEMORY_MIN, MEMORY_MAX, &machine->memory)) {
        machine->problem = L"Its memory in machine.ini isn't from 64 to 2048";
    }
    if (wcscmp(key, L"network") == 0) {
        machine->has_network = wcscmp(value, L"nat") == 0;
        if (!machine->has_network && *value && wcscmp(value, L"none") != 0) {
            machine->problem = L"Its network in machine.ini isn't nat or none";
        }
    }
    if (wcscmp(key, L"clock") == 0) {
        machine->has_utc_clock = wcscmp(value, L"utc") == 0;
        if (!machine->has_utc_clock && *value && wcscmp(value, L"local") != 0) {
            machine->problem = L"Its clock in machine.ini isn't utc or local";
        }
    }
    if (wcscmp(key, L"firmware") == 0) {
        machine->has_uefi = wcscmp(value, L"uefi") == 0;
        if (!machine->has_uefi && *value && wcscmp(value, L"bios") != 0) {
            machine->problem = L"Its firmware in machine.ini isn't uefi or bios";
        }
    }
    if (!place) return;
    if (wcslen(value) < room) wcscpy(place, value);
    else machine->problem = too_long;
}

static void read_text(SavedMachine *machine, wchar_t *text)
{
    if (*text == 0xFEFF) text++; // Notepad may put this invisible mark at the start
    while (text) {
        wchar_t *end = wcschr(text, L'\n');
        if (end) *end++ = 0;
        read_line(machine, text);
        text = end;
    }
}

static bool ini_path(const wchar_t *folder, const wchar_t *ending, wchar_t *path)
{
    return swprintf(path, PATH_ROOM, L"%ls\\" MACHINE_FILE L"%ls", folder, ending) > 0;
}

static FILETIME find_last_use(const wchar_t *folder)
{
    wchar_t path[PATH_ROOM];
    WIN32_FILE_ATTRIBUTE_DATA facts;
    if (!machine_full_path(folder, LOG_FILE, path)
        || !GetFileAttributesExW(path, GetFileExInfoStandard, &facts)) return (FILETIME){0};
    return facts.ftLastWriteTime;
}

// The number of a day, counted from a day long ago. So the difference of two is right even if
// a month or a year ended between them.
static LONGLONG day_number(const SYSTEMTIME *date)
{
    const SYSTEMTIME midnight = {.wYear = date->wYear, .wMonth = date->wMonth, .wDay = date->wDay};
    FILETIME time = {0};
    SystemTimeToFileTime(&midnight, &time);
    // Windows counts in steps of 100 nanoseconds.
    return (LONGLONG)((ULARGE_INTEGER){{time.dwLowDateTime, time.dwHighDateTime}}.QuadPart / 864000000000);
}

void machine_used_text(FILETIME last_used, const SYSTEMTIME *today, wchar_t *text)
{
    static const wchar_t *const months[] = {
        L"January", L"February", L"March", L"April", L"May", L"June", L"July", L"August",
        L"September", L"October", L"November", L"December"
    };
    SYSTEMTIME world, used; // files have the time of Greenwich
    if ((!last_used.dwLowDateTime && !last_used.dwHighDateTime)
        || !FileTimeToSystemTime(&last_used, &world)
        || !SystemTimeToTzSpecificLocalTime(NULL, &world, &used)) {
        wcscpy(text, L"Never started");
        return;
    }
    LONGLONG days = day_number(today) - day_number(&used);
    if (days <= 0) wcscpy(text, L"Used today"); // below 0, somebody changed the clock
    else if (days == 1) wcscpy(text, L"Used yesterday");
    else if (days < 7) swprintf(text, USED_ROOM, L"Used %d days ago", (int)days);
    else if (used.wYear == today->wYear) swprintf(text, USED_ROOM, L"Used on %d %ls", used.wDay, months[used.wMonth - 1]);
    else swprintf(text, USED_ROOM, L"Used on %d %ls %d", used.wDay, months[used.wMonth - 1], used.wYear);
}

bool machine_read(const wchar_t *folder, SavedMachine *machine)
{
    *machine = (SavedMachine){0};
    wchar_t path[PATH_ROOM];
    if (!ini_path(folder, L"", path)) return false;
    wcscpy(machine->folder, folder);
    machine->last_used = find_last_use(folder);

    HANDLE file = CreateFileW(path, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                              NULL, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) {
        DWORD error = GetLastError();
        if (error == ERROR_FILE_NOT_FOUND || error == ERROR_PATH_NOT_FOUND) return false;
        machine->problem = L"Windows can't open its machine.ini";
    } else {
        // UTF-8 is the usual way to keep the letters of all languages in a file. In memory,
        // Windows uses another one, where most letters are one wchar_t.
        static char bytes[FILE_ROOM];
        static wchar_t text[FILE_ROOM + 1];
        DWORD size = 0;
        if (!ReadFile(file, bytes, FILE_ROOM, &size, NULL)) {
            machine->problem = L"Windows can't read its machine.ini";
        } else if (size == FILE_ROOM) {
            machine->problem = L"Its machine.ini is too long";
        } else {
            int length = size ? MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes, size, text, FILE_ROOM) : 0;
            if (size && !length) machine->problem = L"Save its machine.ini as UTF-8";
            text[length] = 0;
            read_text(machine, text);
        }
        CloseHandle(file);
    }
    if (!machine->name[0]) { // then the folder's name is the best one
        const wchar_t *last = wcsrchr(folder, L'\\');
        wcsncpy(machine->name, last ? last + 1 : folder, NAME_ROOM - 1);
    }
    return true;
}

// Adds "key = value" to the text, or nothing if there is no value. Returns false if the value
// can't be in the file.
static bool add_line(wchar_t *text, const wchar_t *key, const wchar_t *value)
{
    if (wcspbrk(value, L"\r\n")) return false; // the rest would be another line
    if (!*value) return true;
    size_t used = wcslen(text);
    return swprintf(text + used, FILE_ROOM - used, L"%ls = %ls\r\n", key, value) > 0;
}

bool machine_write(const SavedMachine *machine)
{
    static wchar_t text[FILE_ROOM];
    static char bytes[FILE_ROOM];
    text[0] = 0;
    wchar_t memory[12] = L"";
    if (machine->memory) swprintf(memory, ARRAYSIZE(memory), L"%d", machine->memory);
    if (!add_line(text, L"name", machine->name) || !add_line(text, L"memory", memory)
        || !add_line(text, L"disk", machine->disks[0])
        || !add_line(text, L"disk2", machine->disks[1]) || !add_line(text, L"cd", machine->cd)
        || !add_line(text, L"floppy", machine->floppy)
        || !add_line(text, L"network", machine->has_network ? L"nat" : L"")
        || !add_line(text, L"clock", machine->has_utc_clock ? L"utc" : L"")
        || !add_line(text, L"firmware", machine->has_uefi ? L"uefi" : L"")) return false;
    // -1 also counts the 0 at the end, which doesn't go to the file.
    int size = WideCharToMultiByte(CP_UTF8, 0, text, -1, bytes, FILE_ROOM, NULL, NULL) - 1;
    if (size < 0) return false;

    // First a new file, which then takes the place of the old one. If the PC turns off in the
    // middle, one of them is still complete.
    wchar_t path[PATH_ROOM], new_path[PATH_ROOM];
    if (!ini_path(machine->folder, L"", path) || !ini_path(machine->folder, L".new", new_path)) return false;
    HANDLE file = CreateFileW(new_path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, NULL);
    if (file == INVALID_HANDLE_VALUE) return false;
    DWORD written = 0;
    bool ok = WriteFile(file, bytes, size, &written, NULL) && written == (DWORD)size
           && FlushFileBuffers(file);
    CloseHandle(file);
    if (ok && MoveFileExW(new_path, path, MOVEFILE_REPLACE_EXISTING)) return true;
    DeleteFileW(new_path);
    return false;
}

bool machine_make_folder(const wchar_t *home, const wchar_t *name, wchar_t *folder)
{
    static const wchar_t *const devices[] = {L"CON", L"PRN", L"AUX", L"NUL", L"COM", L"LPT"};
    wchar_t safe[61];
    size_t length = 0;
    for (; name[length] && length < ARRAYSIZE(safe) - 1; length++) {
        bool is_wrong = name[length] < L' ' || wcschr(L"<>:\"/\\|?*", name[length]);
        safe[length] = is_wrong ? L'_' : name[length];
    }
    // Some letters, such as emojis, take two places. Don't keep half of one at the end.
    if (length && IS_HIGH_SURROGATE(safe[length - 1])) length--;
    while (length && wcschr(L" .", safe[length - 1])) length--; // Windows would remove them
    safe[length] = 0;
    // Names such as "CON" and "COM1.txt" mean devices, since the time of DOS. This
    // also catches harmless ones, such as "Computer", which then get a "PC" before them.
    bool is_device = false;
    for (int i = 0; i < ARRAYSIZE(devices); i++) is_device = is_device || _wcsnicmp(safe, devices[i], 3) == 0;

    SHCreateDirectoryExW(NULL, home, NULL); // does nothing if it exists
    for (int number = 1; number < 1000; number++) {
        wchar_t end[8] = L"";
        if (number > 1) swprintf(end, ARRAYSIZE(end), L" %d", number);
        if (swprintf(folder, PATH_ROOM, L"%ls\\%ls%ls%ls", home, is_device || !length ? L"PC " : L"", safe, end) < 0) return false;
        if (CreateDirectoryW(folder, NULL)) return true;
        if (GetLastError() != ERROR_ALREADY_EXISTS) return false;
    }
    return false;
}

static int compare(const void *a, const void *b)
{
    const SavedMachine *first = a, *second = b;
    int order = CompareFileTime(&second->last_used, &first->last_used); // the newest comes first
    if (!order) order = _wcsicmp(first->name, second->name);
    return order ? order : _wcsicmp(first->folder, second->folder); // so equal names keep their order
}

int machines_list(const wchar_t *home, SavedMachine *list, int room)
{
    wchar_t pattern[PATH_ROOM];
    if (swprintf(pattern, PATH_ROOM, L"%ls\\*", home) < 0) return 0;
    WIN32_FIND_DATAW found;
    HANDLE search = FindFirstFileW(pattern, &found);
    if (search == INVALID_HANDLE_VALUE) return 0;
    int count = 0;
    do {
        // Every folder also has "." (itself) and ".." (the one above).
        bool is_folder = found.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY;
        if (!is_folder || wcscmp(found.cFileName, L".") == 0 || wcscmp(found.cFileName, L"..") == 0) continue;
        wchar_t folder[PATH_ROOM];
        if (swprintf(folder, PATH_ROOM, L"%ls\\%ls", home, found.cFileName) < 0) continue;
        if (machine_read(folder, &list[count])) count++;
    } while (count < room && FindNextFileW(search, &found));
    FindClose(search);
    qsort(list, count, sizeof(*list), compare);
    return count;
}
