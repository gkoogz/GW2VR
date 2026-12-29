#include "PortraitStereo.h"
#include <algorithm>

// The selection model is a small deferred renderer. It draws a surface
// response and a D24 depth buffer, resolves depth and lights the surfaces.
// The colour pass looks up that light at SV_Position. All of those passes
// have to see the same eye, even when the viewer tilts or leans.
namespace vr {
namespace {
using Microsoft::WRL::ComPtr;
using Call=PortraitStereo::Call;
using Tex=PortraitStereo::Tex;
using Context=ID3D11DeviceContext;
using View=ID3D11ShaderResourceView;

bool shows(ID3D11View* view,ID3D11Resource* expected) noexcept {
    if(!view || !expected)return false;
    ComPtr<ID3D11Resource> r;view->GetResource(&r);
    return r.Get()==expected;
}

struct Image {
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<View> view;
    bool make(ID3D11Device* dev,unsigned w,unsigned h,DXGI_FORMAT format) {
        if(view)return true;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=format;d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        ComPtr<Tex> t;
        target.Reset();
        return SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&t)) &&
               SUCCEEDED(dev->CreateRenderTargetView(t.Get(),nullptr,&target)) &&
               SUCCEEDED(dev->CreateShaderResourceView(t.Get(),nullptr,&view));
    }
};

struct Inputs {
    static constexpr UINT count=D3D11_COMMONSHADER_INPUT_RESOURCE_SLOT_COUNT;
    View* original[count]{};
    explicit Inputs(Context* c) {c->PSGetShaderResources(0,count,original);}
    ~Inputs(){for(auto* v:original)if(v)v->Release();}
};

bool singleOutput(Context* c,ID3D11RenderTargetView** out,DXGI_FORMAT format) {
    ID3D11RenderTargetView* targets[D3D11_SIMULTANEOUS_RENDER_TARGET_COUNT]{};
    ComPtr<ID3D11DepthStencilView> z;
    c->OMGetRenderTargets(UINT(std::size(targets)),targets,&z);
    *out=targets[0];
    bool safe=*out && !z;
    for(unsigned i=1;i<std::size(targets);++i)if(targets[i]) {targets[i]->Release();safe=false;}
    ID3D11UnorderedAccessView* writes[D3D11_PS_CS_UAV_REGISTER_COUNT-1]{};
    c->OMGetRenderTargetsAndUnorderedAccessViews(0,nullptr,nullptr,1,UINT(std::size(writes)),writes);
    for(auto* v:writes)if(v) {v->Release();safe=false;}
    ID3D11Buffer* streams[D3D11_SO_BUFFER_SLOT_COUNT]{};
    c->SOGetTargets(UINT(std::size(streams)),streams);
    for(auto* stream:streams)if(stream) {stream->Release();safe=false;}
    if(!safe)return false;
    D3D11_RENDER_TARGET_VIEW_DESC d{};(*out)->GetDesc(&d);
    return d.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D && d.Format==format && !d.Texture2D.MipSlice;
}
} // namespace

struct PortraitStereo::Lighting {
    struct Batch {
        UINT count{},stride{},first{};
        INT base{};
        bool same(const Batch& other) const noexcept {
            return count && count==other.count && stride==other.stride &&
                first==other.first && base==other.base;
        }
    };
    struct Frame {
        Ptr<Tex> normal,linear,source;
        Ptr<ID3D11Resource> depth;
        Batch batch;
        bool prepared{},failed{},built{};
    } frame;
    Batch previous,next;
    Image distance[2],light[2];

    // Reissue a fullscreen draw before GW2 changes any inputs. Touch only
    // the single output and the exact views we have matching eye data for.
    // No command list, context switch or saved game buffer is involved.
    bool fullscreen(Context* c,const Call& call,ID3D11Device* dev,Target (&eyes)[2],
                    unsigned w,unsigned h,bool shade) {
        if(!call.issue || !frame.prepared || frame.failed)return false;
        const auto format=shade?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R32_FLOAT;
        Ptr<ID3D11RenderTargetView> original;
        if(!singleOutput(c,original.GetAddressOf(),format))return false;
        auto& pair=shade?light:distance;
        for(auto& image:pair)if(!image.make(dev,w,h,format))return false;

        Inputs inputs(c);
        struct Binding {UINT slot;View* view[2];} bindings[Inputs::count]{};
        unsigned count=0;
        for(unsigned i=0;i<Inputs::count;++i) {
            auto* native=inputs.original[i];
            if(!native)continue;
            if(shows(native,frame.depth.Get())) {
                D3D11_SHADER_RESOURCE_VIEW_DESC sv{};native->GetDesc(&sv);
                if(sv.Format!=DXGI_FORMAT_R24_UNORM_X8_TYPELESS)return false;
                bindings[count++]={i,{eyes[0].depth.Get(),eyes[1].depth.Get()}};
            } else if(shade && shows(native,frame.normal.Get()))
                bindings[count++]={i,{eyes[0].view.Get(),eyes[1].view.Get()}};
            else if(shade && shows(native,frame.linear.Get()))
                bindings[count++]={i,{distance[0].view.Get(),distance[1].view.Get()}};
        }
        if(!count || bindings[0].slot!=0)return false;
        const float clear[4]{};
        for(unsigned eye=0;eye<2;++eye) {
            c->ClearRenderTargetView(pair[eye].target.Get(),clear);
            c->OMSetRenderTargets(1,pair[eye].target.GetAddressOf(),nullptr);
            for(unsigned j=0;j<count;++j)
                c->PSSetShaderResources(bindings[j].slot,1,&bindings[j].view[eye]);
            call.issue(c,shade?3:4,call.first,call.base);
        }
        for(unsigned j=0;j<count;++j) {
            const UINT slot=bindings[j].slot;
            c->PSSetShaderResources(slot,1,&inputs.original[slot]);
        }
        c->OMSetRenderTargets(1,original.GetAddressOf(),nullptr);
        return true;
    }
};

PortraitStereo::PortraitStereo()=default;
PortraitStereo::~PortraitStereo()=default;
void PortraitStereo::releaseLights() noexcept {lighting_.reset();}
void PortraitStereo::finish() noexcept {
    active_=ready_=false;opaque_=draws_=0;
    if(lighting_)lighting_->frame={};
}
void PortraitStereo::nextFrame() noexcept {
    if(lighting_) {
        lighting_->previous=lighting_->next;
        lighting_->next={};
    }
}

void PortraitStereo::surface(Context* c,const Call& call,unsigned n,unsigned stride,Tex* surface,
                             ID3D11DepthStencilView* z,PortraitView pose) noexcept try {
    if(!c || !surface || !z || !n || n%3 || active_)return;
    D3D11_TEXTURE2D_DESC d{};surface->GetDesc(&d);
    Ptr<ID3D11Device> dev;c->GetDevice(&dev);
    if(!init(dev.Get(),d.Width,d.Height))return;
    if(!lighting_)lighting_=std::make_unique<Lighting>();
    auto& f=lighting_->frame;
    if(f.failed)return;
    if(!f.normal) {
        f.normal=surface;
        z->GetResource(&f.depth);
        f.batch={n,stride,call.first,call.base};
        // On arrival, or a change of model, measure first. Only the
        // convergence scalar can survive. Animation and pose never do.
        if(!lighting_->previous.same(f.batch) || !build(c,pose,nullptr,Lens::Prior,true))return;
        f.prepared=true;
        opaque_=draws_=0;
        const float clear[4]{};
        for(auto& t:eyes_) {
            c->ClearRenderTargetView(t.color.Get(),clear);
            c->ClearDepthStencilView(t.z.Get(),D3D11_CLEAR_DEPTH|D3D11_CLEAR_STENCIL,1,0);
        }
    }
    if(!f.prepared)return;
    if(f.normal.Get()!=surface || !shows(z,f.depth.Get()) || !replay(c,call,n,false))f.failed=true;
} catch(...) {if(lighting_)lighting_->frame.failed=true;}

bool PortraitStereo::matchingDepth(View* depth,bool& prepared) const noexcept {
    if(!lighting_ || !shows(depth,lighting_->frame.depth.Get()))return false;
    prepared=lighting_->frame.prepared;
    return true;
}

void PortraitStereo::resolve(Context* c,const Call& call,Tex* linear) noexcept try {
    if(!c || !lighting_ || !lighting_->frame.normal || !ready_ || !linear)return;
    auto& f=lighting_->frame;
    Ptr<View> input;c->PSGetShaderResources(0,1,&input);
    if(!shows(input.Get(),f.depth.Get())) {f.failed=true;return;}
    f.linear=linear;
    if(!opaque_ || !lighting_->fullscreen(c,call,dev_.Get(),eyes_,w_,h_,false))f.failed=true;
} catch(...) {if(lighting_)lighting_->frame.failed=true;}

void PortraitStereo::shade(Context* c,const Call& call,Tex* target) noexcept try {
    if(!c || !lighting_ || !lighting_->frame.normal || !ready_ || !target)return;
    auto& f=lighting_->frame;
    Ptr<View> input;c->PSGetShaderResources(0,1,&input);
    if(!shows(input.Get(),f.normal.Get()))return;
    f.source=target;
    if(!f.linear)return;
    lighting_->next=f.batch;
    f.built=lighting_->fullscreen(c,call,dev_.Get(),eyes_,w_,h_,true);
} catch(...) {if(lighting_)lighting_->frame.built=false;}

bool PortraitStereo::lightInput(Context* c,LightInput& input) const noexcept {
    if(!lighting_ || !lighting_->frame.source)return true;
    const auto& l=*lighting_;
    Inputs views(c);
    for(unsigned i=0;i<Inputs::count;++i)if(shows(views.original[i],l.frame.source.Get())) {
        if(!l.frame.built || input.original)return false;
        input.slot=i;input.original=views.original[i];
        input.view[0]=l.light[0].view.Get();input.view[1]=l.light[1].view.Get();
    }
    return true;
}
} // namespace vr
