// Puts a Linux kernel in the guest's memory, the way a boot loader does.
#ifndef LINUX_H
#define LINUX_H

#include "hypervisor.h"

// Is this file a Linux kernel?
bool linux_is_kernel(const uint8_t *file, size_t size);

// Copies the kernel into memory and changes "start" so that the CPU begins there.
// Call boot_prepare first, because Linux also needs its tables.
// The initramfs is a small disk in memory with the first programs. Its size can be 0.
// The command line is text with options for the kernel.
// Returns NULL, or what went wrong.
const char *linux_load(uint8_t *memory, size_t memory_size,
                       const uint8_t *kernel, size_t kernel_size,
                       const uint8_t *initramfs, size_t initramfs_size,
                       const char *command_line, HvStart *start);

#endif
