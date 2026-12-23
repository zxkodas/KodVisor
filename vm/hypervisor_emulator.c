// Does the work of one instruction for the CPU, with a part of Windows called the "emulator".
// We need it for devices at memory addresses, and for instructions that move a whole block
// between a port and the memory.
//
// When the guest uses an address without RAM, WHP only says which address. It doesn't say
// what the instruction wanted to do: there are many that use memory, and each one can use
// any register. Microsoft's "emulator" reads the instruction and does its work for the CPU.
// It asks us for what it needs with the functions below. "context" is our Hypervisor.
#include "whp.h"

#include <string.h>

static HRESULT CALLBACK emulator_memory(void *context, WHV_EMULATOR_MEMORY_ACCESS_INFO *access)
{
    Hypervisor *hv = context;
    uint64_t address = access->GpaAddress;
    size_t size = access->AccessSize;
    bool is_write = access->Direction != 0;
    // Some instructions copy between a device and the RAM, so this can be RAM too.
    uint8_t *ram = NULL;
    bool is_hole = address >= hv->hole_address && address - hv->hole_address < hv->hole_size;
    if (!is_hole && address < hv->memory_size && size <= hv->memory_size - address) {
        ram = hv->memory + address;
    }
    if (hv->extra_address && address >= hv->extra_address
        && address - hv->extra_address <= hv->extra_size - size) {
        ram = hv->extra + (address - hv->extra_address);
    }
    if (ram) {
        if (is_write) memcpy(ram, access->Data, size);
        else memcpy(access->Data, ram, size);
        return S_OK;
    }
    if (!is_write && hv->rom && address >= hv->rom_address + hv->rom_hidden
        && address - hv->rom_address <= hv->rom_size - size) {
        memcpy(access->Data, hv->rom + (address - hv->rom_address), size);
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
    Hypervisor *hv = context;
    bool is_write = access->Direction != 0;
    uint32_t answer = hv->use_port(hv->context, access->Port, (uint8_t)access->AccessSize,
                                   is_write, access->Data);
    if (!is_write) access->Data = answer;
    return S_OK;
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

bool create_emulator(Hypervisor *hv)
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
bool use_memory(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context, HvStop *stop)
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

// Does the work of an instruction like "rep insb": read a port again and again, and write
// each answer in memory. BIOSes and disk drivers use them.
bool use_port_with_memory(Hypervisor *hv, const WHV_RUN_VP_EXIT_CONTEXT *context, HvStop *stop)
{
    WHV_EMULATOR_STATUS status = {0};
    HRESULT result = WHvEmulatorTryIoEmulation(hv->emulator, hv, &context->VpContext,
                                               &context->IoPortAccess, &status);
    if (!ok(hv, "emulating an instruction with a port", result)) return false;
    if (status.EmulationSuccessful) stop->reason = HV_STOP_DEVICE;
    return true;
}
