# KodVisor roadmap

## Now

- [x] **Stage 0:** done. This PC can run our own hypervisor through Windows Hypervisor Platform (WHP). `vm.exe` checks it at its start.
- [x] **Stage 1:** done. The user played 2048 and Rogue on our LC-3. The games are in `lc3/games/`, which Git ignores; they come from <https://www.jmeiners.com/lc3-vm/supplies/>.
- [x] **Stage 2:** done. The user tried it. KodasOS, our own small OS (`kodasos/`), runs in our own VM (`vm/`). Try it with `build\vm.exe build\kodasos.bin`.
  - [x] **2.1 It prints.** KodasOS starts in 64-bit mode at 1 MiB and prints through a serial port. If it crashes, `vm.exe` says where.
  - [x] **2.2 It keeps time.** The timer interrupts the guest 100 times per second (`vm/pit.c`, `vm/pic.c`). An idle guest uses no CPU. Late ticks arrive afterwards. `test.ps1` compares the guest with the real clock.
  - [x] **2.3 It reads the keyboard.** A prompt with the commands `help`, `echo`, `time`, `wait`, `test` and `exit`. Ctrl+C closes the VM. The lesson is `docs/lessons/02-hypervisor.md`.

- [ ] **Stage 3:** Linux in our VM. Everything is built. It's done when the user has tried `ssh` and `apk add`.
  - [x] **3.1 Linux says its first words.** `tools/get-linux.ps1` downloads the kernel, and `vm/linux.c` loads it. Try it with `build\vm.exe linux\vmlinuz-virt`. It already starts completely and stops because it has no disk.
  - [x] **3.2 Linux starts without complaints.** It knows the date (`vm/rtc.c`) and the CPU's speed, finds a 16550A serial port, and restarts after `Unable to mount root fs`. `vm/tests_devices.c` tests each device alone.
  - [x] **3.3 A shell you can use.** `tools/make-initramfs.ps1` packs the files. Arrows, Ctrl+C, colors, `vi` and `poweroff` work. Ctrl+Alt+C closes the VM, even if the guest is stuck. `vm/tests_console.c` tests the keys in a real console. The lesson is `docs/lessons/03-linux.md`.
  - The user asked for the network now, instead of in stage 6, to use `ssh`, and for neofetch in the VM.
  - [x] **3.4 Alpine with neofetch.** The initramfs is now Alpine's small system ("minirootfs"), bash, the original neofetch script and our `initramfs/` folder. `neofetch` takes less than a second.
  - [x] **3.5 A network card.** `vm/netcard.c` is a virtio card at a memory address, and `vm/network.c` is the other end of the cable: it answers ARP and `ping` as 10.0.2.2. The guest is 10.0.2.15. `vm/tests_network.c` tests both alone. The lesson is `docs/lessons/04-network.md`.
  - [x] **3.6 Addresses and names.** The guest gets its address by DHCP (`vm/dhcp.c`). Its UDP packets go to the internet through Windows sockets (`vm/nat.c`), and questions about names go to the DNS server that Windows uses. `vm/tests_nat.c` tests all three. The lesson is `docs/lessons/05-internet.md`.
  - [x] **3.7 Real connections.** `vm/tcp.c` is TCP for the guest, and `vm/nat_tcp.c` connects it to Windows sockets. `wget`, `apk add` and `ssh` (OpenSSH) work. `--share-port` lets the guest use one port of this PC. `vm/tests_tcp.c` tests TCP alone, `vm/tests_nat_tcp.c` with a real server, and `test.ps1` moves 20 MB to the guest and 5 MB back. The lesson is `docs/lessons/06-tcp.md`.

- [x] **Stage 4:** BIOS, disks, and a window with a screen. The user approved this plan, with its downloads, on 2026-12-17. Each download waits for its step: add it to `tools/get-pc.ps1` with its hash. The user tried the mouse in KolibriOS on 2026-12-22: it works, with some lag, "like VirtualBox without guest additions".
  - [x] **4.1 The BIOS starts.** `tools/get-pc.ps1` downloads SeaBIOS into `pc/`, and `vm/bios.c` prepares the PC for it. The CPU starts in 16-bit mode. SeaBIOS prints to the terminal that it has no disk. Try it with `build\vm.exe --bios pc\bios-256k.bin`. `vm/tests_bios.c` tests the settings device. The lesson is `docs/lessons/07-bios.md`.
  - [x] **4.2 A window.** `vm/vga.c` is the graphics card (VGA), in text mode, and `vm/window.c` shows its picture. Try it with `build\vm.exe --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin`. `vm/tests_vga.c` checks the pixels of a known text. `vm/tests_window.c` starts SeaBIOS on a hidden desktop and reads its text from the window.
  - [x] **4.3 The keyboard.** `vm/keyboard_chip.c` is the PC's keyboard chip (ports 0x60 and 0x64, IRQ 1), and the window gives it the keys. Start the BIOS with its window and press Esc: the boot menu opens. It's empty until there is a disk. `vm/tests_keyboard.c` tests the chip alone, and `vm/tests_window.c` the window's keys and the menu. Finding the device for a port or an address moved from `vm/machine.c` to `vm/bus.c`.
  - [x] **4.4 A hard disk.** `vm/disk.c` is an IDE disk, and `vm/disk_file.c` keeps it in a file of this PC. FreeDOS starts, and `dir` works. Try it with `build\vm.exe --disk pc\FD14LITE.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin`. It opens the FreeDOS installer: choose English, and then "No - Return to DOS". `vm/tests_disk.c` tests the disk alone. `vm/tests_dos.c` writes files in FreeDOS, closes the VM, starts it again and uses them. `vm/tests_screen.c` has what the tests with a window share.
  - [x] **4.5 Your own FreeDOS.** `vm.exe --new-disk file.img 500` makes an empty disk, and `--disk` works twice. The guest can restart the PC, and with a BIOS the clock shows local time. FreeDOS was installed on an empty disk, and starts alone from it. The lesson shows how: `docs/lessons/08-disks.md`. `vm/tests_dos.c` prepares an empty disk, restarts twice from inside and closes the VM, and both disks keep their files. `test.ps1` restarts a tiny BIOS of our own.
  - [x] **4.6 Graphics.** `vm/vga_modes.c` has the high-resolution modes, up to 1280 x 1024, and `--floppy` adds a floppy disk that the BIOS keeps in memory. KolibriOS shows its desktop, and the keyboard works there. Try it with `build\vm.exe --floppy pc\kolibri.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin`. The Windows key opens its menu. `vm/tests_vga_modes.c` tests the modes alone. `vm/tests_kolibri.c` checks the desktop's size and colors, restarts from inside and checks again.
  - [x] **4.7 The mouse.** `vm/mouse.c` is a PS/2 mouse with a wheel, behind the keyboard chip (IRQ 12). A click in the window gives the mouse to the guest, and Ctrl+Alt gives it back. Try it in KolibriOS. `vm/tests_mouse.c` tests the mouse alone, `vm/tests_window.c` the window's clicks and moves, and `vm/tests_kolibri.c` opens the menu with a click. The lesson is `docs/lessons/09-mouse.md`.
  - Left for stage 5: PCI, CD drives and the older graphics modes.

- [x] **Stage 5:** done. More complete PC hardware, for ReactOS and then Windows XP. The user approved this plan on 2026-12-18. Before each download, ask the user, with the file, source and size. Add it to `tools/get-pc.ps1` with its hash.
  - [x] **5.1 PCI.** `vm/pci.c` is the PCI bus (ports 0xCF8 and 0xCFC), with the chips of an Intel 440FX PC, as in QEMU: the host bridge, the ISA bridge and the IDE cables. The graphics card is on it too, and the BIOS chooses where its pixels are. That needs the card's PCI program, `pc\vgabios-stdvga.bin`, which replaces `vgabios.bin`. SeaBIOS copies itself now. `vm/tests_pci.c` lists the devices and tests their tables. FreeDOS and KolibriOS still start. The lesson is `docs/lessons/10-pci.md`.
  - Each open step names the model and effort for its session. Sonnet at medium effort is for a known device with clear tests. Opus at medium effort is for plans and for hunting unknown problems.
  - [x] **5.2 A CD drive.** `vm/atapi.c` is a CD drive (ATAPI) on the second IDE cable, and `--cd file.iso` puts a disc in it, read-only. SeaBIOS starts from it (El Torito). `vm/tests_cd.c` sends each packet to the drive alone, and `test.ps1` boots a tiny CD that it makes itself (`New-BootCd`), alone and after an empty disk. So nothing was downloaded: ReactOS in 5.4 will be the first real CD. Not done yet: `MODE SENSE`, `GET CONFIGURATION`, `GET EVENT STATUS` and DMA. The lesson is `docs/lessons/11-cd.md`.
  - [x] **5.3 Older graphics modes.** `vm/vga_planar.c` has the 16-color modes (like 640 x 480 with 4 bits per pixel): the card's 4 planes of memory, the 4 ways to write, both ways to read, and the palette. `vm/tests_vga_planar.c` draws with each way and checks the pixels. Not here: the 4-color CGA modes and the 256-color mode 13h, which show black.
  - [x] **5.4 ReactOS.** ReactOS 0.4.15 installs from its CD (`pc\reactos.iso`, from `tools\get-pc.ps1`) onto `pc\reactos.img`, and starts to its desktop. It needed 256 MiB of memory, the RTC's periodic interrupt (`vm/rtc.c`), the bus master's ports in BAR 4 of the IDE chip (`vm/disk_dma.c`, without DMA moves yet), and SET FEATURES and FLUSH CACHE in `vm/disk.c`. A guest that tries out the graphics card's BAR no longer takes the BIOS away (`vm/bus.c`). `vm/tests_reactos.c` starts a copy of the installed disk and checks the desktop. The lesson, with the install steps, is `docs/lessons/12-reactos.md`.
  - The user approved the plan for 5.5 to 5.8 on 2026-12-22: Windows XP with Service Pack 3, 32-bit. The user brings the CD image, as `pc\windows.iso`, and types the product key into the window. Never ask for the key or write it down.
  - [x] **5.5 Windows setup starts.** Windows XP's CD starts, copies its files, and the PC restarts from the disk into the part of setup with windows. Three things were missing, all in the CPU or the disk, and none in the CD drive: `cpuid` no longer offers "machine check", CPU registers that WHP doesn't know answer 0 (both in the new `vm/hypervisor_cpu.c`), and the hard disk understands cylinder, head and sector (`vm/disk.c`). `test.ps1` asks the CPU with a tiny BIOS, and `vm/tests_disk.c` tests the old addresses. F7 wasn't needed: without ACPI, setup chooses "Standard PC" alone.
  - [x] **5.6 The Windows desktop.** Windows XP is installed on `pc\windows.img` and starts to its desktop in about a minute, with the mouse working. The user did the part of setup with windows by hand on 2026-12-22. `vm/tests_xp.c` starts a copy of the disk, waits for the start button, checks the taskbar, the sky and the hill, and waits until the VM rests. It takes any screen size (now 1280 x 960) and only looks at the left half, because of the balloons near the clock. `test.ps1` starts ReactOS and XP at the same time, so each test program has its own hidden desktop now. The lesson is `docs/lessons/13-windows-xp.md`. Stage 5's goal is met; 5.7 and 5.8 finish it.
  - [x] **5.7 Turning off, with ACPI.** Guests can turn the PC off, and that ends the VM. `vm/power.c` is the power chip (Intel's PIIX4, slot 1 function 3), with its timer and IRQ 9. `vm/acpi.c` writes the tables, with the language AML in `vm/aml.c`, and SeaBIOS puts them in memory. FreeDOS and KolibriOS turn the PC off in the tests, and so does a tiny BIOS in `test.ps1`, which proves that the chip did it. ReactOS was installed again (`pc\reactos.img` is the new one). It chose "ACPI PC", turned the PC off, and its mouse works now. Windows XP's setup starts with the tables, up to its license page. Not tried yet: an XP installed with ACPI. The one in `pc\windows.img` was installed before, so it still is a "Standard PC". The lesson is `docs/lessons/14-acpi.md`.
  - [x] **5.8 DMA.** The hard disk and the CD drive move data to the memory themselves (`vm/disk_dma.c`), and `vm/tests_dma.c` tests both alone. XP starts in about 27 seconds instead of 54 to 76. Copying the 5878 files of the CD's `i386` folder to the disk takes 110 to 114 seconds instead of 344 (two runs each, on 2026-12-22). Nobody checked whether XP reads the CD by DMA or only the disk. The lesson is `docs/lessons/15-dma.md`.
  - Left for stage 6: a network card that XP has a driver for. Ours (virtio) isn't one.

**Next:** plan stage 6, on Opus at medium effort. Start Windows with `build\vm.exe --disk pc\windows.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin`. The user wants to do the parts by hand (keys, clicks, looking) while Claude fixes, with the VM on the normal desktop. Stage 3 stays open until the user has tried `ssh` and `apk add`.

## Stages

| # | What we build | Tested with | Passes when | State |
|---|---|---|---|---|
| 0 | Setup and hypervisor check | - | We know whether this Windows can run a hypervisor | Done: it can |
| 1 | LC-3 virtual machine | Own programs, 2048, Rogue | The user can play 2048 | Done |
| 2 | First real hypervisor | KodasOS, a small OS we write | It prints, reads the keyboard and keeps time | Done |
| 3 | Hardware for Linux, network | Linux with BusyBox, Alpine's kernel | Commands and `ssh` work in a Linux shell | Built, the user has to try it |
| 4 | BIOS, disks, window with a screen | FreeDOS, KolibriOS | Both start, KolibriOS shows its desktop | Done |
| 5 | More complete PC hardware | ReactOS, Windows XP | Windows installs and reaches the desktop | Done |
| 6 | The app: VM list, settings, UEFI | Alpine, Debian, Debian with a desktop | Debian is installed using only the app | |
| 7 | Modern Windows | Windows 10, Windows 11 as a bonus | Windows 10 installs and is usable | |

## Known problems

- **FreeDOS sometimes freezes**, and it's rare. Once, it stopped getting typed keys at the prompt, after a restart. Another time it stopped in `fdapm warmboot`, at `Resetting DOS filesystem and BIOS disk handler...`: new keys did nothing, and the VM used about 56% of a CPU thread. That one came in 1 of 3 long runs, each with 8 starts and 25 commands per start. We don't know the reason. Both look as if the guest stops getting interrupts, but that's only a guess. If `vm-tests-dos.exe` fails once, run it again.
- **The first ReactOS install once stopped at 92% of the copy** (file `explorer_old.exe`), with the VM using a whole CPU thread and the disk no longer written. The install after it, with the same code, went through. We don't know the reason. If it comes back: press Tab+K in the window to enter ReactOS's debugger, but it reads commands only from the serial port, so start `vm.exe` with its input from another program.
- **The mouse doesn't move in a ReactOS that was installed before 5.7**. Without ACPI, ReactOS never starts its driver for the keyboard chip. With a new installation, the mouse and the keyboard work.
- **Keys once got lost in XP**, on 2026-12-22. Claude's screen-control tool sent about 20 keys quickly after a Shift+key, and none showed up. Keys with pauses worked. We don't know whether the tool or our keyboard lost them.

## Facts about this PC

- Dell Latitude 3510, Intel Core i3-10110U, 2 cores, 4 threads, 8 GB of RAM.
- Windows 10 IoT Enterprise LTSC 2021 (19044), reinstalled in December 2026. Windows Hypervisor Platform is on.
- Visual Studio Build Tools 2022 with the C++ tools, AddressSanitizer and the Windows SDK 22621.

## Decisions

- **Hypervisor: Windows Hypervisor Platform**, which is part of Windows and supported by Microsoft. It replaced AEHD, Google's driver, on 2026-12-17.
- WHP can emulate each CPU's own interrupt controller (LAPIC). It doesn't emulate the PIC, the IOAPIC or the timer chip (PIT), so we'll write the ones we need.
- WHP stops on an I/O instruction, not after it. Our code must move RIP (the address of the next instruction) forward itself.
- WHP does move RIP past `hlt` by itself. We measured it.
- **SeaBIOS uses PCI** when port 0xCF8 answers. Then it looks for disks only on PCI, through the IDE function. That one says that both cables keep their old ports and IRQs (0x1F0, IRQ 14, and 0x170, IRQ 15). Without a BIOS, nobody answers at the PCI ports, so Linux and KodasOS don't see PCI.
- The graphics card's pixels are hidden until the BIOS turns on its memory in the PCI table. SeaBIOS puts them just below 4 GiB (QEMU's card gets 0xFD000000). If a guest chooses an address that is already used, they stay hidden. SeaBIOS starts the card's program from the settings file `pci1234,1111.rom`, so the program knows which PCI device it belongs to.
- The guest can't see the PCI devices' own ROMs (position 0x30 is 0). Port 0xCF9, which can restart some PCs, isn't there.
- The IDE function has the bus master's 16 ports in BAR 4. ReactOS's driver (UniATA) only looks at the second cable when they're there.
- When a guest tries out the graphics card's BAR with all 1s, its address covers the BIOS. Then the pixels stay hidden, as for any address over the RAM or the BIOS. Otherwise taking them away later took the BIOS too, and a restart found nothing at 0xFFFFFFF0.
- Every guest that starts with a BIOS gets 256 MiB of memory. ReactOS's setup needs more than 64.
- ReactOS's CD writes a debug log to the serial port. Its debugger (`kdb:>`) reads commands from there too: `bt`, `disasm 0x... L 20`. The release has no names for the addresses.
- SeaBIOS learns about the PC from files in the settings device (`vm/settings.c`, QEMU's "fw_cfg"). More names that it knows: `vgaroms/...` for the graphics card's program, `floppyimg/...` for a floppy disk in memory, and `bootorder`. `etc/show-boot-menu` turns the boot menu on. It waits 2.5 seconds for Esc (`etc/boot-menu-wait`, in milliseconds).
- At the start, only the last 128 KiB of SeaBIOS are below 1 MiB, as in QEMU. SeaBIOS unlocks that memory with the PAM bytes of the host bridge and copies the rest itself. In our PC that memory is always normal RAM, also after SeaBIOS "locks" it again, so the guest can still write there.
- **With a screen, SeaBIOS doesn't use the serial port** (`etc/sercon-port`) for its text and keys. The window has both now, the tests read its pixels and send it keys, and the guest's programs may want the port for themselves. Without a screen, SeaBIOS still uses the terminal.
- The keyboard chip always gives the old scan codes ("set 1"), even if the guest turns the translation off. Windows gives us those, and guests normally use them.
- A key waits until the guest has finished its interrupt for the previous one. Otherwise a DOS program that reads a key and then lets the BIOS read it again would lose the next one.
- All the window's keys go to the guest, also Alt+F4. The X closes the VM. Windows keeps Ctrl+Alt+Del and Alt+Tab. When the user goes to another window, the guest is told that all keys came up.
- KolibriOS doesn't ask the chip with 0xA9 whether there is a mouse. It sends a reset (0xFF) with 0xD4, and without an answer it waits for more than a minute.
- **The mouse is relative**: it only says how far it went, and the guest draws its own cursor. So the guest gets the mouse after a click, as in VirtualBox: Windows' cursor is hidden and stays in the window, and jumps back to the middle near the border. Ctrl+Alt, or another window, gives it back. Only the active window takes the cursor, so the tests on their hidden desktop never take the user's.
- The window reads the mouse from normal Windows messages, so the tests can fake them like keys. Windows makes those faster when the mouse moves fast, and the guest may do it again. If that feels wrong, Windows' "raw input" gives the mouse's own steps, but tests can't fake it.
- The mouse makes a packet only when the guest has read the previous one, so a slow guest gets bigger steps. Its bytes wait, like keys, while the guest is busy with IRQ 1 or 12. A byte from command 0xD3 comes even if the guest turned the mouse off, because the chip says it.
- Only the wheel of Microsoft's IntelliMouse (ID 3), not the 5 buttons of ID 4. There's no remote mode (0xF0) and no wrap mode (0xEE): no guest asked for them.
- With a screen, the addresses 0xA0000 to 0xB7FFF aren't RAM, so the graphics card notices when the guest writes the font. The text, from 0xB8000, stays normal RAM. So nobody tells us when it changes, and the window compares it 30 times per second. That costs almost nothing.
- `vgabios.bin` stops if nobody answers at the ports 0x1CE and 0x1CF, which are for high resolutions. They're those of Bochs and QEMU. The card has 16 MiB for pixels, and the biggest mode is 1280 x 1024, because the window has no bigger picture. With its title, that one is a bit too high for a screen of 1920 x 1080.
- Windows normally cuts a window that is bigger than the screen. Ours keeps its size (`WM_GETMINMAXINFO` in `vm/window.c`), so a part can be outside. During the tests of 5.6, this PC's screen changed twice to 1280 x 720 and back. Nothing in our code does that, and we don't know which program did.
- In the high-resolution modes, the guest writes pixels without us noticing. So the window compares all of them, 30 times per second. With KolibriOS at 1024 x 768, the idle VM uses about 5% of a CPU thread. WHP can say which memory changed (`WHvQueryGpaRangeDirtyBitmap`), if that ever costs too much.
- The graphics card doesn't have these yet: the older graphics modes, also those with 4 bits per pixel (the window is black), the black and white mode at 0xB0000, two fonts at once, and double size for 40 columns and 200 lines.
- SeaBIOS copies the floppy disk to the guest's memory, so what the guest writes there is gone after a restart. The file never changes. There's no floppy drive, so a system that looks for one itself finds nothing. KolibriOS doesn't need it, because it reads its disk through the BIOS.
- **Windows refuses an interrupt while the CPU waits for one more instruction**, as after `sti`. So `hv_interrupt` first ends that wait, and then gives the interrupt. The other order failed if the guest used a port right after `sti`.
- SeaBIOS restarts the PC by making the CPU crash on purpose, if the keyboard chip doesn't do it. So with a BIOS, `HV_STOP_CRASH` means "restart".
- Each of the two cables has room for one disk. It accepts FLUSH CACHE, SET FEATURES and RECALIBRATE. It refuses SET MULTIPLE, and IDENTIFY says so. Windows XP uses cylinders and heads on a disk of 4 GB, so the disk knows both ways.
- DMA offers only multiword modes 0 to 2 and Ultra DMA 0 to 2, because faster ones need a guest to see a special cable. SeaBIOS doesn't use DMA, so FreeDOS and KolibriOS still move everything through the data port: about 4 MB per second. FreeDOS needs about 13 seconds for its menu because it sleeps for 7, and its CD driver searches for 4.5. Now the second cable (0x170) answers that it's empty, and the menu comes after 11 seconds.
- A DOS prompt uses a whole CPU thread, because DOS asks for a key again and again. The installed FreeDOS starts FDAPM, and then it rests: it uses less than 1% of a thread.
- A BIOS remembers only 15 keys that nobody has read. A test that types has to wait a bit after each one (`fake_text`).
- The ReactOS and XP tests use copies of `pc\reactos.img` and `pc\windows.img`, which the user installs once (lessons 12 and 13). Without them, those tests fail and say how to make them. The copies need 6 GB for a moment. If the user changes XP's wallpaper or window style, its test fails.
- The tests always use a clean copy of the FreeDOS disk. The one in `pc/` is the user's. To get a clean one, delete it and run `tools\get-pc.ps1`.
- With a BIOS, an address without a device answers with all bits on. Without one, it still stops the VM and is explained.
- **Linux uses our PIC and PIT, without a LAPIC, ACPI or PCI.** It accepts that. The LAPIC and IOAPIC wait until a guest needs them (stage 5 or 7).
- The ACPI tables have no list of interrupt controllers (MADT), because we have only the PIC. They offer no sleep, and no power button. The PCI bus's list of IRQs (`_PRT`) is empty, because none of our PCI devices uses one. A PCI network card will need an entry there.
- The FADT says that the power chip is at port 0x600, where SeaBIOS puts it. If another SeaBIOS chooses another place, `POWER_PORT` must change too.
- SeaBIOS would wait forever for SMM, a hidden mode of the CPU that WHP doesn't have. Bit 1 of position 0x5B in the power chip's PCI table tells it that SMM is ready.
- WHP tells the guest that it has a LAPIC, and doesn't tell it that it's in a VM. `hypervisor_cpu.c` corrects both by stopping at `cpuid`. The simpler way, `CpuidResultList2`, doesn't exist in this Windows.
- WHP also says that the CPU has "machine check", but refuses its registers (0x400 and so on). XP crashed there with `STOP 0x7E`. And XP's `update.sys` reads register 0x17. So we stop at every register that WHP doesn't know (`X64MsrExit`): reading gives 0, and writing does nothing, as in QEMU.
- To find why Windows stopped: a VM that ends could save the guest's memory to a file. The numbers after `STOP: 0x7E` are the error, the instruction, and the addresses of two records with the CPU's registers.
- After a first try, the empty disk has a signature but no program to start, and the PC hangs at "Booting from Hard Disk...". Make the disk again, or choose the CD with Esc.
- WHP doesn't tell the guest the CPU's speed either (`cpuid` 0x15 and 0x16 are 0). WHP's `ProcessorClockFrequency` knows it: 2592007152 Hz. Linux can't measure it with the PIT, probably because each question stops the VM and takes too long. So `hypervisor.c` answers `cpuid` 0x15 with that number.
- For a device at a memory address, WHP doesn't say what the instruction does. `WinHvEmulation`, which is part of Windows, does the instruction's work. So we don't decode instructions ourselves.
- The network card's driver comes from Alpine's `initramfs-virt` (10 MB), not from the package `linux-virt` (42 MB). It has `virtio_net`, `failover`, `net_failover` and `af_packet`.
- The network card takes no packets while the guest has no free buffer: they're lost, as in a real network. TCP sends them again, when the guest says something or after half a second.
- NAT keeps 64 UDP conversations, and forgets the quietest one when it needs room. An answer of more than 1472 bytes is lost, because we don't join or split packets. Normal DNS answers are shorter.
- The guest can reach the internet and the home network, but not 127.0.0.1. Of 10.0.2.2 it can only use port 53 (names) and the one of `--share-port`.
- The guest's TCP connection ends in our program, and Windows makes another one. Passing on the packets themselves would need a driver in Windows.
- TCP keeps up to 64 connections, and refuses more. One that the guest left, but whose server never says goodbye, uses a place until the VM closes. If that becomes a problem, close the quiet ones after some time.
- TCP has no window scaling, so at most 64 KB are on the way to or from the guest. That's enough, because the guest is so near.
- Windows tries for 2 seconds before it says that a port of this PC is closed.
- BusyBox's `wget --post-file` sends a file only up to its first 0 byte. A test that uploads needs text.
- `ping` only works to 10.0.2.2. Other addresses don't answer.
- `test.ps1` needs internet now. It asks for `dns.msftncsi.com`, which Windows uses to check its own connection, so its address never changes.
- Run `test.ps1` from a normal terminal. The shell of Claude's tools types an invisible byte (a "BOM", 0xFEFF) before the first key, so "KodasOS obeys" fails there.
- `vm-tests.exe` only starts from `test.ps1`, because that's where the path to AddressSanitizer is set.
- If a VM is open, `build.ps1` can't replace `vm.exe`. Rename the open one instead of closing the user's VM.
- Alpine's kernel has no `earlyprintk`. Use `earlycon` to see early messages.
- neofetch comes from its author's GitHub, version 7.1.0. Alpine 3.25 only has `fastfetch`, which is similar.
- The Linux files aren't in Git. `get-linux.ps1` checks their hashes. If Alpine deletes one, keep the copy in `linux/` or change the version.
- The guest's clock stops while the PC is suspended, so it doesn't have to catch up with hours of ticks.
- The PIT doesn't have the "read back" command. The RTC has the periodic interrupt (IRQ 8), but not the alarm or the one per second, and ignores a guest that changes the date. The serial port says it has buffers, but holds one character. No guest needs more yet.
- The RTC gives local time with a BIOS, for DOS and Windows, and UTC without one, for Linux. A Linux that starts from a disk will need a choice (stage 6).
- A restart without a BIOS closes the VM, because nobody in the PC could start the guest again.
- WHP can't create a CPU again after deleting it (error 0x80070057). So a restart writes all its registers instead.
- The FreeDOS installer can't prepare an empty second disk: its RAM disk takes the letter `D:`. `fdisk /auto 2` and `reboot` before it solve that.
- KolibriOS comes as a `.7z`, which Windows 10 can't open. So `get-pc.ps1` also downloads `7zr.exe`. If that build of KolibriOS is gone one day, keep the copy in `pc/`, or ask the user before using another.
- With `VM_TESTS_VISIBLE=1`, the tests with a window show it on the normal desktop. Windows of other VMs must be closed then.
- The console is read as key events, not as text, so we don't change its input settings. Windows still catches Ctrl+C, and we pass it to the guest. We do turn on codes for the output, and restore the setting at the end.
- If 65536 characters wait for a stuck guest, new keys are lost. Waiting for room would make Ctrl+Alt+C stop working.
- Linux needs `tsc=reliable`. Without it, it never trusts the CPU's clock, stays in its simplest timer mode and wakes up 1000 times per second. An idle guest used 10% of a CPU.
- A test that fakes keys must give them scan codes. Otherwise Windows joins different keys into one.
- Keep all WHP calls in `hypervisor.c`, `hypervisor_cpu.c` and `hypervisor_emulator.c`, so we can switch to Linux KVM later.
- C instead of Rust: same running speed, much faster builds on this CPU, and the guides use C.
- The LC-3 follows <https://www.jmeiners.com/lc3-vm/>, but is split so that tests can use a fake keyboard and screen.
