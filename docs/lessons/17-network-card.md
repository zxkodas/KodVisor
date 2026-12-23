# Lesson 17: a network card for Windows XP

Linux had a network since [lesson 4](04-network.md), with a virtio card. That one is an invention for VMs, so a system from 2001 has no driver for it. This step adds a copy of a real card: Intel's **82543GC**, sold as "PRO/1000 T". Windows XP and ReactOS already have drivers for it. Try it:

```powershell
build\vm.exe --network nat --disk pc\windows.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

XP finds the card, installs its driver alone, and gets an address. Behind the card, everything is as before: our gateway, DHCP, NAT and TCP.

## How the packets travel

The guest and the card share two **rings**, one for each direction ([intel_card.c](../../vm/intel_card.c)). A ring is a list in the guest's memory. Each entry has the address of a piece of memory, and after the last entry comes the first one again.

- To send, the guest fills an entry and moves the **tail**. The card reads the piece itself and moves the **head**.
- To receive, the guest gives the card empty pieces. The card fills one and moves the head.

Head and tail at the same place means that there's nothing to do. When something happened, the card calls the CPU with an interrupt. The guest reads the reason, and reading it also ends the call.

## Wires inside a register

The card has two small helpers ([intel_wires.c](../../vm/intel_wires.c)). The **EEPROM** keeps the card's address, also without power. The **PHY** is connected to the cable. The guest talks with both over single wires, and moves them by writing bits to a register. One wire is the **clock**: each time it goes up, one bit goes through the other wire. To read one number of 16 bits, XP moves the clock more than 25 times.

## Which IRQ?

A PCI card doesn't choose its IRQ. It only pulls on one of 4 wires of the bus. The BIOS chooses which IRQ each wire means, and writes that into the ISA bridge. `pci_irq` in [pci.c](../../vm/pci.c) follows the same way. Systems with ACPI don't look there. They read a list in our tables, `_PRT`, so that list must say the same.

## What ReactOS taught us

XP worked at the first try. ReactOS showed a blue screen:

```
*** STOP: 0x0000007E (0xC0000005,0xF8E8AC68,...)
***  e1000.sys - Address F8E8AC68 base at F8E88000
```

`0xC0000005` means that a program used a wrong address. The address minus the base is the place in the driver: 0x2C68. The code there turned the card off, with an address that was still 0. So the driver had given up earlier, and then stumbled while cleaning up. The real card can also be used through ports, and ours had none. XP doesn't need them, but ReactOS doesn't start without them.

After that, ReactOS waited forever for a register that only newer cards of this family have. We found it by printing every register that the driver used. Now our card has it too, although the real one doesn't.

## The tests

[tests_intel_card.c](../../vm/tests_intel_card.c) plays the driver: it moves the wires and fills the rings. [tests_web.c](../../vm/tests_web.c) is a small web server. XP gets a text of 5 MB from it and sends it back, and every letter must be the same. ReactOS downloads a page.

## Not here

`ping` still works only to 10.0.2.2. The card doesn't cut big packets into small ones for the guest, which newer systems like. FreeDOS has no driver for this card.

## Try it

In XP, open a command prompt and type `ipconfig /all`. Who is the DHCP server, and which part of our program is that?
