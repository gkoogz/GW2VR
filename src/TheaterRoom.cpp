#include "TheaterRoom.h"
#include "HudPrograms.h"
#include <algorithm>
#include <cmath>

namespace vr {
namespace {
struct V {
    float x,y,z;
    V operator+(V b)const{return {x+b.x,y+b.y,z+b.z};}
    V operator*(float k)const{return {x*k,y*k,z*k};}
};
float dot(V a,V b){return a.x*b.x+a.y*b.y+a.z*b.z;}
V cross(V a,V b){return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
V unit(V a,V fallback) {
    const float q=dot(a,a);
    return q>.000001f && std::isfinite(q)?a*(1/std::sqrt(q)):fallback;
}
V xyz(const float* a){return {a[0],a[1],a[2]};}
struct RoomView {
    float orientation[4],seat[4],angles[4];
};
}

TheaterRoom::Probes TheaterRoom::Probes::place(const FrameInfo& f) noexcept {
    Probes result{};
    const auto lens=f.lens;
    if(!lens.valid() || !std::isfinite(lens.tanX+lens.tanY))return result;
    const V front=unit(xyz(f.camera.front),{0,0,1});
    const V side=unit(cross(xyz(f.camera.up),front),{1,0,0});
    const V up=unit(cross(front,side),{0,1,0});
    // Keep the footprints level in map space, even while the game pitches.
    const V ahead=unit({front.x,0,front.z},{-side.z,0,side.x});
    const V lateral={ahead.z,0,-ahead.x};
    const V feet=xyz(f.theaterFeet);
    const float distance=dot(feet,front);
    const bool actor=f.theaterFeet[3]>0 && dot(feet,feet)<=42*42 && distance>.65f;
    result.feetHeight=actor?feet.y:0;
    result.farPlane=f.zFar;
    result.radius=actor?std::clamp(distance*.145f,.90f,2.8f):1;
    const auto slope=[&](float u,float v){
        return front.y+(2*u-1)*lens.tanX*side.y+(1-2*v)*lens.tanY*up.y;
    };
    for(unsigned i=0;i<8;++i) {
        const bool top=i>=4,outer=(i&2)!=0;
        const float sign=(i&1)?1.f:-1.f;
        auto& site=result.sites[i];
        // A direction outside the captured image has no colour. The spare
        // sightline stays in the same quadrant and must still pass the
        // depth and elevation checks. Never stretch a border texel.
        const float u=.5f+sign*(outer?.28f:.17f),v=top?(outer?.055f:.176f):(outer?.70f:.86f);
        site={u,v,-1,slope(u,v)};
        if(!actor)continue;
        const float rise=top?std::clamp(.85f*distance,4.5f,24.f):0;
        const float r=top?rise*.48f:result.radius;
        const V p=feet+(lateral*sign+ahead*(outer?1.f:-1.f))*r+V{0,rise,0};
        const float z=dot(p,front);
        if(!(z>.32f))continue;
        const float x=.5f+.5f*dot(p,side)/(lens.tanX*z);
        const float y=.5f-.5f*dot(p,up)/(lens.tanY*z);
        if(x>.025f && x<.975f && y>.025f && y<.975f)
            site={x,y,z,slope(x,y)};
    }
    return result;
}

bool TheaterRoom::init(ID3D11Device* d) noexcept {
    using namespace hudProgram;
    if(!d || d->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0)return false;
    if(FAILED(d->CreateComputeShader(roomSample,sizeof(roomSample),nullptr,&sample_)) ||
       FAILED(d->CreateVertexShader(roomVs,sizeof(roomVs),nullptr,&roomVs_)) ||
       FAILED(d->CreateVertexShader(rimVs,sizeof(rimVs),nullptr,&rimVs_)) ||
       FAILED(d->CreatePixelShader(roomPs,sizeof(roomPs),nullptr,&roomPs_)) ||
       FAILED(d->CreatePixelShader(rimPs,sizeof(rimPs),nullptr,&rimPs_)))return false;
    D3D11_BUFFER_DESC cb{};
    cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    cb.ByteWidth=sizeof(Probes);
    if(FAILED(d->CreateBuffer(&cb,nullptr,&probes_)))return false;
    cb.ByteWidth=sizeof(RoomView);
    if(FAILED(d->CreateBuffer(&cb,nullptr,&view_)))return false;
    cb.ByteWidth=sizeof(HudProjection);
    if(FAILED(d->CreateBuffer(&cb,nullptr,&panel_)))return false;

    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.MaxAnisotropy=1;
    sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    if(FAILED(d->CreateSamplerState(&sampler,&linear_)))return false;
    D3D11_BLEND_DESC blend{};
    auto& t=blend.RenderTarget[0];
    t.BlendEnable=TRUE;
    t.SrcBlend=t.SrcBlendAlpha=D3D11_BLEND_ONE;
    t.DestBlend=t.DestBlendAlpha=D3D11_BLEND_INV_SRC_ALPHA;
    t.BlendOp=t.BlendOpAlpha=D3D11_BLEND_OP_ADD;
    t.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
    if(FAILED(d->CreateBlendState(&blend,&shade_)))return false;

    // Even the very first room fades in from an unobtrusive dusk. Start with
    // no past measurements. Both buffers are fixed size, regardless of headset.
    const float seed[4][2][4]={
        {{.20f,.22f,.25f,1},{.28f,.34f,.44f,1}},
        {{.20f,.22f,.25f,1},{.28f,.34f,.44f,1}}
    };
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=2;desc.Height=4;desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R32G32B32A32_FLOAT;
    desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_UNORDERED_ACCESS;
    D3D11_SUBRESOURCE_DATA initial{seed,sizeof(seed[0]),0};
    for(auto& color:colors_) {
        ComPtr<ID3D11Texture2D> tex;
        if(FAILED(d->CreateTexture2D(&desc,&initial,&tex)) ||
           FAILED(d->CreateShaderResourceView(tex.Get(),nullptr,&color.view)) ||
           FAILED(d->CreateUnorderedAccessView(tex.Get(),nullptr,&color.target)))return false;
    }
    return true;
}

bool TheaterRoom::prepare(ID3D11Device* d,ID3D11DeviceContext* c,const Sample& frame,int64_t when) noexcept {
    const auto& f=frame.info;
    if(!d || !c || !frame.world || !frame.depth || f.cameraOnly || !f.lens.valid() ||
       f.panel!=GamePanel::Ordinary || f.layers!=PanelLayers::None ||
       !(f.zFar>0 && std::isfinite(f.zFar)))return false;
    if(!attempted_) {
        attempted_=true;
        available_=init(d);
    }
    if(!available_)return false;
    const bool rewind=sampled_ && when<tick_;
    const uint64_t elapsed=rewind?0:uint64_t(when)-uint64_t(tick_);
    const bool sameWorld=sampled_ && generation_==f.generation;
    const bool paused=rewind || elapsed>5*interval;
    const bool repeated=sameWorld && sequence_==f.sequence;
    if(repeated && paused)return true; // freeze the last visible mix until fresh colour exists
    if(sampled_ && !rewind && (elapsed<interval || repeated)) {
        // Resubmitting a game frame may finish a fade, never start a new one.
        fraction_=float(std::min<uint64_t>(elapsed,interval))/float(interval);
        return true;
    }
    auto p=Probes::place(f);
    if(!sameWorld || paused)p.restartFrom=fraction_;
    c->UpdateSubresource(probes_.Get(),0,nullptr,&p,0,0);
    ID3D11ShaderResourceView* resources[]{frame.world.Get(),frame.depth.Get(),colors_[current_].view.Get()};
    c->CSSetShader(sample_.Get(),nullptr,0);
    c->CSSetConstantBuffers(0,1,probes_.GetAddressOf());
    c->CSSetShaderResources(0,3,resources);
    c->CSSetSamplers(0,1,linear_.GetAddressOf());
    c->CSSetUnorderedAccessViews(0,1,colors_[current_^1u].target.GetAddressOf(),nullptr);
    c->Dispatch(1,1,1);
    ID3D11UnorderedAccessView* empty=nullptr;
    ID3D11ShaderResourceView* none[3]{};
    ID3D11SamplerState* noSampler=nullptr;
    ID3D11Buffer* noBlock=nullptr;
    c->CSSetUnorderedAccessViews(0,1,&empty,nullptr);
    c->CSSetShaderResources(0,3,none);
    c->CSSetSamplers(0,1,&noSampler);
    c->CSSetConstantBuffers(0,1,&noBlock);
    c->CSSetShader(nullptr,nullptr,0);
    current_^=1u;
    generation_=f.generation;
    sequence_=f.sequence;
    sampled_=true;tick_=when;fraction_=0;
    return true;
}

bool TheaterRoom::draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* target,unsigned w,unsigned h,
                       const Eye& eye,const HudPlacement& sheet,ID3D11Buffer* placement) const noexcept {
    if(!sampled_ || !c || !target || !w || !h)return false;
    if(!placement) {
        HudProjection p{};
        const float center[3]{};
        if(!p.place(sheet,eye,1,center))return false;
        if(!sheet.mesh())p.grid[0]=p.grid[1]=p.baseline[3]=1;
        c->UpdateSubresource(panel_.Get(),0,nullptr,&p,0,0);
        placement=panel_.Get();
    }
    const auto* q=eye.orientation;
    const auto* o=eye.position;
    const RoomView view{{q[0],q[1],q[2],q[3]},{o[0],o[1],o[2],fraction_},
                        {eye.left,eye.right,eye.down,eye.up}};
    c->UpdateSubresource(view_.Get(),0,nullptr,&view,0,0);
    const D3D11_VIEWPORT viewport{0,0,float(w),float(h),0,1};
    c->RSSetViewports(1,&viewport);
    c->RSSetState(nullptr);
    c->OMSetRenderTargets(1,&target,nullptr);
    c->OMSetDepthStencilState(nullptr,0);
    c->OMSetBlendState(nullptr,nullptr,~0u);
    c->IASetInputLayout(nullptr);
    c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    c->GSSetShader(nullptr,nullptr,0);
    c->VSSetShader(roomVs_.Get(),nullptr,0);
    c->VSSetConstantBuffers(1,1,view_.GetAddressOf());
    c->PSSetConstantBuffers(1,1,view_.GetAddressOf());
    c->VSSetShaderResources(2,1,colors_[current_].view.GetAddressOf());
    c->PSSetShader(roomPs_.Get(),nullptr,0);
    c->Draw(3,0);
    ID3D11ShaderResourceView* empty=nullptr;
    c->VSSetShaderResources(2,1,&empty);
    c->VSSetConstantBuffers(0,1,&placement);
    c->VSSetShader(rimVs_.Get(),nullptr,0);
    c->PSSetShader(rimPs_.Get(),nullptr,0);
    c->OMSetBlendState(shade_.Get(),nullptr,~0u);
    constexpr auto edges=HudProjection::columns+HudProjection::rows;
    c->Draw(6*(2*(sheet.mesh()?edges:2)+4),0);
    ID3D11Buffer* clear[2]{};
    c->VSSetConstantBuffers(0,2,clear);
    c->PSSetConstantBuffers(1,1,clear);
    c->OMSetBlendState(nullptr,nullptr,~0u);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    return true;
}
} // namespace vr
