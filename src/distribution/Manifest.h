#pragma once
#include "Trust.h"
#include "ProMode.h"
#include <array>
#include <cstddef>
#include <string>
#include <string_view>

namespace vr::dist {
inline constexpr size_t maxManifestBytes=2048;
inline constexpr size_t maxSetupBytes=64ull*1024*1024;
enum class ManifestResult { Available, Current, NoAuthority, Invalid };

struct Patch {
    std::string baseSha256;
    size_t length{};
    std::string sha256;
    std::string filename() const {return "GW2VR-"+baseSha256+".delta";}
};

class Manifest;
// Only Available yields a usable manifest. All other results clear out.
ManifestResult readManifest(Authority issuer,std::string_view file,pro::Version installed,Manifest& out) noexcept;

class Manifest {
    friend ManifestResult readManifest(Authority,std::string_view,pro::Version,Manifest&) noexcept;
    pro::Version version_{};
    size_t length_{},count_{};
    std::string digest_;
    std::array<Patch,8> patches_{};
public:
    pro::Version version() const noexcept {return version_;}
    size_t length() const noexcept {return length_;}
    const std::string& digest() const noexcept {return digest_;}
    // The result belongs to this manifest. A null result means use the full setup.
    const Patch* select(std::string_view baseBytes) const noexcept;
    bool full(std::string_view setupBytes) const noexcept;
    // Re-select against the actual bytes at application time. Failure clears setupOut.
    bool apply(std::string_view baseBytes,std::string_view patchBytes,std::string& setupOut) const noexcept;
};
} // namespace vr::dist
