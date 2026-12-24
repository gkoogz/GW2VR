#pragma once
// One MinHook instance for the host, the add-on and Good Render. The results
// use MinHook's own numbers, which Abi.h repeats as EMHStatus. The library's
// header stays out of here because its enumerators have the same names.
namespace gw2vr::hooks {
int init() noexcept;
int __stdcall create(void* target,void* detour,void** original) noexcept;
int __stdcall remove(void* target) noexcept;
int __stdcall enable(void* target) noexcept;
int __stdcall disable(void* target) noexcept;
}
