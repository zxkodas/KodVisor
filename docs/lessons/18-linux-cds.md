# Lesson 18: Alpine and Debian from their CDs

In [lesson 3](03-linux.md) we put a Linux kernel into memory ourselves. Now Linux comes as for a real PC: from a CD that starts, asks some questions, and installs itself on the disk.

## Installing Alpine

`tools\get-pc.ps1` downloads the CD, `pc\alpine.iso`. In the launcher, make a machine with a new disk of 2 GB, this CD, the network on, and the clock on "UTC". Or do it by hand:

```
build\vm.exe --new-disk pc\alpine.img 2000
build\vm.exe --disk pc\alpine.img --cd pc\alpine.iso --network nat --clock utc --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

1. Log in as `root`. There's no password yet.
2. Type `setup-alpine` and answer the questions. Enter takes the answer in brackets. For the disk, answer `sda`, then `sys`, then `y`.
3. Type `reboot`. The BIOS tries the disk first, so the CD can stay in.

This takes about a minute. The CD is so small that it has no **bootloader**, the program that loads the kernel from the disk. Alpine gets that one from the internet, so the network must be on.

## Installing Debian

Debian's network installer is a CD of 795 MB. Get `debian-13.8.0-amd64-netinst.iso` from <https://www.debian.org/distrib/netinst> and save it as `pc\debian.iso`. Give it a disk of 8 GB and `--memory 1024`. Then choose "Graphical install", which works with the mouse. [Lesson 20](20-debian.md) does this with the launcher and a desktop.

The installer can also read its answers from a file. Debian calls that a **preseed**, and ours is [debian-answers.cfg](../../tools/debian-answers.cfg). The guest gets it from a small web server on your PC. In the folder `tools`, start one with `python -m http.server 8125 --bind 127.0.0.1`, and add `--share-port 8125` to the VM's command. In Debian's first menu, press Esc and type:

```
auto url=http://10.0.2.2:8125/debian-answers.cfg
```

## Who loads what

1. The BIOS loads the first piece of the CD, as in [lesson 11](11-cd.md). That's ISOLINUX, a bootloader for CDs.
2. ISOLINUX loads two files: the kernel, and the **initramfs**, a tiny system that lives in memory.
3. The initramfs has the drivers for the CD drive. It looks for the CD and starts the rest from there.

From step 3 on, Linux doesn't use the BIOS anymore. It talks to our devices itself, so each one has to answer like the real one. Linux shows what it found with `dmesg`.

## What Linux found

- **ata_piix** moves the data of the disk and the CD with DMA ([lesson 15](15-dma.md)).
- **e1000** is the driver for Intel's network card ([lesson 17](17-network-card.md)). It's the same card that Windows XP uses.
- **bochs-drm** is for the graphics card. Linux draws its own letters, at 1024 x 768.
- The **power button** ([lesson 14](14-acpi.md)) turns Linux off cleanly.

We had to change nothing in the devices. The work was done before, in step 6.4: the CD drive's answers, "Eject", and the clock.

## Two clocks

The clock chip of a PC doesn't know its time zone. Windows reads it as the local time, and Linux reads it as **UTC**, the time without any zone. In Argentina, a Linux with the wrong choice is three hours off. That's why the launcher asks.

## The test

[tests_alpine.c](../../vm/tests_alpine.c) starts Alpine from its CD and doesn't install it, so it needs no internet. It types commands in the window, and Linux writes the answers to the serial port, `/dev/ttyS0`. The test compares the clock, sends 5 MB through the network and back, tries to eject the CD while Alpine still uses it, ejects it, and presses the power button.

**Try it:** log in to Alpine and type `cat /proc/interrupts`. Which device interrupts most? Move the mouse and look again.
