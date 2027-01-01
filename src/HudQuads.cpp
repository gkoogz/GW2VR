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
};
static_assert(offsetof(Packed,vs)==320 && offsetof(Packed,ps)==528 && sizeof(Packed)==624);
}

bool HudQuadData::decode(unsigned w,unsigned h,float farMetres,WorldCaption& out,Kind kind,
                         HudReject* why) const noexcept {
    if(why)*why=HudReject::None;
    const auto no=[why](HudReject reason){if(why)*why=reason;return false;};
    auto agrees=[](float a,float b){return std::abs(a-b)<.0001f;};
    const bool text=kind==Kind::Text;
    const bool combat=kind==Kind::Digit || kind==Kind::Accent;
    if(!w || !h || w>8192 || h>8192 || !(farMetres>0))return no(HudReject::Layout);
    if(ps[3]==0)return no(HudReject::Faded);
    if(!(ps[3]>0 && ps[3]<=1) ||
       !(vs[0]>0 && vs[5]>0) || !agrees(vs[0]*w,vs[5]*h) ||
       !agrees(vs[1],0) || !agrees(vs[4],0) || !agrees(vs[12],0) || !agrees(vs[13],0) ||
       !agrees(vs[15],1))return no(HudReject::Layout);
    float metres=0,band=-1;
    if(!combat){
        // Require independent agreement on viewport, projection and clip
        // planes. The masked fill has a fraction before the range pair.
        const bool fill=kind==Kind::Fill;
        const unsigned k=fill ? 21:20;
        if((fill && !(ps[20]>=0 && ps[20]<=1)) ||
           !agrees(ps[4]*w,1) || !agrees(ps[5]*h,1) ||
           !(ps[6]>0 && ps[6]<ps[7] && ps[7]>0 && ps[7]<400000) ||
           !agrees(ps[6]/ps[7],vs[11]) || !agrees(ps[7]*.0254f/farMetres,1) ||
           !(ps[k]>0 && ps[k+1]>=0 && ps[k+1]<=256))return no(HudReject::Range);
        metres=(ps[k]+ps[k+1])*(farMetres/ps[7]);
        if(!(metres>.25f && metres<farMetres))return no(HudReject::Range);
        band=ps[k+1]*(farMetres/ps[7]);
    }
    for(unsigned i=0;i<4;++i){
        const auto& v=vertex[i];
        if(!agrees(v[2],0) || !agrees(v[3],1))return no(HudReject::Shape);
        if(!text){
            if(!agrees(v[0],float(i&1)) || !agrees(v[1],float(i>>1)))return no(HudReject::Shape);
        } else if(!agrees(v[0],vertex[i&1][0]) || !agrees(v[1],vertex[i&2][1]) ||
                  !agrees(v[6],vertex[i&1][6]) || !agrees(v[7],vertex[i&2][7]) ||
                  !(v[6]>=0 && v[6]<=1 && v[7]>=0 && v[7]<=1))return no(HudReject::Shape);
    }
    if(text && !(vertex[3][6]>vertex[0][6] && vertex[3][7]>vertex[0][7]))return no(HudReject::Shape);
    if(!text && (!agrees(vs[17],0) || !agrees(vs[20],0) ||
                 !agrees(vs[28],0) || !agrees(vs[29],0) || !agrees(vs[31],1)))return no(HudReject::Shape);
    const float x=(1+vs[3])*(.5f*w),y=(1-vs[7])*(.5f*h);
    const float sx=vs[0]*(.5f*w),sy=vs[5]*(.5f*h);
    const float l=x+sx*(text?vertex[0][0]:vs[19]),b=y-sy*(text?vertex[3][1]:vs[23]);
    const float r=text?x+sx*vertex[3][0]:l+sx*vs[16];
    const float t=text?y-sy*vertex[0][1]:b-sy*vs[21];
    if(!(r-l>=3 && b-t>=3 && r-l<=w*.6f && b-t<=h*.16f &&
         l<w && t<h && r>0 && b>0))return no(HudReject::Size);
    // A fill narrower than half a pixel cannot reliably be distinguished
    // from its backing in the mask. The backing is captured separately.
    if(kind==Kind::Fill && (r-l)*ps[20]<.5f)return no(HudReject::Size);
    if(combat){
        if(!(x>=0 && x<w && y>0 && y<=h && std::abs(x-(l+r)*.5f)<.24f*w &&
             std::abs(y-(t+b)*.5f)<.18f*h))return no(HudReject::Glyph);
        // A combat glyph is an inset horizontal cell in a four by four
        // grid. Ordinary, single-image interface textures are not digits.
        if(kind==Kind::Digit && !(agrees(vs[33],0) && agrees(vs[36],0) &&
           vs[32]>.1f && vs[32]<.21f && agrees(vs[37],.25f) &&
           vs[35]>=0 && vs[35]+vs[32]<=1.0001f && vs[39]>=0 && vs[39]<=.7501f &&
           agrees(4*vs[39],std::round(4*vs[39])) &&
           agrees(4*(vs[35]+.5f*vs[32])-.5f,std::round(4*(vs[35]+.5f*vs[32])-.5f)) &&
           r-l>.32f*(b-t) && r-l<.85f*(b-t)))return no(HudReject::Glyph);
    }
    auto pixel=[](float p,unsigned n){return unsigned(std::clamp(p,0.f,float(n))+.5f);};
    out={pixel(l,w),pixel(t,h),pixel(r,w),pixel(b,h),metres};
    out.kind=kind;out.band=band;
    out.edges=uint8_t((l<-.5f)|((t<-.5f)<<1)|((r>w+.5f)<<2)|((b>h+.5f)<<3));
    // A number's animation origin differs from its glyph bounds. The
    // game's origin is shared even as the number grows, fades and rises.
    out.contact=combat ? WorldCaption::Contact{x,y}:WorldCaption::Contact{.5f*(l+r),b};
    if(text){
        const auto uv=[](float a){return uint64_t(a*65535.f+.5f);};
        out.region=uv(vertex[0][6])|(uv(vertex[0][7])<<16)|
                   (uv(vertex[3][6])<<32)|(uv(vertex[3][7])<<48);
    } else if(kind==Kind::Art) {
        // A sentinel outside the set of nonempty UV rectangles. Match
        // isolated icons by proximity, never by a specific texture.
        out.region=1;
    }
    return (out.right>out.left+2 && out.bottom>out.top+2) || no(HudReject::Size);
}

unsigned HudQuads::remember(ID3D11ShaderResourceView* ink) noexcept {
    // Name pages hold many different labels. Preserve a source once for
    // this pass, even if many units use it. Only the private sheet
    // outlives observation. All visibility and range tests still apply.
    if(!ink || !context_)return 0;
    for(unsigned j=0;j<used_;++j)if(sources_[j].Get()==ink)return j+1;
    if(used_==std::size(sources_))return 0;
    D3D11_SHADER_RESOURCE_VIEW_DESC page{};
    ink->GetDesc(&page);
    if(page.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || page.Texture2D.MostDetailedMip ||
       page.Format!=DXGI_FORMAT_B4G4R4A4_UNORM)return 0;
    ComPtr<ID3D11Resource> resource;
    ComPtr<ID3D11Texture2D> texture;
    ink->GetResource(&resource);
    if(!resource || FAILED(resource.As(&texture)))return 0;
    D3D11_TEXTURE2D_DESC desc{};
    texture->GetDesc(&desc);
    constexpr unsigned side=HudFrame::pageSide;
    if(desc.Width!=side || desc.Height!=side || desc.ArraySize!=1 ||
       desc.Format!=page.Format || desc.SampleDesc.Count!=1)return 0;
    if(!sheet_){
        ComPtr<ID3D11Device> device;
        context_->GetDevice(&device);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=side*UINT(std::size(sources_));d.Height=side;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=page.Format;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> dst;
        if(!device || FAILED(device->CreateTexture2D(&d,nullptr,&dst)) ||
           FAILED(device->CreateShaderResourceView(dst.Get(),nullptr,&sheet_)))return 0;
        letters_=std::move(dst);
    }
    context_->CopySubresourceRegion(letters_.Get(),0,used_*side,0,0,texture.Get(),0,nullptr);
    sources_[used_]=ink;
    return ++used_;
}

bool HudQuads::staging() noexcept {
    if(batch_.read)return true;
    ComPtr<ID3D11Device> d;context_->GetDevice(&d);
    D3D11_BUFFER_DESC read{};
    read.ByteWidth=HudQuadBatch::limit*sizeof(Packed)+HudGlobe::limit*HudGlobe::step;
    read.Usage=D3D11_USAGE_STAGING;read.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    return d && SUCCEEDED(d->CreateBuffer(&read,nullptr,&batch_.read));
}

// Piggyback the small sprite transforms on the existing asynchronous
// lettering buffer. Never reserve a name slot or touch the source pixels.
void HudQuads::globe() noexcept {
    if(batch_.orbs>=HudGlobe::limit)return;
    ComPtr<ID3D11ShaderResourceView> view;context_->PSGetShaderResources(0,1,&view);
    if(!view)return;
    ComPtr<ID3D11Resource> surface;view->GetResource(&surface);
    ComPtr<ID3D11Texture2D> tex;
    if(!surface || FAILED(surface.As(&tex)))return;
    D3D11_TEXTURE2D_DESC image{};tex->GetDesc(&image);
    if(image.Width!=128 || image.Height!=128)return;
    ComPtr<ID3D11Buffer> vs;context_->VSGetConstantBuffers(0,1,&vs);
    if(!vs)return;
    D3D11_BUFFER_DESC desc{};vs->GetDesc(&desc);
    if(desc.ByteWidth<96 || desc.ByteWidth>HudGlobe::step || !(desc.BindFlags&D3D11_BIND_CONSTANT_BUFFER))return;
    if(!staging())return;
    context_->CopySubresourceRegion(batch_.read.Get(),0,
        HudQuadBatch::limit*sizeof(Packed)+batch_.orbs*HudGlobe::step,0,0,vs.Get(),0,nullptr);
    ++batch_.orbs;
}

bool HudQuads::capture(INT base) noexcept {
    auto* c=context_;
    ComPtr<ID3D11Buffer> vb,vs,ps;
    UINT stride=0,offset=0;
    c->IAGetVertexBuffers(0,1,&vb,&stride,&offset);
    if(!vb || (stride!=32 && stride!=56 && stride!=80))return false;
    if(stride==80)globe();
    if(fixedOnly_ && (stride!=80 || haveCompass_))return false;
    c->PSGetConstantBuffers(0,1,&ps);
    if(!ps)return false;
    D3D11_BUFFER_DESC desc{};
    ps->GetDesc(&desc);
    const bool compass=stride==80 && desc.ByteWidth==64 && !haveCompass_;
    if(fixedOnly_ && !compass)return false;
    const bool combat=desc.ByteWidth==48;
    if(!compass && (combat ? (stride==32 || (!inside_ && !batch_.isolated)):desc.ByteWidth!=96))return false;
    c->VSGetConstantBuffers(0,1,&vs);
    if(!vs)return false;
    vs->GetDesc(&desc);
    if(desc.ByteWidth!=(compass?240u:(stride==80?208u:176u)))return false;
    D3D11_PRIMITIVE_TOPOLOGY topology{};
    c->IAGetPrimitiveTopology(&topology);
    if(topology!=D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST)return false;
    vb->GetDesc(&desc);
    const auto start=uint64_t(offset)+uint64_t(base)*stride;
    if(start+4*stride>desc.ByteWidth)return false;
    if(!compass && batch_.count>=HudQuadBatch::limit){
        ++batch_.over;
        return false;
    }
    // Range-tested text, decoration and fill draws may be interrupted.
    // The first hit must still close the last pass before it is painted.
    ComPtr<ID3D11ShaderResourceView> source;
    auto format=[&](UINT index){
        ComPtr<ID3D11ShaderResourceView> ink;
        c->PSGetShaderResources(index,1,&ink);
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};
        if(ink)ink->GetDesc(&d);
        if(index==0)source=std::move(ink);
        return d.ViewDimension==D3D11_SRV_DIMENSION_TEXTURE2D?d.Format:DXGI_FORMAT_UNKNOWN;
    };
    const auto page=format(0);
    if(compass){
        // Only a masked BGRA map with two paint textures. Check the
        // transform on the GPU before using it. Copy only the constants,
        // never bind the game's resource or draw inside the UI callback.
        if((page!=DXGI_FORMAT_B8G8R8A8_UNORM && page!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) ||
           format(1)!=DXGI_FORMAT_BC3_UNORM || format(2)!=DXGI_FORMAT_BC3_UNORM)return false;
        if(!compass_){
            ComPtr<ID3D11Device> d;
            c->GetDevice(&d);
            D3D11_BUFFER_DESC b{};
            b.ByteWidth=240;b.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
            if(!d || FAILED(d->CreateBuffer(&b,nullptr,&compass_)))return false;
        }
        c->CopyResource(compass_.Get(),vs.Get());
        haveCompass_=true;
        return false;
    }
    Kind kind=Kind::Text;
    if(combat){
        if(inside_)close();
        // An intervening unrelated draw ends the name snapshot, not
        // recognition of digits. The validated glyph layout and the
        // current HUD interval, rather than adjacency, constrain hits.
        if(!batch_.isolated)return false;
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
            // Inline sprites (for example the badge between two names)
            // can use the same packed page as lettering. These still
            // use the range-tested unit quad and sprite transform.
            // A completion star or an emblem can use any color format. Its
            // own range test, checked when decoding, is what identifies it.
            const bool badge=stride==56 && page!=DXGI_FORMAT_UNKNOWN;
            if((page!=DXGI_FORMAT_BC3_UNORM && !badge) ||
               (stride==80 && format(1)!=DXGI_FORMAT_BC1_UNORM))return false;
            kind=stride==80?Kind::Fill:Kind::Art;
        }
        const bool sheet=stride!=32 || page==DXGI_FORMAT_B4G4R4A4_UNORM;
        if(inside_ && !sheet)close();
        // No combat or fallback artwork may be included in the prefix.
        if(sheet && !inside_ && edge_ && batch_.count==batch_.isolated){
            inside_=edge_(owner_,c,true,batch_.isolated!=0);
            if(!inside_)edge_=nullptr;
        }
        batch_.late+=!inside_ && batch_.isolated;
    }
    if(!staging())return false;
    auto* dst=batch_.read.Get();
    const UINT at=batch_.count*sizeof(Packed);
    const unsigned index=inside_ && kind==Kind::Text && page==DXGI_FORMAT_B4G4R4A4_UNORM ?
        remember(source.Get()):0;
    batch_.draws[batch_.count++]={stride,kind,index};
    D3D11_BOX box{UINT(start),0,0,UINT(start+4*stride),1,1};
    c->CopySubresourceRegion(dst,0,at,0,0,vb.Get(),0,&box);
    c->CopySubresourceRegion(dst,0,at+offsetof(Packed,vs),0,0,vs.Get(),0,nullptr);
    c->CopySubresourceRegion(dst,0,at+offsetof(Packed,ps),0,0,ps.Get(),0,nullptr);
    return true;
}
void HudQuads::transfer(ID3D11DeviceContext* c,float z,HudQuadBatch& dest) noexcept {
    dest.orbs=dest.count=dest.isolated=dest.over=dest.late=0;
    if(c && c==context_)batch_.windows.transfer(dest.windows);
    else dest.windows.clear();
    if(c && context_==c && (batch_.count || batch_.orbs)){
        dest.orbs=batch_.orbs;
        batch_.read.Swap(dest.read);
        dest.count=batch_.count;
        dest.isolated=batch_.isolated;
        dest.over=batch_.over;dest.late=batch_.late;
        std::copy_n(batch_.draws,batch_.count,dest.draws);
        dest.farMetres=z;
    }
    clear();
}
bool HudQuadBatch::decode(ID3D11DeviceContext* c,unsigned w,unsigned h,std::vector<WorldCaption>& out,
                          Rejects* rejects,HudGlobe* health) const {
    if(health)*health={};
    out.clear();
    if(rejects)rejects->fill(0);
    if(!count && (!health || !orbs))return true;
    if(orbs>HudGlobe::limit || count>limit || !read || !c)return false;
    out.reserve(count);
    D3D11_MAPPED_SUBRESOURCE m{};
    if(FAILED(c->Map(read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m)))return false;
    for(unsigned i=0;i<count;++i){
        const auto [stride,kind,page]=draws[i];
        if(stride!=32 && stride!=56 && stride!=80)continue;
        const auto* p=static_cast<const char*>(m.pData)+i*sizeof(Packed);
        HudQuadData q{};
        for(unsigned j=0;j<4;++j)std::memcpy(q.vertex[j],p+j*stride,sizeof(q.vertex[j]));
        std::memcpy(q.vs,p+offsetof(Packed,vs),sizeof(q.vs));
        std::memcpy(q.ps,p+offsetof(Packed,ps),(kind==Kind::Digit || kind==Kind::Accent)?48:96);
        WorldCaption label{};
        HudReject why{};
        if(q.decode(w,h,farMetres,label,kind,&why)){
            label.isolated=i<isolated;
            label.order=i;
            if(label.isolated && page && kind==Kind::Text &&
               q.ps[0]==1 && q.ps[1]==1 && q.ps[2]==1){
                // Require one page texel per screen pixel. Clipped,
                // stretched and unfamiliar layouts use the normal pass.
                constexpr unsigned side=HudFrame::pageSide;
                const unsigned x=unsigned(q.vertex[0][6]*side+.5f);
                const unsigned y=unsigned(q.vertex[0][7]*side+.5f);
                if(std::abs(q.vertex[3][6]*side-(x+label.right-label.left))<.01f &&
                   std::abs(q.vertex[3][7]*side-(y+label.bottom-label.top))<.01f)
                    label.ink={uint16_t((page-1)*side+x),uint16_t(y),q.ps[3]};
            }
            out.push_back(label);
        } else if(rejects)++(*rejects)[size_t(why)];
    }
    if(health)for(unsigned i=0;i<orbs;++i){
        const auto* p=static_cast<const char*>(m.pData)+limit*sizeof(Packed)+i*HudGlobe::step;
        panels::Draw t{};t.read=true;
        std::memcpy(t.vs,p,sizeof(t.vs));
        panels::Box a{};
        if(panels::landing(t,{0,0,float(w),float(h)},a))health->offer(w,h,a);
    }
    c->Unmap(read.Get(),0);
    return true;
}
} // namespace vr
