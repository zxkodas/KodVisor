# Roadmap

## Now

- [x] **Stage 0:** done. This PC can run our own hypervisor through Windows Hypervisor Platform (WHP). `build\check-hypervisor.exe` proves it.
- [x] **Stage 1:** done. The user played 2048 and Rogue on our LC-3. The games are in `lc3/games/`, which Git ignores; they come from <https://www.jmeiners.com/lc3-vm/supplies/>.

**Next:** write a short plan for stage 2. Start from `tools/check-hypervisor.c`, which already runs a few guest instructions.

## Stages

| # | What we build | Tested with | Passes when | State |
|---|---|---|---|---|
| 0 | Setup and hypervisor check | - | We know whether this Windows can run a hypervisor | Done: it can |
| 1 | LC-3 virtual machine | Own programs, 2048, Rogue | The user can play 2048 | Done |
| 2 | First real hypervisor | A mini OS we write | It prints, reads the keyboard and keeps time | |
| 3 | Hardware for Linux | Linux with BusyBox, Alpine's kernel | Commands work in a Linux shell | |
| 4 | BIOS, disks, window with a screen | FreeDOS, KolibriOS | Both start, KolibriOS shows its desktop | |
| 5 | More complete PC hardware | ReactOS, Windows 2000 or XP | Windows installs and reaches the desktop | |
| 6 | The app: VM list, settings, network, UEFI | Alpine, Debian, Debian with a desktop | Debian is installed using only the app | |
| 7 | Modern Windows | Windows 10, Windows 11 as a bonus | Windows 10 installs and is usable | |

## Known problems

None.

## Facts about this PC

- Dell Latitude 3510, Intel Core i3-10110U, 2 cores, 4 threads, 8 GB of RAM.
- Windows 10 IoT Enterprise LTSC 2021 (19044), reinstalled in December 2026. Windows Hypervisor Platform is on.
- Visual Studio Build Tools 2022 with the C++ tools, AddressSanitizer and the Windows SDK 22621.

## Decisions

- **Hypervisor: Windows Hypervisor Platform**, which is part of Windows and supported by Microsoft. It replaced AEHD, Google's driver, on 2026-12-17.
- WHP can emulate each CPU's own interrupt controller (LAPIC). It doesn't emulate the PIC, the IOAPIC or the timer chip (PIT), so we'll write the ones we need.
- WHP stops on an I/O instruction, not after it. Our code must move RIP (the address of the next instruction) forward itself.
- Keep all WHP calls in one small file, so we can switch to Linux KVM later.
- C instead of Rust: same running speed, much faster builds on this CPU, and the guides use C.
- The LC-3 follows <https://www.jmeiners.com/lc3-vm/>, but is split so that tests can use a fake keyboard and screen.
