// vm.exe prints to vm.log, in the machine's folder. While it runs, it keeps that file open, and
// nobody else may write there. So this file also says whether the machine is running: we only have
// to try to open it. Windows closes the files of a program that crashes, so it's never wrong.
#include "start.h"
#include "../vm/window.h" // FRAME_CLASS

#include <restartmanager.h>
#include <stdio.h>
#include <string.h>
#pragma comment(lib, "user32.lib")
#pragma comment(lib, "rstrtmgr.lib") // says which program uses a file

#define LAST_LINES 4

// How vm.exe ends when Windows Hypervisor Platform is off: Windows doesn't find its files (this is
// the exit code then), or vm.exe says this.
#define CODE_MISSING_FILE 0xC0000135
#define NO_HYPERVISOR L"the Windows hypervisor is not running"

static bool exists(const wchar_t *path)
{
    DWORD attributes = GetFileAttributesW(path);
    return attributes != INVALID_FILE_ATTRIBUTES && !(attributes & FILE_ATTRIBUTE_DIRECTORY);
}

static bool find_file(const wchar_t *folder, const wchar_t *name, wchar_t *path)
{
    wchar_t in_project[PATH_ROOM];
    if (machine_full_path(folder, name, path) && exists(path)) return true;
    // While we develop, our programs are in "build", and get-pc.ps1 puts the BIOS in "pc".
    return swprintf(in_project, PATH_ROOM, L"..\\pc\\%ls", name) > 0
        && machine_full_path(folder, in_project, path) && exists(path);
}

const wchar_t *start_find_programs(Programs *programs)
{
    wchar_t folder[PATH_ROOM];
    DWORD length = GetModuleFileNameW(NULL, folder, PATH_ROOM); // our own program
    if (!length || length >= PATH_ROOM) return L"The path of KodVisor's folder is too long.";
    *wcsrchr(folder, L'\\') = 0;
    if (!find_file(folder, L"vm.exe", programs->vm))
        return L"vm.exe is missing. It has to be in the same folder as KodVisor.exe.";
    if (!find_file(folder, L"bios-256k.bin", programs->bios))
        return L"bios-256k.bin is missing. It has to be in the same folder as KodVisor.exe.";
    if (!find_file(folder, L"vgabios-stdvga.bin", programs->screen))
        return L"vgabios-stdvga.bin is missing. It has to be in the same folder as KodVisor.exe.";
    if (!find_file(folder, L"setup.rom", programs->setup))
        return L"setup.rom is missing. It has to be in the same folder as KodVisor.exe.";
    // Only some machines need this one. See start_machine.
    if (!find_file(folder, L"uefi.fd", programs->uefi)) *programs->uefi = 0;
    return NULL;
}

// Adds a space and the text in quotes, so that spaces in it don't split it. The other program
// removes the quotes. Inside them, a quote is written \", and before a quote, each \ is written
// twice. Elsewhere, a \ is just a \.
static bool add_quoted(wchar_t *command, const wchar_t *text)
{
    size_t used = wcslen(command);
    if (used + 2 * wcslen(text) + 4 > COMMAND_ROOM) return false; // the worst case
    wchar_t *next = command + used;
    if (used) *next++ = L' ';
    *next++ = L'"';
    for (;;) {
        size_t slashes = wcsspn(text, L"\\");
        text += slashes;
        bool before_quote = *text == L'"' || !*text; // our own quote comes at the end
        for (size_t i = 0; i < slashes * (before_quote ? 2 : 1); i++) *next++ = L'\\';
        if (!*text) break;
        if (*text == L'"') *next++ = L'\\';
        *next++ = *text++;
    }
    *next++ = L'"';
    *next = 0;
    return true;
}

// Adds an option with a file of the machine, or nothing if the machine doesn't have it.
static bool add_file(wchar_t *command, const wchar_t *option, const wchar_t *folder, const wchar_t *path)
{
    wchar_t full[PATH_ROOM];
    if (!*path) return true;
    return machine_full_path(folder, path, full) && add_quoted(command, option)
        && add_quoted(command, full);
}

bool start_make_command(const SavedMachine *machine, const Programs *programs, wchar_t *command)
{
    const wchar_t *folder = machine->folder;
    command[0] = 0;
    if (!add_quoted(command, programs->vm)
        || !add_file(command, L"--bios", folder, machine->has_uefi ? programs->uefi : programs->bios)
        || !add_file(command, L"--screen", folder, programs->screen)
        || !add_file(command, L"--pc-memory", folder, MEMORY_FILE)
        || !(machine->has_uefi ? add_file(command, L"--uefi-settings", folder, UEFI_FILE)
                               : add_file(command, L"--setup", folder, programs->setup))
        || !add_file(command, L"--picture", folder, PICTURE_FILE)) return false;
    for (int i = 0; i < MACHINE_DISKS; i++) {
        if (!add_file(command, L"--disk", folder, machine->disks[i])) return false;
    }
    if (machine->memory) {
        wchar_t memory[12];
        swprintf(memory, ARRAYSIZE(memory), L"%d", machine->memory);
        if (!add_quoted(command, L"--memory") || !add_quoted(command, memory)) return false;
    }
    if (machine->has_network && (!add_quoted(command, L"--network") || !add_quoted(command, L"nat"))) return false;
    if (machine->has_utc_clock && (!add_quoted(command, L"--clock") || !add_quoted(command, L"utc"))) return false;
    if (*machine->name && (!add_quoted(command, L"--name") || !add_quoted(command, machine->name))) return false;
    if (*machine->cd) {
        if (!add_file(command, L"--cd", folder, machine->cd)) return false;
    } else if (!*machine->disks[1]) {
        // An empty drive, so the user can put in a disc later. A second disk would be in its place.
        if (!add_quoted(command, L"--cd") || !add_quoted(command, L"none")) return false;
    }
    return add_file(command, L"--floppy", folder, machine->floppy);
}

static HANDLE open_log(const SavedMachine *machine, DWORD access, DWORD share, DWORD how,
                       SECURITY_ATTRIBUTES *security)
{
    wchar_t path[PATH_ROOM];
    if (!machine_full_path(machine->folder, LOG_FILE, path)) {
        SetLastError(ERROR_FILENAME_EXCED_RANGE);
        return INVALID_HANDLE_VALUE;
    }
    return CreateFileW(path, access, share, security, how, FILE_ATTRIBUTE_NORMAL, NULL);
}

bool start_is_running(const SavedMachine *machine)
{
    HANDLE log = open_log(machine, GENERIC_WRITE, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE,
                          OPEN_EXISTING, NULL);
    if (log == INVALID_HANDLE_VALUE) return GetLastError() == ERROR_SHARING_VIOLATION;
    CloseHandle(log);
    return false;
}

const wchar_t *start_machine(const SavedMachine *machine, const Programs *programs, HANDLE *process)
{
    static wchar_t command[COMMAND_ROOM];
    if (machine->has_uefi && !*programs->uefi)
        return L"uefi.fd is missing. It has to be in the same folder as KodVisor.exe.";
    if (!start_make_command(machine, programs, command)) return L"The path of one of its files is too long.";

    // "Inherit" means that vm.exe gets this open file from us.
    SECURITY_ATTRIBUTES inherit = {.nLength = sizeof(inherit), .bInheritHandle = TRUE};
    HANDLE log = open_log(machine, GENERIC_WRITE, FILE_SHARE_READ, CREATE_ALWAYS, &inherit);
    if (log == INVALID_HANDLE_VALUE) {
        return GetLastError() == ERROR_SHARING_VIOLATION ? L"It's already running."
                                                         : L"Windows doesn't let us write in its folder.";
    }
    STARTUPINFOW startup = {
        .cb = sizeof(startup), .dwFlags = STARTF_USESTDHANDLES,
        .hStdOutput = log, .hStdError = log // and no keyboard: the VM's window has its own
    };
    PROCESS_INFORMATION started;
    BOOL ok = CreateProcessW(programs->vm, command, NULL, NULL, TRUE, CREATE_NO_WINDOW, NULL,
                             machine->folder, &startup, &started);
    CloseHandle(log); // vm.exe has its own now
    if (!ok) return L"Windows can't start vm.exe.";
    CloseHandle(started.hThread);
    *process = started.hProcess;
    return NULL;
}

static HWND find_window_of(DWORD process)
{
    HWND window = NULL;
    while ((window = FindWindowExW(NULL, window, FRAME_CLASS, NULL)) != NULL) { // the next one
        DWORD owner = 0;
        GetWindowThreadProcessId(window, &owner);
        if (owner == process) break;
    }
    return window;
}

// Looks for the VM that has the machine's vm.log open. We could remember the one that we started,
// but the launcher may have been closed and opened again since then. The Restart Manager is a part
// of Windows for installers, which must know who uses the files that they want to change.
static HWND find_window(const SavedMachine *machine)
{
    wchar_t path[PATH_ROOM], key[CCH_RM_SESSION_KEY + 1] = L"";
    const wchar_t *files[] = {path};
    DWORD session, reasons;
    if (!machine_full_path(machine->folder, LOG_FILE, path)
        || RmStartSession(&session, 0, key) != ERROR_SUCCESS) return NULL;
    RM_PROCESS_INFO users[8]; // other programs may be reading it
    UINT needed, count = ARRAYSIZE(users);
    HWND window = NULL;
    if (RmRegisterResources(session, 1, files, 0, NULL, 0, NULL) == ERROR_SUCCESS
        && RmGetList(session, &needed, &count, users, &reasons) == ERROR_SUCCESS) {
        for (UINT i = 0; i < count && !window; i++) window = find_window_of(users[i].Process.dwProcessId);
    }
    RmEndSession(session);
    return window;
}

bool start_show_window(const SavedMachine *machine)
{
    HWND window = find_window(machine);
    if (!window) return false;
    if (IsIconic(window)) ShowWindow(window, SW_RESTORE);
    SetForegroundWindow(window);
    return true;
}

// Goes back from the end of the text to where its last lines start.
static const wchar_t *find_last_lines(const wchar_t *text)
{
    const wchar_t *start = text + wcslen(text);
    for (int lines = 0; start > text; start--) {
        if (start[-1] == L'\n' && ++lines == LAST_LINES) break;
    }
    return start;
}

void start_explain_end(const SavedMachine *machine, DWORD code, wchar_t *text)
{
    char bytes[END_ROOM / 2];
    wchar_t printed[END_ROOM / 2 + 1] = L"";
    HANDLE log = open_log(machine, GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE, OPEN_EXISTING, NULL);
    if (log != INVALID_HANDLE_VALUE) {
        LARGE_INTEGER size = {0}, start = {0};
        GetFileSizeEx(log, &size);
        start.QuadPart = max(0, size.QuadPart - (LONGLONG)sizeof(bytes));
        DWORD count = 0;
        if (SetFilePointerEx(log, start, NULL, FILE_BEGIN)) ReadFile(log, bytes, sizeof(bytes), &count, NULL);
        CloseHandle(log);
        while (count && strchr("\r\n ", bytes[count - 1])) count--;
        // Both programs use the same one, which is UTF-8. See program.manifest.
        if (count) printed[MultiByteToWideChar(CP_ACP, 0, bytes, count, printed, END_ROOM / 2)] = 0;
    }
    if (code == CODE_MISSING_FILE || wcsstr(printed, NO_HYPERVISOR)) {
        swprintf(text, END_ROOM,
                 L"A part of Windows that KodVisor needs is off. Open \"Turn Windows features on or "
                 L"off\" from the Start menu, turn on \"Windows Hypervisor Platform\", and restart the "
                 L"PC.\n\nIf it's on already, turn on virtualization in the BIOS setup of this PC. It "
                 L"may be called VT-x, AMD-V or SVM there.");
        return;
    }
    const wchar_t *last = find_last_lines(printed);
    if (*last) swprintf(text, END_ROOM, L"%ls", last);
    else swprintf(text, END_ROOM, L"The VM ended without saying why (code 0x%lX).", code);
}
