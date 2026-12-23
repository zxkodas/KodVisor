// Tests the launcher without its window: the file of a machine, the command for vm.exe, and how
// a VM that fails is explained.
#include "../ui/picture.h"
#include "../vm/tests.h"
#include "form.h"
#include "remove.h"
#include "start.h"

#include <shellapi.h>
#include <stdlib.h>
#include <string.h>
#include <wchar.h>
#pragma comment(lib, "shell32.lib")

#define CHECK_TEXT(actual, expected) check_text(__LINE__, actual, expected)

int checks, failures;
static wchar_t home[PATH_ROOM]; // a new folder for these tests
static SavedMachine list[MACHINES_MAX];

static void check_text(int line, const wchar_t *actual, const wchar_t *expected)
{
    checks++;
    if (wcscmp(actual, expected) == 0) return;
    failures++;
    printf("FAILED  %s:%d  it is \"%ls\", expected \"%ls\"\n", __FILE__, line, actual, expected);
}

// Makes a folder for a machine. Its path goes to "folder".
static void make_folder(const wchar_t *name, wchar_t *folder)
{
    swprintf(folder, PATH_ROOM, L"%ls\\%ls", home, name);
    CHECK(CreateDirectoryW(folder, NULL), true);
}

static void write_file(const wchar_t *folder, const wchar_t *name, const char *text, size_t size)
{
    wchar_t path[PATH_ROOM];
    swprintf(path, PATH_ROOM, L"%ls\\%ls", folder, name);
    FILE *file = _wfopen(path, L"wb");
    CHECK(file != NULL, true);
    if (!file) return;
    fwrite(text, 1, size, file);
    fclose(file);
}

static void write_ini(const wchar_t *folder, const char *text)
{
    write_file(folder, MACHINE_FILE, text, strlen(text));
}

static void delete_folder(const wchar_t *folder)
{
    wchar_t path[PATH_ROOM + 1] = {0}; // this function wants two 0 at the end
    wcscpy(path, folder);
    SHFILEOPSTRUCTW delete = {.wFunc = FO_DELETE, .pFrom = path, .fFlags = FOF_NO_UI};
    SHFileOperationW(&delete);
}

static void test_reading(void)
{
    wchar_t folder[PATH_ROOM];
    SavedMachine machine;
    make_folder(L"reading", folder);
    CHECK(machine_read(folder, &machine), false); // no file yet

    // The mark of Notepad, line ends of Windows and Linux, a note, an unknown key, an "=" in the
    // name, and no line end after the last line.
    write_ini(folder, "\xEF\xBB\xBFname =  Caf\xC3\xA9 = 1 \r\n; a note\nnew key = 5\n\n"
                      "disk=a b.img\r\n\tdisk2\t=\tD:\\two.img\ncd = \nfloppy = f.img");
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem == NULL, true);
    CHECK_TEXT(machine.folder, folder);
    CHECK_TEXT(machine.name, L"Caf\xE9 = 1");
    CHECK_TEXT(machine.disks[0], L"a b.img");
    CHECK_TEXT(machine.disks[1], L"D:\\two.img");
    CHECK_TEXT(machine.cd, L"");
    CHECK_TEXT(machine.floppy, L"f.img");

    write_ini(folder, ""); // then it has the name of its folder
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem == NULL, true);
    CHECK_TEXT(machine.name, L"reading");

    write_ini(folder, "name = Caf\xE9"); // not UTF-8
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem != NULL, true);

    static const char *const memories[] = {"63", "2049", "lots", "512 MB"};
    for (int i = 0; i < ARRAYSIZE(memories); i++) {
        char text[40];
        snprintf(text, sizeof(text), "memory = %s", memories[i]);
        write_ini(folder, text);
        CHECK(machine_read(folder, &machine), true);
        CHECK(machine.problem != NULL, true);
    }
    write_ini(folder, "memory = 64");
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem == NULL, true);
    CHECK(machine.memory, 64);
    CHECK(machine.has_network, false); // it's only there if the file says so
    write_ini(folder, "network = none");
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem == NULL && !machine.has_network, true);
    write_ini(folder, "clock = noon");
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem != NULL, true);
    write_ini(folder, "firmware = coreboot");
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem != NULL, true);
    write_ini(folder, "firmware = bios");
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem == NULL && !machine.has_uefi, true);
    write_ini(folder, "network = wifi");
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem != NULL, true);

    static char big[20000];
    memset(big, 'x', sizeof(big));
    memcpy(big, "disk = ", 7);
    write_file(folder, MACHINE_FILE, big, PATH_ROOM + 7); // 1 character too many
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem != NULL, true);
    write_file(folder, MACHINE_FILE, big, PATH_ROOM + 6); // just fits
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem == NULL, true);
    CHECK(wcslen(machine.disks[0]), PATH_ROOM - 1);
    write_file(folder, MACHINE_FILE, big, sizeof(big));
    CHECK(machine_read(folder, &machine), true);
    CHECK(machine.problem != NULL, true);
}

static void test_writing(void)
{
    static const wchar_t *const names[] = {L"FreeDOS", L"a = b; #c", L"\"quoted\" 100% %PATH%",
                                           L"\x4E2D\x6587 \xF1", L"\xD83D\xDE00"};
    SavedMachine machine = {0}, read;
    make_folder(L"writing", machine.folder);
    wcscpy(machine.disks[1], L"C:\\some folder\\second.img");
    wcscpy(machine.cd, L"..\\disc.iso");
    machine.memory = 2048;
    machine.has_network = machine.has_utc_clock = machine.has_uefi = true;
    for (int i = 0; i < ARRAYSIZE(names); i++) {
        memset(machine.name, 0, sizeof(machine.name)); // memcmp also sees what is after the text
        wcscpy(machine.name, names[i]);
        CHECK(machine_write(&machine), true);
        CHECK(machine_read(machine.folder, &read), true);
        CHECK(memcmp(&read, &machine, sizeof(read)), 0);
    }
    // This would add a line of its own to the file. The old one has to stay.
    wcscpy(machine.name, L"x\ndisk = evil.img");
    CHECK(machine_write(&machine), false);
    CHECK(machine_read(machine.folder, &read), true);
    CHECK_TEXT(read.name, names[ARRAYSIZE(names) - 1]);
}

static void test_list(void)
{
    wchar_t folder[PATH_ROOM];
    make_folder(L"list-1", folder);
    write_ini(folder, "name = zebra");
    make_folder(L"list-2", folder);
    write_ini(folder, "name = Apple");
    make_folder(L"list-3", folder); // without a file, it isn't a machine
    int count = machines_list(home, list, MACHINES_MAX);
    CHECK(count, 4); // with those of the other tests
    CHECK_TEXT(list[0].name, L"Apple");
    CHECK_TEXT(list[2].name, L"zebra");
    CHECK(machines_list(home, list, 1), 1);
    CHECK(machines_list(folder, list, MACHINES_MAX), 0);
    CHECK(machines_list(L"Z:\\nothing\\here", list, MACHINES_MAX), 0);
}

// Gives the machine a vm.log from this many days ago.
static void write_log(const wchar_t *folder, int days)
{
    write_file(folder, LOG_FILE, "x", 1);
    wchar_t path[PATH_ROOM];
    machine_full_path(folder, LOG_FILE, path);
    HANDLE file = CreateFileW(path, FILE_WRITE_ATTRIBUTES, 0, NULL, OPEN_EXISTING, 0, NULL);
    ULARGE_INTEGER time;
    GetSystemTimeAsFileTime((FILETIME *)&time);
    time.QuadPart -= days * 864000000000ULL; // a day, in steps of 100 nanoseconds
    CHECK(SetFileTime(file, NULL, NULL, (FILETIME *)&time), true);
    CloseHandle(file);
}

static void test_order(void)
{
    static const struct {
        const wchar_t *name;
        int days; // since it was used, or -1 if it never was
    } machines[] = {{L"b never", -1}, {L"c old", 40}, {L"d newest", 1}, {L"a never", -1}, {L"e new", 2}};
    static const wchar_t *const expected[] = {L"d newest", L"e new", L"c old", L"a never", L"b never"};
    wchar_t top[PATH_ROOM], folder[PATH_ROOM], name[NAME_ROOM];
    make_folder(L"order", top);
    for (int i = 0; i < ARRAYSIZE(machines); i++) {
        swprintf(name, NAME_ROOM, L"order\\%ls", machines[i].name);
        make_folder(name, folder);
        write_ini(folder, "");
        if (machines[i].days >= 0) write_log(folder, machines[i].days);
    }
    CHECK(machines_list(top, list, MACHINES_MAX), ARRAYSIZE(expected));
    for (int i = 0; i < ARRAYSIZE(expected); i++) CHECK_TEXT(list[i].name, expected[i]);
}

static void check_used(SYSTEMTIME used, SYSTEMTIME today, const wchar_t *expected)
{
    SYSTEMTIME world;
    FILETIME time;
    TzSpecificLocalTimeToSystemTime(NULL, &used, &world);
    SystemTimeToFileTime(&world, &time);
    wchar_t text[USED_ROOM];
    machine_used_text(time, &today, text);
    CHECK_TEXT(text, expected);
}

static void test_used(void)
{
    // Year, month, a day of the week that nobody looks at, day, hour, minute.
    const SYSTEMTIME today = {2027, 1, 0, 3, 9, 30};
    check_used((SYSTEMTIME){2027, 1, 0, 3, 0, 1}, today, L"Used today");
    check_used((SYSTEMTIME){2027, 1, 0, 4, 12, 0}, today, L"Used today"); // the clock was wrong
    check_used((SYSTEMTIME){2027, 1, 0, 2, 23, 59}, today, L"Used yesterday"); // only some hours ago
    check_used((SYSTEMTIME){2027, 1, 0, 1, 10, 0}, today, L"Used 2 days ago");
    check_used((SYSTEMTIME){2026, 12, 0, 28, 10, 0}, today, L"Used 6 days ago");
    check_used((SYSTEMTIME){2026, 12, 0, 27, 10, 0}, today, L"Used on 27 December 2026");
    check_used((SYSTEMTIME){2027, 1, 0, 3, 10, 0}, (SYSTEMTIME){2027, 9, 0, 9, 9, 0}, L"Used on 3 January");
    wchar_t text[USED_ROOM];
    machine_used_text((FILETIME){0}, &today, text);
    CHECK_TEXT(text, L"Never started");
}

static void test_folders(void)
{
    static const struct {
        const wchar_t *name, *folder;
    } machines[] = {
        {L"My PC", L"My PC"}, {L"My PC", L"My PC 2"}, {L"my pc", L"my pc 3"}, {L"a/b\\c:*?\"<>|", L"a_b_c_______"},
        {L"dots. . ", L"dots"}, {L"..", L"PC "}, {L"con", L"PC con"}, {L"\x4E2D\xF1", L"\x4E2D\xF1"}
    };
    wchar_t top[PATH_ROOM], folder[PATH_ROOM], expected[PATH_ROOM];
    swprintf(top, PATH_ROOM, L"%ls\\new\\folders", home); // both don't exist yet
    for (int i = 0; i < ARRAYSIZE(machines); i++) {
        CHECK(machine_make_folder(top, machines[i].name, folder), true);
        swprintf(expected, PATH_ROOM, L"%ls\\%ls", top, machines[i].folder);
        CHECK_TEXT(folder, expected);
        CHECK(GetFileAttributesW(folder) != INVALID_FILE_ATTRIBUTES, true);
    }
}

static LONGLONG size_of(const wchar_t *path)
{
    WIN32_FILE_ATTRIBUTE_DATA facts;
    if (!GetFileAttributesExW(path, GetFileExInfoStandard, &facts)) return -1;
    return (LONGLONG)facts.nFileSizeHigh << 32 | facts.nFileSizeLow;
}

static void test_form(void)
{
    static Form form;
    wchar_t top[PATH_ROOM], path[PATH_ROOM];
    make_folder(L"form", top);
    write_file(top, L"disc.iso", "x", 1);

    form_open_new(&form);
    CHECK(form_check(&form), FIELD_NAME); // it's empty
    wcscpy(form.texts[FIELD_NAME], L"N\xF1");
    CHECK(form_check(&form), FIELD_COUNT); // the rest has good values
    static const struct {
        Field field;
        const wchar_t *text;
    } wrong[] = {
        {FIELD_MEMORY, L""}, {FIELD_MEMORY, L"63"}, {FIELD_MEMORY, L"99999999999999"}, {FIELD_SIZE, L"0"},
        {FIELD_SIZE, L"2097153"}, {FIELD_CD, L"disc.iso"}, {FIELD_CD, L"C:\\nothing\\here.iso"},
        {FIELD_FLOPPY, L"C:\\Windows"}
    };
    for (int i = 0; i < ARRAYSIZE(wrong); i++) {
        wchar_t good[PATH_ROOM];
        wcscpy(good, form.texts[wrong[i].field]);
        wcscpy(form.texts[wrong[i].field], wrong[i].text);
        CHECK(form_check(&form), wrong[i].field);
        CHECK(form.mistakes[wrong[i].field] != NULL, true);
        wcscpy(form.texts[wrong[i].field], good);
    }
    form.disk_kind = DISK_FILE; // then the size doesn't matter, but the file does
    wcscpy(form.texts[FIELD_SIZE], L"0");
    CHECK(form_check(&form), FIELD_DISK);
    form.disk_kind = DISK_NEW;
    wcscpy(form.texts[FIELD_SIZE], L"3");
    wcscpy(form.texts[FIELD_MEMORY], L"128");
    swprintf(form.texts[FIELD_CD], PATH_ROOM, L" \"%ls\\disc.iso\" ", top); // from "Copy as path"
    CHECK(form_check(&form), FIELD_COUNT);
    CHECK(form_save(&form, top) == NULL, true);

    SavedMachine machine;
    swprintf(path, PATH_ROOM, L"%ls\\N\xF1", top);
    CHECK(machine_read(path, &machine), true);
    CHECK_TEXT(machine.name, L"N\xF1");
    CHECK(machine.memory, 128);
    CHECK(machine.has_network, true); // a new machine has it
    CHECK_TEXT(machine.disks[0], L"disk.img");
    swprintf(path, PATH_ROOM, L"%ls\\disc.iso", top);
    CHECK_TEXT(machine.cd, path);
    machine_full_path(machine.folder, L"disk.img", path);
    CHECK(size_of(path), 3 * 1024 * 1024);

    // Another name and another new disk. The folder and the old disk stay, and so does the second
    // disk, which isn't in the form.
    wcscpy(machine.disks[1], L"D:\\second.img");
    form_open(&form, &machine);
    CHECK(form.disk_kind, DISK_FILE);
    CHECK(form.has_network, true);
    form.has_network = false;
    CHECK(form.has_utc_clock, false);
    form.has_utc_clock = true;
    CHECK(form.has_uefi, false);
    form.has_uefi = true;
    CHECK(form_check(&form), FIELD_COUNT); // "disk.img" is in the machine's folder
    wcscpy(form.texts[FIELD_NAME], L"Other");
    wcscpy(form.texts[FIELD_CD], L"");
    form.disk_kind = DISK_NEW;
    wcscpy(form.texts[FIELD_SIZE], L"1");
    CHECK(form_check(&form), FIELD_COUNT);
    CHECK(form_save(&form, top) == NULL, true);
    CHECK(size_of(path), 3 * 1024 * 1024);
    CHECK(machine_read(form.machine.folder, &machine), true);
    CHECK_TEXT(machine.name, L"Other");
    CHECK_TEXT(machine.disks[0], L"disk 2.img");
    CHECK_TEXT(machine.disks[1], L"D:\\second.img");
    CHECK_TEXT(machine.cd, L"");
    CHECK(machine.has_network, false);
    CHECK(machine.has_utc_clock, true);
    CHECK(machine.has_uefi, true);
    machine_full_path(machine.folder, L"disk 2.img", path);
    CHECK(size_of(path), 1024 * 1024);

    // What goes, and what stays.
    static wchar_t text[REMOVE_ROOM], expected[REMOVE_ROOM];
    remove_describe(&machine, text);
    swprintf(expected, REMOVE_ROOM, L"This folder goes to the recycle bin:\n%ls\n\nIt has these files:\n"
             L"disk 2.img\ndisk.img\nmachine.ini\n\nThese are somewhere else, and stay:\nD:\\second.img", machine.folder);
    CHECK_TEXT(text, expected);

    // If saving fails, nothing new stays. A name with two lines can't be in the file.
    form_open_new(&form);
    wcscpy(form.texts[FIELD_NAME], L"bad\nname");
    CHECK(form_save(&form, top) != NULL, true);
    swprintf(path, PATH_ROOM, L"%ls\\bad_name", top);
    CHECK(GetFileAttributesW(path), INVALID_FILE_ATTRIBUTES);
}

// Splits the command as vm.exe will, and compares the parts.
static void check_command(const SavedMachine *machine, const Programs *programs,
                          const wchar_t *const *expected, int count)
{
    static wchar_t command[COMMAND_ROOM];
    CHECK(start_make_command(machine, programs, command), true);
    int found = 0;
    wchar_t **parts = CommandLineToArgvW(command, &found);
    CHECK(found, count);
    for (int i = 0; i < min(found, count); i++) CHECK_TEXT(parts[i], expected[i]);
    LocalFree(parts);
}

static void test_command(void)
{
    const Programs programs = {L"C:\\My Programs\\vm.exe", L"C:\\b\\bios.bin", L"C:\\b\\vga.bin", L"C:\\b\\setup.rom",
                               L"C:\\b\\uefi.fd"};
    SavedMachine machine = {.folder = L"C:\\Users\\Some One\\100% & more\\it's ^me^"};
#define FOLDER L"C:\\Users\\Some One\\100% & more\\it's ^me^"
#define START L"C:\\My Programs\\vm.exe", L"--bios", L"C:\\b\\bios.bin", L"--screen", L"C:\\b\\vga.bin", \
              L"--pc-memory", FOLDER L"\\bios-settings.bin", L"--setup", L"C:\\b\\setup.rom", \
              L"--picture", FOLDER L"\\screen.png"
    const wchar_t *const nothing[] = {START, L"--cd", L"none"}; // an empty drive
    check_command(&machine, &programs, nothing, ARRAYSIZE(nothing));
    machine.has_uefi = true;
    const wchar_t *const uefi[] = {
        L"C:\\My Programs\\vm.exe", L"--bios", L"C:\\b\\uefi.fd", L"--screen", L"C:\\b\\vga.bin",
        L"--pc-memory", FOLDER L"\\bios-settings.bin", L"--uefi-settings", FOLDER L"\\uefi-settings.bin",
        L"--picture", FOLDER L"\\screen.png", L"--cd", L"none"
    };
    check_command(&machine, &programs, uefi, ARRAYSIZE(uefi));
    machine.has_uefi = false;

    wcscpy(machine.disks[0], L"disk one.img");
    wcscpy(machine.disks[1], L"D:\\ends\\with\\slash\\");
    wcscpy(machine.cd, L"\\\\server\\cds\\\xF1 \"odd\".iso");
    wcscpy(machine.floppy, L"..\\f.img");
    wcscpy(machine.name, L"My \"PC\" \xF1");
    machine.memory = 512;
    machine.has_network = machine.has_utc_clock = true;
    const wchar_t *const all[] = {
        START, L"--disk", FOLDER L"\\disk one.img", L"--disk", L"D:\\ends\\with\\slash\\",
        L"--memory", L"512", L"--network", L"nat", L"--clock", L"utc", L"--name", L"My \"PC\" \xF1", L"--cd", L"\\\\server\\cds\\\xF1 \"odd\".iso",
        L"--floppy", L"C:\\Users\\Some One\\100% & more\\f.img"
    };
    check_command(&machine, &programs, all, ARRAYSIZE(all));
    machine.cd[0] = 0; // the second disk is where the drive would be
    const wchar_t *const no_drive[] = {
        START, L"--disk", FOLDER L"\\disk one.img", L"--disk", L"D:\\ends\\with\\slash\\",
        L"--memory", L"512", L"--name", L"My \"PC\" \xF1", L"--floppy", L"C:\\Users\\Some One\\100% & more\\f.img"
    };
    machine.has_network = machine.has_utc_clock = false;
    check_command(&machine, &programs, no_drive, ARRAYSIZE(no_drive));

    static wchar_t command[COMMAND_ROOM];
    wmemset(machine.cd, L'x', PATH_ROOM - 1); // with the folder before it, it's too long
    CHECK(start_make_command(&machine, &programs, command), false);
}

// Runs the real vm.exe with a disk that doesn't exist. It doesn't need the BIOS for that.
static void test_start(const wchar_t *vm)
{
    Programs programs = {0};
    SavedMachine machine = {.disks = {L"missing.img"}};
    make_folder(L"start", machine.folder);
    CHECK(machine_full_path(home, vm, programs.vm), true);
    static char bios[0x40000]; // vm.exe only looks at the size, and at where the CPU starts
    memset(bios, 0xF4, sizeof(bios));
    write_file(machine.folder, L"bios.bin", bios, sizeof(bios));
    machine_full_path(machine.folder, L"bios.bin", programs.bios);
    machine_full_path(machine.folder, L"bios.bin", programs.screen);

    HANDLE process = NULL;
    CHECK(start_is_running(&machine), false);
    CHECK(start_machine(&machine, &programs, &process) == NULL, true);
    if (!process) return;
    CHECK(WaitForSingleObject(process, 20000), WAIT_OBJECT_0);
    DWORD code = 0;
    GetExitCodeProcess(process, &code);
    CloseHandle(process);
    CHECK(code, 2);
    wchar_t text[END_ROOM], expected[END_ROOM];
    start_explain_end(&machine, code, text);
    swprintf(expected, END_ROOM, L"Can't use %ls\\missing.img: can't open it", machine.folder);
    CHECK_TEXT(text, expected);

    wcscpy(programs.vm, L"C:\\nothing\\vm.exe");
    CHECK(start_machine(&machine, &programs, &process) != NULL, true);
    CHECK(start_is_running(&machine), false);
}

static void test_picture(void)
{
    static uint32_t pixels[1280 * 960];
    wchar_t path[PATH_ROOM];
    Picture picture;
    swprintf(path, PATH_ROOM, L"%ls\\picture.png", home);
    CHECK(picture_load(path, &picture), false); // it isn't there
    for (int i = 0; i < 1280 * 960; i++) pixels[i] = i % 1280 < 640 ? 0xFF0000 : 0x0000FF;
    CHECK(picture_save(path, pixels, 1280, 960, 800, 600), true);
    CHECK(picture_load(path, &picture), true);
    CHECK(picture.width, 800);
    CHECK(picture.height, 600);
    CHECK(picture.pixels[0] & 0xFFFFFF, 0xFF0000);
    CHECK(picture.pixels[799] & 0xFFFFFF, 0x0000FF);
    picture_free(&picture);
    CHECK(picture_save(path, pixels, 640, 100, 800, 600), true); // a small one stays as it is
    CHECK(picture_load(path, &picture), true);
    CHECK(picture.width, 640);
    CHECK(picture.height, 100);
    picture_free(&picture);
    write_file(home, L"picture.png", "not a picture", 13);
    CHECK(picture_load(path, &picture), false);
    CHECK(picture.pixels == NULL, true);
    int width, height;
    picture_fit(720, 400, 112, 84, &width, &height);
    CHECK(width, 112);
    CHECK(height, 62);
    picture_fit(100, 400, 112, 84, &width, &height);
    CHECK(width, 21);
    CHECK(height, 84);
}

static void test_running(void)
{
    SavedMachine machine = {0};
    wchar_t path[PATH_ROOM], text[END_ROOM];
    make_folder(L"running", machine.folder);
    CHECK(start_is_running(&machine), false); // it never ran
    machine_full_path(machine.folder, L"vm.log", path);
    // As start_machine opens it for vm.exe.
    HANDLE log = CreateFileW(path, GENERIC_WRITE, FILE_SHARE_READ, NULL, CREATE_ALWAYS, 0, NULL);
    CHECK(start_is_running(&machine), true);
    HANDLE process = NULL;
    const Programs programs = {L"C:\\vm.exe", L"C:\\b", L"C:\\s"};
    CHECK_TEXT(start_machine(&machine, &programs, &process), L"It's already running.");
    CloseHandle(log);
    CHECK(start_is_running(&machine), false);

    start_explain_end(&machine, 0xC0000005, text);
    CHECK_TEXT(text, L"The VM ended without saying why (code 0xC0000005).");
    start_explain_end(&machine, 0xC0000135, text);
    CHECK(wcsstr(text, L"Windows Hypervisor Platform") != NULL, true);
    static const char lines[] = "one\r\ntwo\r\nthree\r\nfour\r\nfive\r\n\r\n";
    write_file(machine.folder, L"vm.log", lines, sizeof(lines) - 1);
    start_explain_end(&machine, 1, text);
    CHECK_TEXT(text, L"two\r\nthree\r\nfour\r\nfive");
    static char long_line[5000];
    memset(long_line, 'x', sizeof(long_line));
    write_file(machine.folder, L"vm.log", long_line, sizeof(long_line));
    start_explain_end(&machine, 1, text); // only its end
    CHECK(wcslen(text), END_ROOM / 2);
}

int main(int argc, char **argv)
{
    if (argc != 2) return 2; // vm.exe
    wchar_t vm[PATH_ROOM], temporary[PATH_ROOM - 40];
    mbstowcs(vm, argv[1], PATH_ROOM);
    if (!GetTempPathW(ARRAYSIZE(temporary), temporary)) return 2;
    // With a space, and a letter that isn't English, because users have such folders.
    swprintf(home, PATH_ROOM, L"%lsKodVisor test\xF1 %lu", temporary, GetCurrentProcessId());
    if (!CreateDirectoryW(home, NULL)) return 2;
    wchar_t found[PATH_ROOM];
    SetEnvironmentVariableW(L"KODVISOR_HOME", home);
    CHECK(machines_find_home(found), true);
    CHECK_TEXT(found, home);

    test_reading();
    test_writing();
    test_list();
    test_order();
    test_used();
    test_folders();
    test_form();
    test_command();
    test_start(vm);
    test_running();
    test_picture();
    delete_folder(home);
    if (failures) return 1;
    printf("ok      the launcher's files and commands: %d checks\n", checks);
    return 0;
}
