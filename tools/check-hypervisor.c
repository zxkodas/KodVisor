// Answers one question: can this PC run our own hypervisor?
// It creates a tiny virtual machine and lets the real CPU calculate 2 + 3 in it.
#include <stddef.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include "../hypervisor/aehd.h"

#define CODE_ADDRESS 0x1000
#define MEMORY_SIZE 0x10000

static const uint8_t guest_code[] = {
    0xBA, 0xF8, 0x03, // mov dx, 0x3F8   the usual address of a serial port
    0x00, 0xD8,       // add al, bl      2 + 3
    0x04, 0x30,       // add al, '0'     turn the number into a character
    0xEE,             // out dx, al      send it to the "device": our program
    0xF4              // hlt             done
};

static bool order(HANDLE target, DWORD number, void *in, DWORD in_size, void *out, DWORD out_size)
{
    DWORD returned = 0;
    return DeviceIoControl(target, number, in, in_size, out, out_size, &returned, NULL) != 0;
}

static int fail(const char *step)
{
    printf("NO: %s failed (Windows error %lu).\n", step, GetLastError());
    return 1;
}

int main(void)
{
    HANDLE driver = CreateFileW(AEHD_DEVICE, GENERIC_READ | GENERIC_WRITE, 0, NULL,
                                OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, NULL);
    if (driver == INVALID_HANDLE_VALUE) return fail("opening the AEHD driver");

    int32_t version = 0;
    if (!order(driver, AEHD_GET_API_VERSION, NULL, 0, &version, sizeof(version))) {
        return fail("asking the driver's version");
    }
    printf("AEHD driver version %d.%d\n", version >> 16, version & 0xFFFF);

    HANDLE vm = NULL;
    if (!order(driver, AEHD_CREATE_VM, NULL, 0, &vm, sizeof(vm))) return fail("creating a VM");

    // Intel CPUs need a little guest memory for themselves. These addresses are
    // far above our guest's memory, so they never collide with it.
    uint64_t tss = 0xFFFBD000, identity_map = 0xFFFBC000;
    if (!order(vm, AEHD_SET_IDENTITY_MAP_ADDR, &identity_map, sizeof(identity_map), NULL, 0) ||
        !order(vm, AEHD_SET_TSS_ADDR, &tss, sizeof(tss), NULL, 0)) {
        return fail("preparing the VM");
    }

    uint8_t *memory = VirtualAlloc(NULL, MEMORY_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!memory) return fail("getting memory");
    memcpy(memory + CODE_ADDRESS, guest_code, sizeof(guest_code));
    AehdMemory region = {.guest_address = 0, .size = MEMORY_SIZE, .our_address = (uintptr_t)memory};
    if (!order(vm, AEHD_SET_USER_MEMORY_REGION, &region, sizeof(region), NULL, 0)) {
        return fail("giving memory to the VM");
    }

    int32_t cpu_number = 0;
    HANDLE cpu = NULL;
    if (!order(vm, AEHD_CREATE_VCPU, &cpu_number, sizeof(cpu_number), &cpu, sizeof(cpu))) {
        return fail("creating a virtual CPU");
    }
    AehdRun *run = NULL;
    if (!order(cpu, AEHD_VCPU_MMAP, NULL, 0, &run, sizeof(run))) return fail("sharing the CPU's state");

    AehdSregs sregs;
    if (!order(cpu, AEHD_GET_SREGS, NULL, 0, &sregs, sizeof(sregs))) return fail("reading registers");
    sregs.cs.base = 0;
    sregs.cs.selector = 0;
    AehdRegs regs = {.rax = 2, .rbx = 3, .rip = CODE_ADDRESS, .rflags = 2}; // bit 1 is always on
    if (!order(cpu, AEHD_SET_SREGS, &sregs, sizeof(sregs), NULL, 0) ||
        !order(cpu, AEHD_SET_REGS, &regs, sizeof(regs), NULL, 0)) {
        return fail("setting registers");
    }

    char answer = 0;
    for (int stops = 0; stops < 100; stops++) {
        if (!order(cpu, AEHD_RUN, NULL, 0, NULL, 0)) return fail("running the guest");

        if (run->exit_reason == AEHD_EXIT_INTR) continue;
        if (run->exit_reason == AEHD_EXIT_IO && run->io.is_out && run->io.port == 0x3F8) {
            answer = *((char *)run + run->io.data_offset);
            continue;
        }
        if (run->exit_reason == AEHD_EXIT_HLT) {
            printf("The guest says 2 + 3 = %c\n", answer);
            if (answer != '5') break;
            printf("YES: this PC can run our own hypervisor.\n");
            return 0; // Windows closes the VM when the program ends
        }
        printf("The guest stopped for an unexpected reason: %u\n", run->exit_reason);
        break;
    }
    printf("NO: the guest did not finish correctly.\n");
    return 1;
}
