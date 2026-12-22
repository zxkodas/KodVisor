#include "fields.h"
#include "../ui/theme.h"

#include <commctrl.h>
#pragma comment(lib, "comctl32.lib")

static HWND edits[FIELD_COUNT]; // Windows calls such a field an "edit control"

static COLORREF windows_color(uint32_t color) // it wants the order blue, green, red
{
    return RGB(color >> 16 & 0xFF, color >> 8 & 0xFF, color & 0xFF);
}

bool fields_create(HWND window, const Canvas *canvas)
{
    InitCommonControls();
    for (int i = 0; i < FIELD_COUNT; i++) {
        DWORD style = WS_CHILD | ES_AUTOHSCROLL | (i == FIELD_MEMORY || i == FIELD_SIZE ? ES_NUMBER : 0);
        edits[i] = CreateWindowExW(0, L"EDIT", L"", style, 0, 0, 0, 0, window,
                                   (HMENU)(INT_PTR)(FIRST_FIELD_ID + i), NULL, NULL);
        if (!edits[i]) return false;
        SendMessageW(edits[i], WM_SETFONT, (WPARAM)canvas->fonts[FONT_NORMAL], FALSE);
        SendMessageW(edits[i], EM_SETLIMITTEXT, i == FIELD_NAME ? NAME_ROOM - 1 : PATH_ROOM - 1, 0);
    }
    return true;
}

void fields_place(const Launcher *launcher, Canvas *canvas)
{
    int height = draw_lines_height(canvas, 100, L"X", FONT_NORMAL);
    for (int i = 0; i < FIELD_COUNT; i++) {
        RECT box = launcher->fields[i];
        // Under a message, they would shine through, because they're windows of their own.
        if (launcher->title || IsRectEmpty(&box)) {
            ShowWindow(edits[i], SW_HIDE);
            continue;
        }
        InflateRect(&box, -draw_scale(canvas, 10), 0);
        SetWindowPos(edits[i], NULL, box.left, (box.top + box.bottom - height) / 2, box.right - box.left,
                     height, SWP_NOZORDER | SWP_NOACTIVATE | SWP_SHOWWINDOW);
    }
}

void fields_write(const Form *form)
{
    for (int i = 0; i < FIELD_COUNT; i++) SetWindowTextW(edits[i], form->texts[i]);
}

bool fields_update(Form *form, Field field)
{
    wchar_t text[PATH_ROOM];
    GetWindowTextW(edits[field], text, PATH_ROOM);
    if (wcscmp(text, form->texts[field]) == 0) return false;
    wcscpy(form->texts[field], text);
    form->mistakes[field] = NULL;
    return true;
}

void fields_focus(HWND window, const Launcher *launcher)
{
    if (GetActiveWindow() != window) return; // the user is somewhere else. It comes back with them
    Field field = launcher->title ? FIELD_COUNT : view_field_of(launcher->focus);
    HWND target = field == FIELD_COUNT || !edits[field] ? window : edits[field];
    if (GetFocus() == target) return;
    SetFocus(target);
    if (target != window) SendMessageW(target, EM_SETSEL, 0, -1); // marks it, so typing replaces it
}

bool fields_has(HWND window)
{
    for (int i = 0; i < FIELD_COUNT; i++) {
        if (window == edits[i]) return true;
    }
    return false;
}

HBRUSH fields_color(HDC dc)
{
    static HBRUSH brush;
    if (!brush) brush = CreateSolidBrush(windows_color(THEME_PICTURE));
    SetTextColor(dc, windows_color(THEME_TEXT));
    SetBkColor(dc, windows_color(THEME_PICTURE));
    return brush;
}
