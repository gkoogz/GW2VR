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
#include "JointAddress.h"
#include "ProjectionRows.h"
#include "WorldLedger.h"
#ifdef GW2VR_TEST_LAYOUT_SHARE
#include "LayoutShare.h"
#endif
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
// Why a see-through draw of the scene (tested against the depth, writing
// none) did not become a candidate for the eyes.
struct SurfaceRefusal {
    enum Reason : unsigned {
        Shape,      // not a list or strip of whole triangles
        Comparison, // passes behind or regardless of the scenery, not in front of it
        Target,     // not drawn into the scene's own picture
        Unblended,  // replaces the colour and is not a known replacement
        View,       // only a part of the picture (viewport or scissor)
        Generated,  // geometry program or outline drawing
        Writers,    // no refusal: blended sheets that write depth, taken in as see-through
        Reasons
    };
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
    ProjectionRows projection{};
    JointAddress joints{};
};
struct Calibration {
    UINT width{}, height{};
    Lens lens;
    float zFar{};
    std::vector<float> depth; // row-major normalized axial distance
};
struct StreamTicket;
struct MeshRange;
// A validated, normalized triangle list detached from the game's
// buffers. One immutable allocation can feed many scene snapshots.
struct VerifiedIndices {
    std::vector<uint32_t> values;
    UINT last{},stride{};
};
struct ParticleGroup;
struct ParticleTag {
    std::shared_ptr<const ParticleGroup> group;
    unsigned part{};
};
struct NormalDraw;
struct Snapshot {
    std::shared_ptr<Program> vs;
    std::shared_ptr<const VertexSample> vertexSample;
    bool singlePlacement{}; // a placement row normalized at capture
    bool splitVertices{}; // the second stream advances per vertex, never per instance
    // Normalized step is zero per vertex, one per instance.
#ifdef GW2VR_TEST_LAYOUT_SHARE
    SnapshotLayout<Attribute> layout;
#else
    std::vector<Attribute> layout;
#endif
    std::vector<uint8_t> vb, cb; // trimmed vertices with base vertex already applied
    std::shared_ptr<StreamTicket> streamedVB;
    std::shared_ptr<MeshRange> meshRange;
    bool reuseMesh{};
    bool vertexRange() const noexcept {return reuseMesh || streamedVB!=nullptr;}
    UINT vbOffset{},vbBytes{};
    UINT stride{};
    UINT instanceStride{}, instanceCount{1};
    std::vector<uint8_t> instances; // slot 1, rebased to first instance or the same low vertex as slot 0
    std::vector<uint32_t> indices; // owned while decoding, start=0 base=0
    std::shared_ptr<const VerifiedIndices> borrowed;
    const std::vector<uint32_t>& triangles() const noexcept {
        return borrowed?borrowed->values:indices;
    }
    std::shared_ptr<Calibration> camera;
    std::shared_ptr<Material> material;
    D3D11_CULL_MODE cull=D3D11_CULL_NONE;
    bool frontCCW{},displayEncoded{};
    OverlayBlend overlay=OverlayBlend::None;
    SurfaceBlend factors;
    // Always eligible for source depth. A complete original material can
    // also run in each eye. Never calibrate or retain as static scenery.
    bool surfaceOnly{};
    ParticleTag particle;
    unsigned animatedVertices{}; // verified, zero-based streamed actor bytes
    unsigned animationSlot{}; // belongs only to this scene's animation feed, zero for no match
    bool transientGeometry{}; // CPU-writable, dynamic or staging source vertices or indices
    bool strictDepth{}; // source LESS, not LESS_EQUAL, on a read-only draw
    float sourceDepthBias{};
    uint8_t rider{}; // moves with the player, see PlayerParts. Zero for everything else
    uint64_t shadowId{}; // same-frame stream key only, zero if not paired
    UINT cascade{};      // zero for a camera draw, one-based atlas viewport otherwise
    bool extendedShadow{}; // lower priority, may never establish the camera fit
    ledger::Ticket witness{};
    std::shared_ptr<NormalDraw> authored; // optional, from this scene's matching normal pass
    // The desktop depth fit, the eye draw and the secondary depth pass
    // must agree about the length and addressing of both vertex streams.
    bool validInputRows() const noexcept {
        bool first=false,second=false;
        for(const auto& a:layout) {
            if(a.slot>1 || a.step!=(splitVertices?0u:a.slot)) return false;
            const auto length=a.slot?instanceStride:stride;
            if(a.offset!=D3D11_APPEND_ALIGNED_ELEMENT && a.offset>=length) return false;
            if(a.slot) second=true;
            else first=true;
        }
        if(!first || !instanceCount) return false;
        if(!second) return !splitVertices && instances.empty() && !instanceStride && instanceCount==1;
        if(!instanceStride || instanceStride>256 || instances.size()>(8u<<20)) return false;
        if(!splitVertices) return instances.size()==uint64_t(instanceCount)*instanceStride;
        const auto bytes=vertexRange()?vbBytes:vb.size();
        return !singlePlacement && instanceCount==1 && !reuseMesh && stride && bytes && bytes%stride==0 &&
               instances.size()%instanceStride==0 && instances.size()/instanceStride==bytes/stride;
    }
};
} // namespace vr
