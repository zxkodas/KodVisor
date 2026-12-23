# Lesson 14: turning off, with ACPI

Old PCs had a real switch. Newer ones turn off when the system asks for it. But which port does it write to? That's different in each PC. **ACPI** is the standard that answers this: the maker of the PC writes **tables** that describe it, the BIOS puts them in memory, and the system reads them.

## The power chip

Our chip is a part of Intel's PIIX4 ([power.c](../../vm/power.c)). It has three things:

- **Control**, at port 0x604. Bit 13 means "sleep now", and bits 10 to 12 say how deeply. In our PC, 0 there means "off", so the order is the number 0x2000. There's no other kind of sleep yet.
- **A timer** that only counts, 3,579,545 times per second. SeaBIOS and Windows measure time with it. It has 24 bits, so it starts again from 0 every 4.7 seconds. The guest must notice that, so the chip can call the CPU each time the highest bit changes.
- **Events**: which things happened, and which of them the guest wants to hear about. They use IRQ 9. Unlike our other devices, the chip goes on calling until the guest clears the event.

A PC starts without ACPI, for systems that don't know it. Writing 0xF1 to port 0xB2 turns it on.

## The tables

Each one leads to the next ([acpi.c](../../vm/acpi.c)):

```
RSDP -> RSDT -> FADT -> DSDT
```

The guest searches the BIOS's memory for the text `RSD PTR `. That's the RSDP, which says where the RSDT is, a list of tables. The **FADT** has the ports and the IRQ of the power chip. The **DSDT** lists the devices that nobody can find by searching, such as the keyboard, the mouse and the serial port. It also says which number means "off".

The DSDT isn't a simple list. It's written in **AML**, a small language, and Windows has an interpreter for it. Its pieces are boxes in boxes, and each one starts with its length ([aml.c](../../vm/aml.c)).

All the bytes of a table must add up to 0. One byte, the **checksum**, is there only to make that true. But our program doesn't know where in memory SeaBIOS will put the tables, so it can't write the addresses or the checksums. It gives SeaBIOS the tables with a list of orders instead: "copy this file", "add its address here", "fix the checksum there".

## A trap

Intel CPUs have a hidden mode for the BIOS, called SMM. When SeaBIOS sees a power chip, it prepares that mode and waits until it works. Our hypervisor doesn't have it, so SeaBIOS would wait forever. One bit in the chip's PCI table says "that's done already", and we set it from the start, as QEMU does.

## The crash of JEMMEX

FreeDOS crashed at `shutdown` when its memory driver, JEMMEX, was loaded. Without a power chip, SeaBIOS could only halt the CPU, and JEMMEX runs DOS in a mode where that isn't allowed. We repeated the crash with the VM from before this step. With the chip, the PC is off before it gets there.

## The power button

A real power button doesn't cut the power. It only tells the system, which closes the programs, saves what is open, and then turns the PC off with the order from above. In our window, "Turn off" offers **Shut down** for that.

When you press it, the chip sets bit 8 of its events and calls the CPU with IRQ 9. The guest reads the event, clears it by writing a 1 there, and shuts down. The FADT has to say that there is such a button.

A guest without ACPI never hears it. The chip knows, because the guest must first write "I want to hear about this event". So "Shut down" is only there when somebody listens. Otherwise you only see "Turn off", which is like pulling the plug.

## Which systems use it

- **FreeDOS** and **KolibriOS** turn the PC off, and the VM ends.
- **ReactOS** and **Windows XP** look for ACPI only once, during setup. If you installed them before this step, they stay a "Standard PC" and can't use it. In a new ReactOS, the mouse works too, because the DSDT tells it that there is one. We haven't installed a new XP yet. Install them again on a new disk, as lessons [12](12-reactos.md) and [13](13-windows-xp.md) show.

## The tests

[tests_power.c](../../vm/tests_power.c) tests the chip with invented times. Then it does SeaBIOS's part with the tables, and follows the addresses as a guest does. `test.ps1` has a tiny BIOS that turns the PC off, and prints an X if it's still on. `vm/tests_dos.c` turns FreeDOS off with JEMMEX loaded. `vm/tests_reactos.c` clicks on "Shut down" and waits until ReactOS has turned the PC off itself.

## Try it

In `add_devices`, change the first number of `_S5_` from 0 to 5. Which of the systems can still turn the PC off, and why? Then put it back.
