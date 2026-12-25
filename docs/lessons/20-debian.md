# Lesson 20: Debian with a desktop

This is the goal of stage 6: a current Linux with a desktop, installed with the launcher and nothing else. It uses almost everything that we've built since [lesson 7](07-bios.md).

## Make the machine

Get `debian-13.8.0-amd64-netinst.iso` from <https://www.debian.org/distrib/netinst> (795 MB). In the launcher, press "New machine":

| | |
|---|---|
| Memory | 1536 |
| Disk | New disk, 10240 |
| CD | the .iso file |
| Network | On |
| Clock | UTC |
| Starts with | UEFI |

## Install it

Press Start, and choose "Graphical install". The keyboard is enough, and the mouse works after a click in the window. Enter takes the answer that is marked, which is right for most questions. These need more:

1. **Passwords.** You choose one for `root`, who may do everything, and one for yourself.
2. **"Write the changes to disks?"** Answer Yes. It's only the machine's disk, a file on your PC.
3. **"Choose software to install".** Tick **Xfce** with the space bar, and untick "SSH server". Then go to "Continue" with Tab, because Enter only ticks boxes here. Xfce is a light desktop. GNOME needs a 3D card, which our PC doesn't have.

Debian downloads about 1200 packages. All of it took 15 minutes on the PC where this was written. At the end, it takes out the CD itself and restarts.

## Turning off

"Turn off" and then "Shut down" presses the PC's power button ([lesson 14](14-acpi.md)). Xfce hears it and asks what to do, as on a laptop. Choose its "Shut Down". Our own "Turn off" pulls the plug instead.

## Why did the start take a minute?

When this lesson was written, Debian needed about a minute until its login. More than half of that, the screen said "Loading initial ramdisk". We measured it instead of guessing:

1. We counted what the guest does each second. The disk moved only 2.3 MB per second, and the CPU stopped 100,000 times.
2. Each piece of 32 KB took 14 milliseconds. Moving it takes much less.
3. The UEFI's source code has the answer. After each read from an old IDE disk, it waits 10 milliseconds, for the disks of the 1990s.

Linux has its own driver and doesn't wait, so everything is fast later. A UEFI doesn't wait with a newer kind of disk controller, called **AHCI**. Our PC has one since [lesson 21](21-ahci.md), and now Debian needs less than half a minute.

This is a good habit: when something is slow, count first. We had thought of our own disk code, and making that faster wouldn't have changed anything.

## The test

[tests_debian.c](../../vm/tests_debian.c) uses an installed Debian. It can't read the letters of a desktop, so it looks at the colors of a few places on the screen. It logs in, downloads a page from our own small server, and turns the PC off with the power button.

It needs the disk of your machine as `pc\debian.img`, and its `uefi-settings.bin` as `pc\debian-uefi.bin`, with the user `test` and the password `kodvisor`. Use a machine only for that, because the test works on the disk itself. A copy of 10 GB each time would take too long.

**Try it:** open "Terminal Emulator" in Debian and type `lspci`. How many of these devices can you find in the folder `vm`?
