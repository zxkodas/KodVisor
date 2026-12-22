// What the three files that talk to Windows Hypervisor Platform (WHP) share. The rest of the
// program only knows hypervisor.h.
#ifndef WHP_H
#define WHP_H

#include "hypervisor.h"

#include <windows.h>
#include <WinHvPlatform.h>
#include <WinHvEmulation.h>

#define CPU 0 // our VMs have one CPU, number 0

// Each WHP function returns an HRESULT: a number that is negative on failure.
// This remembers the first failure, so callers can write "return ok(...)".
bool ok(Hypervisor *hv, const char *step, HRESULT result);

// In hypervisor_cpu.c: what the guest asks about its CPU. These are the answers of the instruction
// cpuid that we correct.
#define CPUID_ABILITIES 1
#define CPUID_CLOCK_SPEED 0x15
bool answer_cpuid(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context);
bool answer_msr(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context);

// In hypervisor_emulator.c. The last two do the work of the instruction where the guest
// stopped, and write in "stop" how it went.
bool create_emulator(Hypervisor *hv);
bool use_memory(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context, HvStop *stop);
bool use_port_with_memory(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context, HvStop *stop);

#endif
