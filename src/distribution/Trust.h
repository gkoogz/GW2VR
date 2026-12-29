#pragma once
#include <string>
#include <string_view>

namespace vr::dist {
// P-256 public key, 32-byte X followed by 32-byte Y, lower-case hex.
// Separate keys and message prefixes for sales and software releases.
struct Authority {
    std::string_view xy;
    bool valid() const noexcept;
    bool verify(std::string_view body,std::string_view signature) const noexcept;
};
bool hex(std::string_view value,size_t length) noexcept;
std::string sha256(std::string_view bytes);
enum class LicenseResult { Verified, NoAuthority, WrongFormat, Invalid };
LicenseResult license(Authority issuer,std::string_view file) noexcept;
inline constexpr size_t licenseBytes=174;
}
