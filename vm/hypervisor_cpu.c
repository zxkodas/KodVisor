// Answers what the guest asks about its CPU, where WHP's own answer is missing or would confuse it.
#include "whp.h"
#include "lapic.h"

// The instruction cpuid tells a program what its CPU can do. Windows gives the guest good
// answers, except for these. Answer 1 is a list of yes or no bits, and a few are wrong.
#define ABILITY_LAPIC (1u << 9)    // in RDX: a newer interrupt controller. Only some of our PCs
                                   // have it. See lapic.h
#define ABILITY_X2APIC (1u << 21)      // in RCX: another way to use it, which ours doesn't know
#define ABILITY_CLOCK_ALARM (1u << 24) // in RCX: its timer can follow the TSC. Ours can't
#define ABILITY_IN_A_VM (1u << 31) // in RCX: "you are in a VM". Linux then leaves alone
                                   // the parts of a CPU that a VM doesn't have
// In RDX: "machine check", how a CPU reports that it is broken. WHP says that it's there, but
// refuses the CPU registers for it. Windows XP believes the first and crashes on the second.
#define ABILITY_MACHINE_CHECK (1u << 7 | 1u << 14)

// The CPU register with the address of the LAPIC. Bit 8: this is the first CPU. Bit 11: it's on.
#define MSR_LAPIC 0x1B
#define LAPIC_PLACE (LAPIC_ADDRESS | 1u << 8 | 1u << 11)

// Answer 0x15 is the speed of the TSC, a counter inside the CPU that makes a very good
// clock. Windows leaves it empty. Linux could measure it with the PIT, but each question
// to the PIT stops the VM, and that's too slow for Linux to trust the result.
//
// The answer has three numbers: the speed is crystal * top / bottom. A "crystal" gives the main board
// its beat, and Linux expects the LAPIC's timer to follow it. So with a LAPIC, the crystal must have
// that speed. Then we look for the fraction that fits best. Linux multiplies top with the crystal's
// speed in kHz, and only has 32 bits for that, so top can't be more than 4294.
#define MAX_TOP 4294

static void find_fraction(uint64_t speed, uint64_t *top, uint64_t *bottom)
{
    uint64_t best_error = UINT64_MAX;
    for (uint64_t down = 1; down <= 1000; down++) {
        uint64_t up = (speed * down + LAPIC_SPEED / 2) / LAPIC_SPEED; // rounded
        if (up == 0 || up > MAX_TOP) continue;
        uint64_t got = LAPIC_SPEED * up / down;
        uint64_t error = got > speed ? got - speed : speed - got;
        if (error >= best_error) continue;
        best_error = error;
        *top = up;
        *bottom = down;
    }
}

// Answers cpuid with what Windows would have said, except for what we correct.
bool answer_cpuid(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context)
{
    const WHV_X64_CPUID_ACCESS_CONTEXT *cpuid = &context->CpuidAccess;
    UINT64 rax = cpuid->DefaultResultRax, rbx = cpuid->DefaultResultRbx;
    UINT64 rcx = cpuid->DefaultResultRcx, rdx = cpuid->DefaultResultRdx;
    if ((UINT32)cpuid->Rax == CPUID_ABILITIES) {
        rcx |= ABILITY_IN_A_VM;
        rcx &= ~(UINT64)(ABILITY_X2APIC | ABILITY_CLOCK_ALARM);
        rdx &= ~(UINT64)(ABILITY_LAPIC | ABILITY_MACHINE_CHECK);
        if (hv->has_lapic) rdx |= ABILITY_LAPIC;
    } else if ((UINT32)cpuid->Rax == CPUID_CLOCK_SPEED) {
        // The speed is rcx * rbx / rax. In two halves, because rcx only has room for
        // 4.29 GHz.
        rax = 1;
        rbx = 2;
        rcx = hv->clock_speed / 2;
        if (hv->has_lapic) {
            rcx = LAPIC_SPEED;
            find_fraction(hv->clock_speed, &rbx, &rax);
        }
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

// A CPU has hundreds of special registers ("MSRs"), and each model has others. WHP knows the common
// ones and stops here for the rest. Without this, it would tell the guest that such a register
// doesn't exist. But a system that knows the model of the CPU expects its registers. Windows XP reads
// number 0x17 to look for an update of the CPU, and crashes if that fails. So reading gives 0,
// and writing does nothing, as in QEMU.
bool answer_msr(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context)
{
    const WHV_X64_MSR_ACCESS_CONTEXT *msr = &context->MsrAccess;
    bool is_write = msr->AccessInfo.IsWrite != 0;
    uint32_t answer = hv->has_lapic && msr->MsrNumber == MSR_LAPIC ? LAPIC_PLACE : 0;
    // The value has 64 bits, in two halves: these instructions are older than 64-bit CPUs.
    const WHV_REGISTER_NAME names[] = {WHvX64RegisterRip, WHvX64RegisterRax, WHvX64RegisterRdx};
    const WHV_REGISTER_VALUE values[] = {
        {.Reg64 = context->VpContext.Rip + context->VpContext.InstructionLength},
        {.Reg64 = is_write ? msr->Rax : answer}, {.Reg64 = is_write ? msr->Rdx : 0}
    };
    return ok(hv, "answering for a CPU register",
              WHvSetVirtualProcessorRegisters(hv->vm, CPU, names, ARRAYSIZE(names), values));
}
