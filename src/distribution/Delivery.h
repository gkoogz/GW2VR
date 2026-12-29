#pragma once
#include "Manifest.h"
#include <atomic>
#include <filesystem>
#include <functional>
#include <utility>

namespace vr::dist {
enum class DeliveryResult {
    Available, Current, NoAuthority, Invalid, DownloadFailed,
    StageFailed, LaunchFailed, Unconfirmed, Scheduled
};

// Synchronous worker operations, only after the corresponding user action.
// An empty authority or unverified manifest cannot start a download.
DeliveryResult checkUpdate(Authority,pro::Version installed,Manifest& out,
                           const std::atomic_bool* untilStop=nullptr) noexcept;
DeliveryResult installOnExit(const Manifest&,const std::filesystem::path& gameDir,
                             const std::filesystem::path& userDir,const std::atomic_bool* untilStop=nullptr) noexcept;

namespace delivery {
// A single HTTPS response. Append enforces the byte budget even without a
// Content-Length. Redirects and signature verification happen above this layer.
class Response {
    size_t limit_;
    bool overflow_{};
    std::string data_;
public:
    unsigned status{};
    std::wstring location;
    explicit Response(size_t limit):limit_(limit) {}
    bool append(std::string_view bytes);
    size_t remaining() const noexcept {return limit_-data_.size();}
    bool overflow() const noexcept {return overflow_;}
    std::string take() noexcept {return std::move(data_);}
};
struct Source {
    virtual ~Source()=default;
    virtual bool get(const std::wstring& host,const std::wstring& path,Response& response)=0;
};
using Launch=std::function<DeliveryResult(const std::filesystem::path& exe,const std::wstring& command)>;
// Integration seams for offline tests. No switches, preferences or public
// configuration select a transport, host or launcher.
DeliveryResult check(Source&,Authority,pro::Version installed,Manifest& out,
                     const std::atomic_bool* untilStop=nullptr) noexcept;
DeliveryResult install(Source&,const Launch&,const Manifest&,const std::filesystem::path& gameDir,
                       const std::filesystem::path& userDir,const std::atomic_bool* untilStop=nullptr) noexcept;
} // namespace delivery
} // namespace vr::dist
