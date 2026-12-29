#include "PortraitStereo.h"
#include <algorithm>
#include <cmath>

namespace vr {
namespace {
// One small reduction per character-select frame. The native prepass already
// contains the visible surface of the *current* model. Prefer the torso over
// projected weapons and islands of hair. The background is cleared to 1.
// A lit portrait needs its lens before this depth becomes readable. Keep
// one focal distance for that case. Both passes still use this frame's pose,
// vertex animation and materials. The CPU never reads the GPU result.
//
// For perspective z/w = A + B/w. Add shift.xy*(z - focus*w) to clip XY.
// After division this is a parallel, off-axis pair with a common zero plane.
// Do this between the original VS and PS, before clipping/rasterisation. Each
// eye has its own hardware depth test, including newly visible triangles.
constexpr char focusShader[]=R"(
Texture2D<float> nativeZ : register(t0);
Buffer<float4> observer : register(t1);
RWBuffer<float4> leftEye : register(u0);
RWBuffer<float4> rightEye : register(u1);
RWBuffer<float> previous : register(u2);
groupshared float2 sum[256];
[numthreads(16,16,1)]
void main(uint2 id:SV_GroupThreadID,uint ix:SV_GroupIndex) {
    float mode=observer[1].x,aspect=observer[1].y;
    float2 acc=0;
    if(mode!=1) {
        uint w,h;nativeZ.GetDimensions(w,h);
        [unroll] for(uint i=0;i<4;++i) [unroll] for(uint j=0;j<4;++j) {
            float2 q=(id+float2(16*i,16*j)+.5)/64-.5;
            float2 uv=float2(.5,.465)+q*float2(min(.7,.50/aspect),.68);
            float depth=nativeZ.Load(int3(uv*float2(w,h),0));
            float weight=saturate(1-3*dot(q,q));
            if(depth>0 && depth<.99999) acc+=weight*float2(1-depth,1);
        }
    }
    sum[ix]=acc;
    GroupMemoryBarrierWithGroupSync();
    [unroll] for(uint step=128;step>0;step>>=1) {
        if(ix<step)sum[ix]+=sum[ix+step];
        GroupMemoryBarrierWithGroupSync();
    }
    if(ix!=0)return;
    float mean=sum[0].y>30 ? sum[0].x/sum[0].y : 0;
    if(mode==1)mean=previous[0];
    if(mode==2)previous[0]=mean;
    // A small forward bias keeps the visible surface ahead of the art.
    // The selection camera's measured vertical focal length is ~4.92.
    // Scale the two physical eye offsets by a common factor. Preserve
    // both separation and roll while leaning. Leave Z and W unchanged.
    float focus=1-.98*mean;
    float k=mean>.001 && mean<.5 ?
        min(700.,4.92/max(.001,mean)):0;
    float4 shift=observer[0]*float4(1/aspect,1,1/aspect,1)*k;
    leftEye[0]=rightEye[0]=float4(1,0,0,0);
    leftEye[1]=rightEye[1]=float4(0,1,0,0);
    leftEye[2]=float4(shift.xy,1,0);rightEye[2]=float4(shift.zw,1,0);
    leftEye[3]=float4(-focus*shift.xy,0,1);rightEye[3]=float4(-focus*shift.zw,0,1);
    [unroll] for(uint r=4;r<13;++r){leftEye[r]=0;rightEye[r]=0;}
}
)";
static_assert(sizeof(MaterialTransform)==13*16);
} // namespace

void PortraitStereo::reset() noexcept {
    finish();releaseLights();
    shaders_.clear();replace_=0;links_=MaterialLinkCache{};
    for(auto& t:eyes_)t={};
    focus_.Reset();positions_.Reset();observer_.Reset();calibrate_.Reset();dev_.Reset();w_=h_=0;
}

bool PortraitStereo::init(ID3D11Device* dev,unsigned w,unsigned h) {
    if(dev_.Get()==dev && w_==w && h_==h)return calibrate_!=nullptr;
    reset();dev_=dev;w_=w;h_=h;
    if(!dev || dev->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0)return false;
    Ptr<ID3DBlob> code;
    if(FAILED(D3DCompile(focusShader,sizeof(focusShader)-1,nullptr,nullptr,nullptr,"main","cs_5_0",
                        D3DCOMPILE_ENABLE_STRICTNESS,0,&code,nullptr)))return false;
    for(auto& t:eyes_) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&t.image)) ||
           FAILED(dev->CreateShaderResourceView(t.image.Get(),nullptr,&t.view)) ||
           FAILED(dev->CreateRenderTargetView(t.image.Get(),nullptr,&t.color)))return false;
        Ptr<Tex> depth;
        d.Format=DXGI_FORMAT_R24G8_TYPELESS;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE;
        D3D11_DEPTH_STENCIL_VIEW_DESC ds{};
        ds.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;ds.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        D3D11_SHADER_RESOURCE_VIEW_DESC zs{};
        zs.Format=DXGI_FORMAT_R24_UNORM_X8_TYPELESS;zs.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
        zs.Texture2D.MipLevels=1;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&depth)) ||
           FAILED(dev->CreateDepthStencilView(depth.Get(),&ds,&t.z)) ||
           FAILED(dev->CreateShaderResourceView(depth.Get(),&zs,&t.depth)))return false;
        D3D11_BUFFER_DESC b{};
        b.ByteWidth=sizeof(MaterialTransform);b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
        D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
        u.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
        u.Buffer.NumElements=b.ByteWidth/16;
        if(FAILED(dev->CreateBuffer(&b,nullptr,&t.result)) ||
           FAILED(dev->CreateUnorderedAccessView(t.result.Get(),&u,&t.output)))return false;
        b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(dev->CreateBuffer(&b,nullptr,&t.transform)))return false;
    }
    D3D11_BUFFER_DESC b{};
    b.BindFlags=D3D11_BIND_SHADER_RESOURCE;b.ByteWidth=sizeof(PortraitView)+16;
    D3D11_SHADER_RESOURCE_VIEW_DESC view{};
    view.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;view.ViewDimension=D3D11_SRV_DIMENSION_BUFFER;
    view.Buffer.NumElements=2;
    if(FAILED(dev->CreateBuffer(&b,nullptr,&observer_)) ||
       FAILED(dev->CreateShaderResourceView(observer_.Get(),&view,&positions_)))return false;
    Ptr<ID3D11Buffer> focus;
    b.BindFlags=D3D11_BIND_UNORDERED_ACCESS;b.ByteWidth=sizeof(float);
    D3D11_UNORDERED_ACCESS_VIEW_DESC u{};
    u.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;u.Format=DXGI_FORMAT_R32_FLOAT;
    u.Buffer.NumElements=1;
    if(FAILED(dev->CreateBuffer(&b,nullptr,&focus)) ||
       FAILED(dev->CreateUnorderedAccessView(focus.Get(),&u,&focus_)))return false;
    return SUCCEEDED(dev->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&calibrate_));
}

void PortraitStereo::sample(ID3D11DeviceContext* c,unsigned w,unsigned h,PortraitView pose) noexcept try {
    ready_=false;
    if(!c || !w || !h)return;
    Ptr<ID3D11ShaderResourceView> depth;
    c->PSGetShaderResources(0,1,&depth);
    if(!depth)return;
    D3D11_SHADER_RESOURCE_VIEW_DESC sv{};depth->GetDesc(&sv);
    if(sv.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || sv.Texture2D.MostDetailedMip ||
       sv.Format!=DXGI_FORMAT_R24_UNORM_X8_TYPELESS)return;
    Ptr<ID3D11Resource> r;Ptr<Tex> data;
    depth->GetResource(&r);
    if(!r || FAILED(r.As(&data)))return;
    D3D11_TEXTURE2D_DESC d{};data->GetDesc(&d);
    if(d.Width!=w || d.Height!=h || d.ArraySize!=1 || d.SampleDesc.Count!=1)return;
    Ptr<ID3D11Device> dev;c->GetDevice(&dev);
    if(!init(dev.Get(),w,h))return;

    bool prepared=false;
    const auto lens=matchingDepth(depth.Get(),prepared)?Lens::Store:Lens::Measure;
    ready_=build(c,pose,depth.Get(),lens,!prepared);
} catch(...) { ready_=false; }

bool PortraitStereo::build(ID3D11DeviceContext* c,PortraitView pose,ID3D11ShaderResourceView* depth,
                           Lens lens,bool commit) {
    // No compute program or write targets may be active. Restore even an
    // unused texture binding. Do not touch the game's depth or uniforms.
    Ptr<ID3D11ComputeShader> cs;c->CSGetShader(&cs,nullptr,nullptr);
    if(cs)return false;
    ID3D11UnorderedAccessView* bound[3]{};
    c->CSGetUnorderedAccessViews(0,3,bound);
    if(bound[0] || bound[1] || bound[2]) {
        for(auto* item:bound)if(item)item->Release();
        return false;
    }
    Ptr<ID3D11ShaderResourceView> prior,other;
    c->CSGetShaderResources(0,1,&prior);c->CSGetShaderResources(1,1,&other);
    ID3D11ShaderResourceView* inputs[]{depth,positions_.Get()};
    ID3D11ShaderResourceView* restore[]{prior.Get(),other.Get()};
    // Multiply the off-axis shift about the measured convergence plane.
    // Apply once, after the physical lean limit, to both axes of both
    // eyes. The projection at the focus depth stays exactly stationary.
    // Share this factor between the model and its lighting, independently
    // of the painting, controls, and in-world camera.
    constexpr float modelDepth=1.4f;
    const struct { PortraitView eyes;float mode,aspect,pad[2]; } preview{
        {pose.lx*modelDepth,pose.ly*modelDepth,pose.rx*modelDepth,pose.ry*modelDepth},float(lens),float(w_)/h_,{}};
    static_assert(sizeof(preview)==32);
    c->UpdateSubresource(observer_.Get(),0,nullptr,&preview,0,0);
    ID3D11UnorderedAccessView* outputs[]{eyes_[0].output.Get(),eyes_[1].output.Get(),focus_.Get()};
    c->CSSetShader(calibrate_.Get(),nullptr,0);
    c->CSSetShaderResources(0,2,inputs);
    c->CSSetUnorderedAccessViews(0,3,outputs,nullptr);
    c->Dispatch(1,1,1);
    c->CSSetUnorderedAccessViews(0,3,bound,nullptr);
    c->CSSetShaderResources(0,2,restore);
    c->CSSetShader(nullptr,nullptr,0);
    // Do not change the geometry matrix between the surface and colour
    // passes. Store the new calibration separately for the next preview.
    if(commit)for(auto& t:eyes_)c->CopyResource(t.transform.Get(),t.result.Get());
    return true;
}

bool PortraitStereo::start(ID3D11DeviceContext* c,Tex* painting) noexcept {
    if(!ready_ || !painting || active_)return false;
    D3D11_TEXTURE2D_DESC d{};painting->GetDesc(&d);
    if(d.Width!=w_ || d.Height!=h_ || d.SampleDesc.Count!=1 || d.MipLevels!=1 ||
       d.ArraySize!=1 || d.Format!=DXGI_FORMAT_B8G8R8A8_UNORM)return false;
    for(auto& t:eyes_) {
        c->CopyResource(t.image.Get(),painting);
        c->ClearDepthStencilView(t.z.Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
    }
    active_=true;ready_=false;draws_=opaque_=0;
    return true;
}

ID3D11GeometryShader* PortraitStereo::link(ID3D11DeviceContext* c,Call::Lookup lookup) {
    if(!lookup)return nullptr;
    Ptr<ID3D11VertexShader> vs;Ptr<ID3D11PixelShader> ps;
    c->VSGetShader(&vs,nullptr,nullptr);c->PSGetShader(&ps,nullptr,nullptr);
    if(!vs || !ps)return nullptr;
    for(auto& pair:shaders_)if(pair.vs==vs && pair.ps==ps)return pair.gs.Get();

    Programs code;
    if(!lookup(vs.Get(),ps.Get(),code) || !code.vs || !code.ps)return nullptr;
    Ptr<ID3D11GeometryShader> gs;
    if(supportsMaterialInputs(code.ps->data(),code.ps->size())) {
        for(const auto& other:shaders_)if(other.vs==vs && other.gs) {gs=other.gs;break;}
        ShaderLink stage;
        if(!gs && links_.get(code.vs->data(),code.vs->size(),stage,MaterialLinkCache::Use::CurrentOnly))
            dev_->CreateGeometryShader(stage.bytecode->GetBufferPointer(),stage.bytecode->GetBufferSize(),nullptr,&gs);
    }
    // Many outfits can visit this one scene. A bounded cache must not
    // permanently reject every new material after the first 256 pairs.
    if(shaders_.size()<256)shaders_.push_back({vs,ps,gs});
    else {
        shaders_[replace_]={vs,ps,gs};
        replace_=(replace_+1)%shaders_.size();
    }
    return gs.Get();
}

bool PortraitStereo::replay(ID3D11DeviceContext* c,const Call& call,unsigned n,bool card) {
    if(!call.issue || !n || ++draws_>512)return false;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    c->IAGetPrimitiveTopology(&topology);
    if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST || n%3)return false;
    Ptr<ID3D11GeometryShader> prev;c->GSGetShader(&prev,nullptr,nullptr);
    Ptr<ID3D11Buffer> cb;c->GSGetConstantBuffers(0,1,&cb);
    if(prev || cb)return false;
    ID3D11Buffer* streams[D3D11_SO_BUFFER_SLOT_COUNT]{};
    c->SOGetTargets(D3D11_SO_BUFFER_SLOT_COUNT,streams);
    bool safe=true;
    for(auto* stream:streams)if(stream) {stream->Release();safe=false;}
    if(!safe)return false;

    ID3D11RenderTargetView* colors[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    Ptr<ID3D11DepthStencilView> z;
    c->OMGetRenderTargets(D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT,colors,&z);
    Ptr<ID3D11RenderTargetView> color;color.Attach(colors[0]);
    for(unsigned i=1;i<std::size(colors);++i)if(colors[i]) {colors[i]->Release();safe=false;}
    if(!safe || !color || (!card && !z))return false;
    ID3D11UnorderedAccessView* writes[D3D11_PS_CS_UAV_REGISTER_COUNT-1]{};
    c->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,1,UINT(std::size(writes)),writes);
    for(auto* view:writes)if(view) {view->Release();safe=false;}
    if(!safe)return false;
    D3D11_RENDER_TARGET_VIEW_DESC rt{};color->GetDesc(&rt);
    if(rt.Format!=DXGI_FORMAT_B8G8R8A8_UNORM || rt.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D)return false;
    if(z) {
        D3D11_DEPTH_STENCIL_VIEW_DESC zd{};z->GetDesc(&zd);
        if(zd.Format!=DXGI_FORMAT_D24_UNORM_S8_UINT || zd.ViewDimension!=D3D11_DSV_DIMENSION_TEXTURE2D ||
           zd.Flags)return false;
    }
    Ptr<ID3D11DepthStencilState> state;UINT reference{};
    c->OMGetDepthStencilState(&state,&reference);
    D3D11_DEPTH_STENCIL_DESC ds{};
    ds.DepthEnable=TRUE;ds.DepthFunc=D3D11_COMPARISON_LESS;ds.DepthWriteMask=D3D11_DEPTH_WRITE_MASK_ALL;
    if(state)state->GetDesc(&ds);
    if(ds.StencilEnable || (!card && (!ds.DepthEnable ||
       (ds.DepthFunc!=D3D11_COMPARISON_LESS && ds.DepthFunc!=D3D11_COMPARISON_LESS_EQUAL &&
        ds.DepthFunc!=D3D11_COMPARISON_EQUAL))))return false;
    // An equality pass depends on an earlier depth writer. The private
    // targets start clear. Never call a completely rejected pass a model.
    if(!card && !opaque_ && ds.DepthFunc==D3D11_COMPARISON_EQUAL)return false;
    auto* gs=card?nullptr:link(c,call.lookup);
    if(!card && !gs)return false;
    LightInput light;
    if(!card && !lightInput(c,light))return false;

    // All potentially failing steps precede the first pipeline change.
    // The original draw runs after these copies with its exact targets.
    // Foreground paint uses its own shader and stays at the plane.
    if(gs)c->GSSetShader(gs,nullptr,0);
    for(unsigned eye=0;eye<2;++eye) {
        auto& t=eyes_[eye];
        c->OMSetRenderTargets(1,t.color.GetAddressOf(),z?t.z.Get():nullptr);
        if(gs)c->GSSetConstantBuffers(0,1,t.transform.GetAddressOf());
        if(light.original)c->PSSetShaderResources(light.slot,1,&light.view[eye]);
        call.issue(c,n,call.first,call.base);
    }
    if(light.original)c->PSSetShaderResources(light.slot,1,light.original.GetAddressOf());
    c->OMSetRenderTargets(1,color.GetAddressOf(),z.Get());
    if(gs) {
        c->GSSetConstantBuffers(0,1,cb.GetAddressOf());
        c->GSSetShader(nullptr,nullptr,0);
        if(ds.DepthWriteMask==D3D11_DEPTH_WRITE_MASK_ALL)++opaque_;
    }
    return true;
}

void PortraitStereo::draw(ID3D11DeviceContext* c,const Call& call,unsigned count,bool card) noexcept try {
    if(active_ && !replay(c,call,count,card))finish();
} catch(...) {finish();}
} // namespace vr
