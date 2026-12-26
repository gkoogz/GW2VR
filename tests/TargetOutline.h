#pragma once
#include "NativeStereo.h"
#include "PoseCoverage.h"
#include "../src/Bridge.h"
#include "../src/LiveSwitch.h"
#include "../src/PlainView.h"
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <vector>
#ifdef GW2VR_FIXED_SHADERS
#include "FixedStereoShaders.h"
#endif

namespace vr {
namespace switches {
// The line the game draws around the selected target belongs to the shape
// its own camera sees. On (default): that line is taken off the picture dot
// by dot and laid at the distance of the target, so in an eye it keeps the
// shape the game camera saw. Off: it is taken off the picture whole and each
// eye gets a line around the target as that eye sees it (TargetOutline.h).
// On until the new way has been seen to work in the game.
inline LiveSwitch flatOutline{"flat-outline",false};
}
// The outline of the figure under the pointer, for each eye.
//
// How the game does it (frames recorded in the game, 25 Dec 2026,
// OutlineCensus.h): the draws of such a figure add 64 (another kind: 128) to
// the alpha of the scene picture. The last colour pass brightens the marked
// pixels and mixes a fixed colour into every unmarked pixel that touches a
// marked one, also diagonally, whatever its distance: a line one pixel wide.
// Edge smoothing follows. The add-on's copy of the picture before
// post-processing still has that alpha.
//
// So a scene with marks is taken in like this: its animated draws are drawn
// again from the game's camera, each with its label, and those that lie on
// marked pixels are the figure. The line is taken off the picture, and its
// colour and strength are measured there. Each eye labels the same draws with
// the pose it shows and gets the line around them. All of it stays on the
// headset's own card. The processor reads the result later and without
// waiting, only to know whether to go on and which few draws to label.
//
// Not covered, this keeps the old way: a figure none of the animated draws
// belong to (a chest, a door).
class TargetOutline {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    using View=Ptr<ID3D11ShaderResourceView>;
    using Access=Ptr<ID3D11UnorderedAccessView>;
public:
    // How many pixels around the marks are measured. The last of them must be
    // free of the line: it shows what else post-processing did there.
    static constexpr unsigned reach=4;
    // Marked, but nothing to label: ask again after this many scenes.
    static constexpr unsigned pause=8;
    struct Count {unsigned peeked{},looked{},found{},cleaned{},eyes{},draws{},failed{};};
    const Count& count() const noexcept {return count_;}
    bool active() const noexcept {return known_;}
    // While a scene is taken in, before its effects are separated. `curve`
    // is the display response of an earlier scene. Replaces next.world by a
    // copy without the line when this scene's eyes will get their own.
    void scene(ID3D11Device* device,ID3D11DeviceContext* ctx,NativeStereo& draws,Sample& next,
               ID3D11ShaderResourceView* curve) noexcept {
        scene_={};
        if(switches::flatOutline.on()) {known_=false;return;}
        const auto& f=next.info;
        if(!curve || !next.world || !next.surfaceColor || !next.depth || !f.width || !f.height ||
           f.width>4096 || f.height>4096 || !f.lens.valid() || !(f.zFar>0) || !draws.hasPoseDraws()) return;
        collect(ctx);
        try {
            if(!prepare(device)) {++count_.failed;return;}
            if(!known_) {
                // Is anything marked at all? One look at every 16th pixel.
                if(wait_) {--wait_;return;}
                Constants data{};
                data.size[0]=f.width;data.size[1]=f.height;
                ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
                const UINT zero[4]{};
                ctx->ClearUnorderedAccessViewUint(line_.write.Get(),zero);
                ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
                ID3D11ShaderResourceView* in[]={nullptr,next.surfaceColor.Get()};
                run(ctx,peek_.Get(),in,2,line_.write.Get(),(f.width+63)/64,(f.height+63)/64);
                submit(ctx,{});
                ID3D11Buffer* none{};
                ctx->CSSetConstantBuffers(0,1,&none);
                ctx->CSSetShader(nullptr,nullptr,0);
                ++count_.peeked;
                return;
            }
            if(!source_.prepare(device,f.width,f.height)) {++count_.failed;return;}
            Eye game;
            game.left=-f.lens.tanX;game.right=f.lens.tanX;game.down=-f.lens.tanY;game.up=f.lens.tanY;
            if(!draws.drawLabels(ctx,{source_},f.width,f.height,game,false)) return;
            ++count_.looked;
            Constants data{};
            data.size[0]=f.width;data.size[1]=f.height;data.zFar=f.zFar;
            ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
            ID3D11ShaderResourceView* in[]={next.world.Get(),next.surfaceColor.Get(),next.depth.Get(),
                                           source_.depth(),source_.labels(),curve};
            const UINT zero[4]{};
            ctx->ClearUnorderedAccessViewUint(sums_.write.Get(),zero);
            ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
            run(ctx,measure_.Get(),in,6,sums_.write.Get(),(f.width+15)/16,(f.height+15)/16);
            ID3D11ShaderResourceView* sums[]={sums_.read.Get()};
            run(ctx,choose_.Get(),sums,1,line_.write.Get(),1,1);
            submit(ctx,draws.labelledModels());
            if(image(device,f.width,f.height,DXGI_FORMAT_R8G8B8A8_UNORM,clean_)) {
                ID3D11ShaderResourceView* all[]={in[0],in[1],in[2],in[3],in[4],in[5],line_.read.Get()};
                run(ctx,copy_.Get(),in,1,clean_.write.Get(),(f.width+15)/16,(f.height+15)/16);
                run(ctx,clear_.Get(),all,7,clean_.write.Get(),(f.width+15)/16,(f.height+15)/16);
                next.world=clean_.read;
                scene_={f.sequence,f.generation,f.width,f.height,f.lens,true};
                ++count_.cleaned;
            }
        } catch(...) {++count_.failed;scene_={};}
        ID3D11Buffer* none{};
        ctx->CSSetConstantBuffers(0,1,&none);
        ctx->CSSetShader(nullptr,nullptr,0);
    }
    // The separation makes its own picture of next.world. When it could not,
    // the scene goes on showing ours: the next one must not write into it.
    void keepPicture() noexcept {clean_={};}
    // After the solid pass of one eye, with the same pose: which of its
    // pixels belong to the target.
    bool label(ID3D11Device* device,ID3D11DeviceContext* ctx,NativeStereo& draws,const FrameInfo& f,
               UINT w,UINT h,const Eye& eye) noexcept {
        labelled_=false;
        if(!scene_.ready || scene_.sequence!=f.sequence || scene_.generation!=f.generation) return false;
        try {
            if(!eye_.prepare(device,w,h)) return false;
            auto n=models_.empty()?0u:draws.drawLabels(ctx,{eye_,&models_},w,h,eye,true);
            if(!n) n=draws.drawLabels(ctx,{eye_},w,h,eye,true);
            count_.draws=n;
            width_=w;height_=h;
            return labelled_=n!=0;
        } catch(...) {++count_.failed;return false;}
    }
    // On the finished world of the same eye, before the interface.
    bool draw(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11RenderTargetView* rt,UINT outW,UINT outH,
              const Eye& eye,ID3D11ShaderResourceView* eyeDepth) noexcept {
        if(!std::exchange(labelled_,false) || !rt || !eyeDepth) return false;
        const UINT w=width_,h=height_,tw=(w+15)/16,th=(h+15)/16;
        if(!image(device,tw,th,DXGI_FORMAT_R8_UINT,tiles_) || !image(device,tw,th,DXGI_FORMAT_R8_UINT,around_)) {++count_.failed;return false;}
        D3D11_RENDER_TARGET_VIEW_DESC view{};
        rt->GetDesc(&view);
        const bool srgb=view.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || view.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        Ptr<ID3D11RenderTargetView> plain;
        if(srgb && view.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D && !view.Texture2D.MipSlice) {
            Ptr<ID3D11Resource> r;
            rt->GetResource(&r);
            plain=plainView(device,r.Get(),view.Format==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB?DXGI_FORMAT_R8G8B8A8_UNORM:
                                                                                     DXGI_FORMAT_B8G8R8A8_UNORM);
        }
        Constants data{};
        data.size[0]=w;data.size[1]=h;data.out[0]=float(outW);data.out[1]=float(outH);
        data.lens[0]=eye.left;data.lens[1]=eye.right;data.lens[2]=eye.down;data.lens[3]=eye.up;
        // Eye pixels for one pixel of the game, where both look straight on.
        data.scale=.5f*(w/(eye.right-eye.left)/(scene_.width/(2*scene_.lens.tanX))+
                        h/(eye.up-eye.down)/(scene_.height/(2*scene_.lens.tanY)));
        data.linear=srgb && !plain;
        if(!(data.scale>0) || !std::isfinite(data.scale)) return false;
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ctx->UpdateSubresource(constants_.Get(),0,nullptr,&data,0,0);
        ctx->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ID3D11ShaderResourceView* in[]={nullptr,nullptr,eyeDepth,eye_.depth(),eye_.labels(),nullptr,line_.read.Get()};
        run(ctx,find_.Get(),in,7,tiles_.write.Get(),tw,th);
        ID3D11ShaderResourceView* own[]={nullptr,nullptr,nullptr,nullptr,nullptr,tiles_.read.Get()};
        run(ctx,spread_.Get(),own,6,around_.write.Get(),(tw+7)/8,(th+7)/8);
        ID3D11Buffer* noBuffer{};
        ctx->CSSetConstantBuffers(0,1,&noBuffer);
        ctx->CSSetShader(nullptr,nullptr,0);
        ID3D11ShaderResourceView* all[]={nullptr,nullptr,eyeDepth,eye_.depth(),eye_.labels(),around_.read.Get(),line_.read.Get()};
        ID3D11ShaderResourceView* empty[7]{};
        const D3D11_VIEWPORT vp{0,0,float(outW),float(outH),0,1};
        ID3D11RenderTargetView* to=plain?plain.Get():rt;
        ctx->IASetInputLayout(nullptr);
        ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
        ctx->VSSetShader(corner_.Get(),nullptr,0);
        ctx->GSSetShader(nullptr,nullptr,0);
        ctx->RSSetState(nullptr);ctx->RSSetViewports(1,&vp);
        ctx->OMSetRenderTargets(1,&to,nullptr);
        ctx->OMSetBlendState(blend_.Get(),nullptr,~0u);
        ctx->OMSetDepthStencilState(nullptr,0);
        ctx->PSSetConstantBuffers(0,1,constants_.GetAddressOf());
        ctx->PSSetShaderResources(0,7,all);
        ctx->PSSetShader(draw_.Get(),nullptr,0);
        ctx->Draw(3,0);
        ctx->PSSetShaderResources(0,7,empty);
        ctx->PSSetConstantBuffers(0,1,&noBuffer);
        ctx->OMSetBlendState(nullptr,nullptr,~0u);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        ++count_.eyes;
        return true;
    }
    // Reads a finished measurement if there is one. Never waits.
    void collect(ID3D11DeviceContext* ctx) noexcept {
        for(auto& s:slots_) {
            if(!s.busy) continue;
            D3D11_MAPPED_SUBRESOURCE m{};
            const auto hr=ctx->Map(s.copy.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING) continue;
            s.busy=false;
            if(FAILED(hr)) continue;
            const auto* v=static_cast<const uint32_t*>(m.pData);
            const bool newest=s.order>read_;
            if(newest) {
                read_=s.order;
                known_=v[0] || v[5];
                if(!v[5]) {marks=v[4];explained=v[6];}
                // Marks that no labelled draw explains.
                if(!known_ && v[4]) wait_=pause;
                if(v[0]) {
                    ++count_.found;
                    std::memcpy(line,v+24,sizeof line);
                    strict=v[2]!=0;
                    models_.clear();
                    for(unsigned i=1;i<256;++i) if((v[8+i/32]|v[16+i/32])>>(i%32)&1)
                        if(std::find(models_.begin(),models_.end(),s.models[i])==models_.end()) models_.push_back(s.models[i]);
                }
            }
            ctx->Unmap(s.copy.Get(),0);
        }
    }
    // The lines of the last measurement read back, for the marks 64 and 128:
    // what they add and how much of the picture stays, at 1, 2 ... pixels
    // from the marks. strict: some marked pixels belong to no labelled draw.
    float line[2][reach+1][4]{};
    bool strict{};
    unsigned marks{},explained{}; // marked pixels, and those a labelled draw shows
private:
    struct Constants {
        UINT size[2]{};float zFar{};UINT unused{};
        float out[2]{},scale{};UINT linear{};
        float lens[4]{};
    };
    struct Buffer {View read;Access write;Ptr<ID3D11Buffer> data;};
    struct Picture {View read;Access write;UINT w{},h{};};
    struct Slot {Ptr<ID3D11Buffer> copy;bool busy{};uint64_t order{};DrawLabels::Models models{};};
    struct Scene {decltype(FrameInfo::sequence) sequence{};decltype(FrameInfo::generation) generation{};
                  UINT width{},height{};Lens lens{};bool ready{};};
    static constexpr UINT lineWords=24+2*4*(reach+1)+8,sumWords=1040+2*48;
    Ptr<ID3D11Device> device_;
    ID3D11Device* broken_{};
    Ptr<ID3D11ComputeShader> peek_,measure_,choose_,copy_,clear_,find_,spread_;
    Ptr<ID3D11VertexShader> corner_;
    Ptr<ID3D11PixelShader> draw_;
    Ptr<ID3D11BlendState> blend_;
    Ptr<ID3D11Buffer> constants_;
    Buffer sums_,line_;
    Picture clean_,tiles_,around_;
    PoseStencil source_,eye_;
    std::array<Slot,4> slots_;
    std::vector<DrawLabels::Model> models_;
    Scene scene_;
    Count count_;
    UINT width_{},height_{};
    uint64_t order_{},read_{};
    unsigned wait_{};
    bool known_{},labelled_{};
    static void run(ID3D11DeviceContext* ctx,ID3D11ComputeShader* cs,ID3D11ShaderResourceView* const* in,UINT n,
                    ID3D11UnorderedAccessView* out,UINT x,UINT y) {
        ID3D11ShaderResourceView* empty[8]{};
        ID3D11UnorderedAccessView* none{};
        ctx->CSSetShader(cs,nullptr,0);
        ctx->CSSetShaderResources(0,n,in);
        ctx->CSSetUnorderedAccessViews(0,1,&out,nullptr);
        ctx->Dispatch(x,y,1);
        ctx->CSSetUnorderedAccessViews(0,1,&none,nullptr);
        ctx->CSSetShaderResources(0,n,empty);
    }
    void submit(ID3D11DeviceContext* ctx,const DrawLabels::Models& models) noexcept {
        for(auto& s:slots_) if(!s.busy) {
            ctx->CopyResource(s.copy.Get(),line_.data.Get());
            s.busy=true;s.order=++order_;s.models=models;
            return;
        }
    }
    static bool image(ID3D11Device* device,UINT w,UINT h,DXGI_FORMAT format,Picture& p) noexcept {
        if(p.read && p.w==w && p.h==h) return true;
        p={};
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;d.Format=format;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        Ptr<ID3D11Texture2D> t;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&t)) || FAILED(device->CreateShaderResourceView(t.Get(),nullptr,&p.read)) ||
           FAILED(device->CreateUnorderedAccessView(t.Get(),nullptr,&p.write))) {p={};return false;}
        p.w=w;p.h=h;
        return true;
    }
    static bool words(ID3D11Device* device,UINT count,Buffer& b) noexcept {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=4*count;d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
        d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
        const std::vector<uint32_t> zero(count);
        const D3D11_SUBRESOURCE_DATA init{zero.data(),0,0};
        D3D11_SHADER_RESOURCE_VIEW_DESC r{};
        r.Format=DXGI_FORMAT_R32_TYPELESS;r.ViewDimension=D3D11_SRV_DIMENSION_BUFFEREX;
        r.BufferEx.NumElements=count;r.BufferEx.Flags=D3D11_BUFFEREX_SRV_FLAG_RAW;
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.Format=r.Format;u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        u.Buffer.NumElements=count;u.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
        return SUCCEEDED(device->CreateBuffer(&d,&init,&b.data)) &&
               SUCCEEDED(device->CreateShaderResourceView(b.data.Get(),&r,&b.read)) &&
               SUCCEEDED(device->CreateUnorderedAccessView(b.data.Get(),&u,&b.write));
    }
    // Creation happens on the eye thread the first time a scene has
    // pose information. Never run the compiler there in a headset build.
    static Ptr<ID3DBlob> program(const char* entry,const char* profile) noexcept {
#ifdef GW2VR_FIXED_SHADERS
        try {return baked::outline(entry,profile);}
        catch(...) {return {};}
#else
        return compile(entry,profile);
#endif
    }
#if defined(GW2VR_BAKE_SHADERS) || defined(GW2VR_TEST_OUTLINE)
public:
#endif
#if !defined(GW2VR_FIXED_SHADERS) || defined(GW2VR_TEST_OUTLINE)
    static Ptr<ID3DBlob> compile(const char* entry,const char* profile) noexcept;
#endif
private:
    bool prepare(ID3D11Device* device) noexcept {
        if(!device || broken_==device) return false;
        if(device_.Get()==device) return true;
        const auto counts=count_;
        *this=TargetOutline{};
        count_=counts;
        broken_=device; // until everything is there
        const auto make=[&](const char* name,Ptr<ID3D11ComputeShader>& cs) {
            const auto code=program(name,"cs_5_0");
            return code && SUCCEEDED(device->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&cs));
        };
        const auto v=program("corner","vs_5_0"),p=program("draw","ps_5_0");
        if(!v || !p || !make("peek",peek_) || !make("measure",measure_) || !make("choose",choose_) || !make("copy",copy_) || !make("spread",spread_) || !make("clear",clear_) || !make("find",find_) ||
           FAILED(device->CreateVertexShader(v->GetBufferPointer(),v->GetBufferSize(),nullptr,&corner_)) ||
           FAILED(device->CreatePixelShader(p->GetBufferPointer(),p->GetBufferSize(),nullptr,&draw_)) ||
           !words(device,sumWords,sums_) || !words(device,lineWords,line_)) return false;
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=sizeof(Constants);d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device->CreateBuffer(&d,nullptr,&constants_))) return false;
        d.ByteWidth=4*lineWords;d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(auto& s:slots_) if(FAILED(device->CreateBuffer(&d,nullptr,&s.copy))) return false;
        D3D11_BLEND_DESC b{};
        auto& t=b.RenderTarget[0];
        t.BlendEnable=TRUE;t.SrcBlend=D3D11_BLEND_ONE;t.DestBlend=D3D11_BLEND_SRC_ALPHA;t.BlendOp=D3D11_BLEND_OP_ADD;
        t.SrcBlendAlpha=D3D11_BLEND_ZERO;t.DestBlendAlpha=D3D11_BLEND_ONE;t.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED|D3D11_COLOR_WRITE_ENABLE_GREEN|D3D11_COLOR_WRITE_ENABLE_BLUE;
        if(FAILED(device->CreateBlendState(&b,&blend_))) return false;
        device_=device;broken_=nullptr;
        return true;
    }
};
#if !defined(GW2VR_FIXED_SHADERS) || defined(GW2VR_TEST_OUTLINE)
inline Microsoft::WRL::ComPtr<ID3DBlob> TargetOutline::compile(const char* entry,const char* profile) noexcept {
    static const char code[]=R"hlsl(
cbuffer Constants:register(b0) {
    uint2 size;float zFar;uint unused_;
    float2 outSize;float scale;uint toLinear;
    float4 lens;
};
Texture2D<float4> finished:register(t0);
Texture2D<float4> before:register(t1);  // ahead of post-processing
Texture2D<float> solid:register(t2);    // the game's depth / zFar, or the eye's reversed depth
Texture2D<float> labelDepth:register(t3);
Texture2D<uint2> labels:register(t4);
Texture2D<float4> curve:register(t5);
Texture2D<uint> tiles:register(t5);
ByteAddressBuffer sums:register(t0);
ByteAddressBuffer chosen:register(t6);
RWByteAddressBuffer result:register(u0);
RWTexture2D<unorm float4> picture:register(u0);
RWTexture2D<uint> tileOut:register(u0);
static const int R=4;
// Words of the sums: four for each label (pixels, of them marked 64, 128),
// then for each mark its pixels and how many of them have a label, then for
// each mark ten sums at each distance.
static const uint TOTAL=1024,PROFILE=1040;
uint profile(uint mark,uint k) {return 4*(PROFILE+48*(mark-1)+10*k);}
// The mark of a chosen draw, 0 for every other.
uint isChosen(uint label) {
    uint at=4*(label>>5),bit=label&31;
    uint one=chosen.Load(32+at)>>bit&1,two=chosen.Load(64+at)>>bit&1;
    return label ? (two?2:one):0;
}
float4 lineAt(uint mark,int k) {return asfloat(chosen.Load4(96+80*(mark-1)+16*k));}
// The limits are those of the game's own pass.
uint marked(int2 p) {
    float a=all(p>=0) && all(p<int2(size)) ? before.Load(int3(p,0)).a:0;
    return a>.491961?2:a>.24098?1:0;
}
// The add-on's fitted display response, as in LitStereo's displayDelta.
float3 graded(float3 c) {
    float3 x=c-.4,delta=curve.Load(int3(6,0,0)).rgb;
    [unroll] for(int i=0;i<3;++i) delta+=x[i]*(curve.Load(int3(i,0,0)).rgb+x[i]*curve.Load(int3(i+3,0,0)).rgb);
    return saturate(c+delta);
}
[numthreads(16,16,1)]
void peek(uint3 id:SV_DispatchThreadID) {
    uint none;
    if(marked(int2(id.xy*4+2))) result.InterlockedOr(20,1,none);
}
static const int S=16+2*R;
groupshared uint tag[S*S];
groupshared uint any_;
void gather(uint i,uint2 group) {
    if(i==0) any_=0;
    GroupMemoryBarrierWithGroupSync();
    [loop] for(int k=int(i);k<S*S;k+=256) {
        uint t=marked(int2(group*16)+int2(k%S,k/S)-R);
        tag[k]=t;
        if(t) InterlockedOr(any_,1);
    }
    GroupMemoryBarrierWithGroupSync();
}
bool nearest(int at,out int2 way,out float away,out uint mark) {
    way=0;away=99;mark=0;
    [loop] for(int y=-R;y<=R;++y) [loop] for(int x=-R;x<=R;++x) {
        uint t=tag[at+y*S+x];
        float d=sqrt(float(x*x+y*y));
        if(t && d<away && d<=R) {away=d;way=int2(x,y);mark=t;}
    }
    return mark!=0;
}
// The slope comes from small differences of products: whole steps of 1/255
// in them would look like a background that shines through the line.
static const float FINE=4080;
uint fixed_(float v) {return uint(saturate(v)*255+.5);}
[numthreads(16,16,1)]
void measure(uint3 id:SV_DispatchThreadID,uint3 group:SV_GroupID,uint3 own:SV_GroupThreadID,uint i:SV_GroupIndex) {
    // Only the surroundings of marks matter. No draw of the figure lies
    // elsewhere, and any other has no marked pixel here either.
    gather(i,group.xy);
    if(!any_ || any(id.xy>=size)) return;
    int3 p=int3(id.xy,0);
    int at=(own.y+R)*S+own.x+R;
    uint none,label=labels.Load(p).g;
    [branch] if(label) {
        // A label counts only where the game's own depth shows that draw.
        float z=solid.Load(p)*zFar,d=.08/max(labelDepth.Load(p),1e-7);
        if(abs(d-z)>max(.03,.02*z)) label=0;
    }
    if(label) {
        result.InterlockedAdd(16*label,1,none);
        if(tag[at]) result.InterlockedAdd(16*label+4*tag[at],1,none);
    }
    if(tag[at]) {
        result.InterlockedAdd(4*(TOTAL+2*tag[at]),1,none);
        if(label) result.InterlockedAdd(4*(TOTAL+2*tag[at]+1),1,none);
        return;
    }
    int2 way;float away;uint mark;
    if(!nearest(at,way,away,mark)) return;
    uint w=profile(mark,min(uint(away+.5)-1,uint(R-1)));
    float3 b=graded(before.Load(p).rgb),f=finished.Load(p).rgb;
    result.InterlockedAdd(w,1,none);
    result.InterlockedAdd(w+4,fixed_(b.r),none);result.InterlockedAdd(w+8,fixed_(b.g),none);result.InterlockedAdd(w+12,fixed_(b.b),none);
    result.InterlockedAdd(w+16,fixed_(f.r),none);result.InterlockedAdd(w+20,fixed_(f.g),none);result.InterlockedAdd(w+24,fixed_(f.b),none);
    result.InterlockedAdd(w+28,uint(dot(b,b)*FINE+.5),none);
    result.InterlockedAdd(w+32,uint(dot(b,f)*FINE+.5),none);
}
[numthreads(1,1,1)]
void choose() {
    uint pick[17],found=0,wide=0,part=0,marks=0,shown=0;
    [unroll] for(int a=0;a<17;++a) pick[a]=0;
    [loop] for(uint label=1;label<256;++label) {
        uint3 n=sums.Load3(16*label);
        if(n.x<4 || 2*(n.y+n.z)<n.x) continue;
        ++found;
        pick[(n.z>n.y?8:0)+(label>>5)]|=1u<<(label&31);
    }
    bool known=result.Load(0)!=0;
    [loop] for(uint mark=1;mark<3;++mark) {
        uint2 n=sums.Load2(4*(TOTAL+2*mark));
        marks+=n.x;shown+=n.y;
        if(!n.x || n.x>2*n.y) continue;
        // Edge pixels of the redraw miss the game's by a hair. Much more
        // than that is a part of the figure that no labelled draw shows.
        if(n.x>1.15*n.y+20) part=1;
        float4 row[R+1];
        [unroll] for(int q=0;q<=R;++q) row[q]=float4(0,0,0,1);
        uint last=profile(mark,R-1);
        float3 base=(float3(sums.Load3(last+16))-float3(sums.Load3(last+4)))/(255*max(float(sums.Load(last)),1));
        uint width=0;
        float peak=0;
        bool open=true;
        float3 usual=.3;
        [loop] for(int u=0;u<R-1;++u) {
            uint w=profile(mark,u);
            float count=float(sums.Load(w));
            if(count<8) open=false;
            float3 b=float3(sums.Load3(w+4))/(255*max(count,1)),m=float3(sums.Load3(w+16))/(255*max(count,1)),f=max(m-base,0);
            float2 dots=float2(sums.Load2(w+28))/(FINE*max(count,1));
            float vb=max(dots.x-dot(b,b),0),cov=dots.y-dot(b,m),much=length(f-b);
            if(u==0) {peak=much;usual=b;}
            open=open && much>max(.02,.15*peak);
            if(open) {
                // finished = stays * graded + line. A flat background cannot
                // tell the two apart: then the line is taken as added light.
                float stays=saturate((cov+.0002)/(vb+.0002));
                float3 most=f/max(b,.004);
                stays=min(stays,min(most.r,min(most.g,most.b)));
                row[u]=float4(max(f-stays*b,0),stays);
                width=u+1;
            }
        }
        uint to=96+80*(mark-1);
        bool same=known && asfloat(result.Load(to+12))<1;
        // Too few pixels to measure (a figure far away): the last line.
        if(!width && same) width=1;
        else if(width) {
            [unroll] for(int v=0;v<=R;++v)
                result.Store4(to+16*v,asuint(same?lerp(asfloat(result.Load4(to+16*v)),row[v],.35):row[v]));
            result.Store4(256+16*(mark-1),asuint(float4(usual,0)));
        }
        wide=max(wide,width);
    }
    bool ok=found>0 && wide>0;
    result.Store4(0,uint4(ok?1:0,ok?wide:0,part,found));
    result.Store3(16,uint3(marks,0,shown));
    [unroll] for(int g=0;g<16;++g) result.Store(32+4*g,ok?pick[g]:0);
}
[numthreads(16,16,1)]
void clear(uint3 id:SV_DispatchThreadID,uint3 group:SV_GroupID,uint3 own:SV_GroupThreadID,uint i:SV_GroupIndex) {
    gather(i,group.xy);
    if(!any_ || any(id.xy>=size)) return;
    int2 p=int2(id.xy);
    int at=(own.y+R)*S+own.x+R;
    float wide=float(chosen.Load(4));
    if(wide<=0) return;
    // The game's edge smoothing runs after its line and carries a part of it
    // one pixel further, to both sides: into the world and into the figure.
    int2 q=p;
    [branch] if(tag[at]) {
        int2 inward=0;
        [unroll] for(int k=0;k<9;++k) {
            int2 d=int2(k%3,k/3)-1;
            if(!tag[at+d.y*S+d.x]) inward-=d;
        }
        if(!any(inward)) return;
        q=p+2*sign(inward);
        // A thin part has no inside to learn its brightness from.
        if(marked(q)!=tag[at]) return;
        // The figure under the pointer is drawn lighter. By how much shows
        // two pixels further in.
        float3 gain=clamp((finished.Load(int3(q,0)).rgb+.02)/(graded(before.Load(int3(q,0)).rgb)+.02),.5,2.5);
        picture[id.xy]=float4(saturate(graded(before.Load(int3(p,0)).rgb)*gain),1);
        return;
    }
    int2 way;float away;uint mark;
    [branch] if(nearest(at,way,away,mark) && away<wide+1.5) {
        // The picture as it was graded without the line, with what the
        // post-processing adds just outside the line on the same surface.
        float3 rest=0;
        q=p+int2(round(-float2(way)/away*(wide+2.5-away)));
        float z=solid.Load(int3(p,0));
        [branch] if(all(q>=0) && all(q<int2(size)) && !marked(q) && abs(solid.Load(int3(q,0))-z)<.05*z)
            rest=clamp(finished.Load(int3(q,0)).rgb-graded(before.Load(int3(q,0)).rgb),-.1,.1);
        picture[id.xy]=float4(saturate(graded(before.Load(int3(p,0)).rgb)+rest),1);
    }
}
// The game's picture has another order of colours: no plain copy.
[numthreads(16,16,1)]
void copy(uint3 id:SV_DispatchThreadID) {
    if(all(id.xy<size)) picture[id.xy]=finished.Load(int3(id.xy,0));
}
// In an eye: reversed depth, nearer is larger.
uint inEye(int2 p,out float d) {
    d=0;
    uint mark=0;
    [branch] if(all(p>=0) && all(p<int2(size))) {
        d=labelDepth.Load(int3(p,0));
        mark=isChosen(labels.Load(int3(p,0)).g);
        if(solid.Load(int3(p,0))>1.02*d) mark=0;
    }
    return mark;
}
groupshared uint here;
[numthreads(16,16,1)]
void find(uint3 id:SV_DispatchThreadID,uint3 group:SV_GroupID,uint i:SV_GroupIndex) {
    if(i==0) here=0;
    GroupMemoryBarrierWithGroupSync();
    if(all(id.xy<size) && isChosen(labels.Load(int3(id.xy,0)).g)) InterlockedOr(here,1);
    GroupMemoryBarrierWithGroupSync();
    if(i==0) tileOut[group.xy]=here;
}
// A tile beside one with the figure can hold a piece of the line.
[numthreads(8,8,1)]
void spread(uint3 id:SV_DispatchThreadID) {
    uint near_=0;
    [unroll] for(int k=0;k<9;++k) near_|=tiles.Load(int3(int2(id.xy)+int2(k%3,k/3)-1,0));
    tileOut[id.xy]=near_;
}
float4 corner(uint id:SV_VertexID):SV_Position {
    float2 t=float2((id<<1)&2,id&2);
    return float4(t*float2(2,-2)+float2(-1,1),0,1);
}
float3 linearLight(float3 c) {return lerp(c/12.92,pow(max((c+.055)/1.055,0),2.4),step(.04045,c));}
float4 draw(float4 pixel:SV_Position):SV_Target {
    float2 at=pixel.xy*float2(size)/outSize;
    if(!tiles.Load(int3(uint2(at)>>4,0))) discard;
    int2 p=int2(at);
    float d;
    if(inEye(p,d)) discard;
    // The game's line has the same width in game pixels everywhere. Towards
    // the edge of the lens an eye spends more pixels on the same angle.
    float2 ray=lerp(float2(lens.x,lens.w),float2(lens.y,lens.z),at/float2(size));
    float unit=max(scale*pow(1+dot(ray,ray),.75),.25);
    float wide=float(chosen.Load(4)),behind=solid.Load(int3(p,0)),away=99;
    // A part of the figure without a label would get a line on the figure
    // itself. Then only what lies clearly behind it gets one.
    bool strict=chosen.Load(8)!=0;
    uint mark=0;
    int reach=min(int(ceil((wide+1)*unit)),14);
    [loop] for(int y=-reach;y<=reach;++y) [loop] for(int x=-reach;x<=reach;++x) {
        int2 q=p+int2(x,y);
        float far_=length(float2(q)+.5-at);
        [branch] if(far_<away) {
            uint m=inEye(q,d);
            if(m && (!strict || behind<.985*d)) {away=far_;mark=m;}
        }
    }
    float s=max(away/unit,1)-1;
    if(s>=wide) discard;
    int lower=min(int(s),R-1);
    if(!mark) discard;
    float4 c=lerp(lineAt(mark,lower),lineAt(mark,lower+1),s-lower);
    if(!toLinear) return c;
    // This picture blends linear light only. Right for the mean background
    // of the line, and close for one that is lighter or darker.
    float3 usual=asfloat(chosen.Load3(256+16*(mark-1))),with=c.a*usual+c.rgb;
    float3 slope=c.a*pow(max(with,.02)/max(usual,.02),1.3);
    float stays=saturate(min(dot(slope,1./3),1));
    float3 most=linearLight(with)/max(linearLight(usual),1e-4);
    stays=min(stays,min(most.r,min(most.g,most.b)));
    return float4(max(linearLight(with)-stays*linearLight(usual),0),stays);
}
)hlsl";
    Ptr<ID3DBlob> blob,errors;
    if(FAILED(D3DCompile(code,sizeof(code)-1,"TargetOutline",nullptr,nullptr,entry,profile,
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&blob,&errors))) {
#ifdef GW2VR_TEST_OUTLINE
        if(errors) std::fprintf(stderr,"%s\n%s\n",entry,static_cast<const char*>(errors->GetBufferPointer()));
#endif
        return {};
    }
    return blob;
}
#endif
} // namespace vr
