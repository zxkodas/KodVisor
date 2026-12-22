// The window around the guest's screen: a toolbar above it, and a status bar below. The buttons
// only say what the user wants. The VM's own thread does it.
#include "../ui/theme.h"
#include "window_parts.h"

#include <initguid.h> // so the next one also brings the number of the Pictures folder
#include <knownfolders.h>
#include <objbase.h>
#include <shlobj.h>
#include <stdio.h>
#include <string.h>
#include <windowsx.h> // GET_X_LPARAM
#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

#define MAX_SIZE 10000 // more than any picture
// In pixels of a normal screen.
#define SMALLEST_WIDTH 440 // room for the question
#define MARGIN 12
#define GAP 6
#define ICON_WIDTH 44 // of a button without a word
#define LIGHT_WIDTH 96
// In milliseconds.
#define LIGHT_TIME 150 // how long a light stays on. Without this, nobody would see a short use
#define NOTICE_TIME 5000

static const struct {
    const wchar_t *icon, *word;
} tools[TOOL_COUNT] = {
    [TOOL_RESTART] = {ICON_RESTART, L"Restart"},
    [TOOL_KEYS] = {ICON_KEYBOARD, L"Ctrl+Alt+Del"},
    [TOOL_SCREENSHOT] = {ICON_CAMERA, L"Screenshot"},
    [TOOL_OFF] = {ICON_POWER, L"Turn off"},
    [TOOL_CANCEL] = {NULL, L"Cancel"},
    [TOOL_YES] = {NULL, L"Turn off"},
};

static int scale(const Window *window, int size)
{
    return draw_scale(&window->bars, size);
}

SIZE frame_size(const Window *window)
{
    return (SIZE){max(window->picture.width, scale(window, SMALLEST_WIDTH)),
                  window->picture.height + scale(window, TOOLBAR_HEIGHT) + scale(window, STATUS_HEIGHT)};
}

// --- Where things are ---

static int tool_width(Window *window, int tool)
{
    if (tools[tool].icon && !window->has_words) return scale(window, ICON_WIDTH);
    int width = draw_text_width(&window->bars, tools[tool].word, tool == TOOL_YES ? FONT_MAIN : FONT_BOLD)
              + 2 * scale(window, MARGIN);
    if (tools[tool].icon) width += draw_text_width(&window->bars, tools[tool].icon, FONT_ICON) + scale(window, 9);
    return width;
}

// Adds a button at "x". Its top and height are always the same. Returns its width.
static int place_tool(Window *window, int tool, int x)
{
    int width = tool_width(window, tool), height = scale(window, BUTTON_HEIGHT);
    int top = (scale(window, TOOLBAR_HEIGHT) - height) / 2;
    window->tools[tool] = (Button){
        .box = {x, top, x + width, top + height}, .icon = tools[tool].icon,
        .text = tools[tool].icon && !window->has_words ? NULL : tools[tool].word,
        .is_main = tool == TOOL_YES, .is_flat = tool < TOOL_CANCEL, .has_line = tool == TOOL_OFF
    };
    return width;
}

static void place_tools(Window *window)
{
    memset(window->tools, 0, sizeof(window->tools));
    int margin = scale(window, MARGIN), gap = scale(window, GAP);
    int right = window->bars.width - margin;
    if (window->asks) {
        right -= tool_width(window, TOOL_YES);
        place_tool(window, TOOL_YES, right);
        right -= scale(window, MARGIN) + tool_width(window, TOOL_CANCEL);
        place_tool(window, TOOL_CANCEL, right);
        return;
    }
    window->has_words = true;
    int needed = 2 * margin + scale(window, 24); // "Turn off" stands alone, after a gap
    for (int i = 0; i < TOOL_CANCEL; i++) needed += tool_width(window, i) + gap;
    window->has_words = needed <= window->bars.width;
    for (int i = 0, x = margin; i < TOOL_OFF; i++) x += place_tool(window, i, x) + gap;
    place_tool(window, TOOL_OFF, right - tool_width(window, TOOL_OFF));
}

void frame_place(Window *window)
{
    RECT inside;
    GetClientRect(window->frame, &inside);
    int toolbar = scale(window, TOOLBAR_HEIGHT);
    if (!inside.right || !draw_resize(&window->bars, inside.right, toolbar + scale(window, STATUS_HEIGHT))) return;
    // A narrow picture is in the middle.
    MoveWindow(window->handle, (inside.right - window->picture.width) / 2, toolbar,
               window->picture.width, window->picture.height, TRUE);
    frame_redraw(window);
}

void frame_redraw(Window *window)
{
    place_tools(window);
    InvalidateRect(window->frame, NULL, FALSE);
}

static int tool_at(const Window *window, int x, int y)
{
    for (int i = 0; i < TOOL_COUNT; i++) {
        if (PtInRect(&window->tools[i].box, (POINT){x, y})) return i;
    }
    return TOOL_NONE;
}

// --- Drawing ---

// A filled mark means that it's active. The words say the same.
static void draw_mark(Window *window, RECT *place, bool is_on)
{
    int size = scale(window, 10), top = (place->top + place->bottom - size) / 2 + scale(window, 1);
    RECT mark = {place->left, top, place->left + size, top + size};
    if (is_on) draw_box(&window->bars, mark, size / 2, THEME_MAIN);
    else draw_ring(&window->bars, mark, size / 2, scale(window, 2), THEME_QUIET);
    place->left += size + scale(window, 7);
}

static void draw_light(Window *window, RECT *place, const Light *light, bool is_on, const wchar_t *const *words)
{
    RECT part = *place;
    part.right = part.left + scale(window, LIGHT_WIDTH);
    place->left = part.right;
    draw_mark(window, &part, is_on);
    draw_text(&window->bars, part, words[!light->is_there ? 0 : is_on ? 2 : 1], FONT_NORMAL, THEME_QUIET, DT_LEFT);
}

static void draw_status(Window *window)
{
    static const wchar_t *const disk_words[] = {L"No disk", L"Disk idle", L"Disk busy"};
    static const wchar_t *const cd_words[] = {L"No CD", L"CD idle", L"CD busy"};
    Canvas *bars = &window->bars;
    int margin = scale(window, 18);
    RECT place = {margin, scale(window, TOOLBAR_HEIGHT), bars->width - margin, bars->height};
    draw_light(window, &place, &window->disk.light, window->disk.is_on, disk_words);
    draw_light(window, &place, &window->cd.light, window->cd.is_on, cd_words);

    const wchar_t *text = window->has_mouse ? L"Ctrl+Alt frees the mouse" : L"Click to use the mouse";
    if (*window->notice) {
        text = window->notice;
    } else if (window->hot != TOOL_NONE && !window->tools[window->hot].text) {
        text = tools[window->hot].word; // the button has no room for its word
    } else {
        int width = draw_text_width(bars, text, FONT_NORMAL) + scale(window, 17);
        place.left = max(place.left, place.right - width);
        draw_mark(window, &place, window->has_mouse);
    }
    draw_text(bars, place, text, FONT_NORMAL, THEME_TEXT, DT_RIGHT);
}

static void draw_bars(Window *window)
{
    Canvas *bars = &window->bars;
    draw_box(bars, (RECT){0, 0, bars->width, bars->height}, 0, THEME_PANEL);
    if (window->asks) {
        RECT place = {scale(window, MARGIN), 0, window->tools[TOOL_CANCEL].box.left - scale(window, MARGIN),
                      scale(window, TOOLBAR_HEIGHT)};
        draw_text(bars, place, L"Turn off? Unsaved work is lost.", FONT_NORMAL, THEME_TEXT, DT_LEFT);
    }
    for (int i = 0; i < TOOL_COUNT; i++) {
        if (IsRectEmpty(&window->tools[i].box)) continue;
        bool is_hot = window->hot == i;
        button_draw(bars, &window->tools[i], (ButtonState){
            .is_hot = is_hot, .is_down = is_hot && window->down == i,
            .is_focused = window->asks && window->focus == i
        });
    }
    draw_status(window);
}

static void paint(Window *window)
{
    PAINTSTRUCT paint;
    HDC screen = BeginPaint(window->frame, &paint);
    if (window->bars.bitmap) {
        RECT inside;
        GetClientRect(window->frame, &inside);
        int toolbar = scale(window, TOOLBAR_HEIGHT), status = window->bars.height - toolbar;
        draw_bars(window);
        BitBlt(screen, 0, 0, inside.right, toolbar, window->bars.dc, 0, 0, SRCCOPY);
        BitBlt(screen, 0, inside.bottom - status, inside.right, status, window->bars.dc, 0, toolbar, SRCCOPY);
        // Beside a narrow picture it's black. Windows leaves out the picture itself: WS_CLIPCHILDREN.
        PatBlt(screen, 0, toolbar, inside.right, inside.bottom - status - toolbar, BLACKNESS);
    }
    EndPaint(window->frame, &paint);
}

// --- What the buttons do ---

static void show_notice(Window *window, const wchar_t *text)
{
    wcsncpy_s(window->notice, ARRAYSIZE(window->notice), text, _TRUNCATE);
    window->notice_end = GetTickCount64() + NOTICE_TIME;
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
        show_notice(window, text);
    } else {
        show_notice(window, L"Can't save in Pictures");
    }
    CoTaskMemFree(pictures);
}

static void ask(Window *window)
{
    window->asks = true;
    window->focus = TOOL_CANCEL; // so a hasty Enter does nothing
    window->hot = TOOL_NONE;
    SetFocus(window->frame); // the keys answer the question now, and the guest doesn't get them
}

void frame_close_question(Window *window)
{
    if (!window->asks) return;
    window->asks = false;
    window->hot = window->focus = TOOL_NONE;
    SetFocus(window->handle);
    frame_redraw(window);
}

static void use_tool(Window *window, int tool)
{
    switch (tool) {
    case TOOL_RESTART: window->actions.restart(window->context); break;
    case TOOL_KEYS: input_press_ctrl_alt_del(window); break;
    case TOOL_SCREENSHOT: take_screenshot(window); break;
    case TOOL_OFF: ask(window); break;
    case TOOL_CANCEL: frame_close_question(window); break;
    case TOOL_YES:
        frame_close_question(window);
        window->actions.close(window->context);
        break;
    }
    frame_redraw(window);
}

// Only while the toolbar asks something. Otherwise the guest's screen gets the keys.
static void use_key(Window *window, WPARAM key, bool is_repeated)
{
    if (!window->asks || is_repeated) return;
    if (key == VK_ESCAPE) use_tool(window, TOOL_CANCEL);
    else if (key == VK_RETURN || key == VK_SPACE) use_tool(window, window->focus);
    else if (key == VK_TAB || key == VK_LEFT || key == VK_RIGHT) {
        window->focus = window->focus == TOOL_YES ? TOOL_CANCEL : TOOL_YES;
        frame_redraw(window);
    }
}

static void use_mouse(Window *window, UINT message, int x, int y)
{
    int old_hot = window->hot, old_down = window->down;
    window->hot = tool_at(window, x, y);
    if (message == WM_LBUTTONDOWN) {
        window->down = window->hot;
        SetCapture(window->frame); // so we also hear when the button comes up outside the window
    } else if (message == WM_LBUTTONUP) {
        window->down = TOOL_NONE;
        ReleaseCapture();
        // As everywhere in Windows, the user can still change their mind by moving away.
        if (old_down != TOOL_NONE && old_down == window->hot) use_tool(window, old_down);
    } else {
        TRACKMOUSEEVENT leave = {.cbSize = sizeof(leave), .dwFlags = TME_LEAVE, .hwndTrack = window->frame};
        TrackMouseEvent(&leave); // asks for WM_MOUSELEAVE
    }
    if (window->hot != old_hot || window->down != old_down) frame_redraw(window);
}

// --- The lights ---

// Returns true if the light has to be drawn again.
static bool update_light(Light *old, const Light *new, uint64_t *used_at, bool *is_on)
{
    uint64_t now = GetTickCount64();
    bool has_changed = old->is_there != new->is_there;
    if (old->uses != new->uses) *used_at = now;
    *old = *new;
    bool should_be_on = new->is_there && *used_at && now - *used_at < LIGHT_TIME;
    has_changed = has_changed || should_be_on != *is_on;
    *is_on = should_be_on;
    return has_changed;
}

static void update_status(Window *window)
{
    if (IsIconic(window->frame)) return;
    Light disk = {0}, cd = {0};
    window->actions.look(window->context, &disk, &cd);
    bool has_changed = update_light(&window->disk.light, &disk, &window->disk.used_at, &window->disk.is_on);
    has_changed |= update_light(&window->cd.light, &cd, &window->cd.used_at, &window->cd.is_on);
    if (*window->notice && GetTickCount64() >= window->notice_end) {
        window->notice[0] = 0;
        has_changed = true;
    }
    if (has_changed) frame_redraw(window);
}

// Windows calls this for everything that happens to the window, except to the guest's screen.
LRESULT CALLBACK frame_handle_message(HWND handle, UINT message, WPARAM wparam, LPARAM lparam)
{
    Window *window = (Window *)GetWindowLongPtrW(handle, GWLP_USERDATA);
    if (!window) return DefWindowProcW(handle, message, wparam, lparam);
    switch (message) {
    case WM_TIMER:
        window_update(window);
        update_status(window);
        return 0;
    case WM_PAINT:
        paint(window);
        return 0;
    case WM_ERASEBKGND: // we paint everything, so an empty background would only flicker
        return 1;
    case WM_SIZE:
        if (wparam != SIZE_MINIMIZED) frame_place(window);
        return 0;
    case WM_SETFOCUS: // the user comes to this window. The keys are for the guest
        if (!window->asks) SetFocus(window->handle);
        return 0;
    case WM_KEYDOWN:
        use_key(window, wparam, (lparam & 1 << 30) != 0); // bit 30: it was down before
        return 0;
    case WM_MOUSEMOVE: case WM_LBUTTONDOWN: case WM_LBUTTONUP:
        use_mouse(window, message, GET_X_LPARAM(lparam), GET_Y_LPARAM(lparam));
        return 0;
    case WM_MOUSELEAVE:
        window->hot = TOOL_NONE;
        frame_redraw(window);
        return 0;
    case WM_CAPTURECHANGED: // another window took the mouse
        window->down = TOOL_NONE;
        return 0;
    case WM_GETMINMAXINFO: // Windows asks how big the window may get
        // Normally not bigger than the screen, and then a big picture would be cut. Now a part of
        // it is outside the screen, and the user can move the window to see it.
        ((MINMAXINFO *)lparam)->ptMaxTrackSize = (POINT){MAX_SIZE, MAX_SIZE};
        return 0;
    case WM_CLOSE: // the user wants to close it. The VM ends first, and then calls us
        window->actions.close(window->context);
        return 0;
    case MESSAGE_END:
        DestroyWindow(handle);
        return 0;
    case WM_DESTROY:
        PostQuitMessage(0); // ends the loop in run_thread
        return 0;
    default:
        return DefWindowProcW(handle, message, wparam, lparam); // Windows does the normal thing
    }
}
