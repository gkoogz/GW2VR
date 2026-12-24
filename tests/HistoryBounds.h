#pragma once
#include "Observer.h"
#include <d3d11_1.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cmath>
#include <cstring>
#include <memory>
#include <stdexcept>
#include <vector>
#ifdef GW2VR_FIXED_SHADERS
#include "FixedStereoShaders.h"
#endif
#include "FirstUse.h"

namespace vr::scenery {
// A bound belongs to one immutable replay call in one captured angle. Store
// the inputs to the eye matrix (source x, y, homogeneous H, source w).
// Never divide by W. A prop behind the original camera can fill an XR eye.
struct ClipBox {
    float low[4]{},high[4]{};
    bool valid() const noexcept {
        for(unsigned j=0;j<4;++j)
            if(!(low[j]>=-1.e12f && high[j]<=1.e12f && low[j]<=high[j])) return false;
        return high[2]>=1 && low[2]<=1;
    }
    void include(const ClipBox& b) noexcept {
        for(unsigned j=0;j<4;++j) {
            low[j]=std::min(low[j],b.low[j]);
            high[j]=std::max(high[j],b.high[j]);
        }
    }
};
static_assert(sizeof(ClipBox)==32);

// Test support points against the actual asymmetric eye clip planes. The
// same source coordinates and pose are used by the history geometry shader.
// No near/far or size rejection. Z bias can change depth independently.
// The conservative slack includes both large-coordinate cancellation and
// points exactly on the boundary. Unknown or degenerate input stays visible.
struct EyePlanes {
    float plane[4][4]{};
    float guard[4]{};
    bool ready{};
    bool set(const ClipSource& source,const Eye& eye,const CameraDelta& delta) noexcept {
        float m[16];
        ready=false;
        if(!eyePointMatrix(source,eye,m,&delta)) return false;
        for(unsigned i=0;i<4;++i) {
            const float x=m[i*4],y=m[i*4+1],w=m[i*4+3];
            if(!(std::max({std::abs(x),std::abs(y),std::abs(w)})<1.e12f)) return false;
            plane[0][i]=w+x;
            plane[1][i]=w-x;
            plane[2][i]=w+y;
            plane[3][i]=w-y;
            guard[i]=.00002f*(std::abs(x)+std::abs(y))+.001f*std::abs(w);
        }
        return ready=true;
    }
    bool outside(const ClipBox& box) const noexcept {
        if(!ready || !box.valid()) return false;
        float slack=.0001f;
        for(unsigned i=0;i<4;++i)
            slack+=guard[i]*std::max(std::abs(box.low[i]),std::abs(box.high[i]));
        for(const auto& p:plane) {
            float maximum=slack;
            for(unsigned i=0;i<4;++i)
                maximum+=p[i]*(p[i]>=0 ? box.high[i] : box.low[i]);
            if(maximum<0) return true;
        }
        return false;
    }
};

struct HistorySurvey {
    struct Item {
        ClipBox extent;
        bool issued{};
    };
    std::vector<Item> items;
    bool depleted{};
    explicit HistorySurvey(size_t n):items(n) {}
};

// Private XR device only. Once a retained angle has actually been reused,
// run the original VS on complete ranges of dense vertex buffers. Stream
// output sees all vertices before clipping. A single reduction returns a
// bounded packet of extents, never vertex bytes, to the CPU. At most one
// packet in flight. A stale result can only update its original survey.
class HistoryBounds {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
public:
    static constexpr unsigned capacity=98304;
    // The driver builds a program the first time it is drawn, inside the
    // Flush of that pair: 9 to 22 ms for each survey program on the RX 7900
    // XT, by the size of its vertex stage (notes/run/perf-tools/firstuse.cpp
    // --survey: seven new ones in one Flush 64 to 151 ms). One packet holds
    // up to 48 draws, and a turn of the head in a new place brought every
    // program of the scenery at once. Bounds are optional and may arrive a
    // few pairs later: one never-drawn program per packet. Tests raise it.
    static inline unsigned firstUseBudget=1;
    // For a caller whose bounds are not optional: a whole packet as before.
    static constexpr unsigned wholePacket=48;
    unsigned firstUses() const noexcept {return firstUses_;}         // since creation
    unsigned mostFirstUses() const noexcept {return mostFirstUses_;} // in one packet
private:
    unsigned firstUses_{},mostFirstUses_{};
    // The mark travels with the program through every cache that keeps it.
    static constexpr GUID drawnMark{0x6f1c2a54,0x3b9e,0x4d17,{0x9a,0x41,0x7e,0x52,0x0c,0x88,0xd3,0x16}};
    static bool drawnBefore(ID3D11GeometryShader* program) noexcept {
        UINT size=1;
        char mark{};
        return program && SUCCEEDED(program->GetPrivateData(drawnMark,&size,&mark)) && mark;
    }
    static void markDrawn(ID3D11GeometryShader* program) noexcept {
        const char mark=1;
        program->SetPrivateData(drawnMark,1,&mark);
    }
    static constexpr unsigned block=384,calls=48;
    static constexpr unsigned blocks=capacity/block+calls;
    struct Info {UINT first,count;float zScale,zBias;};
    static_assert(sizeof(Info)==16 && blocks<=512);
    struct Slice {unsigned index,first,end;};
    Ptr<ID3D11Buffer> positions_,result_,read_,ranges_;
    Ptr<ID3D11ShaderResourceView> vertices_;
    Ptr<ID3D11UnorderedAccessView> output_;
    Ptr<ID3D11ComputeShader> shader_;
    Ptr<ID3D11Query> count_;
    std::weak_ptr<HistorySurvey> owner_;
    std::array<Slice,calls> slices_{};
    unsigned draws_{},groups_{},points_{};
    bool failed_{};
public:
    static Ptr<ID3DBlob> compile(const char* entry,const char* profile) {
#ifdef GW2VR_FIXED_SHADERS
        return baked::bounds(entry,profile);
#else
        static const char source[]=R"(
            struct Range { uint first, count; float scale, bias; };
            cbuffer Batch : register(b0) { Range work[512]; };
            Buffer<float4> vertex : register(t0);
            RWBuffer<float4> box : register(u0);
            groupshared float4 lo[64], hi[64];
            [numthreads(64,1,1)]
            void reduce(uint group:SV_GroupID,uint lane:SV_GroupIndex) {
                Range r=work[group];
                float4 lower=1.e30,upper=-1.e30;
                for(uint i=lane;i<r.count;i+=64) {
                    float4 p=vertex[r.first+i];
                    // Enclose either branch of the finite-point correction
                    // in ShaderLink, including rounding in z - scale * w.
                    float a=r.scale*p.w;
                    float h=(p.z-a)/r.bias;
                    float pad=4.e-6*(abs(p.z)+abs(a)+abs(r.bias))/abs(r.bias);
                    bool valid=all(abs(p)<1.e12) && abs(h)+pad<1.e12;
                    float4 v=float4(p.xy,h,p.w);
                    lower=min(lower,valid ? float4(v.xy,min(1,h-pad),v.w) : -1.e25);
                    upper=max(upper,valid ? float4(v.xy,max(1,h+pad),v.w) : 1.e25);
                }
                lo[lane]=lower;
                hi[lane]=upper;
                [unroll] for(uint n=32;n;n>>=1) {
                    GroupMemoryBarrierWithGroupSync();
                    if(lane<n) {
                        lo[lane]=min(lo[lane],lo[lane+n]);
                        hi[lane]=max(hi[lane],hi[lane+n]);
                    }
                }
                if(!lane) {
                    box[2*group]=lo[0];
                    box[2*group+1]=hi[0];
                }
            }
        )";
        Ptr<ID3DBlob> result,error;
        if(FAILED(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,entry,profile,
                             D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&result,&error)))
            throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"History bounds");
        return result;
#endif
    }
    bool create(ID3D11Device* device) noexcept try {
        auto buffer=[&](UINT size,UINT bind,Ptr<ID3D11Buffer>& b) {
            D3D11_BUFFER_DESC d{};
            d.ByteWidth=size;
            d.Usage=bind?D3D11_USAGE_DEFAULT:D3D11_USAGE_STAGING;
            d.BindFlags=bind;
            d.CPUAccessFlags=bind?0:D3D11_CPU_ACCESS_READ;
            return SUCCEEDED(device->CreateBuffer(&d,nullptr,&b));
        };
        if(!buffer(capacity*16,D3D11_BIND_STREAM_OUTPUT|D3D11_BIND_SHADER_RESOURCE,positions_) ||
           !buffer(blocks*32,D3D11_BIND_UNORDERED_ACCESS,result_) ||
           !buffer(blocks*32,0,read_) || !buffer(512*16,D3D11_BIND_CONSTANT_BUFFER,ranges_)) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC sr{};
        sr.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
        sr.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
        sr.Buffer.NumElements=capacity;
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.Format=sr.Format;
        u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        u.Buffer.NumElements=blocks*2;
        D3D11_QUERY_DESC query{D3D11_QUERY_SO_STATISTICS,0};
        auto blob=compile("reduce","cs_5_0");
        return SUCCEEDED(device->CreateShaderResourceView(positions_.Get(),&sr,&vertices_)) &&
               SUCCEEDED(device->CreateUnorderedAccessView(result_.Get(),&u,&output_)) &&
               SUCCEEDED(device->CreateQuery(&query,&count_)) &&
               SUCCEEDED(device->CreateComputeShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&shader_));
    } catch(...) {return false;}
    bool pending() const noexcept {return draws_!=0;}
    bool accept(ID3D11DeviceContext* ctx) noexcept {
        if(failed_) return false;
        if(!pending()) return true;
        D3D11_QUERY_DATA_SO_STATISTICS stats{};
        const HRESULT status=ctx->GetData(count_.Get(),&stats,sizeof(stats),D3D11_ASYNC_GETDATA_DONOTFLUSH);
        if(status==S_FALSE) return false;
        if(FAILED(status) || stats.NumPrimitivesWritten!=points_ ||
           stats.PrimitivesStorageNeeded!=points_) {
            failed_=true;
            return false;
        }
        D3D11_MAPPED_SUBRESOURCE data{};
        auto ready=ctx->Map(read_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data);
        if(ready==DXGI_ERROR_WAS_STILL_DRAWING) return false;
        if(FAILED(ready)) {failed_=true;return false;}
        if(auto frame=owner_.lock()) {
            const auto* boxes=static_cast<const ClipBox*>(data.pData);
            for(unsigned i=0;i<draws_;++i) {
                const auto& r=slices_[i];
                auto b=boxes[r.first];
                bool valid=b.valid();
                for(unsigned j=r.first+1;valid && j<r.end;++j) {
                    valid=boxes[j].valid();
                    b.include(boxes[j]);
                }
                if(valid) frame->items[r.index].extent=b;
            }
        }
        ctx->Unmap(read_.Get(),0);
        owner_.reset();
        draws_=groups_=points_=0;
        return true;
    }
    // A passthrough SO declaration on the original vertex bytecode. No
    // rasterizer, pixel shader or head-pose transform during measurement.
    static Ptr<ID3D11GeometryShader> output(ID3D11Device* device,const std::vector<uint8_t>& code) noexcept {
        const D3D11_SO_DECLARATION_ENTRY entry{0,"SV_Position",0,0,4,0};
        const UINT stride=16;
        Ptr<ID3D11GeometryShader> pass;
        device->CreateGeometryShaderWithStreamOutput(code.data(),code.size(),&entry,1,&stride,1,
                                                   D3D11_SO_NO_RASTERIZED_STREAM,nullptr,&pass);
        return pass;
    }
    template<class Call>
    static bool eligible(const Call& d,uint64_t minimum) noexcept {
        const uint64_t indexCount=uint64_t(d.count)*d.instanceCount;
        return indexCount>=minimum && indexCount<=capacity && d.retainable && !d.skinned && !d.surface && !d.refractive &&
               !d.vertexMap.texture && d.measure && d.source.valid() && std::abs(d.source.zBias)>1.e-9f;
    }
    template<class Packet>
    bool submit(ID3D11DeviceContext* ctx,ID3D11DeviceContext1* ranged,Packet& frame,uint64_t minimum,
                unsigned budget=firstUseBudget) noexcept {
        if(failed_ || pending() || !frame.survey || frame.survey->depleted) return false;
        auto& state=*frame.survey;
        std::array<Info,512> work{};
        bool more=false;
        unsigned fresh=0;
        for(unsigned i=0;i<frame.draws.size();++i) {
            const auto& d=frame.draws[i];
            if(state.items[i].issued || d.hidden || !eligible(d,minimum) || (d.ranges.count[0] && !ranged)) continue;
            // Validation proves that [0,max(index)] covers every
            // referenced vertex. Extra points can only enlarge the box.
            // Sparse streams stay on the triangle-only path.
            const UINT pointCount=d.vertices*d.instanceCount;
            if(pointCount>capacity-points_ || draws_==calls) {more=true;continue;}
            if(!drawnBefore(d.measure.Get())) {
                // Two draws of one new program cost the driver once.
                if(fresh>=(std::max)(budget,1u)) {more=true;continue;}
                ++fresh;
                markDrawn(d.measure.Get());
                FirstUse::count();
            }
            if(!draws_) {
                const UINT zero=0;
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_POINTLIST);
                ctx->PSSetShader(nullptr,nullptr,0);
                ctx->SOSetTargets(1,positions_.GetAddressOf(),&zero);
                ctx->Begin(count_.Get());
            }
            const unsigned start=groups_;
            for(unsigned j=0;j<pointCount;j+=block)
                work[groups_++]={points_+j,std::min(pointCount-j,block),d.source.zScale,d.source.zBias};
            slices_[draws_++]={i,start,groups_};
            points_+=pointCount;
            state.items[i].issued=true;
            ctx->IASetInputLayout(d.layout.Get());
            ID3D11Buffer* streams[]{d.vb.Get(),d.perInstance.Get()};
            const UINT strides[]{d.stride,d.instanceStride};
            const UINT offsets[]{d.vbOffset,d.instanceOffset};
            ctx->IASetVertexBuffers(0,2,streams,strides,offsets);
            ctx->VSSetShader(d.vs.Get(),nullptr,0);
            if(d.ranges.count[0])
                ranged->VSSetConstantBuffers1(0,1,d.cb.GetAddressOf(),d.ranges.first,d.ranges.count);
            else ctx->VSSetConstantBuffers(0,1,d.cb.GetAddressOf());
            ctx->GSSetShader(d.measure.Get(),nullptr,0);
            if(d.perInstance) ctx->DrawInstanced(d.vertices,d.instanceCount,0,0);
            else ctx->Draw(d.vertices,0);
        }
        // Hidden calls may be released for a later view. Their bounds are
        // optional. Never mark a hidden draw as measured.
        state.depleted=!more;
        firstUses_+=fresh;
        mostFirstUses_=(std::max)(mostFirstUses_,fresh);
        if(!draws_) return false;
        owner_=frame.survey;
        ctx->End(count_.Get());
        ctx->SOSetTargets(0,nullptr,nullptr);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->UpdateSubresource(ranges_.Get(),0,nullptr,work.data(),0,0);
        ctx->CSSetShader(shader_.Get(),nullptr,0);
        ctx->CSSetConstantBuffers(0,1,ranges_.GetAddressOf());
        ctx->CSSetShaderResources(0,1,vertices_.GetAddressOf());
        ctx->CSSetUnorderedAccessViews(0,1,output_.GetAddressOf(),nullptr);
        ctx->Dispatch(groups_,1,1);
        ID3D11UnorderedAccessView* empty=nullptr;
        ID3D11ShaderResourceView* none=nullptr;
        ID3D11Buffer* zero=nullptr;
        ctx->CSSetUnorderedAccessViews(0,1,&empty,nullptr);
        ctx->CSSetShaderResources(0,1,&none);
        ctx->CSSetConstantBuffers(0,1,&zero);
        ctx->CSSetShader(nullptr,nullptr,0);
        D3D11_BOX region{0,0,0,groups_*32,1,1};
        ctx->CopySubresourceRegion(read_.Get(),0,0,0,0,result_.Get(),0,&region);
        return true;
    }
};
}
