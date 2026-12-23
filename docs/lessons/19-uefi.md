# Lesson 19: UEFI

The BIOS is from 1981. PCs made since about 2012 start with its successor, **UEFI**. Ours is **OVMF**, a UEFI made for virtual machines. We didn't write it, as we didn't write SeaBIOS. What we wrote are the parts of the PC that it needs.

## What is different

| | BIOS | UEFI |
|---|---|---|
| The CPU | starts programs in 16 bits | is already in 64 bits |
| It loads | the first 512 bytes of the disk | a file, such as `\EFI\BOOT\BOOTX64.EFI` |
| The screen | text, or modes from the 1990s | a simple picture in memory |
| Its settings | a few bytes with a battery | names and values in a flash chip |

So a UEFI can read files. The disk has a small partition for it, with the bootloader inside.

## Try it

In the launcher, make a machine and choose "Starts with: UEFI". Or by hand:

```
build\vm.exe --memory 512 --cd pc\alpine.iso --clock utc --uefi-settings pc\uefi-settings.bin --screen pc\vgabios-stdvga.bin --bios pc\uefi.fd
```

Press Esc while the logo shows to open the UEFI's own menu. Our start screen and its F2 are only for the BIOS.

Don't change the choice after installing a system. A system that was installed with a BIOS has no file for a UEFI, and the other way round.

## The flash chip

**Flash** is memory that keeps its bytes without power. Reading it is like reading RAM. Writing is strange: it can only turn a 1 into a 0. To get the 1s back, the guest erases a whole block of 4 KiB at once. An SSD and a USB stick work like that inside, too.

The guest doesn't just write a byte there. It first writes a command, such as "the next byte is data", and then asks the chip whether it's ready. That's [flash.c](../../vm/flash.c), one of our shortest devices. The bytes end up in the file of `--uefi-settings`, and the launcher keeps one in each machine's folder.

Installing Linux writes a setting there: which file on which disk to start.

## The LAPIC

Since [lesson 2](02-hypervisor.md), our PC has a PIC, the chip that collects the interrupts. Newer CPUs have a second one inside, the **LAPIC**. It has its own timer, and OVMF uses it to measure time. That's [lapic.c](../../vm/lapic.c).

The two work together. The PIC is connected to one of the LAPIC's wires, and a guest that only knows the PIC doesn't notice anything. PC makers call this "virtual wire mode", and Linux writes these words when it starts.

## Three things that went wrong

- **It stopped with a new flash chip.** A chip full of 1s has no table of settings, and OVMF doesn't make one. The factory does. So `flash_format` is our factory.
- **It stopped after a restart.** The BIOS and the UEFI tell the CPU which addresses are RAM and which are devices. A real restart forgets that, and ours didn't. OVMF checks it, and SeaBIOS never did.
- **The screen stayed black.** The graphics card has a port for choosing a mode, and OVMF writes to the port after it, where QEMU's card also listens. Ours didn't listen there.

In the first two cases, OVMF said exactly what was wrong: it writes a diary to port 0x402, if something answers there.

## The test

[tests_alpine.c](../../vm/tests_alpine.c) also starts Alpine with the UEFI. Linux saves a setting in the flash chip, restarts, finds it again, and turns off with the power button.

**Try it:** log in to Alpine with the UEFI and type `ls /sys/firmware/efi/efivars`. Those are the settings in the flash chip. Which one has the order of the drives?
