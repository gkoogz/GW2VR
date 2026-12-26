#pragma once

#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstddef>
#include <memory>
#include <string>
#include <unordered_map>
#include <vector>

namespace vr {
// Triangle GS for a private position-only raster pass. Bind a 64-byte,
// row-major float4x4 to GS b0. The output is mul(clipRow, matrix).
struct ShaderLink {
    Microsoft::WRL::ComPtr<ID3DBlob> bytecode;
    UINT positionRegister = ~0u;
};

// Compile from the reflected VS output signature. Clears out on failure.
// This requires the D3D compiler. Keep it off the rendering hot path.
bool buildShaderLink(const void* vs, std::size_t size, ShaderLink& out, std::string* reason = nullptr);
// Check the original pixel shader before inserting a geometry stage. This
// stage preserves VS outputs only, so a PS requiring SV_PrimitiveID is unsafe.
bool supportsMaterialInputs(const void* ps, std::size_t size) noexcept;
// GS b0 for the material pass. The second matrix maps (clip.xyw,1) to
// metres from the captured avatar's feet in world axes. Zero disables it.
struct MaterialTransform {
    float clip[16]{};
    float avatar[16]{};
    // The first three columns map captured geometry into the live camera.
    // Column four is metadata, never consumed by the position transform.
    // [3] signed winding tolerance, [7] early clipping, [15] depth comparison.
    float primary[16]{};
    // X,Y describe a measured sky plane on linked late surfaces.
    // Z,W hold the source clip coefficients A,B. A zero B bypasses
    // conversion for the independent reflection projection.
    float depth[4]{};
};
static_assert(sizeof(MaterialTransform)==208);
// Preserve the original typed interpolants and position register for a
// private material pass. Does not alter the original vertex program.
bool buildMaterialLink(const void* vs, std::size_t size, ShaderLink& out, std::string* reason = nullptr);

class MaterialSources;
class MaterialPrimer;

// Owned by one private scene builder. Distinct game programs can have
// identical output layouts and use the same verified geometry shader.
class MaterialLinkCache {
    std::unordered_map<std::string,ShaderLink> links_;
    std::size_t reused_{};
    std::shared_ptr<MaterialPrimer> primer_;
    bool useLibrary_=true;
public:
    enum class Library { PreferBuiltIn, DynamicOnly };
    MaterialLinkCache()=default;
    explicit MaterialLinkCache(Library library) : useLibrary_(library==Library::PreferBuiltIn) {}
    std::size_t builtIn() const noexcept {return reused_;}
    // Optional, per-session preparation of newly registered layouts. Owner
    // thread only, like get(). Never waits for a result on a cache miss.
    struct Ahead {std::size_t examined{},attempted{},ready{},used{};};
    void watch(const std::shared_ptr<MaterialSources>& source) noexcept;
    Ahead ahead() const noexcept;
    static std::string interfaceOf(const void* data,std::size_t size);
    // Only draws that never enter the scenery history may omit its
    // depth tests. Keep this decision separate from the output signature.
    enum class Use { History, CurrentOnly };
    struct Source {const void* data{};std::size_t size{};Use use=Use::History;};
    // Synchronous to the private builder only. No source bytes or D3D
    // device are held by the cache. get() is the fallback for any miss.
    std::size_t prepare(const std::vector<Source>& sources) noexcept;
    std::size_t layouts() const noexcept {return links_.size();}
    template<class Visit> void layoutNames(Visit visit) const {
        for(const auto& item:links_)visit(item.first);
    }
    bool get(const void* vs,std::size_t size,ShaderLink& out,Use use=Use::History);
};

// Same layout check as buildShaderLink. Position and material programs
// have different outputs and must never share a bytecode cache.
class PositionLinkCache {
    std::unordered_map<std::string,ShaderLink> links_;
public:
    bool get(const void* vs,std::size_t size,ShaderLink& out);
};

// Check structural linkage and the GS resource layout. Reflection does not
// establish the meaning of a VS output or prove arbitrary shader behaviour.
bool verifyShaderLink(const void* vs, std::size_t vsSize, const void* gs, std::size_t gsSize,
                      std::string* reason = nullptr);
} // namespace vr
