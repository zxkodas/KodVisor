# Lesson 10: the PCI bus

Our PC now has a PCI bus. The disks and the graphics card are on it, as in a real PC from about 1995 on. Nothing looks different: FreeDOS and KolibriOS start as before. The difference is in how the BIOS finds the devices.

## Finding devices without guessing

Before PCI, a system had to know that the disk is at port 0x1F0 and hope that it was right. On PCI, each device carries a small table of 256 bytes, its **configuration space**. The first bytes say who made it and what it is:

| Position | What it says | Our graphics card |
|---|---|---|
| 0x00 | maker (vendor) | 0x1234, QEMU and Bochs |
| 0x02 | the maker's number for it (device) | 0x1111, "standard VGA" |
| 0x09 | kind: class, subclass, interface | 03 00 00: display, VGA |
| 0x10 | the first **BAR**: where its memory is | chosen by the BIOS |

The guest reads these tables through two ports. It writes "slot 2, function 0, position 0x10" to port 0xCF8, and then reads the answer from port 0xCFC. A slot where nothing answers gives 0xFFFF as the maker, which no real maker has. See `pci_read` in [pci.c](../../vm/pci.c).

## Our devices

Our PC copies QEMU's, which copies a real PC with Intel's 440FX chipset. Windows and ReactOS know these chips well.

| Slot | Device | What it does |
|---|---|---|
| 0 | 440FX host bridge | connects the CPU, the memory and the bus |
| 1, function 0 | PIIX3 ISA bridge | the chip with the old parts of a PC |
| 1, function 1 | PIIX3 IDE | the two cables for disks |
| 2 | standard VGA | the graphics card |

A **function** is one part of a chip that has several. The ISA bridge says in its table (position 0x0E, bit 7) that more functions follow, so the BIOS also looks at function 1.

## The BIOS chooses the addresses

The graphics card needs 16 MiB for its pixels, somewhere above the RAM. The card doesn't choose where. The BIOS writes all 1s to the BAR and reads it back. The card keeps the bits inside its 16 MiB at 0, so the BIOS reads 0xFF000000: "I need 16 MiB". The BIOS then picks a free address just below 4 GiB, such as 0xFD000000, and writes it there. The card answers there only after the BIOS turns on bit 1 of its command (position 0x04).

When that happens, [bus.c](../../vm/bus.c) asks the hypervisor to move the pixel memory there (`hv_move_memory`). The card's program, `vgabios-stdvga.bin`, reads the BAR to know where the pixels are. The old `vgabios.bin` didn't know PCI, and always used 0xE0000000.

## The BIOS copies itself

When a PC starts, only the last 128 KiB of the BIOS are visible below 1 MiB, and they lead to the ROM, which can't be written. SeaBIOS needs more, and needs to write its variables. So it writes to the host bridge's **PAM** bytes (positions 0x59 to 0x5F), which turn that area into normal memory, and copies all of itself there. Before PCI, nobody answered, so we did that copy for it. Now SeaBIOS does it itself. In our PC this area is always normal memory, and the PAM bytes only keep what the BIOS wrote.

## Try it

```
.\build\vm.exe --floppy pc\kolibri.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

`vm/tests_pci.c` lists the devices on the bus, the way a BIOS does.
