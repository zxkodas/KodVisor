# Lesson 13: Windows XP

Windows XP with Service Pack 3 (32-bit) installs from its CD and shows its desktop. You bring the CD image, as `pc\windows.iso`, and your own product key. Nothing here downloads them.

## Installing it

```
build\vm.exe --new-disk pc\windows.img 4000
build\vm.exe --disk pc\windows.img --cd pc\windows.iso --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

1. The empty disk can't start, so the CD does. This part has blue text screens. It makes a partition, formats it and copies files to it.
2. The PC restarts, now from the disk. The CD can stay in, because the BIOS tries the disk first. This part has windows, and asks for your name and the product key.
3. After another restart comes the desktop. From then on, start it without the CD:

```
build\vm.exe --disk pc\windows.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

Shut XP down from its own menu before you close the window. Closing the window is like pulling the plug.

## How we found what was missing

When Windows can't go on, it shows a blue screen with a **stop code**. `STOP: 0x7E` means that a driver made a mistake that nobody handled. The numbers after it say which mistake, at which instruction, and where in memory Windows saved the CPU's registers. So a blue screen is a clue. Three things were missing, and none was in the CD drive.

1. **A promise that wasn't true.** A program asks the CPU what it can do with the instruction `cpuid`. Our hypervisor's answer included **machine check**, the way a CPU reports that it is broken. But it refused the CPU registers that belong to it. XP believed the promise, used them and crashed. Now `cpuid` doesn't offer it.
2. **Registers that only some CPUs have.** A CPU has hundreds of special registers, called **MSRs**. XP saw an Intel CPU and read number 0x17, which every real one has. The hypervisor doesn't know it, so XP crashed. Now an unknown register reads as 0, and writing to it does nothing. Both answers are in [hypervisor_cpu.c](../../vm/hypervisor_cpu.c).
3. **The old way to name a sector.** Today a disk's sectors are numbered 0, 1, 2 and so on. Old programs say where a sector is instead: which circle (**cylinder**), which side of which plate (**head**), and which place on the circle (**sector**, counted from 1). On our small disk, XP does that too. The formula is in `find_sector`, in [disk.c](../../vm/disk.c):

```
number = (cylinder * heads + head) * sectors_per_track + sector - 1
```

The lesson behind the first two: a guest looks at what the PC says about itself, and trusts it. It's better to offer less than to offer something that doesn't work.

## The tests

`test.ps1` starts a tiny BIOS that asks the CPU the same questions as XP, and `vm/tests_disk.c` tries the old addresses. [tests_xp.c](../../vm/tests_xp.c) starts a copy of `pc\windows.img` and waits for the start button, which takes about a minute. Then it checks the taskbar, the blue sky and the green hill, and waits until XP has nothing to do and the VM rests.

It works with any screen size. It only looks at the left half, because balloons appear near the clock. If you choose another picture for the desktop or another style for the windows, it fails.

ReactOS and XP start at the same time in `test.ps1`. For that, each test program makes its own hidden desktop.

## Try it

Take `ABILITY_MACHINE_CHECK` out of the line with `rdx &=` in `hypervisor_cpu.c`, build, and start XP from a **copy** of its disk. Which stop code do you get? Then put it back.

## Left for later

An XP that was installed before [lesson 14](14-acpi.md) can't turn the PC off. That needs **ACPI**. Without it, setup chose "Standard PC", and it makes that choice only once. There's no network either, because XP has no driver for our network card.
