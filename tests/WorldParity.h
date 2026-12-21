#pragma once
#include "SurfaceDepth.h"
#include "Bridge.h"
#include "SpatialRows.h"
#include "SurfaceTags.h"
#include "LightArchive.h"
#include <wrl/client.h>
#include <d3dcompiler.h>
#include <cmath>
#include <cstring>
#include <algorithm>
#include <stdexcept>
#ifdef GW2VR_FIXED_SHADERS
#include "FixedStereoShaders.h"
#endif

namespace vr::ledger {
// A common set of rays sampled at the original desktop camera. The same
// subsample visits each available stage of a packet. No color comparison
// is made until both views agree about geometry. The usual angular fields
// are relative magnitudes. Hidden rows also record signed camera elevation
// to distinguish a low, upward-facing camera. No identity or map position.
class WorldParity {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    struct Parameters {
        float q[4],position[3],farZ;
        float eye[4],lens[2];
        UINT width,height,secondW,secondH,sequence,mode;
        float surfaceSlope,surfaceOffset;
        UINT tagged,oldCount;
        LightArchive::Transform earlier[4];
    };
    static_assert(sizeof(Parameters)==352);
    struct Transfer {
        Ptr<ID3D11Texture2D> read;
        SpatialRow row;
        UINT elevation{};
        bool pending{};
    };
    Ptr<ID3D11Device> owner_;
    Ptr<ID3D11ComputeShader> shader_;
    Ptr<ID3D11Buffer> constants_;
    Ptr<ID3D11Texture2D> output_;
    Ptr<ID3D11UnorderedAccessView> counts_;
    Ptr<ID3D11VertexShader> vs_;
    Ptr<ID3D11PixelShader> ps_;
    Ptr<ID3D11DepthStencilState> always_;
    Ptr<ID3D11DepthStencilView> refDepth_;
    Ptr<ID3D11ShaderResourceView> refColor_,refBackdrop_;
    Ptr<ID3D11RenderTargetView> refTargets_[2];
    static constexpr UINT refW=384,refH=216;
    uint64_t nextComparison_{};
    SurfaceTags tags_;
    Ptr<ID3D11ShaderResourceView> stampDepth_;
    float slope_{},bias_{};
    Transfer queue_[12]{};
    unsigned write_{},read_{},sampling_{},seen_{};
    uint64_t next_{},anchor_{};
    bool failed_{};
    static void check(HRESULT hr) {
        if(FAILED(hr)) throw std::runtime_error("World parity probe unavailable");
    }
    void initialize(ID3D11DeviceContext* ctx) {
        ctx->GetDevice(&owner_);
        auto code=compile("parity","cs_5_0");
        check(owner_->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shader_));
        D3D11_BUFFER_DESC b{};
        b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        b.ByteWidth=sizeof(Parameters);
        check(owner_->CreateBuffer(&b,nullptr,&constants_));
        D3D11_TEXTURE2D_DESC d{};
        d.Width=64;d.Height=d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_UINT;
        d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        check(owner_->CreateTexture2D(&d,nullptr,&output_));
        check(owner_->CreateUnorderedAccessView(output_.Get(),nullptr,&counts_));
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(auto& slot:queue_) check(owner_->CreateTexture2D(&d,nullptr,&slot.read));
    }
    void makeReference() {
        auto v=compile("seedVS","vs_5_0"),p=compile("seedPS","ps_5_0");
        check(owner_->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&vs_));
        check(owner_->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&ps_));
        D3D11_DEPTH_STENCIL_DESC state{};
        state.DepthEnable=true;state.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;state.DepthFunc=D3D11_COMPARISON_ALWAYS;
        check(owner_->CreateDepthStencilState(&state,&always_));
        D3D11_TEXTURE2D_DESC d{};
        d.Width=refW;d.Height=refH;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_D32_FLOAT;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        Ptr<ID3D11Texture2D> z,scene;
        check(owner_->CreateTexture2D(&d,nullptr,&z));
        check(owner_->CreateDepthStencilView(z.Get(),nullptr,&refDepth_));
        d.Format=DXGI_FORMAT_R8G8B8A8_TYPELESS;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        check(owner_->CreateTexture2D(&d,nullptr,&scene));
        D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
        srv.Format=DXGI_FORMAT_R8G8B8A8_UNORM;srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;srv.Texture2D.MipLevels=1;
        check(owner_->CreateShaderResourceView(scene.Get(),&srv,&refColor_));
        Ptr<ID3D11Texture2D> background;
        d.Format=srv.Format;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        check(owner_->CreateTexture2D(&d,nullptr,&background));
        check(owner_->CreateShaderResourceView(background.Get(),&srv,&refBackdrop_));
        for(unsigned i=0;i<2;++i) {
            D3D11_RENDER_TARGET_VIEW_DESC rt{};
            rt.Format=i?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_UNORM;
            rt.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
            check(owner_->CreateRenderTargetView(scene.Get(),&rt,&refTargets_[i]));
        }
    }
public:
    static Ptr<ID3DBlob> compile(const char* entry,const char* target) {
#ifdef GW2VR_FIXED_SHADERS
        return baked::parity(entry,target);
#else
        static const char source[]=R"hlsl(
struct OldView {float4 x,y,z,projection;};
cbuffer Params:register(b0) {
    float4 q;
    float3 offset;
    float farZ;
    float4 bounds;
    float2 lens;
    uint2 desktop;
    uint2 dims;
    uint sequence;
    uint mode;
    float slope;
    float bias;
    uint tagged;
    uint oldCount;
    OldView earlier[4];
}
cbuffer Selection:register(b1) {uint label;}
uint labelPS():SV_Target {return label;}
Texture2D<uint> family:register(t7);
RWTexture2D<uint> labels:register(u1);
Texture2D<float> sourceZ:register(t0);
Texture2D<float4> source:register(t1);
Texture2D<float> observed:register(t2);
Texture2D<float4> image:register(t3);
Texture2D<float> admitted:register(t4);
Texture2D<float4> replica:register(t5);
Texture2D<float> transmission:register(t6);
float4 seedVS(uint vertex:SV_VertexID):SV_Position {
    return float4(vertex==1?3:-1,vertex==2?-3:1,0,1);
}
// Pixel and compute shaders may choose different reciprocal
// approximations for float division. A sample exactly on a boundary
// must pick the same original texel in both and in the offline check.
uint2 referencePixel(uint2 xy) {
    return ((xy*2u+1u)*desktop)/(2u*dims);
}
float4 seedPS(float4 xy:SV_Position,out float depth:SV_Depth):SV_Target {
    int2 pixel=referencePixel(uint2(xy.xy));
    float d=sourceZ.Load(int3(pixel,0));
    depth=d>0 && d<1?saturate(.08/(d*farZ)):0;
    return float4(source.Load(int3(pixel,0)).rgb,1);
}
RWTexture2D<uint> counts:register(u0);
groupshared uint bins[64];
void count(uint i) {InterlockedAdd(bins[i],1);}
)hlsl"
#include "FieldCheck.hlsli"
R"hlsl(
float biggest(float3 x) {return max(x.r,max(x.g,x.b));}
float3 encode(float3 c) {
    c=saturate(c);
    return c<.0031308 ? c*12.92 : 1.055*pow(c,1/2.4)-.055;
}
bool edge(int2 pixel,float d) {
    float limit=max(.10,d*.012);
    [unroll] for(int i=-1;i<=1;i+=2) {
        if(abs(sourceZ.Load(int3(pixel+int2(i,0),0))*farZ-d)>limit ||
           abs(sourceZ.Load(int3(pixel+int2(0,i),0))*farZ-d)>limit) return true;
    }
    return false;
}
void sampleRay(uint2 cell) {
    count(0);
    // Small common offset changes between packets, never between eyes.
    float2 jitter=float2((sequence*5u)%13,(sequence*11u)%17)/float2(13,17);
    float2 uv=(cell+.15+.7*jitter)/float2(128,72);
    if(mode==4 || mode==5) {
        measureEye(uv);
        checkPreviouslySeen(cell,uv);
    }
    int2 p=clamp(int2(uv*desktop),int2(1,1),int2(desktop)-2);
    uv=(p+.5)/desktop;
    if(mode==6) {
        int2 dst=int2(uv*dims);
        int2 psrc=referencePixel(uint2(dst));
        float3 before=source.Load(int3(psrc,0)).rgb;
        float3 expected=image.Load(int3(psrc,0)).rgb;
        float3 rendered=replica.Load(int3(dst,0)).rgb;
        bool real=biggest(abs(expected-before))>.04;
        bool present=biggest(abs(rendered-before))>.04;
        float error=biggest(abs(expected-rendered));
        [branch] if(tagged) {
            // Test the exact *reference* ray, not the continuous grid UV.
            // A depth discontinuity or a foreground wall invalidates an
            // association even if the original triangle covers that ray.
            uint tag=family.Load(int3(psrc,0));
            float raw=observed.Load(int3(psrc,0));
            float d=sourceZ.Load(int3(psrc,0))*farZ;
            float z=bias/(raw-slope);
            if(tag>0 && tag<=1024 && raw>0 && raw<1 && z>=.08 && z<farZ &&
               d>.08 && z<=d+max(.02,.001*d)) {
                uint x=tag-1;
                InterlockedAdd(labels[uint2(x,0)],1);
                if(real) InterlockedAdd(labels[uint2(x,1)],1);
                if(real && !present) InterlockedAdd(labels[uint2(x,2)],1);
                if(error>.15) {
                    InterlockedAdd(labels[uint2(x,3)],1);
                    if(biggest(rendered-expected)>.15) InterlockedAdd(labels[uint2(x,4)],1);
                    if(all(abs(uv-.5)<.25)) InterlockedAdd(labels[uint2(x,5)],1);
                }
            }
        }
        if(real) count(1);
        if(present) count(2);
        if(real && present) count(3);
        if(real && !present) count(4);
        if(!real && present) count(5);
        if(error>.15) {
            count(6);
            if(biggest(expected-rendered)>.15) count(7);
            if(biggest(rendered-expected)>.15) count(8);
        }
        if(real || present) InterlockedAdd(bins[9],uint(round(error*255)));
        if(real && biggest(expected)>.85) count(10);
        if(real && biggest(expected)>.85 && !present) count(11);
        return;
    }
    float d=sourceZ.Load(int3(p,0))*farZ;
    bool geometry=d>.08 && d<.9999*farZ;
    if(mode==0) {
        float3 before=source.Load(int3(p,0)).rgb;
        float3 after=image.Load(int3(p,0)).rgb;
        float diff=biggest(abs(after-before));
        if(diff<1.5/255) return;
        count(1);
        bool bright=diff>.15;
        if(bright) count(2);
        float allZ=observed.Load(int3(p,0));
        bool located=allZ>0 && allZ<1;
        float reader=transmission.Load(int3(p,0));
        bool front=reader>0 && reader<=1 && reader*min(d,farZ)>=.08-2.e-6;
        if(front) count(10);
        bool ready=front || (located && admitted.Load(int3(p,0))==allZ);
        count(ready?3:located?4:5);
        if(bright) count(ready?6:located?7:8);
        if(!geometry) count(9);
        return;
    }
    if(!geometry) {count(1);return;}
    if(edge(p,d)) {count(2);return;}
    float3 v=float3((uv*float2(2,-2)+float2(-1,1))*lens,-1)*d;
    float z;
    float2 at;
    if(!toEye(v,at,z)) {count(3);return;}
    count(4);
    int2 origin=int2(floor(at*dims-.5));
    float best=1e12,nearest=1e12;
    int2 address=0;
    [unroll] for(int y=0;y<2;++y) [unroll] for(int x=0;x<2;++x) {
        int2 tap=clamp(origin+int2(x,y),0,int2(dims)-1);
        float raw=observed.Load(int3(tap,0));
        if(raw>0 && raw<=1) {
            float hit=.08/raw;
            float difference=abs(hit-z);
            nearest=min(nearest,hit);
            if(difference<best) {best=difference;address=tap;}
        }
    }
    float tolerance=max(.04,z*.0075);
    bool central=all(abs(at-.5)<.25);
    if(best>tolerance && nearest<z-tolerance) {count(5);return;}
    if(central) count(9);
    if(best>tolerance) {
        count(6);
        if(nearest>1e10) count(7);
        if(central) count(10);
        return;
    }
    count(8);
    if(mode>=4) {
        // The display curve is applied later to this private scratch image.
        // Compare in encoded space, excluding source edges and parallax.
        float3 target=source.Load(int3(p,0)).rgb;
        float3 actual=encode(image.Load(int3(address,0)).rgb);
        float error=biggest(abs(target-actual));
        InterlockedAdd(bins[11],uint(round(error*255)));
        if(error>.075) count(12);
        if(error>.20) count(13);
        if(central && error>.20) count(14);
        if(central && biggest(target-actual)>.20) count(15);
    }
}
[numthreads(8,8,1)]
void parity(uint3 id:SV_DispatchThreadID,uint k:SV_GroupIndex) {
    bins[k]=0;
    GroupMemoryBarrierWithGroupSync();
    sampleRay(id.xy);
    GroupMemoryBarrierWithGroupSync();
    InterlockedAdd(counts[uint2(k,0)],bins[k]);
}
)hlsl";
        Ptr<ID3DBlob> code,error;
        auto hr=D3DCompile(source,sizeof source-1,nullptr,nullptr,nullptr,entry,target,
                           D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error);
        if(FAILED(hr)) throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"Probe shader compilation");
        return code;
#endif
    }
    void collect(ID3D11DeviceContext* ctx,SpatialRows& rows) noexcept {
        if(!ctx) return;
        tags_.collect(ctx);
        if(!owner_) return;
        for(unsigned i=0;i<std::size(queue_);++i) {
            auto& s=queue_[read_];
            if(!s.pending) break;
            D3D11_MAPPED_SUBRESOURCE mapped{};
            auto hr=ctx->Map(s.read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&mapped);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING) break;
            if(SUCCEEDED(hr)) {
                const auto words=static_cast<const UINT*>(mapped.pData);
                auto row=s.row;
                const bool eye=row.stage==unsigned(View::FinalLeft) || row.stage==unsigned(View::FinalRight);
                for(unsigned group=0;group<(eye?4u:1u);++group) {
                    row.stage=group ? unsigned(View::FieldLeft)+2*(group-1)+
                        (s.row.stage-unsigned(View::FinalLeft)) : s.row.stage;
                    std::memcpy(row.bins.data(),words+16*group,sizeof(row.bins));
                    if(group==3) row.bins[15]=s.elevation;
                    rows.publish(row);
                }
                ctx->Unmap(s.read.Get(),0);
            } else rows.drop();
            s.pending=false;
            read_=(read_+1)%std::size(queue_);
        }
    }
    // Call at adoption, once per new scene, even when the scene lacks a
    // surface pass. A later eye can never be compared to an earlier frame.
    void select(ID3D11DeviceContext* ctx,SpatialRows& rows,const FrameInfo& f,uint64_t now) noexcept {
        collect(ctx,rows);
        tags_.reset();
        stampDepth_.Reset();
        sampling_=seen_=0;
        if(now<next_ || !f.sequence || f.sequence>UINT32_MAX || !f.capturedMs || failed_) return;
        next_=now+500;
        sampling_=unsigned(f.sequence);anchor_=f.capturedMs;
    }
    bool compare(const FrameInfo& f,uint64_t stamp) const noexcept {
        return !failed_ && sampling_ && sampling_==f.sequence && anchor_==f.capturedMs && stamp>=nextComparison_;
    }
    SurfaceTags* trace(ID3D11Device* device,ID3D11DeviceContext* ctx,const FrameInfo& f,
                       uint64_t stamp,const std::vector<Snapshot>& draws) noexcept {
        if(!compare(f,stamp) || tags_.pending()) return nullptr;
        try {
            Ptr<ID3DBlob> program;
            if(tags_.needsShader()) program=compile("labelPS","ps_5_0");
            if(tags_.prepare(device,ctx,f.width,f.height,draws,program.Get())) return &tags_;
        } catch(...) {tags_.reset();}
        return nullptr;
    }
    void depthTags(ID3D11ShaderResourceView* coverage,float slope,float bias) noexcept {
        if(coverage && slope>=1 && bias<0 && std::isfinite(slope) && std::isfinite(bias)) {
            // Coverage is stored in the private replay's depth range.
            stampDepth_=coverage;
            slope_=slope*SurfaceDepth::end;
            bias_=bias*SurfaceDepth::end;
        }
    }
    // Re-render the source lens in a private target. The same operation
    // serves the sparse live comparison and a selected developer trace.
    // Neither of these targets is allowed to alias incoming scene colour.
    template<class Render>
    bool reference(ID3D11DeviceContext* ctx,const FrameInfo& f,ID3D11ShaderResourceView* depth,
                   ID3D11ShaderResourceView* before,bool encoded,Render render) noexcept {
        if(!ctx || !depth || !before || !f.width || !f.height || failed_) return false;
        try {
            if(!owner_) initialize(ctx);
            if(!refDepth_) makeReference();
            Parameters p{};
            p.width=f.width;p.height=f.height;p.farZ=f.zFar;p.secondW=refW;p.secondH=refH;
            ctx->UpdateSubresource(constants_.Get(),0,nullptr,&p,0,0);
            ctx->RSSetState(nullptr);
            const D3D11_VIEWPORT viewport{0,0,float(refW),float(refH),0,1};
            ctx->RSSetViewports(1,&viewport);
            ctx->OMSetBlendState(nullptr,nullptr,~0u);
            ctx->OMSetDepthStencilState(always_.Get(),0);
            ctx->OMSetRenderTargets(1,refTargets_[0].GetAddressOf(),refDepth_.Get());
            ctx->IASetInputLayout(nullptr);
            ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
            ctx->VSSetShader(vs_.Get(),nullptr,0);
            ctx->GSSetShader(nullptr,nullptr,0);
            ctx->PSSetShader(ps_.Get(),nullptr,0);
            ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
            ID3D11ShaderResourceView* inputs[]{depth,before};
            ctx->PSSetShaderResources(0,2,inputs);
            ctx->Draw(3,0);
            ID3D11ShaderResourceView* none[2]{};
            ctx->PSSetShaderResources(0,2,none);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            Eye camera{};
            camera.left=-f.lens.tanX;camera.right=f.lens.tanX;
            camera.down=-f.lens.tanY;camera.up=f.lens.tanY;
            render(refTargets_[encoded?0:1].Get(),refDepth_.Get(),camera,refW,refH,refBackdrop_.Get());
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            return true;
        } catch(...) {
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            failed_=true;
            return false;
        }
    }
    // Deliberately separate from the headset pass. Seed an original-camera
    // target with the game's own incident color and its actual depth. Replay
    // only accepted transparent geometry with the ordinary material renderer.
    // No reprojected fallback, game state change, pixel dump or XR submission.
    template<class Render>
    void composite(ID3D11DeviceContext* ctx,SpatialRows& rows,uint64_t stamp,const FrameInfo& f,
                   ID3D11ShaderResourceView* depth,ID3D11ShaderResourceView* before,
                   ID3D11ShaderResourceView* after,bool encoded,Render render) noexcept {
        if(!compare(f,stamp) || !depth || !before || !after || !ctx || !owner_) return;
        nextComparison_=stamp+2000;
        if(reference(ctx,f,depth,before,encoded,[&](auto* rt,auto* z,const Eye& camera,UINT w,UINT h,auto* scratch) {
            render(rt,z,camera,w,h,scratch);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            submit(ctx,rows,stamp,View::Composite,f,camera,w,h,depth,before,stampDepth_.Get(),after);
        })) stampDepth_.Reset();
        else rows.drop();
    }
    void submit(ID3D11DeviceContext* ctx,SpatialRows& rows,uint64_t stamp,View stage,
                const FrameInfo& f,const Eye& eye,UINT w,UINT h,ID3D11ShaderResourceView* sourceDepth,
                ID3D11ShaderResourceView* sourceColor,ID3D11ShaderResourceView* measured,
                ID3D11ShaderResourceView* color=nullptr,ID3D11ShaderResourceView* accepted=nullptr,
                ID3D11ShaderResourceView* readers=nullptr,const LightArchive* earlier=nullptr) noexcept {
        const auto mode=unsigned(stage);
        if(!sampling_ || sampling_!=f.sequence || anchor_!=f.capturedMs || mode>6 || (seen_&(1u<<mode)) ||
           !ctx || !w || !h || !sourceDepth || !sourceColor || f.width<3 || f.height<3 ||
           (mode && mode!=6 && !measured) || ((!mode || mode>=4) && !color) || failed_) return;
        seen_|=1u<<mode;
        auto& slot=queue_[write_];
        if(slot.pending) {rows.drop();return;}
        try {
            if(!owner_) initialize(ctx);
            Parameters p{};
            std::copy_n(eye.orientation,4,p.q);std::copy_n(eye.position,3,p.position);
            p.eye[0]=eye.left;p.eye[1]=eye.right;p.eye[2]=eye.down;p.eye[3]=eye.up;
            p.farZ=f.zFar;p.lens[0]=f.lens.tanX;p.lens[1]=f.lens.tanY;
            p.width=f.width;p.height=f.height;p.secondW=w;p.secondH=h;
            p.sequence=unsigned(f.sequence);p.mode=mode;
            const auto* q=p.q;
            const float dirX=-2*(q[0]*q[2]+q[3]*q[1]);
            const float dirY=-2*(q[1]*q[2]-q[3]*q[0]);
            const float dirZ=1-2*(q[0]*q[0]+q[1]*q[1]);
            const auto age=GetTickCount64();
            auto& r=slot.row;r={};
            r.stamp=stamp;r.packet=unsigned(f.sequence);r.stage=mode;
            r.age=age>=f.capturedMs ? UINT(std::min<uint64_t>(age-f.capturedMs,60000)) : 0;
            r.yaw=UINT(std::round(std::abs(std::atan2(dirX,dirZ))*57.29578f));
            r.pitch=UINT(std::round(std::abs(std::asin(std::clamp(dirY,-1.f,1.f)))*57.29578f));
            r.distance=UINT(std::round(100*std::min(1000.f,std::hypot(p.position[0],p.position[1],p.position[2]))));
            slot.elevation=0;
            if(stage==View::FinalLeft || stage==View::FinalRight) {
                const auto& forward=f.camera.front;
                const float horizontal=std::hypot(forward[0],forward[2]);
                const float length=std::hypot(horizontal,forward[1]);
                // 0 is unavailable. 1..181 encode -90..+90 degrees.
                if(length>.95f && length<1.05f)
                    slot.elevation=UINT(91+std::lround(std::atan2(forward[1],horizontal)*57.29578f));
            }
            ID3D11ShaderResourceView* inputs[]{sourceDepth,sourceColor,measured,color,accepted,
                stage==View::Composite?refColor_.Get():nullptr,readers};
            ID3D11ShaderResourceView* history[2]{};
            if(earlier && (stage==View::FinalLeft || stage==View::FinalRight))
                p.oldCount=earlier->views(f,p.earlier,history);
            ID3D11ShaderResourceView* blank[7]{};
            ID3D11Buffer* empty{};
            ID3D11UnorderedAccessView* none{};
            constexpr UINT clear[4]{};
            if(stage==View::Composite && measured && tags_.beginCount(ctx)) {
                p.tagged=1;p.surfaceSlope=slope_;p.surfaceOffset=bias_;
            }
            ctx->UpdateSubresource(constants_.Get(),0,nullptr,&p,0,0);
            ctx->ClearUnorderedAccessViewUint(counts_.Get(),clear);
            ctx->CSSetShader(shader_.Get(),nullptr,0);
            ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
            ctx->CSSetShaderResources(0,7,inputs);
            ctx->CSSetShaderResources(8,2,history);
            ctx->CSSetUnorderedAccessViews(0,1,counts_.GetAddressOf(),nullptr);
            ctx->Dispatch(16,9,1);
            ctx->CSSetUnorderedAccessViews(0,1,&none,nullptr);
            ctx->CSSetShaderResources(0,7,blank);
            ctx->CSSetShaderResources(8,2,blank);
            ctx->CSSetConstantBuffers(0,1,&empty);
            ctx->CSSetShader(nullptr,nullptr,0);
            if(p.tagged) tags_.finishCount(ctx);
            ctx->CopyResource(slot.read.Get(),output_.Get());
            slot.pending=true;
            write_=(write_+1)%std::size(queue_);
        } catch(...) {failed_=true;rows.drop();}
    }
};
} // namespace vr::ledger
