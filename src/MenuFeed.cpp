#include "MenuFeed.h"
#include <algorithm>
#include <cstring>

namespace vr {
using Microsoft::WRL::ComPtr;
struct MenuFeed::Shared {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<IDXGIKeyedMutex> gate;
    HANDLE handle{}; // legacy DXGI handle, valid while the texture lives
    unsigned width{},height{};
    bool create(ID3D11Device* d,unsigned w,unsigned h) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w;desc.Height=h;desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        desc.MiscFlags=D3D11_RESOURCE_MISC_SHARED_KEYEDMUTEX;
        ComPtr<IDXGIResource> resource;
        if(FAILED(d->CreateTexture2D(&desc,nullptr,&texture)) ||
           FAILED(d->CreateRenderTargetView(texture.Get(),nullptr,&target)) ||
           FAILED(texture.As(&gate)) || FAILED(texture.As(&resource)) ||
           FAILED(resource->GetSharedHandle(&handle)))return false;
        device=d;width=w;height=h;
        return true;
    }
};
namespace {
uint64_t pack(float x,float y) noexcept {
    uint32_t a,b;
    std::memcpy(&a,&x,4);std::memcpy(&b,&y,4);
    return uint64_t(a)<<32|b;
}
}
uint64_t MenuFeed::outside() noexcept {return pack(-1.f,-1.f);}

// A retired generation is unreachable through shared_. The reader never
// promotes its weak identity back to a strong owner, so this count can
// only decrease. Release game COM objects here, outside the publication lock.
void MenuFeed::reap() noexcept {
    if(retired_ && retired_.use_count()==1)retired_.reset();
}

ID3D11RenderTargetView* MenuFeed::begin(ID3D11Device* device,unsigned w,unsigned h) noexcept try {
    if(!device || !w || !h)return nullptr;
    reap();
    if(!shared_ || shared_->device.Get()!=device || shared_->width!=w || shared_->height!=h) {
        if(retired_)return nullptr; // only another replacement must retry
        auto next=std::make_shared<Shared>();
        if(!next->create(device,w,h))return nullptr;
        {
            std::lock_guard guard(lock_);
            retired_=std::move(shared_);
            shared_=std::move(next);
            visible_=false;
        }
        reap();
    }
    return shared_->gate->AcquireSync(0,0)==S_OK ? shared_->target.Get() : nullptr;
} catch(...) {return nullptr;}

void MenuFeed::end(ID3D11DeviceContext* ctx,const float bounds[4]) noexcept {
    ctx->Flush();
    shared_->gate->ReleaseSync(0);
    std::lock_guard guard(lock_);
    ++sequence_;
    visible_=true;
    std::copy_n(bounds,4,bounds_);
}
void MenuFeed::hide() noexcept {
    pointer_=outside();
    reap();
    std::lock_guard guard(lock_);
    visible_=false;
}
void MenuFeed::pointer(float x,float y) noexcept {
    pointer_=x>=0 && x<1 && y>=0 && y<1 ? pack(x,y) : outside();
}
void MenuFeed::reset() noexcept {
    pointer_=outside();
    std::shared_ptr<Shared> last;
    {
        std::lock_guard guard(lock_);
        visible_=false;
        last=std::move(shared_);
    }
    // Session::start normally joins first. Even if reset overlaps a read,
    // the sole reader can hold at most one of the two detached generations.
    reap();
    if(!retired_ && last.use_count()>1)retired_=std::move(last);
}

void MenuFeed::Reader::update(MenuFeed& feed,ID3D11Device* device,ID3D11DeviceContext* ctx) noexcept {
    const auto at=feed.pointer_.load();
    const uint32_t a=uint32_t(at>>32),b=uint32_t(at);
    std::memcpy(&cursorX_,&a,4);std::memcpy(&cursorY_,&b,4);
    std::shared_ptr<Shared> shared;
    uint64_t sequence{};
    float bounds[4]{};
    {
        std::lock_guard guard(feed.lock_);
        visible_=feed.visible_;
        shared=feed.shared_;
        sequence=feed.sequence_;
        std::copy_n(feed.bounds_,4,bounds);
    }
    if(!visible_ || !shared || !device || !ctx)return;
    // A temporary strong reference to a retired object could outlive reap().
    if(source_.owner_before(shared) || shared.owner_before(source_)) {
        input_.Reset();gate_.Reset();source_.reset();sequence_=0;
        if(FAILED(device->OpenSharedResource(shared->handle,IID_PPV_ARGS(&input_))) || FAILED(input_.As(&gate_))) {
            input_.Reset();gate_.Reset();
            return;
        }
        source_=shared;
    }
    if(sequence==sequence_)return;
    // Keep the previous complete windows for one more pair when busy.
    if(gate_->AcquireSync(0,0)!=S_OK)return;
    const bool copied=image_.store(device,ctx,input_.Get());
    ctx->Flush();
    gate_->ReleaseSync(0);
    if(!copied)return;
    sequence_=sequence;
    std::copy_n(bounds,4,bounds_);
}
bool MenuFeed::Reader::sheet(CurvedScreen::Sheet& out) const noexcept {
    // The pointer can be over a window that this image does not show yet.
    if(!visible_ || !image_ || !sequence_)return false;
    out.image=image_.view();
    out.width=image_.width();out.height=image_.height();
    out.transparent=true;
    std::copy_n(bounds_,4,out.bounds);
    out.cursorX=cursorX_;out.cursorY=cursorY_;
    return true;
}
} // namespace vr
