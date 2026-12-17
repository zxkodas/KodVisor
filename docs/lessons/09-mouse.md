# Lesson 9: the mouse

KolibriOS has a mouse now. Start it, click in its window, and move.

## A mouse only counts steps

A PS/2 mouse (the round plug next to the keyboard's) doesn't know where its cursor is. It only says "I went 3 steps to the right and 2 up, and the left button is down". That's a **packet** of 3 bytes:

| Byte | What it says |
|---|---|
| 1 | The buttons, and whether each movement is negative |
| 2 | Steps to the right (negative: to the left) |
| 3 | Steps up (negative: down). Windows counts downwards, so we turn the sign around |

The guest adds up the steps and draws its own cursor. See `send_packet` in [mouse.c](../../vm/mouse.c).

A mouse with a wheel sends a 4th byte. But old guests would choke on it, so the mouse only sends it after a secret knock: the guest sets the "packets per second" to 200, then 100, then 80. A normal mouse ignores that. Ours then says "I'm a mouse with a wheel".

## The same chip as the keyboard

In 1987, the keyboard chip got a second cable, for the mouse. The guest talks to both through the same two ports:

| | Keyboard | Mouse |
|---|---|---|
| Send it a byte | write to port 0x60 | write 0xD4 to port 0x64, then the byte to 0x60 |
| Its bytes arrive | port 0x60 | port 0x60, with a mark (bit 5 of port 0x64) |
| Interrupt | IRQ 1 | IRQ 12 |

So a byte from the mouse and a key can't arrive at the same time. See `keyboard_chip_update` in [keyboard_chip.c](../../vm/keyboard_chip.c).

If the guest is slow, the steps add up in the mouse, and the next packet has a bigger movement. Nothing is lost, and nothing piles up.

## Who owns the cursor?

There are two cursors now: Windows' and the guest's. They don't agree, because the guest makes the cursor faster when the mouse moves fast. VirtualBox solves that like we do:

1. A click in the window gives the mouse to the guest. The guest doesn't see that click.
2. Windows' cursor disappears, and can't leave the window. When it comes near the border, we put it back in the middle, so the user can go on in the same direction.
3. **Ctrl+Alt**, or going to another window, gives it back. The title of the window says that.

See `use_mouse` in [window.c](../../vm/window.c).

## How the test clicks

The test can't know where the guest's cursor is. So it first moves very far to the bottom left: the guest's cursor stops in the corner. From there, 10 steps right and 10 up is the menu's button. It clicks, and the menu opens. See `click_menu` in [tests_kolibri.c](../../vm/tests_kolibri.c).
