#include "HudQuads.h"
#include <algorithm>
#include <cstddef>
#include <cmath>
#include <cstring>

namespace vr {
using Microsoft::WRL::ComPtr;

bool HudQuadData::decode(unsigned w,unsigned h,float farMetres,WorldCaption& out) const noexcept {
    // The buffer lengths are shared by some other UI draws. Require
    // independent agreement on viewport, projection, clip planes and
    // a non-degenerate, axis-aligned, textured rectangle.
    auto agrees=[](float a,float b){return std::abs(a-b)<.0001f;};
    if(!w || !h || w>8192 || h>8192 || !(farMetres>0) || !(ps[3]>0 && ps[3]<=1) ||
       !agrees(ps[4]*w,1) || !agrees(ps[5]*h,1) ||
       !(ps[6]>0 && ps[6]<ps[7] && ps[7]>0 && ps[7]<400000) ||
       !agrees(ps[6]/ps[7],vs[11]) || !agrees(ps[7]*.0254f/farMetres,1) ||
       !(vs[0]>0 && vs[5]>0) || !agrees(vs[0]*w,vs[5]*h) ||
       !agrees(vs[1],0) || !agrees(vs[4],0) || !agrees(vs[12],0) || !agrees(vs[13],0) ||
       !agrees(vs[15],1))return false;
    // The observed depth comparison uses a foreground allowance in
    // native units. Add it back before converting the axial range to
    // metres. Never use this value with a different frame's far plane.
    if(!(ps[20]>0 && ps[21]>=0 && ps[21]<=256))return false;
    const float metres=(ps[20]+ps[21])*(farMetres/ps[7]);
    if(!(metres>.25f && metres<farMetres))return false;
    for(unsigned i=0;i<4;++i){
        const auto& v=vertex[i];
        if(!agrees(v[0],vertex[i&1][0]) || !agrees(v[1],vertex[i&2][1]) ||
           !agrees(v[2],0) || !agrees(v[3],1) ||
           !agrees(v[6],vertex[i&1][6]) || !agrees(v[7],vertex[i&2][7]) ||
           !(v[6]>=0 && v[6]<=1 && v[7]>=0 && v[7]<=1))return false;
    }
    if(!(vertex[3][6]>vertex[0][6] && vertex[3][7]>vertex[0][7]))return false;
    const auto x=[&](unsigned i){return (1+vs[3]+vs[0]*vertex[i][0])*(.5f*w);};
    const auto y=[&](unsigned i){return (1-vs[7]-vs[5]*vertex[i][1])*(.5f*h);};
    float l=x(0),t=y(0),r=x(3),b=y(3);
    if(!(r-l>=3 && b-t>=3 && r-l<=w*.6f && b-t<=h*.16f &&
         l<w && t<h && r>0 && b>0))return false;
    auto pixel=[](float p,unsigned n){return unsigned(std::clamp(p,0.f,float(n))+.5f);};
    out={pixel(l,w),pixel(t,h),pixel(r,w),pixel(b,h),metres};
    // Keep the unclipped contact. Losing the first letters at a screen
    // edge must not move the anchor toward the centre of the screen.
    out.contact={.5f*(l+r),b};
    const auto uv=[](float a){return uint64_t(a*65535.f+.5f);};
    out.region=uv(vertex[0][6])|(uv(vertex[0][7])<<16)|
               (uv(vertex[3][6])<<32)|(uv(vertex[3][7])<<48);
    return out.right>out.left+2 && out.bottom>out.top+2;
}

bool HudQuads::capture(INT base) noexcept {
    auto* c=context_;
    ComPtr<ID3D11Buffer> vb,vs,ps;
    UINT stride=0,offset=0;
    c->IAGetVertexBuffers(0,1,&vb,&stride,&offset);
    if(!vb || stride!=sizeof(HudQuadData::vertex[0]))return false;
    c->PSGetConstantBuffers(0,1,&ps);
    if(!ps)return false;
    D3D11_BUFFER_DESC desc{};
    ps->GetDesc(&desc);
    if(desc.ByteWidth!=sizeof(HudQuadData::ps))return false;
    c->VSGetConstantBuffers(0,1,&vs);
    if(!vs)return false;
    vs->GetDesc(&desc);
    if(desc.ByteWidth!=sizeof(HudQuadData::vs))return false;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    c->IAGetPrimitiveTopology(&topology);
    if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST)return false;
    vb->GetDesc(&desc);
    const auto start=uint64_t(offset)+uint64_t(base)*stride;
    if(start+sizeof(HudQuadData::vertex)>desc.ByteWidth)return false;
    // This game-generated text pass uses a 16-bit surface. Retain
    // neither the resource nor its contents. A different batch can
    // still use the regular image-and-range path.
    if(edge_){
        ComPtr<ID3D11ShaderResourceView> ink;
        c->PSGetShaderResources(0,1,&ink);
        D3D11_SHADER_RESOURCE_VIEW_DESC texture{};
        if(ink)ink->GetDesc(&texture);
        const bool sheet=texture.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D &&
                         texture.Format==DXGI_FORMAT_B4G4R4A4_UNORM;
        if(inside_ && !sheet)close();
        if(!batch_.count && sheet)inside_=edge_(owner_,c,true);
    }
    if(!batch_.read){
        ComPtr<ID3D11Device> d;
        c->GetDevice(&d);
        D3D11_BUFFER_DESC read{};
        read.ByteWidth=HudQuadBatch::limit*sizeof(HudQuadData);
        read.Usage=D3D11_USAGE_STAGING;read.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(!d || FAILED(d->CreateBuffer(&read,nullptr,&batch_.read)))return false;
    }
    // Buffer contents may be changed by the very next draw. Copy only
    // these 400 bytes now, then map the entire batch once the summary of
    // the corresponding HUD is ready. No flush or wait on the game thread.
    auto* dst=batch_.read.Get();
    UINT at=batch_.count++*sizeof(HudQuadData);
    D3D11_BOX box{UINT(start),0,0,UINT(start+sizeof(HudQuadData::vertex)),1,1};
    c->CopySubresourceRegion(dst,0,at,0,0,vb.Get(),0,&box);
    c->CopySubresourceRegion(dst,0,at+offsetof(HudQuadData,vs),0,0,vs.Get(),0,nullptr);
    c->CopySubresourceRegion(dst,0,at+offsetof(HudQuadData,ps),0,0,ps.Get(),0,nullptr);
    return true;
}
void HudQuads::transfer(ID3D11DeviceContext* c,float z,HudQuadBatch& dest) noexcept {
    dest.count=dest.isolated=0;
    if(c && context_==c && batch_.count){
        batch_.read.Swap(dest.read);
        dest.count=batch_.count;
        dest.isolated=batch_.isolated;
        dest.farMetres=z;
    }
    clear();
}
std::vector<WorldCaption> HudQuadBatch::decode(ID3D11DeviceContext* c,unsigned w,unsigned h) const {
    std::vector<WorldCaption> out;
    if(!count || count>limit || !read)return out;
    out.reserve(count);
    D3D11_MAPPED_SUBRESOURCE m{};
    if(FAILED(c->Map(read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m)))return out;
    for(unsigned i=0;i<count;++i){
        HudQuadData q;
        std::memcpy(&q,static_cast<const char*>(m.pData)+i*sizeof(q),sizeof(q));
        WorldCaption label{};
        if(q.decode(w,h,farMetres,label)){
            label.isolated=i<isolated;
            out.push_back(label);
        }
    }
    c->Unmap(read.Get(),0);
    return out;
}
} // namespace vr
