<p align="center">
  <img src="docs/images/banner.png" alt="KodVisor: a whole PC in a window. Behind the name, the app's list of machines and a window where KolibriOS shows its desktop" width="100%">
</p>

<p align="center">
  <a href="#download"><b>Download</b></a> &nbsp;·&nbsp;
  <a href="#what-runs-in-it">What runs in it</a> &nbsp;·&nbsp;
  <a href="#how-it-works">How it works</a> &nbsp;·&nbsp;
  <a href="#build-it-yourself">Build it</a> &nbsp;·&nbsp;
  <a href="#learn-from-it">Lessons</a>
</p>

**KodVisor** is a virtual machine for Windows, in plain C. The name is Kod + hypervisor, the part that lets a guest run on the real CPU. It has its own graphics card, keyboard, disks, clock and network card, all written here. The goal is an app like VirtualBox, built in small stages that a beginner can read and follow.

## Download

The second beta, 0.2.0, is for 64-bit Windows 10, and was only tested on one PC.

1. Turn on **Windows Hypervisor Platform** (in "Turn Windows features on or off"), and restart the PC.
2. Get `KodVisor-0.2.0-beta.zip` from the [releases](https://github.com/zxkodas/KodVisor/releases), and unpack all of it into a folder.
3. Start `KodVisor.exe`. The program isn't signed, so Windows may say that it protected your PC: "More info", then "Run anyway".

No operating system comes with it. Press **New machine**, choose an install CD (an `.iso` file), and give it a new disk.

Each machine's window has buttons to restart, pause, change the CD, take a screenshot, go full screen and turn off. When the logo shows, F2 opens the setup of the machine's BIOS, and Esc chooses the drive for one start.

<p align="center">
  <img src="docs/images/bios-setup.png" alt="KodVisor's BIOS setup, with the pages Main, Boot and Exit, showing the memory, the date and the drives" width="720">
</p>

<p align="center"><em>The setup inside the machine's BIOS, also written here.</em></p>

New machines have a network, and can start with a BIOS or a UEFI. Machines from 0.1.0 have the network off: "Edit" turns it on.

The beta has no sound, no USB and no snapshots. KodasOS, and Linux without an install CD, still need the terminal: see below.

<p align="center">
  <img src="docs/images/freedos-installer.png" alt="The FreeDOS 1.4 installer, running in the VM's window" width="720">
</p>

<p align="center"><em>FreeDOS installing itself on an empty disk. The disk is a file, and every pixel comes from <a href="vm/vga.c">vga.c</a>.</em></p>

## What runs in it

| Guest | What it shows |
|---|---|
| **KodasOS** | A tiny 64-bit system, also written here. It prints, keeps time and reads the keyboard |
| **Alpine Linux** | A real kernel with a shell. `wget`, `apk add` and `ssh` reach the internet through our own TCP |
| **Debian** | A current Linux with the Xfce desktop. It starts with a UEFI and installs from the internet |
| **SeaBIOS** | The PC starts in 16-bit mode, like a real one, and looks for a disk |
| **FreeDOS** | Starts from a hard disk, installs itself on a second one, and restarts the PC |
| **KolibriOS** | A desktop in high resolution, from a floppy disk of 1.44 MB |
| **ReactOS** | A free system like Windows. It installs from its CD onto a hard disk |
| **Windows XP** | The same with your own CD image and product key, up to the desktop with the green hill. With `--network nat`, it reaches the internet |

<p align="center">
  <img src="docs/images/vm-window.png" alt="The KolibriOS desktop in a KodVisor window, with the toolbar above it and the status bar below" width="720">
</p>

<p align="center"><em>KolibriOS at 1024 x 768. The whole system, with its games, fits on one floppy disk.</em></p>

Linux, asked about the PC it's in:

```
root@vm
-------
OS: Alpine Linux v3.25 x86_64
Kernel: 7.3.9-0-virt
Uptime: 4 secs
Packages: 16 (apk)
Shell: sh
Terminal: /dev/ttyS0
CPU: Intel i3-10110U (1) @ 2.592GHz
Memory: 67MiB / 215MiB
```

## How it works

The guest's code runs directly on the real CPU. When it touches a device, the CPU stops and hands control to our program, which plays the part of that device. Then the guest goes on and never notices.

```mermaid
flowchart LR
    guest["Guest<br>FreeDOS, KolibriOS, Linux, KodasOS"]
    whp["Windows Hypervisor Platform<br>runs the guest on the real CPU"]
    machine["machine.c<br>the main loop"]
    bus["bus.c<br>whose port is this?"]
    devices["Devices<br>screen, keyboard, disks,<br>timer, clock, serial port"]
    network["Network card<br>DHCP, DNS, TCP"]
    guest --> whp --> machine --> bus
    bus --> devices
    bus --> network
```

Three parts come from others. Windows provides the hypervisor, [SeaBIOS](https://www.seabios.org) is the BIOS, and [OVMF](https://github.com/tianocore/tianocore.github.io/wiki/OVMF) is the UEFI.

## Build it yourself

It's made and tested on 64-bit Windows 10. You need **Windows Hypervisor Platform** turned on (in "Turn Windows features on or off"), and the Visual Studio 2022 Build Tools with C++. If Windows doesn't let you run scripts, type `Set-ExecutionPolicy -Scope Process Bypass` first. It only affects that PowerShell window.

```powershell
git clone https://github.com/zxkodas/KodVisor.git
cd KodVisor
.\build.ps1
.\build\vm.exe build\kodasos.bin
```

That's KodasOS. Type `help`, and `exit` to leave.

**FreeDOS**, in its own window. The first command downloads it, with SeaBIOS, a UEFI, KolibriOS, and the CDs of ReactOS and Alpine (about 210 MB):

```powershell
.\tools\get-pc.ps1
.\build\vm.exe --disk pc\FD14LITE.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

**KolibriOS**, with its desktop. Click in the window to give it the mouse, and press Ctrl+Alt to get it back:

```powershell
.\build\vm.exe --floppy pc\kolibri.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

**Linux**, in the terminal. Downloads about 30 MB:

```powershell
.\tools\get-linux.ps1
.\build.ps1
.\build\vm.exe linux\vmlinuz-virt build\initramfs.cpio
```

Ctrl+Alt+C in the terminal closes any VM. The downloads are checked against known hashes.

## Learn from it

Each lesson is about one page. It explains one idea, shows where it is in the code, and ends with something to try or break.

1. [A computer made of code](docs/lessons/01-lc3.md): LC-3, a small invented computer that plays 2048
2. [Borrowing the real CPU](docs/lessons/02-hypervisor.md)
3. [Linux in our VM](docs/lessons/03-linux.md)
4. [A network card](docs/lessons/04-network.md)
5. [Addresses and names](docs/lessons/05-internet.md): DHCP, NAT and DNS
6. [Connections](docs/lessons/06-tcp.md): TCP
7. [Starting like a real PC](docs/lessons/07-bios.md)
8. [Your own FreeDOS](docs/lessons/08-disks.md): disks and restarts
9. [The mouse](docs/lessons/09-mouse.md)
10. [PCI](docs/lessons/10-pci.md)
11. [The CD drive](docs/lessons/11-cd.md)
12. [ReactOS](docs/lessons/12-reactos.md)
13. [Windows XP](docs/lessons/13-windows-xp.md)
14. [Turning off](docs/lessons/14-acpi.md): ACPI
15. [DMA](docs/lessons/15-dma.md): letting the disk do the carrying
16. [The setup of a BIOS](docs/lessons/16-bios-setup.md)
17. [A network card for Windows XP](docs/lessons/17-network-card.md)
18. [Alpine and Debian from their CDs](docs/lessons/18-linux-cds.md)
19. [UEFI](docs/lessons/19-uefi.md): what came after the BIOS
20. [Debian with a desktop](docs/lessons/20-debian.md)
21. [AHCI](docs/lessons/21-ahci.md): why Debian starts faster now

The comments in the code say *why* something is done, in plain words.

## Where it's going

- [x] A first virtual machine: LC-3
- [x] A real hypervisor, and an OS for it
- [x] Linux, with internet
- [x] BIOS, disks, a window and a mouse, with FreeDOS and the KolibriOS desktop
- [x] More PC hardware: ReactOS and Windows XP, turning off, and faster disks
- [x] The first beta of the app, with a list of machines and their settings
- [x] A power button, a network card for guests with a BIOS, and UEFI: Debian with a desktop
- [ ] **Next:** modern Windows

[ROADMAP.md](ROADMAP.md) has every step, decision and known problem.

## Tests

```powershell
.\test.ps1
```

This builds everything and tests each device alone. Then it starts the real guests, types in them and reads their screens. It needs both downloads and an internet connection. The tests of ReactOS and Windows XP also need disks where you installed them (lessons 12 and 13).

`.\tools\make-release.ps1` makes the zip of the release, and tries it in an empty folder.
