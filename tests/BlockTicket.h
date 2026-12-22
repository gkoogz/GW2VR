#pragma once
#include <d3d11.h>
#include <atomic>
#include <memory>

namespace vr {
struct LightHandle;
struct BlockTicket {
    enum State { writing,ready,reading,done,failed };
    std::atomic<State> state{writing};
    std::shared_ptr<const LightHandle> handle;
    UINT stride{};
    // Two pages carry compressed material blocks. Separate, lazy pages
    // carry exact single-level displacement fields, one texel per cell.
    static constexpr UINT maxBlocks=2048,maxFields=192;
    static constexpr UINT fields=4, extent=2048;
    DXGI_FORMAT field=DXGI_FORMAT_UNKNOWN;
    UINT page{};
    DXGI_FORMAT format() const noexcept {
        if(field!=DXGI_FORMAT_UNKNOWN) return field;
        return stride==8 ? DXGI_FORMAT_R16G16B16A16_UINT : DXGI_FORMAT_R32G32B32A32_UINT;
    }
    static bool transferable(DXGI_FORMAT f) noexcept {
        switch(f) {
        case DXGI_FORMAT_R16G16_FLOAT:case DXGI_FORMAT_R16G16_UNORM:case DXGI_FORMAT_R16G16_SNORM:
        case DXGI_FORMAT_R32_FLOAT:case DXGI_FORMAT_R8G8B8A8_UNORM:return true;
        default:return false;
        }
    }
};
}
