# Lesson 16: the setup of a BIOS

When you turn on a real PC, a logo appears, and a key such as F2 opens blue or gray pages: the
**BIOS setup**. Ours is the program `setup.rom`, from the folder `setup/`. There's no system yet
when it runs: no Windows, no files, no C library. How can it do anything?

## Who starts it

SeaBIOS lets cards bring their own programs, called **option ROMs**. The graphics card has one. A
ROM starts with the bytes `55 AA` and its size, and all its bytes must add up to 0. We give ours
to SeaBIOS as a file, and it calls it just before it looks for a system on the disks. When our
program returns, SeaBIOS goes on.

## Two modes

The BIOS is from the time of 16-bit CPUs, and today's CPU still starts as one. That is **real
mode**: an address is `segment * 16 + offset`, and reaches only 1 MB. But our C compiler makes
32-bit code, which needs **protected mode**. There, an address can reach 4 GB, and a table (the
**GDT**) says what each segment is.

One bit in the register `cr0` switches between them. So `setup/entry.asm` does this:

1. It copies the program to the address for which it was linked, and saves the old stack.
2. It loads the GDT, sets the bit, and jumps into the 32-bit code. The jump matters: until then, the
   CPU still reads the instructions as 16-bit ones.
3. It calls `setup_start`, which is normal C.

The BIOS's own functions, such as "is there a key?", only work in real mode. So `bios_call`
switches back, calls the function with `int`, and switches again. That happens about 50 times per
second while the setup waits for you.

## Where the settings live

The program can't save a file. But the clock's chip has 128 bytes of memory, and a small battery
keeps both while the PC is off. That's why old PCs forgot the date *and* their settings when the
battery was empty.

`setup/order.c` writes there. SeaBIOS reads the order of the drives from two of those bytes, 0x3D
and 0x38. Each drive has half a byte: 1 is a floppy disk, 2 a hard disk and 3 a CD. In our PC, the
battery is the file of `--pc-memory` (`vm/battery.c`).

## Why it has to restart

SeaBIOS reads the order *before* it calls us. So a new order only works the next time, and "Save"
also restarts the PC. Many real setups do the same.

"Start this one time" (Esc) uses a trick. It saves the old order in other bytes, writes the new
one, leaves a mark, and restarts. At the next start, SeaBIOS has already read the new order when our
program sees the mark. So it puts the old order back, and shows nothing.

## Try it

Start a machine in KodVisor, press F2, and put the CD first. Then look at `bios-settings.bin` in
the machine's folder with a hex viewer:

```powershell
Format-Hex "$env:USERPROFILE\KodVisor\<your machine>\bios-settings.bin"
```

In the row `00000030`, the byte at 0x3D is now `13`: first 3, the CD, and then 1.
