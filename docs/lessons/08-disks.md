# Lesson 8: your own FreeDOS

The VM can have two disks now, and it restarts like a real PC. That's enough to install a system: one disk has the installer, and the other one is empty.

## A disk is a file

A disk is a long row of **sectors**, pieces of 512 bytes. In our file, sector 0 is the first 512 bytes, sector 1 the next 512, and so on. An empty disk is a file full of zeros. Windows can remember "here are 400 MB of zeros" without writing them, so a new disk takes almost no space. It's called a **sparse** file. See `disk_file_create` in [disk_file.c](../../vm/disk_file.c).

A system needs two more things on it:

| Step | What it writes |
|---|---|
| **Partition** (`fdisk`) | A small table in sector 0: "from here to there is drive D:" |
| **Format** (`format`) | An empty list of files, in that part |

## What does a restart forget?

`machine_reset` in [machine.c](../../vm/machine.c) makes the PC new:

| Forgets | Keeps |
|---|---|
| The memory, the CPU and most devices | The disks |
| The BIOS's variables | The memory of the clock chip, because it has a battery |

The guest has two ways to ask for a restart. The polite one is a command to the keyboard chip, because in 1984 that chip had a free wire to the CPU. The other one is to crash so badly that the CPU can't go on. A real PC then restarts, so now ours does too.

## A bug we had

First, we threw the virtual CPU away at each restart and asked Windows for a new one. That's the simplest idea, but Windows refused: `error 0x80070057`, "a parameter is wrong". A VM can't get the same CPU twice. So now we keep it, and write the starting value into its registers. See `clear_cpu` in [hypervisor.c](../../vm/hypervisor.c).

We found it with a BIOS of 50 bytes that only counts and restarts. It's still in `test.ps1`. When something big fails, try to make the smallest thing that fails in the same way.

## Try it: install FreeDOS

```powershell
.\build.ps1
.\build\vm.exe --new-disk pc\my-dos.img 500
.\build\vm.exe --disk pc\FD14LITE.img --disk pc\my-dos.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

1. Choose English, and then "No - Return to DOS". The installer can't prepare an empty disk here: it puts its own temporary disk at `D:` first, and then it gets confused.
2. Type `fdisk /auto 2` to make the partition on disk 2. Then type `reboot`. The VM restarts by itself.
3. Choose English, and then "Yes". From here on, "No" is often the chosen answer, so look before you press Enter. Say yes to format `D:`, choose your keyboard and "Plain DOS system", and install. That takes about half a minute.
4. When it asks for a restart, close the window instead. You don't need the installer anymore.

Now start your own disk. It's `C:` this time, because it's the only one:

```powershell
.\build\vm.exe --disk pc\my-dos.img --screen pc\vgabios-stdvga.bin --bios pc\bios-256k.bin
```

Type `time /d`, and compare it with the clock of Windows. To turn the VM off, type `shutdown` ([lesson 14](14-acpi.md) explains how that works), or close the window.

## What comes next

DOS only shows text. In the next step, the graphics card learns to show pixels, and KolibriOS shows a desktop.
