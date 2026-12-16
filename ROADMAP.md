# Roadmap

## Now

- [x] **Stage 0:** done. This Windows cannot run a hypervisor. See "Known problems".
- [ ] **Stage 1, last step:** download 2048 and Rogue into `lc3/games/` (ask first), then the user plays 2048.

**Next:** the user chooses where stage 2 runs (see "Known problems"), then write a short plan for it.

## Stages

| # | What we build | Tested with | Passes when | State |
|---|---|---|---|---|
| 0 | Setup and hypervisor check | - | We know whether this Windows can run a hypervisor | Done: it can't |
| 1 | LC-3 virtual machine | Own programs, 2048, Rogue | The user can play 2048 | Built, tests pass, games left |
| 2 | First real hypervisor | A mini OS we write | It prints, reads the keyboard and keeps time | |
| 3 | Hardware for Linux | Linux with BusyBox, Alpine's kernel | Commands work in a Linux shell | |
| 4 | BIOS, disks, window with a screen | FreeDOS, KolibriOS | Both start, KolibriOS shows its desktop | |
| 5 | More complete PC hardware | ReactOS, Windows 2000 or XP | Windows installs and reaches the desktop | |
| 6 | The app: VM list, settings, network, UEFI | Alpine, Debian, Debian with a desktop | Debian is installed using only the app | |
| 7 | Modern Windows | Windows 10, Windows 11 as a bonus | Windows 10 installs and is usable | |

## Known problems

- **Windows Hypervisor Platform can't be turned on** (2026-12-16). This is MiniOS11 LTSC-24H2 v26.0 by DProjects, a trimmed-down Windows. The packages that define the feature are gone, and so are Hyper-V, Virtual Machine Platform and WSL. Don't investigate again or copy the files in by hand.
  - Suggested: use Linux with KVM, first inside VirtualBox with nested virtualization (not tested on this PC), later on a real disk.
  - Alternative: install an official Windows. The feature then exists, and the app stays a Windows app.

## Facts about this PC

- Dell Latitude 3510, 2 cores, 4 threads, 8 GB of RAM, Windows Enterprise LTSC 2024.
- The CPU is Intel, even though Windows shows the name "AMD Ryzen 7 5700X". Virtualization is on in the BIOS.

## Decisions

- C instead of Rust: same running speed, much faster builds on this CPU, and the guides use C.
- The LC-3 follows <https://www.jmeiners.com/lc3-vm/>, but is split so that tests can use a fake keyboard and screen.
