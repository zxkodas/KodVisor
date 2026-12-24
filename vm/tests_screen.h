// Helps the tests that use a VM with its window: start it, press its keys, and read the text
// on its screen.
#ifndef TESTS_SCREEN_H
#define TESTS_SCREEN_H

#include <stdbool.h>
#include <stdint.h>
#include <windows.h>

#define PATIENCE 20000 // milliseconds
#define SCREEN_WIDTH 720 // in text mode
#define SCREEN_HEIGHT 400

extern uint32_t *screen_pixels; // the last picture that was read. See screen_use_size

// Goes to another desktop, where nobody sees the windows. If the environment variable
// VM_TESTS_VISIBLE is set, it stays in the normal one, so you can watch. Then close your own VMs
// first, and don't touch the windows of the tests. Call this first. "font_path" is the
// file with the program of the graphics card. Prints what went wrong and returns false.
bool screen_prepare(const char *font_path);

// Starts a VM in that desktop. "options" is the rest of its command line.
// Use screen_end_vm afterwards.
bool screen_start_vm(const char *vm_path, const char *options, PROCESS_INFORMATION *process);

// What vm.exe prints goes to this file, if it's set before screen_start_vm. Then screen_log_has says
// whether it printed this text.
extern const char *screen_log;
bool screen_log_has(const char *expected);
const char *screen_read_log(void); // all of it, until the next call

// If the environment variable VM_MEASURE is set, prints how long this VM has run, how much CPU time it
// used, and the most memory it had. "moment" says what just happened. See tools/measure.ps1. Returns
// whether it's set, because then a test can leave out what comes afterwards.
bool screen_measure(HANDLE process, const char *moment);

// Closes its window, as the user does, and checks that the VM ends well.
void screen_end_vm(HWND window, PROCESS_INFORMATION *process);

// Waits until the guest has turned the PC off, which ends the VM. Use screen_end_vm afterwards,
// which checks that it ended well.
void screen_expect_off(HANDLE process);

// Returns the part of the VM's window with the guest's screen, or NULL if no window comes. The
// whole window is GetAncestor(window, GA_ROOT).
HWND screen_wait_for_window(void);

// The size of the pictures that we read. At first it's the one of the text mode, which
// screen_expect needs. This makes a new "screen_pixels".
bool screen_use_size(int width, int height);

// Reads the window's picture into "screen_pixels".
void screen_read(HWND window);

// The CPU time that a process used, in milliseconds.
uint64_t screen_time_used(HANDLE process);

// Checks that the VM rests: at most 600 ms of CPU time in 3 seconds. A big system is still busy
// for a while after its desktop comes, so this tries again for up to 90 seconds.
void screen_check_rest(HANDLE process);

// Waits until this text is on the screen. Returns false if it doesn't come.
bool screen_expect(HWND window, const char *expected);

// What Windows does when a key goes down or comes up. "number" is its scan code.
void fake_key(HWND window, WPARAM key, uint32_t number, bool is_extended, bool is_down);

// What Windows does when the mouse moves or a button changes. "x" and "y" are a place in the
// window. "buttons" are those that are down now: MK_LBUTTON and so on.
void fake_mouse(HWND window, UINT message, int x, int y, WPARAM buttons);

// Presses the keys for this text, on an American keyboard.
void fake_text(HWND window, const char *text);

// Starts a program in Windows or ReactOS: opens its window "Run", and types this there.
void fake_run(HWND window, const char *command);

#endif
