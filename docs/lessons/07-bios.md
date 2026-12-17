# Lesson 7: starting like a real PC

Until now, our program did the hard part of starting. It put the guest in memory, wrote the tables for 64-bit mode and told the CPU where to begin. A real PC has nobody to do that. It has the **BIOS**: a program in a chip, already there when you press the power button.

We didn't write one. We use **SeaBIOS**, which other VM programs use too.

## The first instruction

A PC's CPU still starts as if it were 1978, in **16-bit mode**. Its first instruction is always at the same address, 16 bytes before the end of 4 GiB. There's only room for a jump there. `hv_start_bios` in [hypervisor.c](../../vm/hypervisor.c) puts the CPU in that state.

The BIOS is in two places, and [bios.c](../../vm/bios.c) puts it in both:

| Where | Why |
|---|---|
| At the end of 4 GiB | The CPU starts there. It's **ROM**: memory that the guest can read, but not change |
| At the end of the first 1 MiB | 16-bit programs can't reach further than that |

## How does it know what PC it's in?

On a real PC, the BIOS is made for that exact model. SeaBIOS isn't, so it has to ask. Our [settings.c](../../vm/settings.c) is a device that only exists in VMs. It works like a shelf with small files:

1. The guest writes a number to port `0x510`: "I want file 0x20."
2. It reads port `0x511` again and again, and gets one byte each time.

We put four files there: how much memory there is, "print your text to the serial port", "offer the boot menu", and "if there's no disk, wait forever".

## One instruction, many stops

To read such a file, SeaBIOS uses `rep insb`: one instruction that reads a port many times and puts every byte in memory. A normal port instruction is easy for us, because only one register changes. This one also changes memory and other registers. So we let a part of Windows do its work, in [hypervisor_emulator.c](../../vm/hypervisor_emulator.c).

## A bug we had

At first, we copied only the last 128 KiB of SeaBIOS to low memory, the usual amount. The guest crashed at address `0xDFFEF`. The copy began at `0xE0000`, so the CPU was running *just below* it, where there was nothing. SeaBIOS is bigger than 128 KiB, and normally asks a chip of the PC for the rest. We don't have that chip, so now we copy all of it.

When something crashes, compare the address with where things begin and end. It often tells you the answer.

## Try it

```powershell
.\tools\get-pc.ps1
.\build.ps1
.\build\vm.exe --bios pc\bios-256k.bin
```

The first command downloads SeaBIOS. The last one clears the terminal, as a PC does with its screen. You'll see SeaBIOS look for a floppy disk and a hard disk, and find neither. Close it with Ctrl+Alt+C.

Then look for `etc/boot-fail-wait` in [bios.c](../../vm/bios.c). It's a time in milliseconds. Change `UINT32_MAX` to `5000`, build, and run it again. What does SeaBIOS say now?

After 5 seconds, our program says that the guest crashed. It's right: SeaBIOS crashes the CPU *on purpose*, because a real PC restarts when that happens. Our VM will learn to restart in step 4.5. Change the number back afterwards.

## What comes next

A PC has a screen, not a serial port. In the next step, SeaBIOS gets its own window.
