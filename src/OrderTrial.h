#pragma once
#include <windows.h>
#include <filesystem>

namespace vr {
// A single local preview experiment. No recording or persistent setting.
// The rig controls its own experiment and never touches the player's request.
class OrderTrial {
    std::filesystem::path request_,used_;
    bool pending_{};
public:
    void prepare(const std::filesystem::path& settings) noexcept {
        pending_=false;
        if(settings.empty() || !settings.has_parent_path()) return;
        try {
            const auto root=settings.parent_path();
            request_=root/L"image-order-0.9.51.10.once";
            used_=root/L"image-order-0.9.51.10.used";
            WIN32_FILE_ATTRIBUTE_DATA data{};
            pending_=GetFileAttributesExW(request_.c_str(),GetFileExInfoStandard,&data) &&
                !(data.dwFileAttributes&(FILE_ATTRIBUTE_DIRECTORY|FILE_ATTRIBUTE_REPARSE_POINT)) &&
                !data.nFileSizeLow && !data.nFileSizeHigh;
        } catch(...) {
            // No suitable path. Keep the usual order.
        }
    }
    // Claim only after a usable True VR pair. Failed headset starts, Depth
    // Mode and the separate world device must leave the request intact.
    bool claim(bool visible) noexcept {
        if(!pending_ || !visible) return false;
        pending_=false;
        return MoveFileW(request_.c_str(),used_.c_str())!=FALSE;
    }
};
}
