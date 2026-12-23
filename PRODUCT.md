# Product

<!-- impeccable:product-schema 1 -->

## Platform

adaptive

A native Windows desktop program. The schema has no value for that, so `adaptive` only means "not the web". There is no iOS or Android version.

## Stack

C11 with MSVC, without libraries. `ui/` draws our own pixels, and Windows draws the letters. The BIOS setup is a small program inside the guest, with its own pixels.

## Users

People who want what VirtualBox and VMware do, in a modern and comfortable form. They come back to a machine they already have, look at it, and start it.

## Product Purpose

Runs a whole PC in a window on Windows. Success: opening KodVisor and being back in the last machine takes one key.

## Positioning

A complete PC (graphics card, disks, clock, network card) written from zero in readable C, in small stages.

## Operating Context

- `KodVisor.exe` shows the machines. Each one runs in its own `vm.exe`, and goes on if the launcher closes.
- The guest's screen can be anything from 640 x 400 text to a desktop of 1280 x 1024. It's the content, and the interface is around it.
- The guest takes the mouse after a click, and Ctrl+Alt frees it.

## Capabilities and Constraints

- Each machine is a folder with `machine.ini`: name, memory, up to two disks, a CD, a floppy.
- Works now: list, new, edit, remove, start, running or off, and an explanation when a VM fails.
- Planned for 0.1.0: toolbar and status lights, a picture of the last screen, resize, full screen, pause, changing the CD, a BIOS start screen and its setup.
- Not in 0.1.0: snapshots, sound, USB, saved states. "Start" therefore turns a PC on. It doesn't continue where it was, and no text may promise that.
- Drawing is done by the CPU. The BIOS setup has a fixed low resolution and no Windows fonts.

## Brand Commitments

- The name KodVisor, and its mark: a K whose arm is one orange shape. Near-black, white and orange. `tools/make-images.ps1` draws the icon, the banner and the BIOS's logo.
- The interface uses the same colors, from `ui/theme.h`.
- Plain English in short sentences, without hype.

## Evidence on Hand

- Real screens of FreeDOS and KolibriOS in `docs/images/`. ReactOS and Windows XP also run.
- No users, reviews or measurements against other products. Nothing may suggest them.

## Product Principles

1. The last machine comes first.
2. The guest's screen is the star, and our interface steps back.
3. Every control does something now. What isn't built isn't shown.
4. When something fails, say what happened and what to do.

## Accessibility & Inclusion

Everything works with the keyboard and shows the focus. Text has a contrast of at least 4.5:1. State is never shown by color alone.
