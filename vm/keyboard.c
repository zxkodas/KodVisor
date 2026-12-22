#include "keyboard.h"

#include <windows.h>

// Some keys have no character, so terminals send a few for them: Escape, which is
// \x1b, and then a code. Linux programs know these codes since the terminals of the 1970s.
static const struct {
    WORD key;
    const char *text;
} special_keys[] = {
    {VK_UP, "\x1b[A"},
    {VK_DOWN, "\x1b[B"},
    {VK_RIGHT, "\x1b[C"},
    {VK_LEFT, "\x1b[D"},
    {VK_HOME, "\x1b[H"},
    {VK_END, "\x1b[F"},
    {VK_DELETE, "\x1b[3~"},
    {VK_PRIOR, "\x1b[5~"}, // Page Up
    {VK_NEXT, "\x1b[6~"},  // Page Down
    {VK_BACK, "\x7f"},     // Backspace. Windows says \b, but Linux expects this one
};

#define CTRL_C "\x03" // the character that Ctrl+C has always been in terminals

// Signals that the user pressed Ctrl+C. It's outside of Keyboard, and never closed,
// because Windows may call console_event at any moment.
static HANDLE ctrl_c;

// Windows calls this from a thread of its own.
static BOOL WINAPI console_event(DWORD event)
{
    if (event != CTRL_C_EVENT) return FALSE; // do the normal thing, which is to close us
    SetEvent(ctrl_c);
    return TRUE;
}

// Puts all the text in the buffer, or nothing if it doesn't fit.
static bool add_text(Keyboard *keyboard, const char *text, unsigned long length)
{
    unsigned long added = keyboard->added;
    if (length > KEYBOARD_ROOM - (added - keyboard->taken)) return false;
    for (unsigned long i = 0; i < length; i++) {
        keyboard->text[(added + i) % KEYBOARD_ROOM] = text[i];
    }
    // Last, because now the other thread can read them.
    keyboard->added = added + length;
    keyboard->pressed(keyboard->context);
    return true;
}

// Reads a file, or what another program sends.
static void read_file(Keyboard *keyboard)
{
    const HANDLE events[] = {keyboard->quit, keyboard->has_room};
    char key;
    DWORD size;
    while (ReadFile(keyboard->input, &key, 1, &size, NULL) && size == 1) {
        while (!add_text(keyboard, &key, 1)) {
            if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) return;
        }
    }
}

static void press_key(Keyboard *keyboard, const KEY_EVENT_RECORD *event)
{
    // Only the left Alt. The right one, AltGr, writes letters in some languages.
    bool ctrl = event->dwControlKeyState & (LEFT_CTRL_PRESSED | RIGHT_CTRL_PRESSED);
    bool alt = event->dwControlKeyState & LEFT_ALT_PRESSED;
    if (ctrl && alt && event->wVirtualKeyCode == 'C') {
        keyboard->close(keyboard->context);
        return;
    }
    if (ctrl && alt && event->wVirtualKeyCode == 'P') {
        keyboard->pause(keyboard->context);
        return;
    }
    // If the buffer is full, the key is lost. We can't wait until there is room: we have
    // to keep reading to notice Ctrl+Alt+C, and a stuck guest never makes room.
    for (int i = 0; i < ARRAYSIZE(special_keys); i++) {
        if (event->wVirtualKeyCode == special_keys[i].key) {
            add_text(keyboard, special_keys[i].text, (unsigned long)strlen(special_keys[i].text));
            return;
        }
    }
    char key = event->uChar.AsciiChar;
    if (key) add_text(keyboard, &key, 1); // Shift alone, for example, has no character
}

static void read_console(Keyboard *keyboard)
{
    // We read what happens to the keyboard, instead of text. Windows would only give
    // us text after Enter, and it would show it, but showing it is the guest's job.
    const HANDLE events[] = {keyboard->quit, ctrl_c, keyboard->input};
    for (;;) {
        switch (WaitForMultipleObjects(3, events, FALSE, INFINITE)) {
        case WAIT_OBJECT_0 + 1:
            add_text(keyboard, CTRL_C, 1);
            break;
        case WAIT_OBJECT_0 + 2: {
            INPUT_RECORD record;
            DWORD count;
            if (!ReadConsoleInputA(keyboard->input, &record, 1, &count)) return;
            // Skip the rest, such as releasing a key or moving the mouse.
            if (record.EventType == KEY_EVENT && record.Event.KeyEvent.bKeyDown) {
                // Windows may join several presses of one key into one event.
                for (int i = 0; i < record.Event.KeyEvent.wRepeatCount; i++) {
                    press_key(keyboard, &record.Event.KeyEvent);
                }
            }
            break;
        }
        default:
            return;
        }
    }
}

static DWORD WINAPI run_thread(void *parameter)
{
    Keyboard *keyboard = parameter;
    if (keyboard->is_console) read_console(keyboard);
    else read_file(keyboard);
    return 0;
}

bool keyboard_create(Keyboard *keyboard, void *context, void (*pressed)(void *context),
                     void (*pause)(void *context), void (*close)(void *context))
{
    *keyboard = (Keyboard){.context = context, .pressed = pressed, .pause = pause, .close = close};
    keyboard->input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    keyboard->is_console = GetConsoleMode(keyboard->input, &mode) != 0;
    if (keyboard->is_console) {
        // If the text comes from another program, Ctrl+C isn't for the guest, and closes
        // us as usual.
        if (!ctrl_c) ctrl_c = CreateEventW(NULL, FALSE, FALSE, NULL);
        if (!ctrl_c || !SetConsoleCtrlHandler(console_event, TRUE)) return false;
    }

    keyboard->has_room = CreateEventW(NULL, FALSE, FALSE, NULL);
    keyboard->quit = CreateEventW(NULL, TRUE, FALSE, NULL); // TRUE: stays on once it's set
    if (!keyboard->has_room || !keyboard->quit) return false;
    keyboard->thread = CreateThread(NULL, 0, run_thread, keyboard, 0, NULL);
    return keyboard->thread != NULL;
}

void keyboard_destroy(Keyboard *keyboard)
{
    if (keyboard->is_console) SetConsoleCtrlHandler(console_event, FALSE);
    if (keyboard->thread) {
        SetEvent(keyboard->quit);
        // ReadFile doesn't know about "quit", so it has to be cancelled. That does
        // nothing if the thread hasn't reached ReadFile yet, so try until it ends.
        while (WaitForSingleObject(keyboard->thread, 10) == WAIT_TIMEOUT) {
            CancelSynchronousIo(keyboard->thread);
        }
        CloseHandle(keyboard->thread);
    }
    if (keyboard->quit) CloseHandle(keyboard->quit);
    if (keyboard->has_room) CloseHandle(keyboard->has_room);
    *keyboard = (Keyboard){0};
}

bool keyboard_take(Keyboard *keyboard, char *key)
{
    unsigned long taken = keyboard->taken;
    if (taken == keyboard->added) return false;
    *key = keyboard->text[taken % KEYBOARD_ROOM];
    keyboard->taken = taken + 1;
    SetEvent(keyboard->has_room);
    return true;
}
