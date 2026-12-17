#include "keyboard.h"

#include <windows.h>

#define NO_KEY -1

// Waits for the next key. Returns false when there won't be any more.
static bool read_key(Keyboard *keyboard, char *key)
{
    if (!keyboard->is_console) {
        DWORD size;
        return ReadFile(keyboard->input, key, 1, &size, NULL) && size == 1;
    }

    // We read what happens to the keyboard, instead of text. Windows would only give
    // us text after Enter, and it would show it, but showing it is the guest's job.
    // Windows still handles Ctrl+C: it closes our program, even if the guest is stuck.
    const HANDLE events[] = {keyboard->quit, keyboard->input};
    while (WaitForMultipleObjects(2, events, FALSE, INFINITE) == WAIT_OBJECT_0 + 1) {
        INPUT_RECORD record;
        DWORD count;
        if (!ReadConsoleInputA(keyboard->input, &record, 1, &count)) return false;
        // Skip the rest: releasing a key, moving the mouse, and keys without a
        // character, such as the arrows.
        if (record.EventType != KEY_EVENT || !record.Event.KeyEvent.bKeyDown) continue;
        *key = record.Event.KeyEvent.uChar.AsciiChar;
        if (*key) return true;
    }
    return false;
}

static DWORD WINAPI run_thread(void *parameter)
{
    Keyboard *keyboard = parameter;
    const HANDLE events[] = {keyboard->quit, keyboard->taken};
    char key;
    while (read_key(keyboard, &key)) {
        // Two threads use "key". "Interlocked" functions do their work in one step,
        // so the other thread never sees it half done.
        InterlockedExchange(&keyboard->key, (unsigned char)key);
        keyboard->pressed(keyboard->context);
        // Wait until the guest is ready for another one, so we never lose keys.
        if (WaitForMultipleObjects(2, events, FALSE, INFINITE) != WAIT_OBJECT_0 + 1) break;
    }
    return 0;
}

bool keyboard_create(Keyboard *keyboard, void *context, void (*pressed)(void *context))
{
    *keyboard = (Keyboard){.context = context, .pressed = pressed, .key = NO_KEY};
    keyboard->input = GetStdHandle(STD_INPUT_HANDLE);
    DWORD mode;
    keyboard->is_console = GetConsoleMode(keyboard->input, &mode) != 0;

    keyboard->taken = CreateEventW(NULL, FALSE, FALSE, NULL);
    keyboard->quit = CreateEventW(NULL, TRUE, FALSE, NULL); // TRUE: stays on once it's set
    if (!keyboard->taken || !keyboard->quit) return false;
    keyboard->thread = CreateThread(NULL, 0, run_thread, keyboard, 0, NULL);
    return keyboard->thread != NULL;
}

void keyboard_destroy(Keyboard *keyboard)
{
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
    if (keyboard->taken) CloseHandle(keyboard->taken);
    *keyboard = (Keyboard){0};
}

bool keyboard_take(Keyboard *keyboard, char *key)
{
    long value = InterlockedExchange(&keyboard->key, NO_KEY);
    if (value == NO_KEY) return false;
    *key = (char)value;
    SetEvent(keyboard->taken);
    return true;
}
