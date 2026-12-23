KodVisor 0.2.0-beta
===================

A virtual machine for Windows: a PC inside your PC. It is a learning project and still a
beta. It was only tested on one PC, with 64-bit Windows 10.

https://github.com/zxkodas/KodVisor


Before you start
----------------

1. Turn on "Windows Hypervisor Platform": open the Start menu, type "Turn Windows features
   on or off", check that box, and restart the PC.
2. Unpack the whole zip into a folder, and keep the files together.
3. Start KodVisor.exe. The program isn't signed, so Windows may say that it protected your
   PC. "More info" and then "Run anyway" starts it.


Your first machine
------------------

No operating system comes with KodVisor. You bring the install CD (an .iso file) or a disk
image. Press "New machine", give it a name, choose the CD, and keep "New disk".

These started on the PC where it was made: Debian 13 (debian.org) and Alpine Linux
(alpinelinux.org), FreeDOS 1.4 (freedos.org), KolibriOS as a floppy disk (kolibrios.org),
ReactOS 0.4.15 (reactos.org), and Windows XP with your own CD and product key.

For Debian with a desktop, choose 1536 MB of memory, a disk of 10240 MB, the clock on UTC, and
"Starts with: UEFI". The installer is the "netinst" CD, and it needs the network. Of its
desktops, Xfce is a light one.


Keys
----

F2 while the logo shows   the setup of the machine's BIOS, such as the order of the drives
Esc while the logo shows  choose the drive for this one start
                          (with a UEFI, Esc opens its own menu, and F2 does nothing)
Ctrl+Alt                  give the mouse back to Windows
Ctrl+Alt+F                full screen, and back


Your files
----------

Each machine is a folder in the folder "KodVisor" of your user folder. To remove KodVisor,
delete the folder where you unpacked it, and that one if you don't want your machines.


Not there yet
-------------

No sound, no USB, no snapshots and no fast 3D. Each machine has one CPU and at most 2 GB of
memory. Machines from version 0.1.0 have the network off: "Edit" turns it on.


Licenses
--------

KodVisor has the MIT license: see LICENSE.txt.

bios-256k.bin and vgabios-stdvga.bin are SeaBIOS 1.17.0, unchanged, as QEMU 11.2.0 ships it.
SeaBIOS has the GNU LGPL, version 3: see seabios-COPYING.LESSER.txt and seabios-COPYING.txt.
Its exact source code:
  https://github.com/coreboot/seabios/tree/rel-1.17.0
  https://www.seabios.org/downloads/seabios-1.17.0.tar.gz
The settings that QEMU built it with:
  https://github.com/qemu/qemu/blob/v11.2.0/roms/config.seabios-256k
  https://github.com/qemu/qemu/blob/v11.2.0/roms/config.vga-stdvga

uefi.fd is OVMF, a UEFI for virtual machines, from the same QEMU (its file is called
edk2-x86_64-code.fd). It is unpacked and otherwise unchanged. It has the BSD-2-Clause-Patent
license, and its parts have others: see uefi-licenses.txt.
