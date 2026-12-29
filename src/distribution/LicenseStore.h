#pragma once
#include "Trust.h"
#include "ProMode.h"
#include <atomic>
#include <filesystem>

namespace vr::dist {
enum class StoreResult {
    Missing, Verified, NoAuthority, Unsigned, Invalid, ReadError, SaveError, Cancelled, PickerError
};
// Pass an existing private, absolute user directory. Only Verified establishes
// Pro Forever. A failed activation leaves any earlier entitlement unchanged.
StoreResult loadLicense(Authority,const std::filesystem::path& userDir) noexcept;
StoreResult activateLicense(Authority,const std::filesystem::path& userDir,
                            const std::filesystem::path& selectedFile) noexcept;
// Explicit user action only. Call synchronously on a worker compatible with
// COM STA. To unload, set stopping, then join the worker before releasing it.
StoreResult pickLicense(Authority,const std::filesystem::path& userDir,
                        const std::atomic_bool& stopping) noexcept;
pro::Activation activationStatus(StoreResult) noexcept;
} // namespace vr::dist
