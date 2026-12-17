// Answers one question: can this PC run our own hypervisor?
// It creates a tiny virtual machine and lets the real CPU calculate 2 + 3 in it.
//
// It uses Windows Hypervisor Platform (WHP), the part of Windows that lets a
// normal program run guest code on the real CPU. WHP calls a virtual machine a
// "partition". If this program doesn't start because WinHvPlatform.dll is
// missing, turn on "Windows Hypervisor Platform" in Windows Features.
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <WinHvPlatform.h>
#pragma comment(lib, "WinHvPlatform.lib") // tells the linker where the WHP functions are

#define CODE_ADDRESS 0x1000
#define MEMORY_SIZE 0x10000
#define SERIAL_PORT 0x3F8

static const uint8_t guest_code[] = {
    0xBA, 0xF8, 0x03, // mov dx, 0x3F8   the usual address of a serial port
    0x00, 0xD8,       // add al, bl      2 + 3
    0x04, 0x30,       // add al, '0'     turn the number into a character
    0xEE,             // out dx, al      send it to the "device": our program
    0xF4              // hlt             done
};

// Each WHP function returns an HRESULT: a number that is negative on failure.
static int fail(const char *step, HRESULT result)
{
    printf("NO: %s failed (Windows error 0x%08lX).\n", step, (unsigned long)result);
    return 1;
}

int main(void)
{
    WHV_CAPABILITY capability = {0};
    HRESULT result = WHvGetCapability(WHvCapabilityCodeHypervisorPresent,
                                      &capability, sizeof(capability), NULL);
    if (FAILED(result)) return fail("asking Windows about its hypervisor", result);
    if (!capability.HypervisorPresent) {
        printf("NO: the Windows hypervisor is not running.\n");
        return 1;
    }

    WHV_PARTITION_HANDLE vm = NULL;
    result = WHvCreatePartition(&vm);
    if (FAILED(result)) return fail("creating a VM", result);

    // WHP must know the number of CPUs before it sets the VM up.
    WHV_PARTITION_PROPERTY cpu_count = {.ProcessorCount = 1};
    result = WHvSetPartitionProperty(vm, WHvPartitionPropertyCodeProcessorCount,
                                     &cpu_count, sizeof(cpu_count));
    if (FAILED(result)) return fail("choosing the number of CPUs", result);
    result = WHvSetupPartition(vm);
    if (FAILED(result)) return fail("setting up the VM", result);

    // The guest's memory is normal memory of our program that the VM can also use.
    uint8_t *memory = VirtualAlloc(NULL, MEMORY_SIZE, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!memory) return fail("getting memory", HRESULT_FROM_WIN32(GetLastError()));
    memcpy(memory + CODE_ADDRESS, guest_code, sizeof(guest_code));
    result = WHvMapGpaRange(vm, memory, 0, MEMORY_SIZE,
                            WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite |
                            WHvMapGpaRangeFlagExecute);
    if (FAILED(result)) return fail("giving memory to the VM", result);

    result = WHvCreateVirtualProcessor(vm, 0, 0);
    if (FAILED(result)) return fail("creating a virtual CPU", result);

    // A new CPU starts where a BIOS would be. CS is the register that says where
    // code begins, so we change it and leave its other settings alone.
    const WHV_REGISTER_NAME cs_name = WHvX64RegisterCs;
    WHV_REGISTER_VALUE cs;
    result = WHvGetVirtualProcessorRegisters(vm, 0, &cs_name, 1, &cs);
    if (FAILED(result)) return fail("reading registers", result);
    cs.Segment.Base = 0;
    cs.Segment.Selector = 0;

    const WHV_REGISTER_NAME names[] = {
        WHvX64RegisterCs, WHvX64RegisterRax, WHvX64RegisterRbx,
        WHvX64RegisterRip, WHvX64RegisterRflags
    };
    const WHV_REGISTER_VALUE values[] = {
        cs, {.Reg64 = 2}, {.Reg64 = 3},
        {.Reg64 = CODE_ADDRESS}, {.Reg64 = 2} // bit 1 of RFLAGS is always on
    };
    result = WHvSetVirtualProcessorRegisters(vm, 0, names, ARRAYSIZE(names), values);
    if (FAILED(result)) return fail("setting registers", result);

    char answer = 0;
    for (int stops = 0; stops < 100; stops++) {
        // The guest runs until it needs us. "stop" then says why it stopped.
        WHV_RUN_VP_EXIT_CONTEXT stop;
        result = WHvRunVirtualProcessor(vm, 0, &stop, sizeof(stop));
        if (FAILED(result)) return fail("running the guest", result);

        if (stop.ExitReason == WHvRunVpExitReasonX64IoPortAccess &&
            stop.IoPortAccess.AccessInfo.IsWrite &&
            stop.IoPortAccess.PortNumber == SERIAL_PORT) {
            answer = (char)stop.IoPortAccess.Rax;

            // WHP stops on the "out" instruction, not after it. We did its work,
            // so move past it. Otherwise the guest would repeat it forever.
            const WHV_REGISTER_NAME rip_name = WHvX64RegisterRip;
            WHV_REGISTER_VALUE rip = {
                .Reg64 = stop.VpContext.Rip + stop.VpContext.InstructionLength
            };
            result = WHvSetVirtualProcessorRegisters(vm, 0, &rip_name, 1, &rip);
            if (FAILED(result)) return fail("moving to the next instruction", result);
            continue;
        }
        if (stop.ExitReason == WHvRunVpExitReasonX64Halt) {
            printf("The guest says 2 + 3 = %c\n", answer);
            if (answer != '5') break;
            printf("YES: this PC can run our own hypervisor.\n");
            return 0; // Windows closes the VM when the program ends
        }
        printf("The guest stopped for an unexpected reason: 0x%X\n", (unsigned)stop.ExitReason);
        break;
    }
    printf("NO: the guest did not finish correctly.\n");
    return 1;
}
