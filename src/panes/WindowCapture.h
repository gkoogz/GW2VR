#pragma once
#include "WindowList.h"
#include <d3d11.h>

// Live pictures of windows. The worker has its own device. WinRT headers
// stay in the .cpp.
namespace vr::pane {
struct Wish{Id id{};HWND window{};DWORD pid{},tid{};uint8_t perSecond{};uint8_t rank{};bool thumb{};}; // rank 0: used
struct Picture{ID3D11ShaderResourceView* view{};float uv[4]{0,0,1,1};unsigned width{},height{};
               int64_t time{};bool stale{};Refusal why{};};  // time: SystemRelativeTime
class WindowCapture{
public:
    bool start(LUID adapter) noexcept;
    void stop() noexcept;                                    // at most 600 ms
    void refresh() noexcept;                                 // build a new List soon
    List list() const noexcept;
    void front(HWND) noexcept;                               // headset thread, from the read it does anyway
    void wish(const Wish*,unsigned count) noexcept;
    void renew(Id) noexcept;                                 // M2: a new frame even if nothing changes
    void popups(const Real&,HMONITOR) noexcept;              // M2: id 0 ends the monitor session
    class Reader{                                            // headset thread, headset device
    public:
        void update(WindowCapture&,ID3D11Device*,ID3D11DeviceContext*,unsigned ease) noexcept;
        Picture window(Id) const noexcept;
        Picture thumb(HWND) const noexcept;
        Picture icon(HWND) const noexcept;
        Picture popup(unsigned) const noexcept;
        void forget(Id) noexcept;
    };
};
} // namespace vr::pane
