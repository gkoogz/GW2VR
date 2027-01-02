#include "AddonWindows.h"
#include "imgui.h"
#include <algorithm>
#include <cstddef>

namespace vr {
namespace {
constexpr UINT stride=sizeof(ImDrawVert);
static_assert(stride==20 && offsetof(ImDrawVert,pos)==0 && offsetof(ImDrawVert,uv)==8 && offsetof(ImDrawVert,col)==16);
bool stream(ID3D11Buffer* b,UINT bind,UINT& bytes) noexcept {
    if(!b)return false;
    D3D11_BUFFER_DESC d{};b->GetDesc(&d);bytes=d.ByteWidth;
    return d.Usage==D3D11_USAGE_DYNAMIC && d.BindFlags==bind && d.CPUAccessFlags==D3D11_CPU_ACCESS_WRITE &&
        !d.MiscFlags && d.ByteWidth && d.ByteWidth<=AddonWindows::byteLimit;
}
bool rgba(DXGI_FORMAT f) noexcept {
    return f==DXGI_FORMAT_R8G8B8A8_UNORM || f==DXGI_FORMAT_B8G8R8A8_UNORM ||
        f==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB || f==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
}
}

void AddonWindows::discard() noexcept {
    if(active_==this)active_=nullptr;
    context_=nullptr;
    sourceV_.Reset();sourceI_.Reset();sourceCB_.Reset();
    for(UINT i=0;i<commands_;++i)command_[i]={};
    packets_=commands_=endIndex_=0;
    deferred_=sample_=sealed_=accepted_=protected_=overflow_=false;
    surface_=0;
}

void AddonWindows::begin(ID3D11DeviceContext* c,ID3D11Texture2D* back,bool deferred,bool sample) noexcept {
    discard();
    if(active_ || !c || !back || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return;
    D3D11_TEXTURE2D_DESC d{};back->GetDesc(&d);
    if(!rgba(d.Format) || d.MipLevels!=1 || d.ArraySize!=1 || d.SampleDesc.Count!=1 ||
       !d.Width || !d.Height || d.Width>8192 || d.Height>8192 || !(d.BindFlags&D3D11_BIND_RENDER_TARGET))return;
    Ref<ID3D11Device> a,b;
    c->GetDevice(&a);back->GetDevice(&b);
    if(!a || a.Get()!=b.Get())return;
    if(a.Get()!=device_.Get()) {
        packet_={};bytes_=0;
        device_=a;
        before_.Reset();
    }
    if(d.Width!=desc_.Width || d.Height!=desc_.Height || d.Format!=desc_.Format)before_.Reset();
    desc_=d;
    surface_=reinterpret_cast<uintptr_t>(static_cast<ID3D11Resource*>(back));
    deferred_=deferred;sample_=sample;
    context_=c;active_=this;++counts.frames;
}

void AddonWindows::seal() noexcept {
    if(active_!=this || !context_)return;
    active_=nullptr;context_=nullptr;
    sourceV_.Reset();sourceI_.Reset();sourceCB_.Reset();
    sealed_=true;
    counts.sampled+=sampled();
}

bool AddonWindows::valid(ID3D11Device* d,unsigned w,unsigned h) const noexcept {
    return sealed_ && d && d==device_.Get() && desc_.Width==w && desc_.Height==h;
}

ID3D11Texture2D* AddonWindows::nativeImage(ID3D11Texture2D* back) const noexcept {
    if(!deferred_ || !accepted_)return back;
    // nullptr selects the earlier working HUD if the late panel could
    // not be isolated. Reusing the live back buffer would double its ink.
    return sealed_ && protected_ && surface_==reinterpret_cast<uintptr_t>(static_cast<ID3D11Resource*>(back))
        ? before_.Get():nullptr;
}

bool AddonWindows::saveNative(ID3D11Texture2D* t) noexcept {
    if(uint64_t(desc_.Width)*desc_.Height*4>64ull*1024*1024)return false;
    if(!before_) {
        auto d=desc_;
        d.Usage=D3D11_USAGE_DEFAULT;d.CPUAccessFlags=d.MiscFlags=d.BindFlags=0;
        if(FAILED(device_->CreateTexture2D(&d,nullptr,&before_)))return false;
    }
    context_->CopyResource(before_.Get(),t);
    return true;
}

bool AddonWindows::copy(ID3D11Buffer* v,ID3D11Buffer* i,ID3D11Buffer* cb,UINT vb,UINT ib) noexcept {
    if(packets_==packetLimit || vb+ib>byteLimit)return false;
    auto& p=packet_[packets_];
    // Retained spare capacity is charged too. A smaller subsequent frame
    // must not permanently lose its last slot to an obsolete large packet.
    for(unsigned j=packetLimit;bytes_-p.vb-p.ib+vb+ib>byteLimit && j>packets_+1;) {
        auto& unused=packet_[--j];
        bytes_-=unused.vb+unused.ib;unused={};
    }
    if(bytes_-p.vb-p.ib+vb+ib>byteLimit)return false;
    if(p.vb!=vb || p.ib!=ib) {
        bytes_-=p.vb+p.ib;p={};
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=vb;d.BindFlags=D3D11_BIND_VERTEX_BUFFER;
        if(FAILED(device_->CreateBuffer(&d,nullptr,&p.v)))return false;
        d.ByteWidth=ib;d.BindFlags=D3D11_BIND_INDEX_BUFFER;
        if(FAILED(device_->CreateBuffer(&d,nullptr,&p.i))){p={};return false;}
        d.ByteWidth=64;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        if(FAILED(device_->CreateBuffer(&d,nullptr,&p.projection))){p={};return false;}
        p.vb=vb;p.ib=ib;bytes_+=vb+ib;
    }
    // Other overlays may WRITE_DISCARD the same objects before POST.
    context_->CopyResource(p.v.Get(),v);context_->CopyResource(p.i.Get(),i);
    context_->CopyResource(p.projection.Get(),cb);
    sourceV_=v;sourceI_=i;sourceCB_=cb;
    ++packets_;++counts.packets;counts.copiedKiB+=(vb+ib+1023)/1024;
    return true;
}

void AddonWindows::take(ID3D11DeviceContext* c,UINT n,UINT first,INT base) noexcept {
    if(overflow_ || (accepted_ && !sample_))return;
    ++counts.indexed;
    if(!n || n%3 || base<0)return;
    Ref<ID3D11Buffer> vb,ib,cb;
    UINT step{},offset{},io{},vSize{},iSize{},cbSize{};
    c->IAGetVertexBuffers(0,1,&vb,&step,&offset);
    if(step!=stride || !stream(vb.Get(),D3D11_BIND_VERTEX_BUFFER,vSize))return;
    ++counts.packed;
    DXGI_FORMAT format{};
    c->IAGetIndexBuffer(&ib,&format,&io);
    const UINT indexSize=format==DXGI_FORMAT_R16_UINT?2:format==DXGI_FORMAT_R32_UINT?4:0;
    if(!indexSize || !stream(ib.Get(),D3D11_BIND_INDEX_BUFFER,iSize) ||
       io%indexSize || offset%4 || (uint64_t(first)+n)*indexSize+io>iSize ||
       (uint64_t(base)+1)*stride+offset>vSize)return;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    c->IAGetPrimitiveTopology(&topology);
    if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST)return;

    ID3D11RenderTargetView* out[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    // Some hosts leave an unused depth view bound. Its depth and
    // stencil *tests* must both be disabled below.
    c->OMGetRenderTargets(UINT(std::size(out)),out,nullptr);
    bool single=out[0]!=nullptr;
    Ref<ID3D11Resource> color;
    if(out[0])out[0]->GetResource(&color);
    for(unsigned i=0;i<std::size(out);++i)if(out[i]){if(i)single=false;out[i]->Release();}
    if(!single || surface_!=reinterpret_cast<uintptr_t>(color.Get()))return;
    ++counts.output;
    Ref<ID3D11BlendState> blend;
    UINT mask{};
    c->OMGetBlendState(&blend,nullptr,&mask);
    if(!blend || !(mask&1))return;
    D3D11_BLEND_DESC bd{};blend->GetDesc(&bd);
    const auto& b=bd.RenderTarget[0];
    if(!b.BlendEnable || bd.AlphaToCoverageEnable || b.BlendOp!=D3D11_BLEND_OP_ADD ||
       b.SrcBlend!=D3D11_BLEND_SRC_ALPHA || b.DestBlend!=D3D11_BLEND_INV_SRC_ALPHA ||
       b.RenderTargetWriteMask!=D3D11_COLOR_WRITE_ENABLE_ALL)return;
    ++counts.blend;
    Ref<ID3D11RasterizerState> raster;
    c->RSGetState(&raster);if(!raster)return;
    D3D11_RASTERIZER_DESC rd{};raster->GetDesc(&rd);
    if(!rd.ScissorEnable || rd.CullMode!=D3D11_CULL_NONE || rd.FillMode!=D3D11_FILL_SOLID)return;
    UINT size=1;D3D11_VIEWPORT vp{};
    c->RSGetViewports(&size,&vp);
    if(size!=1 || vp.TopLeftX || vp.TopLeftY || vp.Width!=float(desc_.Width) || vp.Height!=float(desc_.Height))return;
    Command cmd;
    size=1;c->RSGetScissorRects(&size,&cmd.clip);
    auto& clip=cmd.clip;
    clip.left=std::max(0L,clip.left);clip.top=std::max(0L,clip.top);
    clip.right=std::min(LONG(desc_.Width),clip.right);clip.bottom=std::min(LONG(desc_.Height),clip.bottom);
    if(size!=1 || clip.left>=clip.right || clip.top>=clip.bottom)return;
    Ref<ID3D11DepthStencilState> ds;
    c->OMGetDepthStencilState(&ds,nullptr);if(!ds)return;
    D3D11_DEPTH_STENCIL_DESC dd{};ds->GetDesc(&dd);
    if(dd.DepthEnable || dd.StencilEnable)return;
    ++counts.raster;
    Ref<ID3D11GeometryShader> gs;
    c->GSGetShader(&gs,nullptr,nullptr);if(gs)return;
    Ref<ID3D11Predicate> predicate;
    BOOL condition{};
    c->GetPredication(&predicate,&condition);if(predicate)return;
    c->VSGetConstantBuffers(0,1,&cb);
    if(!stream(cb.Get(),D3D11_BIND_CONSTANT_BUFFER,cbSize) || cbSize!=64)return;
    ++counts.matrix;
    c->PSGetShaderResources(0,1,&cmd.image);
    c->PSGetSamplers(0,1,&cmd.sampler);
    if(!cmd.image || !cmd.sampler)return;
    D3D11_SHADER_RESOURCE_VIEW_DESC sd{};cmd.image->GetDesc(&sd);
    if(sd.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || !rgba(sd.Format))return;
    // Only texture inputs. Never replay a scene, shared surface or
    // intermediate render target as if it were an icon atlas.
    Ref<ID3D11Resource> input;
    Ref<ID3D11Texture2D> atlas;
    cmd.image->GetResource(&input);
    if(!input || FAILED(input.As(&atlas)))return;
    D3D11_TEXTURE2D_DESC td{};atlas->GetDesc(&td);
    if(td.BindFlags!=D3D11_BIND_SHADER_RESOURCE || td.MiscFlags || td.ArraySize!=1 || td.SampleDesc.Count!=1)return;

    ++counts.matched;
    counts.maxWidth=std::max(counts.maxWidth,td.Width);counts.maxHeight=std::max(counts.maxHeight,td.Height);
    if(!accepted_ && deferred_) {
        Ref<ID3D11Texture2D> t;
        protected_=SUCCEEDED(color.As(&t)) && saveNative(t.Get());
        if(protected_)++counts.saved;else ++counts.missing;
    }
    accepted_=true;
    if(!sample_)return;
    const UINT start=first*indexSize+io;
    const bool fresh=sourceV_.Get()!=vb.Get() || sourceI_.Get()!=ib.Get() ||
                     sourceCB_.Get()!=cb.Get() || start<endIndex_;
    if(commands_==commandLimit || (fresh && !copy(vb.Get(),ib.Get(),cb.Get(),vSize,iSize))) {
        ++counts.overflow;overflow_=true;return;
    }
    endIndex_=start+n*indexSize;
    cmd.n=n;cmd.first=first;cmd.base=base;cmd.packet=packets_-1;
    cmd.offset=offset;cmd.indexOffset=io;cmd.format=format;
    command_[commands_++]=std::move(cmd);
}

void AddonWindows::expand(float bounds[4]) const noexcept {
    for(unsigned j=0;j<commands_;++j) {
        const auto& r=command_[j].clip;
        bounds[0]=std::min(bounds[0],float(r.left)/desc_.Width);
        bounds[1]=std::min(bounds[1],float(r.top)/desc_.Height);
        bounds[2]=std::max(bounds[2],float(r.right)/desc_.Width);
        bounds[3]=std::max(bounds[3],float(r.bottom)/desc_.Height);
    }
}

void AddonWindows::draw(ID3D11DeviceContext* c) const noexcept {
    if(!sampled())return;
    for(unsigned j=0;j<commands_;++j) {
        const auto& d=command_[j];
        const auto& p=packet_[d.packet];
        c->VSSetConstantBuffers(0,1,p.projection.GetAddressOf());
        c->IASetVertexBuffers(0,1,p.v.GetAddressOf(),&stride,&d.offset);
        c->IASetIndexBuffer(p.i.Get(),d.format,d.indexOffset);
        c->RSSetScissorRects(1,&d.clip);
        c->PSSetSamplers(0,1,d.sampler.GetAddressOf());
        c->PSSetShaderResources(0,1,d.image.GetAddressOf());
        c->DrawIndexed(d.n,d.first,d.base);
    }
}
} // namespace vr
