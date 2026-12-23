# Lesson 2: borrowing the real CPU

In lesson 1, our C code imitated every instruction. Now the real CPU runs the guest's instructions at full speed, and our code only helps when the guest needs something. A program that does this is a **hypervisor**. VirtualBox is one too.

The **guest** is the system inside the VM: KodasOS. The **host** is Windows and our program.

## The loop

Compare it with the fetch, decode, execute loop of the LC-3. It's `machine_run` in [machine.c](../../vm/machine.c):

1. **Run** the guest. It may run millions of instructions, and we don't see any of them.
2. **It stops**, for one of these reasons:

| Why it stops | What we do |
|---|---|
| It talks to a device | Act like that device |
| It has nothing to do (`hlt`) | Sleep until something happens |
| A tick or a key is due | Interrupt the guest |
| It did something impossible | Say where it crashed |

3. **Go back** to 1.

## Devices are just C code

A guest talks to devices through **ports**, which are numbered like memory. To print an "A", KodasOS writes 65 to port `0x3F8`. The CPU stops, our loop finds who owns that port, and [serial.c](../../vm/serial.c) prints the letter. The guest can't tell that there is no real chip.

## Interrupts

How does KodasOS notice a key while it's busy? It could ask "any key?" all the time, but that wastes the CPU. Instead, the device **interrupts**. Here is the whole trip of one key:

1. The keyboard's thread gets the key and stops the guest ([keyboard.c](../../vm/keyboard.c)).
2. The serial port keeps the key and calls the PIC on line 4.
3. The PIC checks that nothing more important is going on ([pic.c](../../vm/pic.c)).
4. The CPU drops what it was doing and looks in a table, the IDT, for the function to run ([interrupts.c](../../kodasos/interrupts.c)).
5. That function saves the registers, so the interrupted code never notices ([entry.asm](../../kodasos/entry.asm)).
6. `key_arrived` reads the key from the port and stores it ([terminal.c](../../kodasos/terminal.c)).

The timer makes the same trip 100 times per second, on line 0. That is how KodasOS knows the time.

## A trap: the missed wake-up

This looks correct, but it has a bug:

```c
while (key_count == 0) {
    sleep();
}
```

A key can arrive after the check and before the sleep. Then the guest sleeps although there is a key to read. The fix is to disable interrupts, check, and then enable them and sleep in one go. Look for it in `read_key`.

Bugs like this depend on exact timing, so they can hide for months. They are the hard part of writing an OS.

## A trap of our own: two ticks at once

FreeDOS sometimes froze when it restarted the PC, and for days nobody knew why. Its program FDAPM waits like this, here written as C:

```c
end = ticks + 18; // about one second
while (ticks != end) { }
```

`!=` is the problem. When Windows was busy, our VM was late, and gave the guest two ticks with nothing in between. So `ticks` jumped from 17 to 19, and FDAPM waited for a number that was already gone. On a real PC that can't happen, so the mistake was ours: a VM must also copy the *rhythm* of a real PC. Now `pit_hold_ticks` in [pit.c](../../vm/pit.c) leaves some time after each tick.

## Try it

```powershell
.\build.ps1
.\build\vm.exe .\build\kodasos.bin
```

Then add your own command. In [kernel.c](../../kodasos/kernel.c), find the line with `"time"` in `run_command`, and add this above it:

```c
} else if (after_word(line, "hello")) {
    print("Hello yourself!\n");
```

Build, run and type `hello`. What happens if you type `hello you`? Guess first, then look at `after_word` to see why.

## What comes next

KodasOS only needs three devices, and we know exactly how it uses them. In stage 3 the guest is Linux, which expects more hardware and checks it carefully.
