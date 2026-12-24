// The window around the guest's screen: a toolbar above it, and a status bar below. What the
// buttons do is in window_tools.c.
#include "../ui/theme.h"
#include "window_parts.h"

#include <string.h>
#include <windowsx.h> // GET_X_LPARAM

// In pixels of a normal screen.
#define MARGIN 12
#define GAP 6
#define ICON_WIDTH 44 // of a button without a word
#define LIGHT_WIDTH 96
// In milliseconds.
#define LIGHT_TIME 150 // how long a light stays on. Without this, nobody would see a short use

static const struct {
    const wchar_t *icon, *word;
} tools[TOOL_COUNT] = {
    [TOOL_RESTART] = {ICON_RESTART, L"Restart"},
    [TOOL_PAUSE] = {ICON_PAUSE, L"Pause"},
    [TOOL_KEYS] = {ICON_KEYBOARD, L"Ctrl+Alt+Del"},
    [TOOL_SCREENSHOT] = {ICON_CAMERA, L"Screenshot"},
    [TOOL_CD] = {ICON_DISC, L"CD"},
    [TOOL_FULL] = {ICON_FULL, L"Full screen"},
    [TOOL_OFF] = {ICON_POWER, L"Turn off"},
    [TOOL_CANCEL] = {NULL, L"Cancel"},
    [TOOL_YES] = {NULL, L"Turn off"},
    [TOOL_SHUT_DOWN] = {NULL, L"Shut down"},
    [TOOL_CD_OUT] = {NULL, L"Take out"},
    [TOOL_CD_OTHER] = {NULL, L"Choose a disc"},
};

// In a narrow window, some buttons lose their words, in this order. The status bar shows the word
// of the one under the mouse.
static const int first_without_words[] = {
    TOOL_FULL, TOOL_SCREENSHOT, TOOL_KEYS, TOOL_RESTART, TOOL_PAUSE, TOOL_CD, TOOL_OFF
};

static int scale(const Window *window, int size)
{
    return draw_scale(&window->bars, size);
}

// --- Where things are ---

static const wchar_t *word_of(const Window *window, int tool)
{
    if (tool == TOOL_PAUSE && window->is_paused) return L"Continue";
    return tools[tool].word;
}

// The answer that we suggest. Shutting down is better than turning off, because nothing is lost.
static bool is_main(const Window *window, int tool)
{
    return tool == TOOL_SHUT_DOWN || (tool == TOOL_YES && !window->can_shut_down);
}

static int tool_width(Window *window, int tool, bool has_word)
{
    if (!has_word) return scale(window, ICON_WIDTH);
    int width = draw_text_width(&window->bars, word_of(window, tool), is_main(window, tool) ? FONT_MAIN : FONT_BOLD)
              + 2 * scale(window, MARGIN);
    if (tools[tool].icon) width += draw_text_width(&window->bars, tools[tool].icon, FONT_ICON) + scale(window, 9);
    return width;
}

// Adds a button. "x" is its left side, or its right side if "from_right". Its top and height are
// always the same. Returns its width.
static int place_tool(Window *window, int tool, int x, bool from_right, bool has_word)
{
    int width = tool_width(window, tool, has_word), height = scale(window, BUTTON_HEIGHT);
    int top = (scale(window, TOOLBAR_HEIGHT) - height) / 2;
    int left = from_right ? x - width : x;
    bool is_on = tool == TOOL_PAUSE && window->is_paused;
    window->tools[tool] = (Button){
        .box = {left, top, left + width, top + height},
        .icon = is_on ? ICON_PLAY : tools[tool].icon, .text = has_word ? word_of(window, tool) : NULL,
        .is_main = is_main(window, tool), .is_flat = tool < TOOL_CANCEL, .has_line = tool == TOOL_OFF,
        .is_chosen = is_on, .is_disabled = tool == TOOL_KEYS && window->is_paused // nobody would get them
    };
    return width;
}

static void place_tools(Window *window)
{
    memset(window->tools, 0, sizeof(window->tools));
    if (!size_shows_toolbar(window)) return;
    int margin = scale(window, MARGIN), gap = scale(window, GAP);
    int right = window->bars.width - margin;
    if (window->asks) { // the main answer is on the right, and Cancel on the left
        for (int i = TOOL_COUNT - 1; i >= TOOL_CANCEL; i--) {
            if (tools_is_shown(window, i)) right -= place_tool(window, i, right, true, true) + margin;
        }
        return;
    }
    bool has_word[TOOL_CANCEL];
    int needed = 2 * margin + scale(window, 24); // "Turn off" stands alone, after a gap
    for (int i = 0; i < TOOL_CANCEL; i++) {
        has_word[i] = true;
        if (tools_is_shown(window, i)) needed += tool_width(window, i, true) + gap;
    }
    for (int i = 0; i < ARRAYSIZE(first_without_words) && needed > window->bars.width; i++) {
        int tool = first_without_words[i];
        has_word[tool] = false;
        if (tools_is_shown(window, tool)) needed -= tool_width(window, tool, true) - tool_width(window, tool, false);
    }
    for (int i = 0, x = margin; i < TOOL_OFF; i++) {
        if (tools_is_shown(window, i)) x += place_tool(window, i, x, false, has_word[i]) + gap;
    }
    place_tool(window, TOOL_OFF, right, true, has_word[TOOL_OFF]);
}

void frame_redraw(Window *window)
{
    place_tools(window);
    InvalidateRect(window->frame, NULL, FALSE);
}

static int tool_at(const Window *window, int x, int y)
{
    for (int i = 0; i < TOOL_COUNT; i++) {
        if (PtInRect(&window->tools[i].box, (POINT){x, y}) && !window->tools[i].is_disabled) return i;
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

    const wchar_t *text = window->is_paused ? L"Paused"
                        : window->has_mouse ? L"Ctrl+Alt frees the mouse" : L"Click to use the mouse";
    if (*window->notice) {
        text = window->notice;
    } else if (window->hot != TOOL_NONE && !window->tools[window->hot].text) {
        text = word_of(window, window->hot); // the button has no room for its word
    } else {
        int width = draw_text_width(bars, text, FONT_NORMAL) + scale(window, 17);
        place.left = max(place.left, place.right - width);
        draw_mark(window, &place, window->has_mouse || window->is_paused);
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
        const wchar_t *text = window->asks == ASKS_CD ? window->cd_name
                            : window->can_shut_down ? L"Turning off loses unsaved work."
                                                    : L"Turn off? Unsaved work is lost.";
        draw_text(bars, place, text, FONT_NORMAL, THEME_TEXT, DT_LEFT);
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
        int top = size_shows_toolbar(window) ? toolbar : 0;
        int bottom = inside.bottom - (size_shows_status(window) ? status : 0);
        BitBlt(screen, 0, 0, inside.right, top, window->bars.dc, 0, 0, SRCCOPY);
        BitBlt(screen, 0, bottom, inside.right, inside.bottom - bottom, window->bars.dc, 0, toolbar, SRCCOPY);
        // Around the picture it's black. Windows leaves out the picture itself: WS_CLIPCHILDREN.
        PatBlt(screen, 0, top, inside.right, bottom - top, BLACKNESS);
    }
    EndPaint(window->frame, &paint);
}

// --- The keys and the mouse ---

// Only while the toolbar asks something. Otherwise the guest's screen gets the keys.
static void use_key(Window *window, WPARAM key, bool is_repeated)
{
    if (!window->asks || is_repeated) return;
    if (key == VK_ESCAPE) tools_use(window, TOOL_CANCEL);
    else if (key == VK_RETURN || key == VK_SPACE) tools_use(window, window->focus);
    else if (key == VK_TAB || key == VK_LEFT || key == VK_RIGHT) {
        bool goes_back = key == VK_LEFT || (key == VK_TAB && GetKeyState(VK_SHIFT) < 0);
        do { // to the next button that is there
            window->focus += goes_back ? -1 : 1;
            if (window->focus < TOOL_CANCEL) window->focus = TOOL_COUNT - 1;
            if (window->focus == TOOL_COUNT) window->focus = TOOL_CANCEL;
        } while (!tools_is_shown(window, window->focus));
        frame_redraw(window);
    }
}

static void use_mouse(Window *window, UINT message, int x, int y)
{
    int old_hot = window->hot, old_down = window->down;
    size_show_bars(window, y <= 0 || (window->shows_bars && y < scale(window, TOOLBAR_HEIGHT)));
    window->hot = tool_at(window, x, y);
    if (message == WM_LBUTTONDOWN) {
        window->down = window->hot;
        SetCapture(window->frame); // so we also hear when the button comes up outside the window
    } else if (message == WM_LBUTTONUP) {
        window->down = TOOL_NONE;
        ReleaseCapture();
        // As everywhere in Windows, the user can still change their mind by moving away.
        if (old_down != TOOL_NONE && old_down == window->hot) tools_use(window, old_down);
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
    if (*window->cd_name && !cd.is_there) {
        tools_lost_cd(window);
        has_changed = true;
    }
    if (*window->notice && GetTickCount64() >= window->notice_end) {
        window->notice[0] = 0;
        has_changed = true;
        if (window->is_full) size_place(window);
    }
    if (has_changed) frame_redraw(window);
}

// The user shuts Windows down anyway. It may end our program as soon as our window has answered. So
// first this waits until the VM has ended and saved its settings: then window_destroy calls us.
static void end_with_windows(Window *window)
{
    window->actions.close(window->context);
    MSG message;
    while (GetMessageW(&message, NULL, 0, 0) > 0) DispatchMessageW(&message);
    PostQuitMessage(0); // once more for the loop in run_thread, because ours took the first one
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
        size_changed(window, wparam);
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
        size_show_bars(window, false);
        frame_redraw(window);
        return 0;
    case WM_CAPTURECHANGED: // another window took the mouse
        window->down = TOOL_NONE;
        return 0;
    case WM_GETMINMAXINFO: // Windows asks how big the window may get
        size_limit(window, (MINMAXINFO *)lparam);
        return 0;
    case WM_CLOSE: // the user wants to close it. The VM ends first, and then calls us
        window->actions.close(window->context);
        return 0;
    case WM_QUERYENDSESSION: // may Windows shut down? For the guest, that would be a power cut
        // Windows shows this text, and the user can go back or shut down anyway.
        ShutdownBlockReasonCreate(handle, L"A virtual machine is running. Shut it down first, or it may lose data.");
        return FALSE;
    case WM_ENDSESSION: // what the user chose
        if (wparam) end_with_windows(window);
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
