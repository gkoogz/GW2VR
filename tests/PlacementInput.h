#pragma once
#include <d3d11.h>
#include <algorithm>
#include <cstdint>

namespace vr {
// A DrawIndexed can use the first instance record, and a vertex input of
// stride zero is also a single, constant record. Normalize these to one
// step-rate-one row so WARP and both eyes use precisely the same inputs.
// The caller has already excluded shaders that consume generated IDs.
struct PlacementInput {
    enum class Kind : unsigned char { None, Instance, Fixed, Vertex };
    Kind kind{};
    UINT extent{};
    static constexpr UINT size(DXGI_FORMAT fmt) noexcept {
        // Only accepted input-assembler formats. The source layout has
        // already been created successfully on the game's device.
        if(fmt>=DXGI_FORMAT_R32G32B32A32_FLOAT && fmt<=DXGI_FORMAT_R32G32B32A32_SINT) return 16;
        if(fmt>=DXGI_FORMAT_R32G32B32_FLOAT && fmt<=DXGI_FORMAT_R32G32B32_SINT) return 12;
        if((fmt>=DXGI_FORMAT_R16G16B16A16_FLOAT && fmt<=DXGI_FORMAT_R16G16B16A16_SINT) ||
           (fmt>=DXGI_FORMAT_R32G32_FLOAT && fmt<=DXGI_FORMAT_R32G32_SINT)) return 8;
        if((fmt>=DXGI_FORMAT_R10G10B10A2_UNORM && fmt<=DXGI_FORMAT_R11G11B10_FLOAT) ||
           (fmt>=DXGI_FORMAT_R8G8B8A8_UNORM && fmt<=DXGI_FORMAT_R8G8B8A8_SINT) ||
           (fmt>=DXGI_FORMAT_R16G16_FLOAT && fmt<=DXGI_FORMAT_R16G16_SINT) ||
           (fmt>=DXGI_FORMAT_R32_FLOAT && fmt<=DXGI_FORMAT_R32_SINT) ||
           fmt==DXGI_FORMAT_B8G8R8A8_UNORM) return 4;
        if((fmt>=DXGI_FORMAT_R8G8_UNORM && fmt<=DXGI_FORMAT_R8G8_SINT) ||
           fmt==DXGI_FORMAT_R16_FLOAT || (fmt>=DXGI_FORMAT_R16_UNORM && fmt<=DXGI_FORMAT_R16_SINT)) return 2;
        if(fmt>=DXGI_FORMAT_R8_UNORM && fmt<=DXGI_FORMAT_R8_SINT) return 1;
        return 0;
    }
    bool add(const D3D11_INPUT_ELEMENT_DESC& a,UINT& next) noexcept {
        if(!a.InputSlot) return a.InputSlotClass==D3D11_INPUT_PER_VERTEX_DATA && !a.InstanceDataStepRate;
        if(a.InputSlot!=1 || a.InstanceDataStepRate>1) return false;
        const bool vertex=a.InputSlotClass==D3D11_INPUT_PER_VERTEX_DATA;
        if((vertex && a.InstanceDataStepRate) || (!vertex && a.InputSlotClass!=D3D11_INPUT_PER_INSTANCE_DATA)) return false;
        const Kind k=vertex?Kind::Vertex:(a.InstanceDataStepRate?Kind::Instance:Kind::Fixed);
        if(kind!=Kind::None && kind!=k) return false;
        const auto bytes=size(a.Format);
        if(!bytes) return false;
        const auto align=std::min(bytes,4u);
        const auto offset=a.AlignedByteOffset==D3D11_APPEND_ALIGNED_ELEMENT ?
            (next+align-1u)&~(align-1u) : a.AlignedByteOffset;
        if(offset>256u-bytes) return false;
        next=offset+bytes;
        extent=std::max(extent,next);
        kind=k;
        return true;
    }
    struct Range { UINT offset{},size{},stride{}; };
    // A nonzero stride in a second per-vertex slot describes a parallel
    // stream, even when the same shader also accepts per-instance input.
    // Clip both prefixes to a common vertex count. Actual indices still
    // have to fit when the worker first sees the index buffer.
    bool vertices(UINT stride,UINT offset,UINT first,UINT length,UINT limit,bool direct,Range& out) const noexcept {
        if(kind!=Kind::Vertex || !extent || stride<extent || stride>256) return false;
        const auto start=uint64_t(offset)+uint64_t(stride)*first;
        if(start>=length) return false;
        const UINT rows=std::min({limit,(length-UINT(start))/stride,(2u<<20)/stride});
        if(rows<3 || (direct && rows!=limit)) return false;
        out={UINT(start),rows*stride,stride};
        return true;
    }
    bool read(UINT step,UINT offset,UINT first,UINT count,UINT capacity,Range& result) const noexcept {
        if(kind==Kind::None || !extent || !count || (kind==Kind::Vertex && step) ||
           (kind!=Kind::Instance && first) || (count>1 && (!step || kind!=Kind::Instance))) return false;
        // A zero vertex stride repeats the addressed attributes. Do not
        // infer a size from a neighbouring draw or from the buffer tail.
        const auto stride=step?step:extent;
        if(stride>256 || stride<extent) return false;
        const auto start=uint64_t(offset)+uint64_t(step)*first;
        const auto bytes=uint64_t(stride)*count;
        if(bytes>8u*1024*1024 || start+bytes>capacity) return false;
        result={UINT(start),UINT(bytes),stride};
        return true;
    }
};
}
