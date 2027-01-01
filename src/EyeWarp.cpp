#include "EyeWarp.h"
#include "EyePrograms.h"
#include <algorithm>
#include <cmath>
#include <utility>

namespace vr {
namespace {
void axes(const Eye& eye,float (&m)[3][3]) noexcept {
    const float x=eye.orientation[0],y=eye.orientation[1],z=eye.orientation[2],w=eye.orientation[3];
    const float rows[3][3]{{1-2*(y*y+z*z),2*(x*y+z*w),2*(x*z-y*w)},
                           {2*(x*y-z*w),1-2*(x*x+z*z),2*(y*z+x*w)},
                           {2*(x*z+y*w),2*(y*z-x*w),1-2*(x*x+y*y)}};
    for(int axis=0;axis<3;++axis)std::copy_n(rows[axis],3,m[axis]);
}
bool usable(const Eye& e) noexcept {
    float n=0;
    for(float q:e.orientation)n+=q*q;
    for(float p:e.position)if(!std::isfinite(p))return false;
    // Keep tangent projection and the angular tile walk well defined
    // even on a corrupt or nearly collapsed runtime frustum.
    return std::abs(n-1)<.01f && e.right-e.left>.001f && e.up-e.down>.001f &&
           e.left>=-128 && e.right<=128 && e.down>=-128 && e.up<=128;
}
bool translation(const Eye& fresh,const Eye& drawn,const float (&basis)[3][3],
                 bool orbitMotion,float (&delta)[3]) noexcept {
    float moved=0;
    for(int k=0;k<3;++k) {
        float v=0;
        for(int j=0;j<3;++j)v+=(fresh.position[j]-drawn.position[j])*basis[k][j];
        delta[k]=v;
        moved+=v*v;
    }
    // Only a verified orbit on the same boom gets the wider bound.
    return std::sqrt(moved)<(orbitMotion?3.f:1.5f);
}
} // namespace

bool EyeWarp::withinTravel(const Eye& fresh,const Eye& drawn,bool orbitMotion) noexcept {
    float basis[3][3],delta[3];
    axes(drawn,basis);
    return translation(fresh,drawn,basis,orbitMotion,delta);
}

bool EyeWarp::constants(const Eye& fresh,unsigned w,unsigned h,const Eye& drawn,EyeExtent source,Constants& out,
                        bool orbitMotion) noexcept {
    if(!w || !h || !source.valid() || !usable(fresh) || !usable(drawn))return false;
    float n[3][3],o[3][3];
    axes(fresh,n);axes(drawn,o);
    float* rows[]{out.across,out.up,out.back};
    for(int i=0;i<3;++i)for(int k=0;k<3;++k)
        rows[i][k]=n[i][0]*o[k][0]+n[i][1]*o[k][1]+n[i][2]*o[k][2];
    float delta[3];
    if(!translation(fresh,drawn,o,orbitMotion,delta))return false;
    for(int k=0;k<3;++k)rows[k][3]=delta[k];
    const Eye* e[]{&fresh,&drawn};
    float* lens[]{out.fresh,out.drawn};
    for(int i=0;i<2;++i) {
        lens[i][0]=e[i]->left;lens[i][1]=e[i]->right;lens[i][2]=e[i]->down;lens[i][3]=e[i]->up;
    }
    out.size[0]=float(w);out.size[1]=float(h);out.size[2]=float(source.width);out.size[3]=float(source.height);
    // The source stores reversed depth, .08 metres / axial distance.
    out.limits[0]=40;out.limits[1]=.035f;
    out.limits[2]=.08f;out.limits[3]=1/out.limits[2];
    return true;
}

bool EyeWarp::project(const Eye& eye,const Center& live,Projection& out) noexcept {
    if(!usable(eye) || !(live.weight>0 && live.weight<=1) || !live.lens.valid() ||
       !(live.lens.tanX<128 && live.lens.tanY<128 && live.zFar>.08f && std::isfinite(live.zFar)))return false;
    // The eye already includes head pose, steering, boom, scale and IPD.
    // Change basis once, including the camera-to-camera translation. The
    // observer uses +Z forward, whereas the XR view uses -Z forward.
    float basis[3][3];
    axes(eye,basis);
    float* vectors[]{out.right,out.up,out.forward};
    for(int k=0;k<3;++k) {
        const auto convert=[&](const float* p) {
            const auto* r=live.toGame.rotation;
            return p[0]*r[k]+p[1]*r[3+k]-p[2]*r[6+k];
        };
        for(int j=0;j<3;++j)vectors[j][k]=(j==2?-1.f:1.f)*convert(basis[j]);
        vectors[k][3]=convert(eye.position)+live.toGame.translation[k];
        if(!std::isfinite(vectors[k][3]))return false;
    }
    for(const auto* v:vectors)if(!(std::abs(v[0]*v[0]+v[1]*v[1]+v[2]*v[2]-1)<.02f))return false;
    out.lens[0]=.5f/live.lens.tanX;out.lens[1]=-.5f/live.lens.tanY;
    out.lens[2]=live.zFar;out.lens[3]=live.weight;
    return std::isfinite(out.lens[0]) && std::isfinite(out.lens[1]);
}

bool EyeWarp::bindCenter(ID3D11DeviceContext* c,const Eye& eye,const Center& live,bool direct) noexcept {
    Projection data{};
    if(!live || !project(eye,live,data))return false;
    auto& program=direct?over_:hybrid_;
    if(!program) {
        const auto* bytes=direct?eyeProgram::liveOver:eyeProgram::trueDepth;
        const auto count=direct?sizeof(eyeProgram::liveOver):sizeof(eyeProgram::trueDepth);
        if(FAILED(device_->CreatePixelShader(bytes,count,nullptr,&program)))return false;
    }
    if(!projection_) {
        D3D11_BUFFER_DESC d{};d.ByteWidth=sizeof(data);d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device_->CreateBuffer(&d,nullptr,&projection_)))return false;
    }
    c->UpdateSubresource(projection_.Get(),0,nullptr,&data,0,0);
    ID3D11ShaderResourceView* views[]{live.color,live.depth};
    c->PSSetShaderResources(4,2,views);
    c->PSSetConstantBuffers(1,1,projection_.GetAddressOf());
    return true;
}

bool EyeWarp::init(ID3D11Device* device) noexcept {
    if(!device)return false;
    if(device_.Get()==device)return ready_;
    *this={};
    device_=device;
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=sizeof(Constants);cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC sd{};
    sd.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sd.ComparisonFunc=D3D11_COMPARISON_NEVER;sd.MaxAnisotropy=1;
    D3D11_RASTERIZER_DESC rd{};
    rd.FillMode=D3D11_FILL_SOLID;rd.CullMode=D3D11_CULL_NONE;rd.DepthClipEnable=TRUE;
    ready_=SUCCEEDED(device->CreateVertexShader(eyeProgram::screen,sizeof(eyeProgram::screen),nullptr,&vs_)) &&
        SUCCEEDED(device->CreatePixelShader(eyeProgram::warp,sizeof(eyeProgram::warp),nullptr,&warp_)) &&
        SUCCEEDED(device->CreatePixelShader(eyeProgram::summary,sizeof(eyeProgram::summary),nullptr,&tiles_)) &&
        SUCCEEDED(device->CreatePixelShader(eyeProgram::spread,sizeof(eyeProgram::spread),nullptr,&spread_)) &&
        SUCCEEDED(device->CreatePixelShader(eyeProgram::keep,sizeof(eyeProgram::keep),nullptr,&keep_)) &&
        SUCCEEDED(device->CreateBuffer(&cb,nullptr,&params_)) && SUCCEEDED(device->CreateSamplerState(&sd,&linear_)) &&
        SUCCEEDED(device->CreateRasterizerState(&rd,&raster_));
    return ready_;
}

void EyeWarp::pass(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,ID3D11PixelShader* ps,
                   ID3D11RenderTargetView* second,ID3D11BlendState* blend) noexcept {
    const D3D11_VIEWPORT vp{0,0,float(w),float(h),0,1};
    ID3D11RenderTargetView* targets[]{rt,second};
    c->OMSetRenderTargets(second?2:1,targets,nullptr);
    c->OMSetBlendState(blend,nullptr,~0u);c->OMSetDepthStencilState(nullptr,0);
    c->RSSetViewports(1,&vp);c->RSSetState(raster_.Get());
    c->IASetInputLayout(nullptr);c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto* vertex=vs_.Get();
#ifdef GW2VR_WARP_COVER_TRIAL
    const auto cover=ps==warp_.Get()?displayTrial:WarpCover::Draw{};
    if(cover)vertex=cover.program;
#endif
    c->VSSetShader(vertex,nullptr,0);c->GSSetShader(nullptr,nullptr,0);
    c->HSSetShader(nullptr,nullptr,0);c->DSSetShader(nullptr,nullptr,0);
    c->PSSetShader(ps,nullptr,0);c->PSSetConstantBuffers(0,1,params_.GetAddressOf());
#ifdef GW2VR_WARP_COVER_TRIAL
    if(cover) {
        constexpr float black[]{0,0,0,1},outside[]{-1,-1,-1,-1};
        c->ClearRenderTargetView(rt,black);
        if(second)c->ClearRenderTargetView(second,outside);
        c->VSSetConstantBuffers(0,1,&cover.rectangles);
        c->Draw(cover.vertices,0);
        ID3D11Buffer* unbind=nullptr;
        c->VSSetConstantBuffers(0,1,&unbind);
    } else
#endif
        c->Draw(3,0);
    ID3D11ShaderResourceView* empty[6]{};
    const bool center=ps==hybrid_.Get() || ps==over_.Get();
    c->PSSetShaderResources(0,center?6:4,empty);
    if(center) {
        ID3D11Buffer* none=nullptr;
        c->PSSetConstantBuffers(1,1,&none);
    }
    if(blend)c->OMSetBlendState(nullptr,nullptr,~0u);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->RSSetState(nullptr);
}

bool EyeWarp::summarize(ID3D11DeviceContext* c,ID3D11ShaderResourceView* depth,EyeExtent size,ID3D11RenderTargetView* nearest) noexcept {
    if(!ready_ || !c || !depth || !nearest || !size.valid())return false;
    Constants data{};
    data.size[2]=float(size.width);data.size[3]=float(size.height);
    c->UpdateSubresource(params_.Get(),0,nullptr,&data,0,0);
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->PSSetShaderResources(1,1,&depth);
    c->PSSetSamplers(0,1,linear_.GetAddressOf());
    const auto n=tiles(size);
    pass(c,nearest,n.width,n.height,tiles_.Get());
    return true;
}

bool EyeWarp::store(ID3D11DeviceContext* c,ID3D11ShaderResourceView* depth,EyeExtent size,
                    ID3D11RenderTargetView* copy,ID3D11RenderTargetView* nearest) noexcept {
    return copy && summarize(c,depth,size,nearest) && this->copy(c,depth,size,copy);
}

bool EyeWarp::copy(ID3D11DeviceContext* c,ID3D11ShaderResourceView* depth,EyeExtent size,ID3D11RenderTargetView* to) noexcept {
    if(!ready_ || !c || !depth || !to || !size.valid())return false;
    c->OMSetRenderTargets(0,nullptr,nullptr);
    c->PSSetShaderResources(1,1,&depth);
    pass(c,to,size.width,size.height,keep_.Get());
    return true;
}

bool EyeWarp::draw(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& fresh,const Picture& p,
                   ID3D11RenderTargetView* reached,const Center* live) noexcept {
    usedCenter_=false;
    Constants data{};
    if(!ready_ || !c || !rt || !p.color || !p.depth || !p.nearest ||
       !constants(p.surround.sample(fresh),w,h,p.eye,p.size,data,p.orbitMotion))return false;
    data.clear[0]=reached && p.solid;
    // The optional glass check inside the current frame must read the
    // old depth from the real eye. Outside, the older picture and its
    // own occlusion data travel together at the bounded position.
    if(data.clear[0] && p.surround.limited()) {
        float basis[3][3];axes(p.eye,basis);
        for(int k=0;k<3;++k)for(int j=0;j<3;++j)
            data.clear[k+1]-=p.surround.shift[j]*basis[k][j];
    }
    const auto n=tiles(p.size);
    // Reuse one scratch target for equal tile grids, two for asymmetric
    // eyes. Only the allocation survives. The spread pass repaints it.
    const unsigned next=reach_[recent_].size==n ? recent_ : (recent_^1u);
    auto& reach=reach_[next];
    if(!reach.view || reach.size!=n) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=n.width;d.Height=n.height;d.Format=DXGI_FORMAT_R32_FLOAT;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        Ptr<ID3D11Texture2D> image;
        Reach freshReach;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&image)) ||
           FAILED(device_->CreateRenderTargetView(image.Get(),nullptr,&freshReach.target)) ||
           FAILED(device_->CreateShaderResourceView(image.Get(),nullptr,&freshReach.view)))return false;
        freshReach.size=n;
        reach=std::move(freshReach);
#ifdef GW2VR_WARP_COVER_TRIAL
        ++tileAllocations;
#endif
    }
    recent_=next;
    c->UpdateSubresource(params_.Get(),0,nullptr,&data,0,0);
    c->PSSetShaderResources(2,1,&p.nearest);
    c->PSSetSamplers(0,1,linear_.GetAddressOf());
    pass(c,reach.target.Get(),n.width,n.height,spread_.Get());
    ID3D11ShaderResourceView* input[]{p.color,p.depth,reach.view.Get(),data.clear[0]?p.solid:nullptr};
    c->PSSetShaderResources(0,4,input);
    c->PSSetSamplers(0,1,linear_.GetAddressOf());
    usedCenter_=live && bindCenter(c,fresh,*live,false);
    pass(c,rt,w,h,usedCenter_?hybrid_.Get():warp_.Get(),reached);
    return true;
}

bool EyeWarp::over(ID3D11DeviceContext* c,ID3D11RenderTargetView* rt,unsigned w,unsigned h,const Eye& eye,
                   ID3D11ShaderResourceView* sceneZ,ID3D11ShaderResourceView* solidZ,
                   const Center& live,ID3D11RenderTargetView* reached) noexcept {
    usedCenter_=false;
    if(!ready_ || !c || !rt || !w || !h || !live)return false;
    if(!blend_) {
        D3D11_BLEND_DESC state{};
        state.IndependentBlendEnable=TRUE;
        auto& p=state.RenderTarget[0];
        p.BlendEnable=TRUE;
        p.SrcBlend=D3D11_BLEND_SRC_ALPHA;p.DestBlend=D3D11_BLEND_INV_SRC_ALPHA;p.BlendOp=D3D11_BLEND_OP_ADD;
        p.SrcBlendAlpha=D3D11_BLEND_ZERO;p.DestBlendAlpha=D3D11_BLEND_ONE;p.BlendOpAlpha=D3D11_BLEND_OP_ADD;
        p.RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_ALL;
        state.RenderTarget[1].RenderTargetWriteMask=D3D11_COLOR_WRITE_ENABLE_RED;
        if(FAILED(device_->CreateBlendState(&state,&blend_)))return false;
    }
    if(!bindCenter(c,eye,live,true))return false;
    Constants data{};
    data.size[0]=float(w);data.size[1]=float(h);
    data.fresh[0]=eye.left;data.fresh[1]=eye.right;data.fresh[2]=eye.down;data.fresh[3]=eye.up;
    data.clear[0]=sceneZ && solidZ && solidZ!=sceneZ;
    data.clear[1]=sceneZ!=nullptr;
    c->UpdateSubresource(params_.Get(),0,nullptr,&data,0,0);
    ID3D11ShaderResourceView* old[]{nullptr,sceneZ,nullptr,solidZ};
    c->PSSetShaderResources(0,4,old);
    c->PSSetSamplers(0,1,linear_.GetAddressOf());
    pass(c,rt,w,h,over_.Get(),reached,blend_.Get());
    usedCenter_=true;
    return true;
}
} // namespace vr
