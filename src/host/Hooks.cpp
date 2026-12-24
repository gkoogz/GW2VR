#include "Hooks.h"
#include <MinHook.h>
namespace gw2vr::hooks {
// There is no matching uninitialize. It would write back bytes that another
// program may have patched after us, and take that hook down as well.
int init() noexcept {
    const auto r=MH_Initialize();
    return r==MH_ERROR_ALREADY_INITIALIZED?MH_OK:r;
}
int __stdcall create(void* target,void* detour,void** original) noexcept { return MH_CreateHook(target,detour,original); }
int __stdcall remove(void* target) noexcept { return target?MH_RemoveHook(target):MH_ERROR_NOT_CREATED; }
int __stdcall enable(void* target) noexcept { return target?MH_EnableHook(target):MH_ERROR_NOT_CREATED; }
int __stdcall disable(void* target) noexcept { return target?MH_DisableHook(target):MH_ERROR_NOT_CREATED; }
}
