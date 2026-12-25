# Lesson 21: AHCI, or why Debian starts faster

In [lesson 20](20-debian.md), Debian needed about a minute to start, and we found out why: the UEFI waits 10 milliseconds after each piece that it reads from an old IDE disk. Now the hard disks of a PC with a UEFI use a newer controller. A **controller** is the chip between the CPU and the disks.

## The old way

An IDE disk has registers, and each one is a port. To read something, the guest writes to about a dozen of them, one after the other: which sector, how many, and at last the command. Then it needs a few more for the bus master, which moves the bytes ([lesson 15](15-dma.md)). Each of these writes is an exit: the guest stops, and our program answers.

## The new way

**SATA** is the thin cable that replaced the wide IDE one. **AHCI** is how a system talks to the controller of SATA disks, since about 2005. Its idea is to write the whole order down first:

1. The guest fills a place in the **command list**. It's in the guest's own memory, so nothing stops. The list has 32 places, called slots.
2. The slot leads to a **command table**. That has the command, with the same values that went into the IDE registers, and a list of the pieces of memory where the bytes go.
3. The guest writes one bit to a register called **PxCI** ("command issue"): "slot 0 is ready".
4. The controller fetches everything by itself, moves the bytes, writes the disk's answer into the guest's memory, and calls the CPU with an interrupt.

It's like giving a waiter a written order instead of calling out each dish.

## The code

- [ahci.c](../../vm/ahci.c) is the controller. `run_slot` does step 4. It doesn't know what a command means: it passes it to [disk.c](../../vm/disk.c), the same code as for IDE.
- All the addresses come from the guest, so each one goes through `guest_memory()`, as in lesson 15.
- `pci_add_ahci` in [pci.c](../../vm/pci.c) puts it in slot 5 of the PCI bus ([lesson 10](10-pci.md)). There it says "I'm a SATA controller that speaks AHCI", and Linux and the UEFI choose their driver by that.
- `bus_update_pci_calls` in [bus.c](../../vm/bus.c) passes its interrupt on. PCI devices may share an IRQ, so an IRQ is only quiet when all of its devices are.

Only a PC with a UEFI gets it. Windows XP is older than AHCI and has no driver for it, so a PC with a BIOS keeps IDE. The CD drive also stays on IDE.

## What we got

`tools\measure.ps1` starts the systems and measures. The old and the new version took turns, three times each:

| | IDE | AHCI |
|---|---|---|
| Debian's login | 57.7 s | 22.2 s |
| CPU time until then | 54.5 s | 18.9 s |
| Windows XP's desktop, on IDE both times | 16.2 s | 16.2 s |

XP is there for a reason. It didn't change, so the PC wasn't just less busy the second time.

The waiting was in the UEFI's code for IDE disks. Its code for AHCI first looks whether the disk is done, and ours always is, because `run_slot` finishes before the guest goes on. We had expected to save about 25 seconds, and it was 35. We haven't measured where the other 10 come from.

## A new disk is dangerous

A mistake in a graphics card gives a wrong picture. A mistake in a disk controller destroys files, and maybe nobody notices for weeks. So the first Debian on AHCI was a copy. It wrote 1.7 GB, restarted, and compared the **checksums**: a short number made from all bytes of a file, which changes if the file does. Then the old version read the same disk through IDE. Two different ways to the same bytes had to agree.

## The tests

[tests_ahci.c](../../vm/tests_ahci.c) plays the guest with a small piece of memory, and also gives wrong addresses. [tests_alpine.c](../../vm/tests_alpine.c) writes 20 MB in a real Linux, restarts, and compares them.

**Try it:** in Debian, open the terminal and type `cat /proc/interrupts`. Which IRQ does `ahci` have? Copy a big file and look again. Then find that IRQ in [acpi.c](../../vm/acpi.c).
