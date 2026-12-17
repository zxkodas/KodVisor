# Lesson 4: A network card

Linux can now talk to another computer. That computer is our own program.

## A device without ports

Until now, the guest talked to devices through ports, with two special instructions. The network card is different: it has a **memory address**, `0xD0000000`, where there is no RAM. This is called MMIO.

The guest uses a normal instruction, and WHP stops because that memory doesn't exist. But WHP only says which address. It doesn't say which register holds the value, and many instructions can use memory. Windows includes an **emulator** that reads the instruction and does its work. It asks us for the value. See `use_memory` in [hypervisor.c](../../vm/hypervisor.c).

## Lists instead of registers

Each stop costs time, so sending a packet byte by byte would be very slow. The card follows **virtio**, a standard made for VMs. The guest leaves the packets in its own memory, and writes in a list where they are. Then one stop is enough: "look at the list". We read the packets directly, because the guest's RAM is also our memory.

We can't trust that list. A guest with a mistake could write an address outside its RAM, and we would read or change our own program. So every address goes through `guest_memory` in [netcard.c](../../vm/netcard.c), which checks it.

The part of Linux that knows how to use the card is a **driver**, `virtio_net`. [initramfs/init](../../initramfs/init) loads it.

## What ping does

1. Linux wants to reach the **IP** address 10.0.2.2, but a card only understands **MAC** addresses. So it asks everyone: "who has 10.0.2.2?" That question is called ARP.
2. We answer with our MAC.
3. Linux sends "are you there?" with some bytes. That's ICMP.
4. We swap the two addresses and send the same bytes back.

All of that is in [network.c](../../vm/network.c), and no packet leaves the PC yet.

## Try it

```powershell
.\build\vm.exe .\linux\vmlinuz-virt .\build\initramfs.cpio
```

| Type this | To see |
|---|---|
| `ping 10.0.2.2` | The answers from our program. Ctrl+C stops it |
| `ping -c 2 10.0.2.99` | What happens when nobody has that address |
| `ip addr` | The card, `eth0`, with its MAC and its IP |
| `ip neigh` | The MACs that Linux learned by asking. Try it before and after a `ping` |
| `cat /proc/interrupts` | The line `virtio0` counts our calls |

Then change something: in `network.c`, the answer to a ping has `to[IP_TIME_LEFT] = 64`. Write another number up to 255, run `.\build.ps1`, and look for it in what `ping` prints.

## What comes next

10.0.2.2 will become a door. When the guest wants to talk to the internet, our program will open a normal Windows connection and carry the data between both.
