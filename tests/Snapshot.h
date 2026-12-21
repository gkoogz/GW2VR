#pragma once
// Numeric inputs only, for a bounded diagnostic on a private WARP device.
// Transient for one run. Never serialize, log, or send a shader or buffer.
#include <d3d11.h>
#include <vector>
#include <cstdint>
#include <string>
#include <memory>
#include <atomic>
#include "View.h"
#include "Material.h"
#include "VertexMap.h"
#include "WorldLedger.h"
namespace vr {
// Optional replay of a bounded subset of the read-only scene depth pass.
// This flag is sampled once at capture start. Private display has a separate
// opt-in so the same captured packet can be compared with overlays off/on.
inline std::atomic<bool> captureOverlays{false};
enum class OverlayBlend : unsigned { None=0, Alpha=1, Premultiplied=2, AddAlpha=3, Add=4, Captured=5 };
struct SurfaceBlend {
    D3D11_BLEND src{},dst{};
    // Only factors defined by shader output and destination RGB can be
    // reproduced without desktop alpha, a second output or a blend constant.
    static bool supported(D3D11_BLEND b) {
        return (b>=D3D11_BLEND_ZERO && b<=D3D11_BLEND_INV_SRC_ALPHA) ||
               b==D3D11_BLEND_DEST_COLOR || b==D3D11_BLEND_INV_DEST_COLOR;
    }
    bool valid() const {return supported(src) && supported(dst);}
};
struct Attribute {
    std::string semantic;
    UINT index{};
    DXGI_FORMAT format{};
    UINT offset{};
    UINT slot{},step{};
};
struct Program {
    std::vector<uint8_t> code;
    VertexRead vertex{};
};
struct Calibration {
    UINT width{}, height{};
    Lens lens;
    float zFar{};
    std::vector<float> depth; // row-major normalized axial distance
};
struct StreamTicket;
struct MeshRange;
struct Snapshot {
    std::shared_ptr<Program> vs;
    std::shared_ptr<const VertexSample> vertexSample;
    bool singlePlacement{}; // a placement row normalized at capture
    std::vector<Attribute> layout; // per-vertex slot 0, optional per-instance slot 1
    std::vector<uint8_t> vb, cb; // trimmed vertices with base vertex already applied
    std::shared_ptr<StreamTicket> streamedVB;
    std::shared_ptr<MeshRange> meshRange;
    bool reuseMesh{};
    bool vertexRange() const noexcept {return reuseMesh || streamedVB!=nullptr;}
    UINT vbOffset{},vbBytes{};
    UINT stride{};
    UINT instanceStride{}, instanceCount{1};
    std::vector<uint8_t> instances; // rebased to StartInstanceLocation
    std::vector<uint32_t> indices; // triangle list, start=0 base=0
    std::shared_ptr<Calibration> camera;
    std::shared_ptr<Material> material;
    D3D11_CULL_MODE cull=D3D11_CULL_NONE;
    bool frontCCW{},displayEncoded{};
    OverlayBlend overlay=OverlayBlend::None;
    SurfaceBlend factors;
    // Always eligible for source depth. A complete original material can
    // also run in each eye. Never calibrate or retain as static scenery.
    bool surfaceOnly{};
    unsigned animatedVertices{}; // verified, zero-based streamed actor bytes
    unsigned animationSlot{}; // belongs only to this scene's animation feed, zero for no match
    bool transientGeometry{}; // CPU-writable, dynamic or staging source vertices or indices
    bool strictDepth{}; // source LESS, not LESS_EQUAL, on a read-only draw
    float sourceDepthBias{};
    uint64_t shadowId{}; // same-frame stream key only, zero if not paired
    UINT cascade{};      // zero for a camera draw, one-based atlas viewport otherwise
    bool extendedShadow{}; // lower priority, may never establish the camera fit
    ledger::Ticket witness{};
};
} // namespace vr
