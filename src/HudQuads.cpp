#include "HudQuads.h"
#include <algorithm>
#include <cstddef>
#include <cmath>
#include <cstring>

namespace vr {
using Microsoft::WRL::ComPtr;

namespace {
using Kind=WorldCaption::Kind;
// Copy each resource only once, with room for the widest format.
// The unused tail of each chunk is never interpreted as input.
struct Packed {
    float vertices[4*20],vs[52],ps[24];
    unsigned tile[4];
};
static_assert(offsetof(Packed,vs)==320 && offsetof(Packed,tile)==624 && sizeof(Packed)==640);
}

bool HudQuadData::decode(unsigned w,unsigned h,float farMetres,WorldCaption& out,Kind kind) const noexcept {
    auto agrees=[](float a,float b){return std::abs(a-b)<.0001f;};
    const bool text=kind==Kind::Text;
    const bool combat=kind==Kind::Digit || kind==Kind::Accent;
    if(!w || !h || w>8192 || h>8192 || !(farMetres>0) || !(ps[3]>0 && ps[3]<=1) ||
       !(vs[0]>0 && vs[5]>0) || !agrees(vs[0]*w,vs[5]*h) ||
       !agrees(vs[1],0) || !agrees(vs[4],0) || !agrees(vs[12],0) || !agrees(vs[13],0) ||
       !agrees(vs[15],1))return false;
    float metres=0;
    if(!combat){
        // Require independent agreement on viewport, projection and clip
        // planes. The masked fill has a fraction before the range pair.
        const bool fill=kind==Kind::Fill;
        const unsigned k=fill ? 21:20;
        if((fill && !(ps[20]>=0 && ps[20]<=1)) ||
           !agrees(ps[4]*w,1) || !agrees(ps[5]*h,1) ||
           !(ps[6]>0 && ps[6]<ps[7] && ps[7]>0 && ps[7]<400000) ||
           !agrees(ps[6]/ps[7],vs[11]) || !agrees(ps[7]*.0254f/farMetres,1) ||
           !(ps[k]>0 && ps[k+1]>=0 && ps[k+1]<=256))return false;
        metres=(ps[k]+ps[k+1])*(farMetres/ps[7]);
        if(!(metres>.25f && metres<farMetres))return false;
    }
    for(unsigned i=0;i<4;++i){
        const auto& v=vertex[i];
        if(!agrees(v[2],0) || !agrees(v[3],1))return false;
        if(!text){
            if(!agrees(v[0],float(i&1)) || !agrees(v[1],float(i>>1)))return false;
        } else if(!agrees(v[0],vertex[i&1][0]) || !agrees(v[1],vertex[i&2][1]) ||
                  !agrees(v[6],vertex[i&1][6]) || !agrees(v[7],vertex[i&2][7]) ||
                  !(v[6]>=0 && v[6]<=1 && v[7]>=0 && v[7]<=1))return false;
    }
    if(text && !(vertex[3][6]>vertex[0][6] && vertex[3][7]>vertex[0][7]))return false;
    if(!text && (!agrees(vs[17],0) || !agrees(vs[20],0) ||
                 !agrees(vs[28],0) || !agrees(vs[29],0) || !agrees(vs[31],1)))return false;
    const float x=(1+vs[3])*(.5f*w),y=(1-vs[7])*(.5f*h);
    const float sx=vs[0]*(.5f*w),sy=vs[5]*(.5f*h);
    const float l=x+sx*(text?vertex[0][0]:vs[19]),b=y-sy*(text?vertex[3][1]:vs[23]);
    const float r=text?x+sx*vertex[3][0]:l+sx*vs[16];
    const float t=text?y-sy*vertex[0][1]:b-sy*vs[21];
    if(!(r-l>=3 && b-t>=3 && r-l<=w*.6f && b-t<=h*.16f &&
         l<w && t<h && r>0 && b>0))return false;
    if(combat){
        if(!(x>=0 && x<w && y>0 && y<=h && std::abs(x-(l+r)*.5f)<.24f*w &&
             std::abs(y-(t+b)*.5f)<.18f*h))return false;
        // A combat glyph is an inset horizontal cell in a four by four
        // grid. Ordinary, single-image interface textures are not digits.
        if(kind==Kind::Digit && !(agrees(vs[33],0) && agrees(vs[36],0) &&
           vs[32]>.1f && vs[32]<.21f && agrees(vs[37],.25f) &&
           vs[35]>=0 && vs[35]+vs[32]<=1.0001f && vs[39]>=0 && vs[39]<=.7501f &&
           agrees(4*vs[39],std::round(4*vs[39])) &&
           agrees(4*(vs[35]+.5f*vs[32])-.5f,std::round(4*(vs[35]+.5f*vs[32])-.5f)) &&
           r-l>.32f*(b-t) && r-l<.85f*(b-t)))return false;
    }
    auto pixel=[](float p,unsigned n){return unsigned(std::clamp(p,0.f,float(n))+.5f);};
    out={pixel(l,w),pixel(t,h),pixel(r,w),pixel(b,h),metres};
    out.kind=kind;
    // A number's animation origin differs from its glyph bounds. The
    // game's origin is shared even as the number grows, fades and rises.
    out.contact=combat ? WorldCaption::Contact{x,y}:WorldCaption::Contact{.5f*(l+r),b};
    if(text){
        const auto uv=[](float a){return uint64_t(a*65535.f+.5f);};
        out.region=uv(vertex[0][6])|(uv(vertex[0][7])<<16)|
                   (uv(vertex[3][6])<<32)|(uv(vertex[3][7])<<48);
    } else if(kind==Kind::Art) {
        // A decoration without a text row can still be tracked. This
        // non-text key cannot be a valid positive-area UV rectangle.
        out.region=1;
    }
    return out.right>out.left+2 && out.bottom>out.top+2;
}

bool HudQuads::capture(INT base) noexcept {
    auto* c=context_;
    ComPtr<ID3D11Buffer> vb,vs,ps;
    UINT stride=0,offset=0;
    c->IAGetVertexBuffers(0,1,&vb,&stride,&offset);
    if(!vb || (stride!=32 && stride!=56 && stride!=80))return false;
    c->PSGetConstantBuffers(0,1,&ps);
    if(!ps)return false;
    D3D11_BUFFER_DESC desc{};
    ps->GetDesc(&desc);
    const bool combat=desc.ByteWidth==48;
    if(combat ? (stride==32 || (!inside_ && !combat_)):desc.ByteWidth!=96)return false;
    c->VSGetConstantBuffers(0,1,&vs);
    if(!vs)return false;
    vs->GetDesc(&desc);
    if(desc.ByteWidth!=(stride==80?208u:176u))return false;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    c->IAGetPrimitiveTopology(&topology);
    if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST)return false;
    vb->GetDesc(&desc);
    const auto start=uint64_t(offset)+uint64_t(base)*stride;
    if(start+4*stride>desc.ByteWidth)return false;
    // The first contiguous range-tested pass includes text, decorations
    // and masked fills. Take the end snapshot BEFORE the first combat
    // glyph, even when both passes use the same vertex layout.
    auto format=[&](UINT index){
        ComPtr<ID3D11ShaderResourceView> ink;
        c->PSGetShaderResources(index,1,&ink);
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};
        if(ink)ink->GetDesc(&d);
        return d.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D?d.Format:DXGI_FORMAT_UNKNOWN;
    };
    const auto page=format(0);
    Kind kind=Kind::Text;
    if(combat){
        if(inside_)close();
        if(!combat_)return false;
        if(stride==56 && page==DXGI_FORMAT_B8G8R8A8_UNORM){
            kind=Kind::Digit;
            pendingIcons_=0;
        } else if(page==DXGI_FORMAT_BC3_UNORM && pendingIcons_<2){
            // Some numbers start with an icon. Keep only a short prefix
            // and require a digit at the exact same origin at decode.
            ++pendingIcons_;
            kind=Kind::Accent;
        } else return false;
    } else {
        if(stride!=32){
            if(page!=DXGI_FORMAT_BC3_UNORM ||
               (stride==80 && format(1)!=DXGI_FORMAT_BC1_UNORM))return false;
            kind=stride==80?Kind::Fill:Kind::Art;
        }
        const bool sheet=stride!=32 || page==DXGI_FORMAT_B4G4R4A4_UNORM;
        if(inside_ && !sheet)close();
        if(edge_ && !batch_.count && sheet)inside_=edge_(owner_,c,true);
        combat_=false;
    }
    if(!batch_.read){
        ComPtr<ID3D11Device> d;
        c->GetDevice(&d);
        D3D11_BUFFER_DESC read{};
        read.ByteWidth=HudQuadBatch::limit*sizeof(Packed);
        read.Usage=D3D11_USAGE_STAGING;read.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(!d || FAILED(d->CreateBuffer(&read,nullptr,&batch_.read)))return false;
    }
    if(!batch_.count && inside_ && stamp_){
        if(!raw_){
            ComPtr<ID3D11Device> device;
            c->GetDevice(&device);
            D3D11_BUFFER_DESC d{};
            d.ByteWidth=sizeof(Packed)*HudQuadBatch::limit;
            d.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
            d.MiscFlags=D3D11_RESOURCE_MISC_BUFFER_ALLOW_RAW_VIEWS;
            D3D11_UNORDERED_ACCESS_VIEW_DESC view{};
            view.ViewDimension=D3D11_UAV_DIMENSION_BUFFER;
            view.Format=DXGI_FORMAT_R32_TYPELESS;
            view.Buffer.NumElements=d.ByteWidth/4;
            view.Buffer.Flags=D3D11_BUFFER_UAV_FLAG_RAW;
            if(device && SUCCEEDED(device->CreateBuffer(&d,nullptr,&upload_)))
                device->CreateUnorderedAccessView(upload_.Get(),&view,&raw_);
        }
        useRaw_=raw_.Get()!=nullptr;
    }
    pending_=useRaw_ && (inside_ || combat) && stamp_;
    auto* dst=useRaw_ ? upload_.Get():batch_.read.Get();
    const UINT at=batch_.count*sizeof(Packed);
    batch_.draws[batch_.count++]={stride,kind};
    D3D11_BOX box{UINT(start),0,0,UINT(start+4*stride),1,1};
    c->CopySubresourceRegion(dst,0,at,0,0,vb.Get(),0,&box);
    c->CopySubresourceRegion(dst,0,at+offsetof(Packed,vs),0,0,vs.Get(),0,nullptr);
    c->CopySubresourceRegion(dst,0,at+offsetof(Packed,ps),0,0,ps.Get(),0,nullptr);
    return true;
}
void HudQuads::transfer(ID3D11DeviceContext* c,float z,HudQuadBatch& dest) noexcept {
    dest.count=dest.isolated=0;
    dest.tiles=false;
    if(c && context_==c && batch_.count){
        if(useRaw_)c->CopyResource(batch_.read.Get(),upload_.Get());
        batch_.read.Swap(dest.read);
        dest.tiles=batch_.tiles && stamp_ && !pending_;
        dest.count=batch_.count;
        dest.isolated=batch_.isolated;
        std::copy_n(batch_.draws,batch_.count,dest.draws);
        dest.farMetres=z;
    }
    clear();
}
bool HudQuadBatch::decode(ID3D11DeviceContext* c,unsigned w,unsigned h,std::vector<WorldCaption>& out) const {
    out.clear();
    if(!count)return true;
    if(count>limit || !read || !c)return false;
    out.reserve(count);
    D3D11_MAPPED_SUBRESOURCE m{};
    if(FAILED(c->Map(read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m)))return false;
    bool valid=tiles;
    for(unsigned i=0;i<count;++i){
        const auto [stride,kind]=draws[i];
        if(stride!=32 && stride!=56 && stride!=80)continue;
        const auto* p=static_cast<const char*>(m.pData)+i*sizeof(Packed);
        HudQuadData q{};
        for(unsigned j=0;j<4;++j)std::memcpy(q.vertex[j],p+j*stride,sizeof(q.vertex[j]));
        std::memcpy(q.vs,p+offsetof(Packed,vs),sizeof(q.vs));
        std::memcpy(q.ps,p+offsetof(Packed,ps),(kind==Kind::Digit || kind==Kind::Accent)?48:96);
        WorldCaption label{};
        if(q.decode(w,h,farMetres,label,kind)){
            label.isolated=i<isolated;
            if(valid && (label.isolated || kind==Kind::Digit || kind==Kind::Accent)){
                unsigned tile[4];
                std::memcpy(tile,p+offsetof(Packed,tile),sizeof(tile));
                const unsigned x=tile[0]&65535,y=tile[0]>>16;
                const unsigned tw=tile[1]&65535,th=tile[1]>>16;
                valid=tile[2] && x+tw<=w && y+th<=h &&
                    tw==label.right-label.left && th==label.bottom-label.top;
                if(valid)label.tile={x,y,tile[3],true};
            }
            out.push_back(label);
        }
    }
    c->Unmap(read.Get(),0);
    if(tiles && !valid)for(auto& q:out)q.tile={};
    return true;
}
} // namespace vr
