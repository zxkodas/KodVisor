// What the buttons of the window's toolbar do. They only say what the user wants, and the VM's own
// thread does it.
#include "window_parts.h"

#include <initguid.h> // so the next one also brings the number of the Pictures folder
#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>
#include <commdlg.h> // the window where the user chooses a file
#include <stdio.h>
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")
#pragma comment(lib, "comdlg32.lib")

#define NOTICE_TIME 5000 // milliseconds
#define PATH_ROOM 1024

void tools_notice(Window *window, const wchar_t *text)
{
    wcsncpy_s(window->notice, ARRAYSIZE(window->notice), text, _TRUNCATE);
    window->notice_end = GetTickCount64() + NOTICE_TIME;
    if (window->is_full) size_place(window); // the status bar appears
}

// Finds a name for a new file in the folder. Two screenshots in the same second get other names.
static bool find_free_name(const wchar_t *folder, wchar_t *path, size_t room, const wchar_t **name)
{
    SYSTEMTIME now;
    GetLocalTime(&now);
    for (int i = 1; i < 100; i++) {
        wchar_t number[8] = L"";
        if (i > 1) swprintf(number, ARRAYSIZE(number), L" (%d)", i);
        if (swprintf(path, room, L"%ls\\KodVisor %04d-%02d-%02d %02d.%02d.%02d%ls.png", folder, now.wYear,
                     now.wMonth, now.wDay, now.wHour, now.wMinute, now.wSecond, number) < 0) return false;
        *name = path + wcslen(folder) + 1;
        if (GetFileAttributesW(path) == INVALID_FILE_ATTRIBUTES) return true;
    }
    return false;
}

static void take_screenshot(Window *window)
{
    wchar_t path[1024], text[ARRAYSIZE(window->notice)];
    const wchar_t *name;
    PWSTR pictures = NULL; // Windows makes this text, and we give it back
    const wchar_t *folder = window->screenshots;
    if (!folder && SUCCEEDED(SHGetKnownFolderPath(&FOLDERID_Pictures, 0, NULL, &pictures))) folder = pictures;
    const VgaPicture *picture = &window->picture;
    if (folder && find_free_name(folder, path, ARRAYSIZE(path), &name)
        && picture_save(path, picture->pixels, picture->width, picture->height, 0, 0)) {
        _snwprintf_s(text, ARRAYSIZE(text), _TRUNCATE, L"Saved in Pictures: %ls", name);
        tools_notice(window, text);
    } else {
        tools_notice(window, L"Can't save in Pictures");
    }
    CoTaskMemFree(pictures);
}

// --- Questions ---

bool tools_is_shown(const Window *window, int tool)
{
    switch (tool) {
    case TOOL_CD: return !window->asks && window->has_cd_drive;
    case TOOL_CANCEL: return window->asks != ASKS_NOTHING;
    case TOOL_YES: return window->asks == ASKS_OFF;
    case TOOL_SHUT_DOWN: return window->asks == ASKS_OFF && window->can_shut_down;
    case TOOL_CD_OUT: case TOOL_CD_OTHER: return window->asks == ASKS_CD;
    default: return !window->asks;
    }
}

static void ask(Window *window, Question question)
{
    window->asks = question;
    window->focus = TOOL_CANCEL; // so a hasty Enter does nothing
    window->hot = TOOL_NONE;
    SetFocus(window->frame); // the keys answer the question now, and the guest doesn't get them
}

void tools_close_question(Window *window)
{
    if (!window->asks) return;
    window->asks = ASKS_NOTHING;
    window->hot = window->focus = TOOL_NONE;
    SetFocus(window->handle);
    size_show_bars(window, false);
    size_place(window); // in full screen, the bars go away
}

// --- The CD ---

// The name of the file is enough for the user to know which disc it is.
static void set_cd_name(Window *window, const wchar_t *path)
{
    const wchar_t *name = path;
    for (; *path; path++) {
        if (*path == L'\\' || *path == L'/') name = path + 1;
    }
    wcsncpy_s(window->cd_name, ARRAYSIZE(window->cd_name), name, _TRUNCATE);
}

void tools_prepare(Window *window)
{
    wchar_t path[PATH_ROOM];
    if (window->cd_file && MultiByteToWideChar(CP_ACP, 0, window->cd_file, -1, path, PATH_ROOM)) set_cd_name(window, path);
}

static void take_out_cd(Window *window)
{
    window->actions.change_cd(window->context, NULL);
    window->cd_name[0] = 0;
    tools_notice(window, L"The CD drive is empty");
}

void tools_lost_cd(Window *window)
{
    take_out_cd(window); // the drive is empty already, and this closes the file
    if (window->asks == ASKS_CD) tools_close_question(window);
}

static void choose_cd(Window *window)
{
    wchar_t path[PATH_ROOM] = L"", text[ARRAYSIZE(window->notice)];
    char narrow[PATH_ROOM * 3]; // a character can take 3 bytes in UTF-8
    OPENFILENAMEW question = {
        .lStructSize = sizeof(question), .hwndOwner = window->frame, .lpstrFile = path, .nMaxFile = PATH_ROOM,
        .lpstrTitle = L"Choose a disc", .lpstrFilter = L"CD images (*.iso)\0*.iso\0All files\0*.*\0",
        .Flags = OFN_FILEMUSTEXIST | OFN_HIDEREADONLY | OFN_NOCHANGEDIR
    };
    // Windows runs the messages of our window meanwhile, so the guest's screen goes on.
    if (!GetOpenFileNameW(&question)) return; // the user changed their mind
    if (!WideCharToMultiByte(CP_ACP, 0, path, -1, narrow, sizeof(narrow), NULL, NULL)) return;
    const char *problem = window->actions.change_cd(window->context, narrow);
    if (problem) {
        _snwprintf_s(text, ARRAYSIZE(text), _TRUNCATE, L"Can't use it: %hs", problem);
    } else {
        set_cd_name(window, path);
        _snwprintf_s(text, ARRAYSIZE(text), _TRUNCATE, L"In the CD drive: %ls", window->cd_name);
    }
    tools_notice(window, text);
}

// --- The rest ---

static void set_pause(Window *window, bool paused)
{
    if (paused) { // the guest must not think that they're down all the time
        input_release_keys(window);
        input_free_mouse(window);
    }
    window->is_paused = paused;
    window->actions.pause(window->context, paused);
    if (window->is_full) size_place(window); // the status bar says it
}

void tools_use(Window *window, int tool)
{
    switch (tool) {
    case TOOL_RESTART:
        window->is_paused = false;
        window->actions.restart(window->context);
        break;
    case TOOL_PAUSE: set_pause(window, !window->is_paused); break;
    case TOOL_KEYS: input_press_ctrl_alt_del(window); break;
    case TOOL_SCREENSHOT: take_screenshot(window); break;
    case TOOL_CD:
        if (*window->cd_name) ask(window, ASKS_CD);
        else choose_cd(window);
        break;
    case TOOL_FULL: size_toggle_full(window); break;
    case TOOL_OFF:
        window->can_shut_down = window->actions.hears_power_button(window->context);
        ask(window, ASKS_OFF);
        break;
    case TOOL_CANCEL: tools_close_question(window); break;
    case TOOL_YES:
        tools_close_question(window);
        window->actions.close(window->context);
        break;
    case TOOL_SHUT_DOWN:
        tools_close_question(window);
        window->is_paused = false;
        window->actions.press_power_button(window->context);
        tools_notice(window, L"The system was asked to shut down");
        break;
    case TOOL_CD_OUT:
        tools_close_question(window);
        take_out_cd(window);
        break;
    case TOOL_CD_OTHER:
        tools_close_question(window);
        choose_cd(window);
        break;
    }
    frame_redraw(window);
}
