#pragma once
#include <d3d11.h>
#include "ViewportScale.h"
#ifdef GW2VR_TEST_PIXEL_DELTA
#include "PixelDelta.h"
#endif
#include <vector>
#include <memory>
#include <cstdint>
#include <array>
namespace vr {
struct LightTicket;
struct NormalTicket;
struct BlockTicket;
struct PixelProgram {
    std::vector<uint8_t> code;
    unsigned textures{},samplers{},constants{};
    unsigned cubes{},screenSamples{};
    std::vector<ViewportScale> viewport;
    // A rejected PS is never placed in executable code. Keep it only for
    // disassembly on the private worker before substituting a diffuse pass.
    bool needsDiffuse{};
    // Positive evidence from the accepted program, never assumed for
    // translated, unknown or manually constructed pixel shaders.
    bool fixedCoverage{};
    bool colorOnly{}; // Verified RGB shader without sampled resources.
    uint8_t refusal{}; // why it is drawn simplified, MaterialCapture::Refusal
#ifdef GW2VR_EYE_AUDIT
    unsigned serial{};
    std::shared_ptr<PixelProgram> original;
#endif
    std::vector<uint8_t> diffuseSource;
};
// Environment cubes can be plain or block compressed. One stacked image
// holds six faces of successively smaller levels at the top level's pitch.
namespace cubes {
inline UINT block(DXGI_FORMAT f) noexcept {
    switch(f) {
    case DXGI_FORMAT_BC1_UNORM:case DXGI_FORMAT_BC1_UNORM_SRGB: return 8;
    case DXGI_FORMAT_BC2_UNORM:case DXGI_FORMAT_BC2_UNORM_SRGB:
    case DXGI_FORMAT_BC3_UNORM:case DXGI_FORMAT_BC3_UNORM_SRGB:
    case DXGI_FORMAT_BC7_UNORM:case DXGI_FORMAT_BC7_UNORM_SRGB:
    case DXGI_FORMAT_BC6H_UF16:case DXGI_FORMAT_BC6H_SF16: return 16;
    default:return 0;
    }
}
inline UINT texel(DXGI_FORMAT f) noexcept {
    switch(f) {
    case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM:
    case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB: return 4;
    case DXGI_FORMAT_R16G16B16A16_FLOAT: return 8;
    default:return 0;
    }
}
inline bool supported(DXGI_FORMAT f) noexcept {return block(f) || texel(f);}
inline UINT pitch(DXGI_FORMAT f,UINT side) noexcept {
    return block(f)?((side+3)/4)*block(f):side*texel(f);
}
inline UINT rows(DXGI_FORMAT f,UINT side) noexcept {return block(f)?(side+3)/4:side;}
}
struct TransientImage {
    UINT w{},h{},pitch{},level{};
    DXGI_FORMAT format{};
    std::vector<uint8_t> pixels;
    bool pendingCopy{}; // Valid mapping during capture only. Cleared before publishing.
    // Mutually exclusive with pixels. A one-shot GPU light publication,
    // containing no game device COM references.
    std::shared_ptr<LightTicket> light;
    std::shared_ptr<NormalTicket> normals;
    // Coordinates in one-shot page cells. Each cell is a 4x4 compressed
    // block for BC material maps or one original texel for other formats.
    std::shared_ptr<BlockTicket> blocks;
    UINT blockX{},blockY{};
    // Authored, successively smaller mips in the same one-shot page.
    // The published SRV is contiguous, with no uninitialized levels.
    struct MipOrigin {uint16_t x{},y{};};
    std::array<MipOrigin,5> blockTail{};
    UINT tailCount{};
    bool fourByteColour() const noexcept {
        // BC2/3/5 have the same row pitch, but one row covers four lines.
        return format==DXGI_FORMAT_R8G8B8A8_UNORM || format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB ||
               format==DXGI_FORMAT_B8G8R8A8_UNORM || format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
    }
    size_t blockBytes() const noexcept {
        if(fourByteColour()) {
            size_t bytes=size_t(pitch)*h;
            for(UINT i=1;i<=tailCount && i<=blockTail.size();++i)
                bytes+=size_t(w>>i)*(h>>i)*4;
            return bytes;
        }
        const size_t base=size_t(pitch)*(h/4);
        size_t bytes=base;
        for(UINT i=0;i<tailCount && i<blockTail.size();++i) bytes+=base>>(2*(i+1));
        return bytes;
    }
    // One stacked readback. Face-major, with successively smaller mip
    // rectangles at a fixed row pitch. Zero identifies a regular 2D image.
    UINT cubeMips{};
};
struct Material {
    std::shared_ptr<PixelProgram> program;
    std::array<std::shared_ptr<TransientImage>,16> textures;
    std::array<D3D11_SAMPLER_DESC,16> samplers{};
    std::array<std::vector<uint8_t>,4> constants;
#ifdef GW2VR_TEST_PIXEL_DELTA
    std::array<PixelRef,4> sharedConstants;
#endif
    const std::vector<uint8_t>& constant(size_t slot) const noexcept {
#ifdef GW2VR_TEST_PIXEL_DELTA
        if(sharedConstants[slot]) return sharedConstants[slot]->bytes;
#endif
        return constants[slot];
    }
    // Belongs to the binding. A byte-identical ordinary texture can share
    // the same private SRV, and a screen light can arrive via CPU staging.
    bool viewLight14{},viewLight13{};
    bool surfaceLight{}; // proven opaque light input on a blended draw
    // Depth and scene colour are screen inputs. Recreate them on the
    // current eye's device. Scene colour can change within a pass.
    unsigned backgroundVersion{};
    enum : unsigned {reflection=1u<<10, softDepth=1u<<12, background=1u<<14};
    // Planar materials are opaque depth writers that consume the previous
    // scene. Never confuse these attachments with a lighting texture.
    bool refractive{};
    std::shared_ptr<LightTicket> mirror;
    unsigned screenInputs{};
    UINT sourceW{},sourceH{};
};
}
