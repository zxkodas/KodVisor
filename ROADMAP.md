# Roadmap

## Now

- [x] **Stage 0:** done. This PC can run our own hypervisor through Windows Hypervisor Platform (WHP). `build\check-hypervisor.exe` proves it.
- [x] **Stage 1:** done. The user played 2048 and Rogue on our LC-3. The games are in `lc3/games/`, which Git ignores; they come from <https://www.jmeiners.com/lc3-vm/supplies/>.
- [x] **Stage 2:** done. The user tried it. KodasOS, our own small OS (`kodasos/`), runs in our own VM (`vm/`). Try it with `build\vm.exe build\kodasos.bin`.
  - [x] **2.1 It prints.** KodasOS starts in 64-bit mode at 1 MiB and prints through a serial port. If it crashes, `vm.exe` says where.
  - [x] **2.2 It keeps time.** The timer interrupts the guest 100 times per second (`vm/pit.c`, `vm/pic.c`). An idle guest uses no CPU. Late ticks arrive afterwards. `test.ps1` compares the guest with the real clock.
  - [x] **2.3 It reads the keyboard.** A prompt with the commands `help`, `echo`, `time`, `wait`, `test` and `exit`. Ctrl+C closes the VM. The lesson is `docs/lessons/02-hypervisor.md`.

- [ ] **Stage 3:** Linux in our VM. The plan is approved.
  - [x] **3.1 Linux says its first words.** `tools/get-linux.ps1` downloads the kernel, and `vm/linux.c` loads it. Try it with `build\vm.exe linux\vmlinuz-virt`. It already starts completely and stops because it has no disk.
  - [ ] **3.2 Linux starts without complaints.** These are still missing:
    - `vm/pit.c`: one-shot mode, reading the counter, and counter 2 with port 0x61. Linux says `Unable to calibrate against PIT`, so it doesn't know the CPU's speed and can't use its best clock (the TSC).
    - `vm/serial.c`: say why it interrupts (the IIR register), interrupt when it's ready to send, remember its settings, and look like a 16550A.
    - New `vm/rtc.c`, the clock with the date (ports 0x70 and 0x71). Linux says `Unable to read current time from RTC`.
    - `vm/machine.c`: writing 0xFE to port 0x64 restarts a PC. End with `[the guest restarted]`, and add `panic=-1` to the Linux options.
    - Passes when those two complaints are gone, and Linux restarts after `Unable to mount root fs`. Add unit tests for each device.
  - [ ] **3.3 A shell you can use.**
    - New `tools/make-initramfs.ps1`: packs BusyBox (already in `linux/`) and an `init` script into a cpio file. `build.ps1` calls it.
    - `vm/keyboard.c`: codes for the arrows, Home, End and Delete. Ctrl+C goes to the guest, through `SetConsoleCtrlHandler`. Ctrl+Alt+C closes the VM, even if the guest is stuck. The user chose this.
    - `vm/main.c`: turn on colors and cursor codes in the console, and restore the old setting at the end.
    - `test.ps1` checks `echo`, `ls`, `uname`, `date`, `sleep 1`, Ctrl+C, an idle shell that rests, and `poweroff`. `Test-Guest` must learn to wait for the prompt before it types.
    - Lesson `docs/lessons/03-linux.md`. Then the user tries it, with `top` and `vi` too.

**Next:** step 3.2.


## Stages

| # | What we build | Tested with | Passes when | State |
|---|---|---|---|---|
| 0 | Setup and hypervisor check | - | We know whether this Windows can run a hypervisor | Done: it can |
| 1 | LC-3 virtual machine | Own programs, 2048, Rogue | The user can play 2048 | Done |
| 2 | First real hypervisor | KodasOS, a small OS we write | It prints, reads the keyboard and keeps time | Done |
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
- **Linux uses our PIC and PIT, without a LAPIC, ACPI or PCI.** It accepts that. The LAPIC and IOAPIC wait until a guest needs them (stage 5 or 7).
- WHP tells the guest that it has a LAPIC, and doesn't tell it that it's in a VM. `hypervisor.c` corrects both by stopping at `cpuid`. The simpler way, `CpuidResultList2`, doesn't exist in this Windows.
- WHP doesn't tell the guest the CPU's speed either (`cpuid` 0x15 and 0x16 are 0). WHP's `ProcessorClockFrequency` knows it: 2592007152 Hz. If Linux measures it badly with the PIT, answer `cpuid` 0x15 with that.
- Alpine's kernel has no `earlyprintk`. Use `earlycon` to see early messages.
- The Linux files aren't in Git. `get-linux.ps1` checks their hashes. If Alpine deletes one, keep the copy in `linux/` or change the version.
- The guest's clock stops while the PC is suspended, so it doesn't have to catch up with hours of ticks.
- The PIT only has counter 0, can't be read, and only does the modes that repeat. Linux (stage 3) will probably need more.
- The console is read as key events, not as text. So we never change its settings, and Ctrl+C works even if the guest is stuck.
- Keep all WHP calls in one small file, so we can switch to Linux KVM later.
- C instead of Rust: same running speed, much faster builds on this CPU, and the guides use C.
- The LC-3 follows <https://www.jmeiners.com/lc3-vm/>, but is split so that tests can use a fake keyboard and screen.
