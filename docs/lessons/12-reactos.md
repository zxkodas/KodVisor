# Lesson 12: ReactOS

ReactOS is a free system that works like Windows XP. It installs from its CD onto our hard disk, and then shows its desktop. `tools\get-pc.ps1` downloads the CD (version 0.4.15, 117 MB) and unpacks `pc\reactos.iso`.

## Installing it

```
build\vm.exe --new-disk pc\reactos.img 2000
build\vm.exe --disk pc\reactos.img --cd pc\reactos.iso --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

The empty disk can't start, so SeaBIOS starts the CD. The first part of the setup has blue text screens: press Enter on each one. It makes a partition on the whole disk, formats it with FAT, installs the boot loader and copies the files (about 5 minutes). Then the PC restarts by itself, and the second part has windows: press Enter or Alt+N (Next) on each page. The administrator password can stay empty. After another restart comes the desktop. From then on, start it without the CD:

```
build\vm.exe --disk pc\reactos.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

## How we found what was missing

The CD's ReactOS writes a **debug log** to the first serial port, and our VM shows it in the terminal. When something goes wrong, ReactOS stops in its own **debugger**, `kdb:>`. It reads commands from the serial port too: `bt` shows where it stopped, and `disasm` shows the instructions there. Four things were missing.

1. **Memory.** Setup needs more than 64 MiB, so every guest that starts with a BIOS gets 256 MiB now ([main.c](../../vm/main.c)).
2. **The RTC's periodic interrupt.** To measure how fast the CPU is, ReactOS asks the clock chip to call it 1024 times per second on IRQ 8, and counts. Our RTC never called, so ReactOS waited forever. Now it does ([rtc.c](../../vm/rtc.c)). Register A says the rate, bit 6 of register B turns the calls on, and register C says why the chip called. Reading C means "seen", and only then can the next call come.
3. **The bus master.** The PCI IDE chip has a part that can move sectors to the memory alone (**DMA**). Its 16 ports are in BAR 4. Our chip had no BAR 4, and then ReactOS's disk driver (UniATA) never looked at the second cable, so it didn't find the CD. Now the ports are there ([disk_dma.c](../../vm/disk_dma.c)). They can't move anything yet: our disks say that they don't know DMA. But the status port is useful already: its bit 2 says "this cable called", and drivers look there.
4. **Small disk commands.** SET FEATURES (choose a speed), FLUSH CACHE (write what waits in the disk's memory) and two old ones. FLUSH CACHE makes Windows really write what it still keeps in memory, so it survives a power cut. The others change almost nothing in our disk, but a disk that refuses them looks broken ([disk.c](../../vm/disk.c)).

One more bug came at the restart after the copy. To learn the size of a BAR, ReactOS writes all 1s to it. The graphics card's address then became the last 16 MiB under 4 GiB, where the BIOS is, and our VM moved the pixels there. When the PC restarted, taking the pixels away took the BIOS away too, and the CPU found nothing at its first instruction. Now the pixels never go over the BIOS or the RAM ([bus.c](../../vm/bus.c)).

## The tests

`vm/tests_devices.c` tests the periodic interrupt with invented times, `vm/tests_disk.c` the new commands and the bus master's ports, and `vm/tests_pci.c` its BAR. `vm/tests_reactos.c` starts the installed ReactOS from a copy of `pc\reactos.img`, waits for the desktop, checks the taskbar, the background and the icons' names, and checks that the VM rests while ReactOS has nothing to do.

## Left for later

DMA itself: the disk moving sectors alone. The copy works without it, 2 bytes at a time. Once, the first install stopped at 92% of the copy, with the CPU busy. It didn't happen again.
