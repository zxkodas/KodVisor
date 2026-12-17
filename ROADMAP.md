# Roadmap

## Now

- [x] **Stage 0:** done. This PC can run our own hypervisor through Windows Hypervisor Platform (WHP). `build\check-hypervisor.exe` proves it.
- [x] **Stage 1:** done. The user played 2048 and Rogue on our LC-3. The games are in `lc3/games/`, which Git ignores; they come from <https://www.jmeiners.com/lc3-vm/supplies/>.
- [ ] **Stage 2:** our mini OS (`minios/`) runs in our own VM (`vm/`). Try it with `build\vm.exe build\minios.bin`.
  - [x] **2.1 It prints.** The guest starts in 64-bit mode at 1 MiB and prints through a serial port. If it crashes, `vm.exe` says where.
  - [ ] **2.2 It keeps time.**
    - Write the PIC (tells the CPU "a device needs you") and the PIT (timer) as plain C, like `vm/serial.c`, with fake-clock tests in `vm/tests.c`.
    - Deliver interrupts to the guest. If it can't accept one yet, ask WHP to stop when it can (`WHvX64RegisterDeliverabilityNotifications`).
    - Rest while the guest is halted. Halted with interrupts disabled means off. Today every halt means off.
    - A helper thread interrupts a busy guest when a tick is due (`WHvCancelRunVirtualProcessor`). Late ticks are delivered afterwards, not lost.
    - The mini OS's interrupt code must save every register that C may change, including the SSE ones.
    - Test: the guest waits 1 second halted and 1 second busy, and `test.ps1` compares that with the real clock.
  - [ ] **2.3 It reads the keyboard.**
    - Serial input with its interrupt (IRQ 4) and a keyboard thread. A key waits until the guest has read the previous one. Ctrl+C closes the VM.
    - A prompt with backspace and the commands `help`, `echo`, `time`, `wait`, `exit`.
    - Lesson `docs/lessons/02-hypervisor.md`. Test by piping commands in, then the user tries it.

**Next:** step 2.2. The plan for stage 2 is approved, so start building.


## Stages

| # | What we build | Tested with | Passes when | State |
|---|---|---|---|---|
| 0 | Setup and hypervisor check | - | We know whether this Windows can run a hypervisor | Done: it can |
| 1 | LC-3 virtual machine | Own programs, 2048, Rogue | The user can play 2048 | Done |
| 2 | First real hypervisor | A mini OS we write | It prints, reads the keyboard and keeps time | In progress |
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
- WHP does move RIP past `hlt` by itself. We measured it.
- Keep all WHP calls in one small file, so we can switch to Linux KVM later.
- C instead of Rust: same running speed, much faster builds on this CPU, and the guides use C.
- The LC-3 follows <https://www.jmeiners.com/lc3-vm/>, but is split so that tests can use a fake keyboard and screen.
