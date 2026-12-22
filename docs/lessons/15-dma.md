# Lesson 15: DMA, or letting the disk do the carrying

## The slow way

Until now, every byte of a disk went through the CPU. The guest asks for a sector, and then
reads the **data port** 256 times, 2 bytes each time. This is called **PIO** (programmed
input/output): the program does the moving.

On a real PC that keeps the CPU busy. In a VM it's much worse. Each time the guest touches a
port, the real CPU leaves the guest, Windows calls our program, we answer, and the guest goes on.
That round trip is an **exit**, and it costs far more than the 2 bytes are worth.

## The fast way

**DMA** (direct memory access) means that the disk writes to the memory itself. The guest only
says where. Then a few exits are enough for 128 KiB, instead of thousands.

The part that moves the bytes is the **bus master**, inside the IDE chip (`vm/disk_dma.c`).
The guest does this:

1. It writes a list in its memory: "put 4096 bytes here, then 8192 bytes there". The list is
   the **PRD table**. A list is needed because the pieces of one file can be far apart in memory.
2. It writes the address of the list to the bus master.
3. It gives the disk a command, `READ DMA` or `WRITE DMA`.
4. It sets the **start** bit of the bus master.
5. It does something else, until the disk's interrupt says that everything has moved.

For us, "moving" is one `memcpy`, because the guest's memory is a big array in our program. So
we do it at once, when the guest has done both step 3 and step 4, in either order
(`disk_dma_run`).

## Never trust an address from the guest

The list has addresses that the guest chose. A broken or bad guest could name one outside its
memory. Without a check, `memcpy` would then change our own program. So `move` checks every
address and size before it copies. `vm/tests_dma.c` tries a wrong one.

## Telling the guest

A guest only uses DMA if the disk says that it can, in its answer to `IDENTIFY`. There it also
names the speeds, and the guest picks one with `SET FEATURES`. In a VM the speed changes nothing,
but a driver expects to find the one that it chose.

The CD drive does the same. Its commands travel in packets, and one bit says "answer by DMA".

## What we got

Windows XP used to need about a minute to start. Now it needs less than half a minute. Nothing
in XP was changed: it saw a better disk and used it.
