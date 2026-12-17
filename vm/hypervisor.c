// Every call to Windows Hypervisor Platform (WHP) is in this file.
// WHP calls a VM a "partition" and its CPU a "virtual processor".
#include "hypervisor.h"

#include <stdio.h>
#include <windows.h>
#include <WinHvPlatform.h>
#pragma comment(lib, "WinHvPlatform.lib") // tells the linker where the WHP functions are

#define CPU 0 // our VMs have one CPU, number 0
#define INTERRUPTS_ENABLED 0x200 // a bit of RFLAGS, the register with the state of the CPU

// Each WHP function returns an HRESULT: a number that is negative on failure.
// This remembers the first failure, so callers can write "return ok(...)".
static bool ok(Hypervisor *hv, const char *step, HRESULT result)
{
    if (SUCCEEDED(result)) return true;
    snprintf(hv->error, sizeof(hv->error), "%s failed (Windows error 0x%08lX)",
             step, (unsigned long)result);
    return false;
}

bool hv_create(Hypervisor *hv, size_t memory_size)
{
    *hv = (Hypervisor){.memory_size = memory_size};

    WHV_CAPABILITY capability = {0};
    HRESULT result = WHvGetCapability(WHvCapabilityCodeHypervisorPresent,
                                      &capability, sizeof(capability), NULL);
    if (!ok(hv, "asking Windows about its hypervisor", result)) return false;
    if (!capability.HypervisorPresent) {
        snprintf(hv->error, sizeof(hv->error), "the Windows hypervisor is not running");
        return false;
    }

    if (!ok(hv, "creating a VM", WHvCreatePartition(&hv->vm))) return false;

    WHV_PARTITION_PROPERTY cpu_count = {.ProcessorCount = 1};
    result = WHvSetPartitionProperty(hv->vm, WHvPartitionPropertyCodeProcessorCount,
                                     &cpu_count, sizeof(cpu_count));
    if (!ok(hv, "choosing the number of CPUs", result)) return false;
    if (!ok(hv, "setting up the VM", WHvSetupPartition(hv->vm))) return false;

    // The guest's RAM is normal memory of our program that the VM can also use.
    // Windows fills it with zeros.
    hv->memory = VirtualAlloc(NULL, memory_size, MEM_COMMIT | MEM_RESERVE, PAGE_READWRITE);
    if (!hv->memory) {
        return ok(hv, "getting memory", HRESULT_FROM_WIN32(GetLastError()));
    }
    result = WHvMapGpaRange(hv->vm, hv->memory, 0, memory_size,
                            WHvMapGpaRangeFlagRead | WHvMapGpaRangeFlagWrite |
                            WHvMapGpaRangeFlagExecute);
    if (!ok(hv, "giving memory to the VM", result)) return false;

    return ok(hv, "creating a virtual CPU", WHvCreateVirtualProcessor(hv->vm, CPU, 0));
}

void hv_destroy(Hypervisor *hv)
{
    if (hv->vm) WHvDeletePartition(hv->vm); // also deletes its CPU
    if (hv->memory) VirtualFree(hv->memory, 0, MEM_RELEASE);
    hv->vm = NULL;
    hv->memory = NULL;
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
        WHvX64RegisterRip, WHvX64RegisterRsp, WHvX64RegisterRflags
    };
    const WHV_REGISTER_VALUE values[] = {
        code, data, data,
        data, data, data,
        task, {.Table = {.Limit = (UINT16)(start->gdt_size - 1), .Base = start->gdt}},
        {.Reg64 = start->page_tables},
        {.Reg64 = 0x620},      // big page tables, and SSE: the fast math C compilers use
        {.Reg64 = 0x500},      // 64-bit mode: requested and active
        {.Reg64 = 0x80010033}, // protected mode, page tables, and the math unit
        {.Reg64 = start->entry}, {.Reg64 = start->stack},
        {.Reg64 = 2}           // bit 1 is always on. Interrupts start disabled
    };
    C_ASSERT(ARRAYSIZE(names) == ARRAYSIZE(values));
    return ok(hv, "switching the CPU to 64-bit mode",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), values));
}

bool hv_run(Hypervisor *hv, HvStop *stop)
{
    WHV_RUN_VP_EXIT_CONTEXT context = {0};
    HRESULT result = WHvRunVirtualProcessor(hv->vm, CPU, &context, sizeof(context));
    if (!ok(hv, "running the guest", result)) return false;

    *stop = (HvStop){
        .reason = HV_STOP_UNKNOWN,
        .rip = context.VpContext.Rip,
        .code = (uint32_t)context.ExitReason,
        .instruction_size = context.VpContext.InstructionLength,
    };

    switch (context.ExitReason) {
    case WHvRunVpExitReasonX64IoPortAccess:
        // "String" instructions send a whole block of memory. Nobody needs them yet.
        if (context.IoPortAccess.AccessInfo.StringOp) break;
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
        stop->reason = HV_STOP_BAD_MEMORY;
        stop->bad_address = context.MemoryAccess.Gpa;
        break;
    default:
        break;
    }

    // sti enables interrupts, but the CPU still waits for one more instruction. That
    // makes "sti, hlt" safe: an interrupt can't slip in between and leave the CPU
    // halted. If it stopped at hlt or at I/O, that one instruction is over.
    const WHV_X64_VP_EXECUTION_STATE state = context.VpContext.ExecutionState;
    bool one_more = state.InterruptShadow
                 && stop->reason != HV_STOP_HALT && stop->reason != HV_STOP_IO;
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
    const WHV_REGISTER_NAME names[] = {
        WHvRegisterPendingInterruption, WHvRegisterInterruptState
    };
    const WHV_REGISTER_VALUE values[] = {
        {.PendingInterruption = {
            .InterruptionPending = 1,
            .InterruptionType = WHvX64PendingInterrupt,
            .InterruptionVector = vector
        }},
        {.Reg64 = 0} // the CPU isn't waiting for one more instruction. See hv_run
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
