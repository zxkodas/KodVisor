// Answers one question: can this Windows run our own hypervisor?
// It only reads information. It changes nothing.
#include <stdio.h>
#include <windows.h>

#pragma warning(push)
#pragma warning(disable : 4201) // Microsoft's own header uses unnamed structs
#include <WinHvPlatform.h>
#pragma warning(pop)

typedef HRESULT(WINAPI *GetCapabilityFn)(WHV_CAPABILITY_CODE, VOID *, UINT32, UINT32 *);

int main(void)
{
    // Load the library by hand. If we linked to it normally, this program
    // couldn't even start on a PC where the library is missing.
    HMODULE library = LoadLibraryExW(L"WinHvPlatform.dll", NULL, LOAD_LIBRARY_SEARCH_SYSTEM32);
    if (!library) {
        printf("NO: Windows Hypervisor Platform is not installed (WinHvPlatform.dll is missing).\n");
        return 1;
    }

    GetCapabilityFn get_capability =
        (GetCapabilityFn)(void *)GetProcAddress(library, "WHvGetCapability");
    if (!get_capability) {
        printf("NO: WinHvPlatform.dll is there, but WHvGetCapability is missing from it.\n");
        return 1;
    }

    WHV_CAPABILITY capability = {0};
    UINT32 size = 0;
    HRESULT result = get_capability(WHvCapabilityCodeHypervisorPresent,
                                    &capability, sizeof(capability), &size);
    if (FAILED(result)) {
        printf("NO: Windows returned error 0x%08lX.\n", (unsigned long)result);
        return 1;
    }
    if (!capability.HypervisorPresent) {
        printf("NO: the feature is installed, but the hypervisor is not running. Restart Windows.\n");
        return 1;
    }

    printf("YES: this Windows can run our own hypervisor.\n");
    return 0;
}
