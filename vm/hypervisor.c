// Every call to Windows Hypervisor Platform (WHP) is in this file.
// WHP calls a VM a "partition" and its CPU a "virtual processor".
#include "hypervisor.h"

#include <stdio.h>
#include <string.h>
#include <windows.h>
#include <WinHvPlatform.h>
#include <WinHvEmulation.h>
#pragma comment(lib, "WinHvPlatform.lib") // tells the linker where the WHP functions are
#pragma comment(lib, "WinHvEmulation.lib")

#define CPU 0 // our VMs have one CPU, number 0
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

// Each WHP function returns an HRESULT: a number that is negative on failure.
// This remembers the first failure, so callers can write "return ok(...)".
static bool ok(Hypervisor *hv, const char *step, HRESULT result)
{
    if (SUCCEEDED(result)) return true;
    snprintf(hv->error, sizeof(hv->error), "%s failed (Windows error 0x%08lX)",
             step, (unsigned long)result);
    return false;
}

// --- Devices at memory addresses ---
// When the guest uses an address without RAM, WHP only says which address. It doesn't say
// what the instruction wanted to do: there are many that use memory, and each one can use
// any register. Microsoft's "emulator" reads the instruction and does its work for the CPU.
// It asks us for what it needs with the functions below. "context" is our Hypervisor.

static HRESULT CALLBACK emulator_memory(void *context, WHV_EMULATOR_MEMORY_ACCESS_INFO *access)
{
    Hypervisor *hv = context;
    uint64_t address = access->GpaAddress;
    size_t size = access->AccessSize;
    bool is_write = access->Direction != 0;
    // Some instructions copy between a device and the RAM, so this can be RAM too.
    if (address < hv->memory_size && size <= hv->memory_size - address) {
        uint8_t *ram = hv->memory + address;
        if (is_write) memcpy(ram, access->Data, size);
        else memcpy(access->Data, ram, size);
        return S_OK;
    }

    uint64_t value = 0;
    if (is_write) memcpy(&value, access->Data, size);
    if (!hv->use_device(hv->context, address, (uint8_t)size, is_write, &value)) return E_FAIL;
    if (!is_write) memcpy(access->Data, &value, size);
    return S_OK;
}

static HRESULT CALLBACK emulator_port(void *context, WHV_EMULATOR_IO_ACCESS_INFO *access)
{
    (void)context;
    (void)access;
    return E_NOTIMPL; // ports don't need the emulator. See hv_finish_io
}

static HRESULT CALLBACK emulator_get(void *context, const WHV_REGISTER_NAME *names,
                                     UINT32 count, WHV_REGISTER_VALUE *values)
{
    return WHvGetVirtualProcessorRegisters(((Hypervisor *)context)->vm, CPU, names, count, values);
}

static HRESULT CALLBACK emulator_set(void *context, const WHV_REGISTER_NAME *names,
                                     UINT32 count, const WHV_REGISTER_VALUE *values)
{
    return WHvSetVirtualProcessorRegisters(((Hypervisor *)context)->vm, CPU, names, count, values);
}

// Finds where an address of the guest's program is in memory, with the guest's page tables.
static HRESULT CALLBACK emulator_translate(void *context, WHV_GUEST_VIRTUAL_ADDRESS address,
                                           WHV_TRANSLATE_GVA_FLAGS flags,
                                           WHV_TRANSLATE_GVA_RESULT_CODE *code,
                                           WHV_GUEST_PHYSICAL_ADDRESS *translated)
{
    WHV_TRANSLATE_GVA_RESULT result = {0};
    HRESULT error = WHvTranslateGva(((Hypervisor *)context)->vm, CPU, address, flags,
                                    &result, translated);
    *code = result.ResultCode;
    return error;
}

static bool create_emulator(Hypervisor *hv)
{
    const WHV_EMULATOR_CALLBACKS callbacks = {
        .Size = sizeof(callbacks),
        .WHvEmulatorIoPortCallback = emulator_port,
        .WHvEmulatorMemoryCallback = emulator_memory,
        .WHvEmulatorGetVirtualProcessorRegisters = emulator_get,
        .WHvEmulatorSetVirtualProcessorRegisters = emulator_set,
        .WHvEmulatorTranslateGvaPage = emulator_translate,
    };
    return ok(hv, "creating the emulator", WHvEmulatorCreateEmulator(&callbacks, &hv->emulator));
}

// Does the work of an instruction that used an address without RAM.
static bool use_memory(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context, HvStop *stop)
{
    stop->reason = HV_STOP_BAD_MEMORY;
    stop->bad_address = context->MemoryAccess.Gpa;
    // A device can't hold code. If the guest tries to run it, it's lost.
    if (context->MemoryAccess.AccessInfo.AccessType == WHvMemoryAccessExecute) return true;

    WHV_EMULATOR_STATUS status = {0};
    HRESULT result = WHvEmulatorTryMmioEmulation(hv->emulator, hv, &context->VpContext,
                                                 &context->MemoryAccess, &status);
    if (!ok(hv, "emulating an instruction", result)) return false;
    if (status.EmulationSuccessful) stop->reason = HV_STOP_DEVICE;
    else if (!status.MemoryCallbackFailed) stop->reason = HV_STOP_UNKNOWN; // a rare instruction
    return true;
}

bool hv_create(Hypervisor *hv, size_t memory_size, void *context, HvUseDevice use_device)
{
    *hv = (Hypervisor){
        .memory_size = memory_size, .context = context, .use_device = use_device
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

    if (!create_emulator(hv)) return false;
    return ok(hv, "creating a virtual CPU", WHvCreateVirtualProcessor(hv->vm, CPU, 0));
}

void hv_destroy(Hypervisor *hv)
{
    if (hv->emulator) WHvEmulatorDestroyEmulator(hv->emulator);
    if (hv->vm) WHvDeletePartition(hv->vm); // also deletes its CPU
    if (hv->memory) VirtualFree(hv->memory, 0, MEM_RELEASE);
    hv->emulator = NULL;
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
