#include "HudExtract.h"
#include "HudLabels.h"
#include "HudPrograms.h"
#include <algorithm>
#include <cmath>

namespace vr {
namespace {
DXGI_FORMAT input(DXGI_FORMAT f) noexcept {
    switch(f) {
    case DXGI_FORMAT_R8G8B8A8_TYPELESS:case DXGI_FORMAT_R8G8B8A8_UNORM:case DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:
        return DXGI_FORMAT_R8G8B8A8_UNORM;
    case DXGI_FORMAT_B8G8R8A8_TYPELESS:case DXGI_FORMAT_B8G8R8A8_UNORM:case DXGI_FORMAT_B8G8R8A8_UNORM_SRGB:
        return DXGI_FORMAT_B8G8R8A8_UNORM;
    default:return DXGI_FORMAT_UNKNOWN;
    }
}
bool plain(const D3D11_TEXTURE2D_DESC& d) noexcept {
    return d.ArraySize==1 && d.MipLevels==1 && d.SampleDesc.Count==1;
}
bool owned(ID3D11DeviceChild* item,ID3D11Device* dev) noexcept {
    ComPtr<ID3D11Device> owner;
    if(!item)return false;
    item->GetDevice(&owner);return owner.Get()==dev;
}
} // namespace

bool HudExtract::Image::bind(ID3D11Device* dev,ID3D11Texture2D* image){
    if(!owned(image,dev))return false;
    if(texture.Get()!=image){texture=image;view.Reset();}
    return view || SUCCEEDED(dev->CreateShaderResourceView(image,nullptr,&view));
}
bool HudExtract::Image::copy(ID3D11Device* dev,ID3D11DeviceContext* ctx,ID3D11Texture2D* src){
    if(!owned(src,dev))return false;
    D3D11_TEXTURE2D_DESC d{};src->GetDesc(&d);d.Format=input(d.Format);
    if(!plain(d) || d.Format==DXGI_FORMAT_UNKNOWN)return false;
    D3D11_TEXTURE2D_DESC old{};if(texture)texture->GetDesc(&old);
    if(old.Width!=d.Width || old.Height!=d.Height || old.Format!=d.Format){
        d.Usage=D3D11_USAGE_DEFAULT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        d.MiscFlags=d.CPUAccessFlags=0;
        Texture temp;
        if(FAILED(dev->CreateTexture2D(&d,nullptr,&temp)) || !bind(dev,temp.Get()))return false;
    }
    if(!view)return false;
    ctx->CopyResource(texture.Get(),src);return true;
}

bool HudExtract::Sheet::prepare(ID3D11Device* d,unsigned w,unsigned h,DXGI_FORMAT format) {
    D3D11_TEXTURE2D_DESC desc{};
    if(image)image->GetDesc(&desc);
    if(pixels && desc.Width==w && desc.Height==h && desc.Format==format)return true;
    image.Reset();pixels.Reset();
    desc={};desc.Width=w;desc.Height=h;desc.Format=format;
    desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
    desc.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    return SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&image)) &&
           SUCCEEDED(d->CreateUnorderedAccessView(image.Get(),nullptr,&pixels));
}

bool HudExtract::beginTiles(ID3D11Texture2D* target,const D3D11_TEXTURE2D_DESC& desc) noexcept {
    currentTarget_.Reset();
    if(!(desc.BindFlags&D3D11_BIND_SHADER_RESOURCE))return false;
    auto* d=device_.Get();
    if(!stamp_ && FAILED(d->CreateComputeShader(hudProgram::stamp,sizeof(hudProgram::stamp),nullptr,&stamp_)))return false;
    const unsigned w=desc.Width,h=desc.Height;
    if(!previousPixels_.prepare(d,w,h,DXGI_FORMAT_R32_UINT) ||
       !tiles_.prepare(d,w,h,DXGI_FORMAT_R8G8B8A8_UNORM))return false;
    D3D11_SHADER_RESOURCE_VIEW_DESC srv{};
    srv.Format=input(desc.Format);srv.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;
    srv.Texture2D.MipLevels=1;
    if(FAILED(d->CreateShaderResourceView(target,&srv,&currentTarget_)))return false;
    UINT empty[4]{};
    ctx_->ClearUnorderedAccessViewUint(previousPixels_.pixels.Get(),empty);
    sheetWidth_=w;sheetHeight_=h;
    return true;
}

bool HudExtract::stamp(void* opaque,ID3D11UnorderedAccessView* raw,unsigned index,unsigned stride) noexcept {
    auto& self=*static_cast<HudExtract*>(opaque);
    if(!self.currentTarget_ || !raw)return false;
    // Called at the next draw boundary, after the game actually painted
    // the quad. Temporarily unbind its target to read it on our private
    // compute pipeline. Never reissue, replace or modify a game draw.
    auto* c=self.ctx_.Get();
    ComPtr<ID3DDeviceContextState> saved;
    c->SwapDeviceContextState(self.state_.Get(),&saved);
    if(!saved)return false;
    UINT info[]{index,stride,self.sheetWidth_,self.sheetHeight_};
    ID3D11ShaderResourceView* src[]{self.currentTarget_.Get(),self.startInk_.view.Get()};
    ID3D11UnorderedAccessView* output[]{self.previousPixels_.pixels.Get(),self.tiles_.pixels.Get(),raw};
    c->UpdateSubresource(self.constants_.Get(),0,nullptr,info,0,0);
    c->CSSetShader(self.stamp_.Get(),nullptr,0);
    c->CSSetShaderResources(0,2,src);
    c->CSSetUnorderedAccessViews(0,3,output,nullptr);
    c->CSSetConstantBuffers(0,1,self.constants_.GetAddressOf());
    c->Dispatch(1,1,1);
    ID3D11ShaderResourceView* off[2]{};
    ID3D11UnorderedAccessView* unbound[3]{};
    c->CSSetShaderResources(0,2,off);
    c->CSSetUnorderedAccessViews(0,3,unbound,nullptr);
    c->SwapDeviceContextState(saved.Get(),nullptr);
    return true;
}

bool HudExtract::initialize(ID3D11DeviceContext* c) {
    if(!c || c->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)return false;
    if(ctx_.Get()==c && device_)return valid_;
    if(ctx_ || device_)reset();
    if(FAILED(c->QueryInterface(IID_PPV_ARGS(&ctx_))))return false;
    ctx_->GetDevice(&device_);
    ComPtr<ID3D11Device1> d;
    if(!device_ || FAILED(device_.As(&d)) || d->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0)return false;
    const D3D_FEATURE_LEVEL level=d->GetFeatureLevel();
    const auto flags=(d->GetCreationFlags()&D3D11_CREATE_DEVICE_SINGLETHREADED) ?
        UINT(D3D11_1_CREATE_DEVICE_CONTEXT_STATE_SINGLETHREADED) : 0u;
    // Use a private compute pipeline on the producer, including for
    // single-threaded GW2 devices. The original state stays untouched.
    if(FAILED(d->CreateDeviceContextState(flags,&level,1,D3D11_SDK_VERSION,__uuidof(ID3D11Device),
                                         nullptr,&state_)))return false;
    D3D11_BUFFER_DESC cb{};cb.ByteWidth=16;cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    D3D11_SAMPLER_DESC s{};
    s.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    s.AddressU=s.AddressV=s.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    s.ComparisonFunc=D3D11_COMPARISON_NEVER;s.MaxAnisotropy=1;
    valid_=SUCCEEDED(d->CreateComputeShader(hudProgram::cs,sizeof(hudProgram::cs),nullptr,&extract_)) &&
        SUCCEEDED(d->CreateBuffer(&cb,nullptr,&constants_)) && SUCCEEDED(d->CreateSamplerState(&s,&linear_));
    return valid_;
}

bool HudExtract::nameEdge(void* opaque,ID3D11DeviceContext* c,bool beginning) noexcept {
    auto& self=*static_cast<HudExtract*>(opaque);
    ComPtr<ID3D11RenderTargetView> view;
    c->OMGetRenderTargets(1,&view,nullptr);
    if(!view)return false;
    ComPtr<ID3D11Resource> resource;
    view->GetResource(&resource);
    const auto key=reinterpret_cast<uintptr_t>(resource.Get());
    if(!beginning && (!self.target_ || self.target_!=key))return false;
    Texture source;
    if(FAILED(resource.As(&source)))return false;
    D3D11_TEXTURE2D_DESC d{};
    source->GetDesc(&d);
    if(d.Width<64 || d.Height<64 || d.Width>8192 || d.Height>8192 ||
       uint64_t(d.Width)*d.Height>12*1024*1024 || 2*d.Height+(d.Height+2)/3>D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)
        return false;
    Image& image=beginning?self.startInk_:self.endInk_;
    if(!image.copy(self.device_.Get(),c,source.Get()))return false;
    if(beginning){
        self.target_=key;
        self.beginTiles(source.Get(),d);
    }
    else self.namePass_=true;
    return true;
}

bool HudExtract::resize(unsigned w,unsigned h) {
    if(w && h && w==width_ && h==height_ && gridOut_)return true;
    if(w<64 || h<64 || w>8192 || h>8192 || uint64_t(w)*h>1024u*1024*12)return false;
    width_=height_=0;
    latest_={};grid_.Reset();gridOut_.Reset();slots_={};
    const auto d=device_.Get();
    D3D11_TEXTURE2D_DESC map{};
    nameRows_=(2*h+(h+2)/3<=D3D11_REQ_TEXTURE2D_U_OR_V_DIMENSION)?h:0;
    map.Width=(w+3)/4;map.Height=(h+3)/4*(nameRows_?2u:1u);
    map.Format=DXGI_FORMAT_R32_UINT;map.MipLevels=map.ArraySize=map.SampleDesc.Count=1;
    map.BindFlags=D3D11_BIND_UNORDERED_ACCESS;
    if(FAILED(d->CreateTexture2D(&map,nullptr,&grid_)) ||
       FAILED(d->CreateUnorderedAccessView(grid_.Get(),nullptr,&gridOut_)))return false;
    auto ink=map;
    ink.Width=w;ink.Height=h+(h+2)/3+nameRows_;ink.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    map.BindFlags=0;map.Usage=D3D11_USAGE_STAGING;map.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    for(auto& s:slots_)
        if(FAILED(d->CreateTexture2D(&ink,nullptr,&s.color)) ||
           FAILED(d->CreateUnorderedAccessView(s.color.Get(),nullptr,&s.output)) ||
           FAILED(d->CreateTexture2D(&map,nullptr,&s.read)))return false;
    width_=w;height_=h;return true;
}

void HudExtract::collect(uint64_t now) {
    if(latest_.layout && !latest_.layout->current(now,generation_))latest_={};
    Slot* order[]{&slots_[0],&slots_[1],&slots_[2]};
    std::sort(std::begin(order),std::end(order),[](const Slot* a,const Slot* b){
        auto id=[](const Slot* s){return s->pending ? s->layout->sequence:0;};
        return id(a)>id(b);
    });
    for(Slot* slot:order) {
        auto& s=*slot;
        if(!s.pending) continue;
        if(!s.layout->current(now,generation_) || (latest_.layout && s.layout->sequence<=latest_.layout->sequence)){
            s.pending=false;continue;
        }
        D3D11_MAPPED_SUBRESOURCE result{};
        const HRESULT hr=ctx_->Map(s.read.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&result);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) continue;
        s.pending=false;
        if(FAILED(hr))continue;
        struct Unmap {
            ID3D11DeviceContext* c;ID3D11Texture2D* tex;
            ~Unmap(){c->Unmap(tex,0);}
        } cleanup{ctx_.Get(),s.read.Get()};
        if(result.RowPitch%4 || result.RowPitch<(width_+3)/4*4)continue;
        std::vector<WorldCaption> labels;
        // The two staging resources form a single frame. A busy quad
        // readback must not publish an empty, detached name layer.
        if(!s.quads.decode(ctx_.Get(),width_,height_,labels)){
            s.pending=true;
            continue;
        }
        for(const auto& q:labels){
            if(q.kind==WorldCaption::Kind::Digit)++counts_.digits;
            else if(q.kind!=WorldCaption::Kind::Accent)++counts_.quads;
        }
        const auto* cells=static_cast<const uint32_t*>(result.pData);
        const unsigned pitch=result.RowPitch/4;
        const auto* names=s.layout->namePass?cells+size_t(pitch)*((height_+3)/4):nullptr;
        if(HudLabels::separate(*s.layout,cells,pitch,latest_.layout.get(),labels,names)) {
            unsigned used=0;
            for(const auto& a:s.layout->labels){
                if(a.tile.valid){
                    ++counts_.pieces;
                    used=std::max(used,a.tile.y+(a.bottom-a.top));
                }
                if(a.kind==WorldCaption::Kind::Number){
                    ++counts_.numbers;
                    counts_.placedDigits+=a.glyphs;
                } else if(a.kind==WorldCaption::Kind::Fill){
                    ++counts_.bars;
                    for(unsigned j=0;j<s.layout->nativeLabels;++j){
                        const auto& b=s.layout->labels[j];
                        if(b.kind==WorldCaption::Kind::Text && a.metres==b.metres &&
                           a.contact.x==b.contact.x && a.contact.y==b.contact.y){
                            ++counts_.attached;
                            break;
                        }
                    }
                }
            }
            for(const auto& a:s.layout->combatParts)if(a.tile.valid){
                ++counts_.pieces;
                used=std::max(used,a.tile.y+(a.bottom-a.top));
            }
            if(used){
                if(!s.tiles.image || used>height_)continue;
                // Reuse the existing name layer, no extra bridge plane.
                D3D11_BOX rows{0,0,0,width_,used,1};
                ctx_->CopySubresourceRegion(s.color.Get(),0,0,height_+s.layout->extraRows,0,
                                            s.tiles.image.Get(),0,&rows);
                ++counts_.sheets;
            }
            counts_.nativeLabels+=s.layout->nativeLabels;
            counts_.namePasses+=s.layout->namePass;
            for(unsigned i=0;i<s.layout->nativeLabels;++i){
                const auto& a=s.layout->labels[i];
                counts_.isolated+=a.isolated;
                counts_.tracked+=a.contact.dx!=0 || a.contact.dy!=0;
                const unsigned h=a.bottom-a.top,w=a.right-a.left;
                counts_.maxHeight=std::max(counts_.maxHeight,h);
                counts_.maxWidth=std::max(counts_.maxWidth,w);
                counts_.strips+=w>=4*h && h<13;
                counts_.tall+=h>23;
                for(unsigned j=0;j<i;++j){
                    const auto& b=s.layout->labels[j];
                    if(b.contact.x==a.contact.x && b.contact.y==a.contact.y){
                        ++counts_.groups;
                        break;
                    }
                }
                if(a.isolated){
                    unsigned across=0,below=0;
                    const unsigned l=a.left/4,r=(a.right+3)/4;
                    for(unsigned y=a.top/4;y<std::min((height_+3)/4,(a.bottom+31)/4);++y){
                        unsigned n=0;
                        for(unsigned x=l;x<r;++x)n+=((cells[size_t(y)*pitch+x]>>16)&31)>=6;
                        if(4*y<a.bottom)across=std::max(across,n);
                        else below=std::max(below,n);
                    }
                    counts_.underlays+=across*2>=r-l;
                    counts_.neighbours+=below*2>=r-l;
                }
            }
            latest_={s.color.Get(),s.layout};
            ++counts_.ready;
            const auto n=unsigned(s.layout->labels.size());
            counts_.withLabels+=n>0;
            counts_.mostLabels=std::max(n,counts_.mostLabels);
        } else {
            ++counts_.rejected;
            // A full-frame difference can be a map, a fade, or a change
            // of scene colour space. Never place it on the desk.
            latest_={};
            for(auto& held:slots_)if(held.layout && held.layout->sequence<s.layout->sequence)held.pending=false;
            return;
        }
    }
}

void HudExtract::observe(const good_render::Moment& m,const Bridge& bridge,uint64_t now) noexcept {
    if(m.moment==good_render::MOMENT_WORLD_FINISHED){
        finish();
        if(!m.map && m.context && bridge.pendingWorld() && initialize(m.context))
            native_.begin(m.context,this,nameEdge,stamp);
        return;
    }
    if(m.moment!=good_render::MOMENT_BEFORE_WINDOWS && m.moment!=good_render::MOMENT_UI_FINISHED)return;
    if(!m.map)HudQuads::boundary(m.context);
    native_.stop();
    currentTarget_.Reset();
    if(m.moment==good_render::MOMENT_BEFORE_WINDOWS)++counts_.hud;
    else ++counts_.ui;
    if(m.map || !m.context || !bridge.pendingWorld() || !initialize(m.context))return;
    ComPtr<ID3D11RenderTargetView> target;
    m.context->OMGetRenderTargets(1,&target,nullptr);
    if(!target)return;
    ComPtr<ID3D11Resource> image;target->GetResource(&image);
    Texture color;
    if(FAILED(image.As(&color)))return;
    if(m.moment==good_render::MOMENT_BEFORE_WINDOWS){
        beforeWindows_=panels_.copy(device_.Get(),m.context,color.Get());
    } else {
        submit(m.context,color.Get(),m.mask,bridge,now);
        finish();
    }
}

bool HudExtract::submit(ID3D11DeviceContext* c,ID3D11Texture2D* output,ID3D11ShaderResourceView* mask,
                        const Bridge& bridge,uint64_t now) noexcept try {
    auto* bg=bridge.pendingWorld();
    const auto view=bridge.pickSource();
    if(!bg || !output || !view.depth || !view.lens.valid() || !initialize(c))return false;
    const auto world=bridge.generation();
    if(generation_!=world){
        latest_={};generation_=world;
        for(auto& slot:slots_)slot.pending=false;
    }
    D3D11_TEXTURE2D_DESC ui{},scene{},z{};
    bg->GetDesc(&scene);output->GetDesc(&ui);view.depth->GetDesc(&z);
    if(!plain(scene) || !plain(ui) || !plain(z) || input(scene.Format)==DXGI_FORMAT_UNKNOWN ||
       input(ui.Format)==DXGI_FORMAT_UNKNOWN || !resize(ui.Width,ui.Height))return false;
    collect(now);
    Slot* slot=nullptr;
    for(auto& s:slots_) if(!s.pending && s.color.Get()!=latest_.color){slot=&s;break;}
    if(!slot || !world_.bind(device_.Get(),bg) || !depth_.bind(device_.Get(),view.depth) ||
       !final_.copy(device_.Get(),c,output))return false;
    if(mask){
        D3D11_SHADER_RESOURCE_VIEW_DESC desc{};mask->GetDesc(&desc);
        ComPtr<ID3D11Resource> image;mask->GetResource(&image);
        ComPtr<ID3D11Texture2D> tex;
        D3D11_TEXTURE2D_DESC m{};
        if(SUCCEEDED(image.As(&tex)))tex->GetDesc(&m);
        if(!owned(mask,device_.Get()) || desc.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D ||
           desc.Texture2D.MostDetailedMip!=0 || z.Width!=m.Width || z.Height!=m.Height ||
           input(desc.Format)==DXGI_FORMAT_UNKNOWN)mask=nullptr;
    }
    slot->layout=std::make_shared<HudFrame>();
    auto& f=*slot->layout;
    f.width=width_;f.height=height_;f.time=now;f.sequence=++sequence_;
    f.generation=generation_;f.camera=view.camera;f.lens=view.lens;f.extraRows=(height_+2)/3;
    D3D11_TEXTURE2D_DESC panel{};
    if(beforeWindows_ && panels_.texture)panels_.texture->GetDesc(&panel);
    const bool windows=panel.Width==ui.Width && panel.Height==ui.Height;
    D3D11_TEXTURE2D_DESC pass{};
    if(namePass_ && endInk_.texture)endInk_.texture->GetDesc(&pass);
    f.nameRows=nameRows_;
    f.namePass=nameRows_ && namePass_ && pass.Width==ui.Width && pass.Height==ui.Height &&
        input(pass.Format)==input(ui.Format);
    struct Constants {UINT w,h;float farPlane;UINT flags;};
    Constants k{width_,height_,view.farMetres,
        UINT(scene.Width==width_ && scene.Height==height_)|(mask?2u:0u)|(windows?4u:0u)|(f.namePass?8u:0u)};
    ComPtr<ID3DDeviceContextState> saved;
    ctx_->SwapDeviceContextState(state_.Get(),&saved);
    if(!saved)return false;
    ID3D11ShaderResourceView* sources[]{world_.view.Get(),final_.view.Get(),depth_.view.Get(),mask,
        windows?panels_.view.Get():nullptr,f.namePass?startInk_.view.Get():nullptr,
        f.namePass?endInk_.view.Get():nullptr};
    ID3D11UnorderedAccessView* destinations[]{slot->output.Get(),gridOut_.Get()};
    c->UpdateSubresource(constants_.Get(),0,nullptr,&k,0,0);
    c->CSSetShader(extract_.Get(),nullptr,0);
    c->CSSetShaderResources(0,7,sources);
    c->CSSetUnorderedAccessViews(0,2,destinations,nullptr);
    c->CSSetConstantBuffers(0,1,constants_.GetAddressOf());
    c->CSSetSamplers(0,1,linear_.GetAddressOf());
    c->Dispatch((width_+31)/32,(height_+31)/32,1);
    ID3D11ShaderResourceView* empty[7]{};
    ID3D11UnorderedAccessView* none[2]{};
    c->CSSetShaderResources(0,7,empty);c->CSSetUnorderedAccessViews(0,2,none,nullptr);
    c->CopyResource(slot->read.Get(),grid_.Get());
    ctx_->SwapDeviceContextState(saved.Get(),nullptr);
    native_.transfer(c,view.farMetres,slot->quads);
    if(!f.namePass){
        slot->quads.isolated=0;
        slot->quads.tiles=false;
    }
    if(slot->quads.tiles)std::swap(slot->tiles,tiles_);
    ++counts_.submitted;
    counts_.masks+=mask!=nullptr;
    slot->pending=true;
    return true;
} catch(...) {latest_={};return false;}
} // namespace vr
