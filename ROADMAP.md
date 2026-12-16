# Roadmap

## Now

- [x] **Stage 0:** done. This PC can run our own hypervisor through AEHD. `build\check-hypervisor.exe` proves it.
- [ ] **Stage 1, last step:** download 2048 and Rogue into `lc3/games/` (ask first), then the user plays 2048.

**Waiting:** the user is going to reinstall with an official Windows (not Home). Don't start stage 2 before that. Afterwards:
1. Install Visual Studio Build Tools 2022 (C++ tools) and Git, then run `.\test.ps1`. Its AEHD check will fail, which is expected.
2. Turn on Windows Hypervisor Platform and restart.
3. Use it for stage 2 instead of AEHD, because Microsoft still supports it. Port `tools/check-hypervisor.c` first.

**Next:** write a short plan for stage 2. Start from `tools/check-hypervisor.c`, which already runs a few guest instructions.

## Stages

| # | What we build | Tested with | Passes when | State |
|---|---|---|---|---|
| 0 | Setup and hypervisor check | - | We know whether this Windows can run a hypervisor | Done: it can |
| 1 | LC-3 virtual machine | Own programs, 2048, Rogue | The user can play 2048 | Built, tests pass, games left |
| 2 | First real hypervisor | A mini OS we write | It prints, reads the keyboard and keeps time | |
| 3 | Hardware for Linux | Linux with BusyBox, Alpine's kernel | Commands work in a Linux shell | |
| 4 | BIOS, disks, window with a screen | FreeDOS, KolibriOS | Both start, KolibriOS shows its desktop | |
| 5 | More complete PC hardware | ReactOS, Windows 2000 or XP | Windows installs and reaches the desktop | |
| 6 | The app: VM list, settings, network, UEFI | Alpine, Debian, Debian with a desktop | Debian is installed using only the app | |
| 7 | Modern Windows | Windows 10, Windows 11 as a bonus | Windows 10 installs and is usable | |

## Known problems

- **Windows Hypervisor Platform is missing** (2026-12-16). This is MiniOS11 LTSC-24H2 v26.0 by DProjects, a trimmed-down Windows without the packages for it. We don't need it: see AEHD under "Decisions". Don't investigate again.
- **AEHD loses Google's support on 2026-12-31.** The installed driver isn't expected to stop working that day, but it gets no more fixes. Its installer is in the Android SDK folder, under `extras\google\Android_Emulator_Hypervisor_Driver`. Keep a copy.
- **AEHD needs Hyper-V to be off.** It's off now.
## Facts about this PC

- Dell Latitude 3510, 2 cores, 4 threads, 8 GB of RAM, Windows Enterprise LTSC 2024.
- The CPU is Intel, even though Windows shows the name "AMD Ryzen 7 5700X". Virtualization is on in the BIOS.

## Decisions

- **Hypervisor: AEHD 2.2**, Google's driver for the Android emulator, already installed with a valid signature. It's Linux's KVM ported to Windows, so KVM guides apply. It emulates the interrupt controllers (PIC, IOAPIC, LAPIC). No timer chip (PIT) was found in its source, so we'll probably write that.
- Keep all AEHD calls in one small file, so we can switch to Windows Hypervisor Platform or Linux KVM later.
- C instead of Rust: same running speed, much faster builds on this CPU, and the guides use C.
- The LC-3 follows <https://www.jmeiners.com/lc3-vm/>, but is split so that tests can use a fake keyboard and screen.
