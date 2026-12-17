# Lesson 3: Linux in our VM

Linux is a real system that billions of devices use, and it was never written for us. We don't change it. We only act like a PC well enough that it doesn't notice.

## The trip to a shell

1. **Load.** [linux.c](../../vm/linux.c) puts the kernel and the initramfs in the guest's memory. It also leaves a page of facts, such as how much memory there is. On a real PC, a program called a boot loader does this.
2. **Start.** The **kernel** is the core of Linux: it shares the CPU, the memory and the devices between programs. It looks for hardware, and each answer comes from our C code.
3. **Unpack.** The kernel has no commands of its own. It finds them in the **initramfs**, a set of files that it unpacks into memory. So we don't need a disk yet.
4. **Run `/init`.** That's process number 1, and it's our own script: [initramfs/init](../../initramfs/init). It prepares some folders and starts the shell.

The **shell** is the program that shows `vm:~#` and runs what you type. Here the shell and most commands are one program: BusyBox. It comes with **Alpine**, a small Linux **distribution**: a kernel plus the programs that make it useful.

The initramfs is two archives, one after the other: Alpine's files and ours. [make-initramfs.ps1](../../tools/make-initramfs.ps1) packs them.

## Keys that aren't letters

A serial port only carries characters, and the Up arrow has none. Old terminals solved that by sending several: Escape, `[` and `A`. Linux still expects exactly that, so [keyboard.c](../../vm/keyboard.c) has a small table.

It works in the other direction too. To show a blue folder, `ls` prints Escape, `[1;34m` and the name. The Windows console obeys these codes if we ask it to ([main.c](../../vm/main.c)).

Ctrl+C is also a character: number 3. The kernel doesn't give it to the program. It stops the program instead.

## A trap: clocks that nobody trusts

Everything worked, but Linux used 10% of a CPU while doing nothing. It was waking up 1000 times per second.

When Linux has nothing to do, it can ask the timer for a single, later interrupt. It only does that if it has a precise clock. The CPU has one, but Linux wants to compare it with a second precise clock before it trusts it, and our VM has none. The option `tsc=reliable` says "trust it", and then Linux rests.

No message said that anything was wrong. We only found it because a test measures how much CPU an idle guest uses.

## Try it

```powershell
.\build\vm.exe .\linux\vmlinuz-virt .\build\initramfs.cpio
```

| Type this | To see |
|---|---|
| `neofetch` | Facts about your VM, next to Alpine's logo. `neofetch --ascii_distro debian` borrows another logo |
| `ls -l /` | The files of this Linux |
| `ps` | What is running. Find number 1 |
| `top` | The same, live. `q` closes it |
| `cat /proc/interrupts` | How many times each device interrupted. Run it twice. Which lines grew? |
| `vi /tmp/note` | An editor. `i` to write, Escape to stop writing, `:wq` and Enter to save and leave |
| `sleep 100` | Nothing, until you press Ctrl+C |
| `poweroff` | The end |

If your window isn't 80 characters wide, long lines look wrong. Type `resize` and Linux asks the console for its size.

Ctrl+Alt+C closes the VM, even if the guest is stuck. Use the left Alt key.

Everything you save disappears when the VM closes, because it was only in memory. To see why, read `initramfs/init` again: no line uses a disk.

Then add your own command. Put this line in `initramfs/init`, above `hostname vm`:

```sh
echo 'echo Hello from my own command' > /bin/hello; chmod +x /bin/hello
```

Run `.\build.ps1`, start Linux and type `hello`.

## What comes next

We put Linux in memory ourselves, which only works because we know its format. In stage 4 the guest starts as on a real PC: a BIOS reads the first piece of a disk and runs it. And it will have a screen instead of only text through a serial port.
