// Every call to Windows Hypervisor Platform (WHP) is here and in hypervisor_emulator.c.
// WHP calls a VM a "partition" and its CPU a "virtual processor".
#include "whp.h"

#include <stdio.h>
#include <string.h>
#pragma comment(lib, "WinHvPlatform.lib") // tells the linker where the WHP functions are
#pragma comment(lib, "WinHvEmulation.lib")

// What the guest may do with a piece of memory. It can always run code there.
#define CAN_READ (WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagExecute)
#define CAN_WRITE WHvMapGpaRangeFlagWrite

#define INTERRUPTS_ENABLED 0x200 // a bit of RFLAGS, the register with the state of the CPU

// The instruction cpuid tells a program what its CPU can do. Windows gives the guest good
// answers, except for these. Answer 1 is a list of yes or no bits, and two are wrong.
#define CPUID_ABILITIES 1
#define ABILITY_LAPIC (1u << 9)    // in RDX: a newer interrupt controller. We don't have it
#define ABILITY_IN_A_VM (1u << 31) // in RCX: "you are in a VM". Linux then leaves alone
                                   // the parts of a CPU that a VM doesn't have

// Answer 0x15 is the speed of the TSC, a counter inside the CPU that makes a very good
// clock. Windows leaves it empty. Linux could measure it with the PIT, but each question
// to the PIT stops the VM, and that's too slow for Linux to trust the result.
#define CPUID_CLOCK_SPEED 0x15

bool ok(Hypervisor *hv, const char *step, HRESULT result)
{
    if (SUCCEEDED(result)) return true;
    snprintf(hv->error, sizeof(hv->error), "%s failed (Windows error 0x%08lX)",
             step, (unsigned long)result);
    return false;
}

// Gets memory from Windows, full of zeros, and lets the guest use it at this address. It stays
// normal memory of our program too. hv_destroy gives it back.
static bool give_memory(Hypervisor *hv, uint8_t **memory, uint64_t address, size_t size,
                        WHV_MAP_GPA_RANGE_FLAGS allowed)
{
    *memory = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!*memory) return ok(hv, "getting memory", HRESULT_FROM_WIN32(GetLastError()));
    return ok(hv, "giving memory to the VM",
              WHvMapGpaRange(hv->vm, *memory, address, size, allowed));
}

bool hv_create(Hypervisor *hv, size_t memory_size, void *context, HvUseDevice use_device,
               HvUsePort use_port)
{
    *hv = (Hypervisor){
        .memory_size = memory_size, .context = context,
        .use_device = use_device, .use_port = use_port
    };

    WHV_CAPABILITY capability = {0};
    HRESULT result = WHvGetCapability(WHvCapabilityCodeHypervisorPresent,
                                      &capability, sizeof(capability), NULL);
    if (!ok(hv, "asking Windows about its hypervisor", result)) return false;
    if (!capability.HypervisorPresent) {
        snprintf(hv->error, sizeof(hv->error), "the Windows hypervisor is not running");
        return false;
    }

    result = WHvGetCapability(WHvCapabilityCodeProcessorClockFrequency,
                              &capability, sizeof(capability), NULL);
    if (!ok(hv, "asking for the CPU's speed", result)) return false;
    hv->clock_speed = capability.ProcessorClockFrequency;

    if (!ok(hv, "creating a VM", WHvCreatePartition(&hv->vm))) return false;

    WHV_PARTITION_PROPERTY cpu_count = {.ProcessorCount = 1};
    result = WHvSetPartitionProperty(hv->vm, WHvPartitionPropertyCodeProcessorCount,
                                     &cpu_count, sizeof(cpu_count));
    if (!ok(hv, "choosing the number of CPUs", result)) return false;

    // Stop at cpuid, but only for the answers that we correct. See answer_cpuid.
    WHV_PARTITION_PROPERTY stops = {.ExtendedVmExits = {.X64CpuidExit = 1}};
    result = WHvSetPartitionProperty(hv->vm, WHvPartitionPropertyCodeExtendedVmExits,
                                     &stops, sizeof(stops));
    if (!ok(hv, "asking to stop at cpuid", result)) return false;
    const UINT32 answers[] = {CPUID_ABILITIES, CPUID_CLOCK_SPEED};
    result = WHvSetPartitionProperty(hv->vm, WHvPartitionPropertyCodeCpuidExitList,
                                     answers, sizeof(answers));
    if (!ok(hv, "choosing when to stop at cpuid", result)) return false;

    if (!ok(hv, "setting up the VM", WHvSetupPartition(hv->vm))) return false;

    if (!give_memory(hv, &hv->memory, 0, memory_size, CAN_READ | CAN_WRITE)) return false;
    if (!create_emulator(hv)) return false;
    return ok(hv, "creating a virtual CPU", WHvCreateVirtualProcessor(hv->vm, CPU, 0));
}

void hv_destroy(Hypervisor *hv)
{
    if (hv->emulator) WHvEmulatorDestroyEmulator(hv->emulator);
    if (hv->vm) WHvDeletePartition(hv->vm); // also deletes its CPU
    if (hv->memory) VirtualFree(hv->memory, 0, MEM_RELEASE);
    if (hv->extra) VirtualFree(hv->extra, 0, MEM_RELEASE);
    if (hv->rom) VirtualFree(hv->rom, 0, MEM_RELEASE);
    hv->emulator = NULL;
    hv->vm = NULL;
    hv->memory = NULL;
    hv->extra = NULL;
    hv->rom = NULL;
}

bool hv_add_rom(Hypervisor *hv, uint64_t address, const uint8_t *bytes, size_t size)
{
    hv->rom_address = address;
    hv->rom_size = size;
    // Without CAN_WRITE, a guest that writes here stops, as at a device.
    if (!give_memory(hv, &hv->rom, address, size, CAN_READ)) return false;
    memcpy(hv->rom, bytes, size);
    return true;
}

bool hv_add_memory(Hypervisor *hv, size_t size)
{
    hv->extra_size = size;
    hv->extra = VirtualAlloc(NULL, size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!hv->extra) return ok(hv, "getting memory", HRESULT_FROM_WIN32(GetLastError()));
    return true;
}

bool hv_move_memory(Hypervisor *hv, uint64_t address)
{
    if (address == hv->extra_address) return true;
    if (hv->extra_address) {
        HRESULT result = WHvUnmapGpaRange(hv->vm, hv->extra_address, hv->extra_size);
        if (!ok(hv, "moving memory in the VM", result)) return false;
        hv->extra_address = 0;
    }
    if (!address) return true;
    HRESULT result = WHvMapGpaRange(hv->vm, hv->extra, address, hv->extra_size,
                                    CAN_READ | CAN_WRITE);
    if (!ok(hv, "moving memory in the VM", result)) return false;
    hv->extra_address = address;
    return true;
}

bool hv_remove_memory(Hypervisor *hv, uint64_t address, size_t size)
{
    hv->hole_address = address;
    hv->hole_size = size;
    return ok(hv, "taking memory from the VM", WHvUnmapGpaRange(hv->vm, address, size));
}

bool hv_start_64bit(Hypervisor *hv, const HvStart *start)
{
    // The CPU keeps its own copy of the GDT entries it's using. Normally it reads
    // them from the table, but here we fill in the copies, so they must match boot.c.
    const WHV_REGISTER_VALUE code = {.Segment = {
        .Limit = 0xFFFFFFFF, .Selector = start->code_selector, .Attributes = 0xA09B
    }};
    const WHV_REGISTER_VALUE data = {.Segment = {
        .Limit = 0xFFFFFFFF, .Selector = start->data_selector, .Attributes = 0xC093
    }};
    // The CPU refuses to run in 64-bit mode without a task register. We don't use it.
    const WHV_REGISTER_VALUE task = {.Segment = {.Limit = 0x67, .Attributes = 0x008B}};

    const WHV_REGISTER_NAME names[] = {
        WHvX64RegisterCs, WHvX64RegisterDs, WHvX64RegisterEs,
        WHvX64RegisterFs, WHvX64RegisterGs, WHvX64RegisterSs,
        WHvX64RegisterTr, WHvX64RegisterGdtr,
        WHvX64RegisterCr3, WHvX64RegisterCr4, WHvX64RegisterEfer, WHvX64RegisterCr0,
        WHvX64RegisterRip, WHvX64RegisterRsp, WHvX64RegisterRsi, WHvX64RegisterRflags
    };
    const WHV_REGISTER_VALUE values[] = {
        code, data, data,
        data, data, data,
        task, {.Table = {.Limit = (UINT16)(start->gdt_size - 1), .Base = start->gdt}},
        {.Reg64 = start->page_tables},
        {.Reg64 = 0x620},      // big page tables, and SSE: the fast math C compilers use
        {.Reg64 = 0x500},      // 64-bit mode: requested and active
        {.Reg64 = 0x80010033}, // protected mode, page tables, and the math unit
        {.Reg64 = start->entry}, {.Reg64 = start->stack}, {.Reg64 = start->argument},
        {.Reg64 = 2}           // bit 1 is always on. Interrupts start disabled
    };
    C_ASSERT(ARRAYSIZE(names) == ARRAYSIZE(values));
    return ok(hv, "switching the CPU to 64-bit mode",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), values));
}

// Clears what a guest before a restart may have left in the CPU. Windows doesn't let us replace
// the CPU with a new one. Some special registers stay as they are, such as those for fast math.
// Systems set those before they use them.
static bool clear_cpu(Hypervisor *hv)
{
    static const WHV_REGISTER_NAME names[] = {
        WHvX64RegisterRax, WHvX64RegisterRbx, WHvX64RegisterRcx, WHvX64RegisterRdx,
        WHvX64RegisterRsi, WHvX64RegisterRdi, WHvX64RegisterRbp, WHvX64RegisterRsp,
        WHvX64RegisterR8, WHvX64RegisterR9, WHvX64RegisterR10, WHvX64RegisterR11,
        WHvX64RegisterR12, WHvX64RegisterR13, WHvX64RegisterR14, WHvX64RegisterR15,
        WHvX64RegisterDr7, // stops at chosen addresses, for programs that search bugs
        // An interrupt that was about to start, and what hv_stop_when_ready asked for.
        WHvRegisterPendingInterruption, WHvRegisterInterruptState,
        WHvX64RegisterDeliverabilityNotifications
    };
    const WHV_REGISTER_VALUE zeros[ARRAYSIZE(names)] = {0};
    return ok(hv, "clearing the CPU",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), zeros));
}

bool hv_start_bios(Hypervisor *hv)
{
    if (!clear_cpu(hv)) return false;

    // In 16-bit mode, an address has two parts: a segment, which is the start of a 64 KiB
    // piece of memory, and a position in it. "Base" is that start. Normally it's the
    // selector times 16, but Intel made an exception for the very first instruction: this base
    // is near the end of the 4 GiB that a 32-bit CPU can use, where the BIOS's chip is.
    const WHV_REGISTER_VALUE code = {.Segment = {
        .Base = 0xFFFF0000, .Limit = 0xFFFF, .Selector = 0xF000, .Attributes = 0x9B
    }};
    const WHV_REGISTER_VALUE data = {.Segment = {.Limit = 0xFFFF, .Attributes = 0x93}};
    const WHV_REGISTER_VALUE task = {.Segment = {.Limit = 0xFFFF, .Attributes = 0x8B}};
    const WHV_REGISTER_VALUE table = {.Table = {.Limit = 0xFFFF}}; // at address 0

    const WHV_REGISTER_NAME names[] = {
        WHvX64RegisterCs, WHvX64RegisterDs, WHvX64RegisterEs,
        WHvX64RegisterFs, WHvX64RegisterGs, WHvX64RegisterSs,
        WHvX64RegisterTr, WHvX64RegisterGdtr, WHvX64RegisterIdtr,
        WHvX64RegisterCr3, WHvX64RegisterCr4, WHvX64RegisterEfer, WHvX64RegisterCr0,
        WHvX64RegisterRip, WHvX64RegisterRflags
    };
    const WHV_REGISTER_VALUE values[] = {
        code, data, data,
        data, data, data,
        task, table, table,
        {.Reg64 = 0}, {.Reg64 = 0}, {.Reg64 = 0},
        {.Reg64 = 0x60000010}, // not in protected mode, so it's in 16-bit mode
        {.Reg64 = 0xFFF0},     // 16 bytes before the end. There's only a jump there
        {.Reg64 = 2}           // interrupts start disabled
    };
    C_ASSERT(ARRAYSIZE(names) == ARRAYSIZE(values));
    return ok(hv, "switching the CPU to 16-bit mode",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), values));
}

// Answers cpuid with what Windows would have said, except for what we correct.
static bool answer_cpuid(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context)
{
    const WHV_X64_CPUID_ACCESS_CONTEXT *cpuid = &context->CpuidAccess;
    UINT64 rax = cpuid->DefaultResultRax, rbx = cpuid->DefaultResultRbx;
    UINT64 rcx = cpuid->DefaultResultRcx, rdx = cpuid->DefaultResultRdx;
    if ((UINT32)cpuid->Rax == CPUID_ABILITIES) {
        rcx |= ABILITY_IN_A_VM;
        rdx &= ~(UINT64)ABILITY_LAPIC;
    } else if ((UINT32)cpuid->Rax == CPUID_CLOCK_SPEED) {
        // The speed is rcx * rbx / rax. In two halves, because rcx only has room for
        // 4.29 GHz.
        rax = 1;
        rbx = 2;
        rcx = hv->clock_speed / 2;
    }

    const WHV_REGISTER_NAME names[] = {
        WHvX64RegisterRip,
        WHvX64RegisterRax, WHvX64RegisterRbx, WHvX64RegisterRcx, WHvX64RegisterRdx
    };
    const WHV_REGISTER_VALUE values[] = {
        {.Reg64 = context->VpContext.Rip + context->VpContext.InstructionLength},
        {.Reg64 = rax}, {.Reg64 = rbx}, {.Reg64 = rcx}, {.Reg64 = rdx}
    };
    return ok(hv, "answering cpuid",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), values));
}

bool hv_run(Hypervisor *hv, HvStop *stop)
{
    WHV_RUN_VP_EXIT_CONTEXT context = {0};
    for (;;) {
        HRESULT result = WHvRunVirtualProcessor(hv->vm, CPU, &context, sizeof(context));
        if (!ok(hv, "running the guest", result)) return false;
        if (context.ExitReason != WHvRunVpExitReasonX64Cpuid) break;
        if (!answer_cpuid(hv, &context)) return false; // nobody else needs to know
    }

    *stop = (HvStop){
        .reason = HV_STOP_UNKNOWN,
        .rip = context.VpContext.Rip,
        .address = context.VpContext.Cs.Base + context.VpContext.Rip,
        .code = (uint32_t)context.ExitReason,
        .instruction_size = context.VpContext.InstructionLength,
    };

    switch (context.ExitReason) {
    case WHvRunVpExitReasonX64IoPortAccess:
        if (context.IoPortAccess.AccessInfo.StringOp) { // it moves a block of memory
            if (!use_port_with_memory(hv, &context, stop)) return false;
            break;
        }
        stop->reason = HV_STOP_IO;
        stop->port = context.IoPortAccess.PortNumber;
        stop->size = (uint8_t)context.IoPortAccess.AccessInfo.AccessSize;
        stop->is_write = context.IoPortAccess.AccessInfo.IsWrite != 0;
        stop->rax = context.IoPortAccess.Rax;
        stop->value = (uint32_t)stop->rax;
        if (stop->size < 4) stop->value &= (1u << (stop->size * 8)) - 1;
        break;
    case WHvRunVpExitReasonX64Halt:
        stop->reason = HV_STOP_HALT;
        break;
    case WHvRunVpExitReasonX64InterruptWindow:
        stop->reason = HV_STOP_READY;
        break;
    case WHvRunVpExitReasonCanceled:
        stop->reason = HV_STOP_ASKED;
        break;
    case WHvRunVpExitReasonUnrecoverableException:
        stop->reason = HV_STOP_CRASH;
        break;
    case WHvRunVpExitReasonMemoryAccess:
        if (!use_memory(hv, &context, stop)) return false;
        break;
    default:
        break;
    }

    // sti enables interrupts, but the CPU still waits for one more instruction. That
    // makes "sti, hlt" safe: an interrupt can't slip in between and leave the CPU
    // halted. If it stopped at hlt or to use a device, that one instruction
    // is over.
    const WHV_X64_VP_EXECUTION_STATE state = context.VpContext.ExecutionState;
    bool one_more = state.InterruptShadow
                 && stop->reason != HV_STOP_HALT && stop->reason != HV_STOP_IO
                 && stop->reason != HV_STOP_DEVICE;
    stop->can_interrupt = (context.VpContext.Rflags & INTERRUPTS_ENABLED) && !one_more
                       && !state.InterruptionPending; // the previous one hasn't started yet
    return true;
}

bool hv_finish_io(Hypervisor *hv, const HvStop *stop, uint32_t answer)
{
    uint64_t rax = stop->rax;
    if (!stop->is_write) {
        // The answer replaces only the bytes that the guest asked for. A 4-byte
        // answer also clears the upper half: that's how 64-bit CPUs work.
        uint64_t mask = stop->size < 4 ? (1ull << (stop->size * 8)) - 1 : UINT64_MAX;
        rax = (rax & ~mask) | (answer & mask);
    }

    // WHP stops on the instruction, not after it. We did its work, so move past
    // it. Otherwise the guest would repeat it forever.
    const WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRax};
    const WHV_REGISTER_VALUE values[] = {
        {.Reg64 = stop->rip + stop->instruction_size}, {.Reg64 = rax}
    };
    return ok(hv, "moving to the next instruction",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), values));
}

bool hv_interrupt(Hypervisor *hv, uint8_t vector)
{
    // The order matters. While the CPU waits for one more instruction, it refuses interrupts.
    const WHV_REGISTER_NAME names[] = {
        WHvRegisterInterruptState, WHvRegisterPendingInterruption
    };
    const WHV_REGISTER_VALUE values[] = {
        {.Reg64 = 0}, // the CPU isn't waiting for one more instruction. See hv_run
        {.PendingInterruption = {
            .InterruptionPending = 1,
            .InterruptionType = WHvX64PendingInterrupt,
            .InterruptionVector = vector
        }}
    };
    return ok(hv, "interrupting the guest",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), values));
}

bool hv_stop_when_ready(Hypervisor *hv)
{
    const WHV_REGISTER_NAME name = WHvX64RegisterDeliverabilityNotifications;
    const WHV_REGISTER_VALUE value = {.DeliverabilityNotifications = {.InterruptNotification = 1}};
    return ok(hv, "waiting until the guest can be interrupted",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, &name, 1, &value));
}

void hv_stop(Hypervisor *hv)
{
    WHvCancelRunVirtualProcessor(hv->vm, CPU, 0);
}
