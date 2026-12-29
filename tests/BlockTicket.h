#pragma once
#include <d3d11.h>
#include <atomic>
#include <memory>

namespace vr {
struct LightHandle;
struct BlockMarks;
struct BlockTicket {
#ifdef GW2VR_TEST_SOURCE_VERSIONS
    std::shared_ptr<struct ResidentBindings> bindings;
    // Published by the reader before the transition to done. The next
    // writer takes this reply only on reacquiring this exact page.
    std::shared_ptr<const struct ResidentFeed> reply;
#endif
#ifdef GW2VR_TEST_BLOCK_DELTA
    std::shared_ptr<BlockMarks> marks;
#endif
    enum State { writing,ready,reading,done,failed };
    std::atomic<State> state{writing};
    std::shared_ptr<const LightHandle> handle;
    UINT stride{};
    // Two pages carry compressed material blocks. Separate, lazy pages
    // carry exact single-level displacement fields, one texel per cell.
    static constexpr UINT maxBlocks=2048,maxFields=192;
    static constexpr UINT fields=4, extent=2048;
    // Two optional 2048 by 256 pages hold the authored lower levels of
    // ordinary RGBA and BGRA textures. Never take a displacement slot.
    static constexpr UINT colours=2, texelPages=fields+colours, maxColour=256;
    DXGI_FORMAT field=DXGI_FORMAT_UNKNOWN;
    UINT page{};
    bool colour() const noexcept {return field!=DXGI_FORMAT_UNKNOWN && page>=fields;}
    static DXGI_FORMAT colourFormat(DXGI_FORMAT f) noexcept {
        switch(f) {
        case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        case DXGI_FORMAT_R8G8B8A8_TYPELESS:return DXGI_FORMAT_R8G8B8A8_UNORM;
        case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        case DXGI_FORMAT_B8G8R8A8_TYPELESS:return DXGI_FORMAT_B8G8R8A8_UNORM;
        default:return DXGI_FORMAT_UNKNOWN;
        }
    }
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
