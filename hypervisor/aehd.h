// How our program talks to AEHD, Google's Android Emulator Hypervisor Driver.
// AEHD is Linux's KVM ported to Windows. It lets a normal program run guest
// code on the real CPU. The numbers and layouts below must match the driver:
// https://github.com/google/android-emulator-hypervisor-driver
// (include/uapi/linux/kvm.h and arch/x86/include/uapi/asm/kvm.h, version 2.2)
#ifndef AEHD_H
#define AEHD_H

#include <stddef.h>
#include <stdint.h>
#include <windows.h>
#include <winioctl.h>

#define AEHD_DEVICE L"\\\\.\\AEHD"

// Programs give a driver orders by number.
#define AEHD_ORDER(n) ((DWORD)CTL_CODE(0xE3E3u, (n), METHOD_BUFFERED, FILE_ANY_ACCESS))
#define AEHD_GET_API_VERSION AEHD_ORDER(0x00)
#define AEHD_CREATE_VM AEHD_ORDER(0x01)
#define AEHD_CREATE_VCPU AEHD_ORDER(0x41)
#define AEHD_SET_USER_MEMORY_REGION AEHD_ORDER(0x46)
#define AEHD_SET_TSS_ADDR AEHD_ORDER(0x47)
#define AEHD_SET_IDENTITY_MAP_ADDR AEHD_ORDER(0x48)
#define AEHD_RUN AEHD_ORDER(0x80)
#define AEHD_GET_REGS AEHD_ORDER(0x81)
#define AEHD_SET_REGS AEHD_ORDER(0x82)
#define AEHD_GET_SREGS AEHD_ORDER(0x83)
#define AEHD_SET_SREGS AEHD_ORDER(0x84)
#define AEHD_VCPU_MMAP AEHD_ORDER(0x87)

// Why the guest stopped and gave control back to us.
enum {
    AEHD_EXIT_IO = 2,    // it talked to a device
    AEHD_EXIT_HLT = 5,   // it has nothing to do
    AEHD_EXIT_INTR = 10  // the driver just wants us to check in; run again
};

typedef struct {
    uint32_t slot;
    uint32_t flags;
    uint64_t guest_address; // where the guest sees this memory
    uint64_t size;
    uint64_t our_address;   // where it really is, inside our program
} AehdMemory;

typedef struct {
    uint64_t rax, rbx, rcx, rdx, rsi, rdi, rsp, rbp;
    uint64_t r8, r9, r10, r11, r12, r13, r14, r15;
    uint64_t rip, rflags;
} AehdRegs;

typedef struct {
    uint64_t base;
    uint32_t limit;
    uint16_t selector;
    uint8_t type, present, dpl, db, s, l, g, avl, unusable, padding;
} AehdSegment;

typedef struct {
    uint64_t base;
    uint16_t limit;
    uint16_t padding[3];
} AehdTable;

typedef struct {
    AehdSegment cs, ds, es, fs, gs, ss, tr, ldt;
    AehdTable gdt, idt;
    uint64_t cr0, cr2, cr3, cr4, cr8, efer, apic_base;
    uint64_t interrupt_bitmap[4];
} AehdSregs;

// The driver shares this with us. It explains each stop. Only the part we use.
typedef struct {
    uint8_t request_interrupt_window, user_event_pending, padding1[6];
    uint32_t exit_reason;
    uint8_t ready_for_interrupt, if_flag;
    uint16_t flags;
    uint64_t cr8, apic_base;
    struct {
        uint8_t is_out, size;
        uint16_t port;
        uint32_t count;
        uint64_t data_offset; // where the data is, counted from this struct's start
    } io;
} AehdRun;

_Static_assert(sizeof(AehdMemory) == 32, "must match the driver");
_Static_assert(sizeof(AehdRegs) == 144, "must match the driver");
_Static_assert(sizeof(AehdSegment) == 24, "must match the driver");
_Static_assert(sizeof(AehdSregs) == 312, "must match the driver");
_Static_assert(offsetof(AehdRun, io) == 32, "must match the driver");

#endif
