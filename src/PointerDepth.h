#pragma once
#include "Bridge.h"
#include "PointerAim.h"
#include "GroundDrop.h"
#include <algorithm>
#include <cmath>
#include <memory>
#include <new>
namespace vr {
// Read a bounded patch for desk pointing, one texel otherwise. Never wait or
// flush here. Each result belongs to a specific pick and camera, even if
// multiple reads happen within one coarse Windows clock tick.
class PointerDepth {
    struct Read {
        ComPtr<ID3D11Texture2D> stage;
        uint64_t when{},serial{};
        PointerSample pick;
        float farMetres{};
        PointerRect box;
        DrawCamera::Ticket view;
        void retire() noexcept {when=0;view.reset();}
    };
    static constexpr unsigned capacity=3;
    Read slots_[capacity];
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext> ctx_;
    // Keep the newest completed patch across a brief missed read. No
    // D3D mapping survives collect(). Ring entries may complete out of order.
    std::unique_ptr<float[]> pixels_;
    PointerPatch patch_{};
    float inverse_{};
    bool usable_{};
    uint64_t last_{};
public:
    uint64_t submitted{},received{};
    unsigned prefetched{},early{},retargeted{},matched{},corrected{},fallback{};
    PointerSample sample;
    const PointerPatch* patch() const noexcept {return usable_ ? &patch_:nullptr;}
    float measured() const noexcept {return inverse_;}
    // Use the same age and proximity check as the ray. A retained patch
    // can be available again when the hand returns before it expires.
    GroundDrop drop(uint64_t generation) const noexcept {
        return usable_ && sample.avatar ? GroundDrop::find(patch_,sample.relative,sample.feet,sample.lens,
                                                          sample.u,sample.v,inverse_,generation):GroundDrop{};
    }
    void clear() noexcept {
        for(auto& r:slots_) r.retire();
        last_=0;
        received=0;
        sample={};patch_={};usable_=false;
    }
    float collect(uint64_t now,float u,float v) noexcept {
        ++submitted;
        if(!ctx_) return -1;
        // Process the newest read first. When several complete on the
        // same tick, copy only the one we can actually use.
        Read* reads[]{&slots_[0],&slots_[1],&slots_[2]};
        std::sort(std::begin(reads),std::end(reads),[](const Read* a,const Read* b){
            return a->serial>b->serial;
        });
        for(auto* ready:reads) if(ready->when) {
            auto& r=*ready;
            if(r.serial<=received || now<r.when || now-r.when>90) {r.retire();continue;}
            // A depth copy and its matrix votes can finish in either order.
            // Keep their common frame ticket while the staging ring has room.
            // Never stall the producer, delay input, or borrow a nearby view.
            good_render::Camera draw{};
            const auto state=r.view ? r.view->apply(draw):DrawCamera::Result::Unavailable;
            if(r.view && state==DrawCamera::Result::Unavailable &&
               submitted-r.serial<capacity-1 && now-r.when<60)continue;
            D3D11_MAPPED_SUBRESOURCE map{};
            HRESULT hr=ctx_->Map(r.stage.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
            if(hr==DXGI_ERROR_WAS_STILL_DRAWING) continue;
            if(SUCCEEDED(hr)) {
                if(map.RowPitch%sizeof(float)==0 && map.RowPitch>=r.box.cols*sizeof(float)) {
                    PointerPatch mapped{r.box,static_cast<const float*>(map.pData),
                                        int(map.RowPitch/sizeof(float)),r.farMetres};
                    const float inverse=mapped.read(r.pick.u,r.pick.v);
                    if(inverse>=0) {
                        received=r.serial;
                        sample=r.pick;
                        if(state!=DrawCamera::Result::Unavailable) {
                            sample.fromDraw(draw);
                            ++matched;
                            corrected+=state==DrawCamera::Result::Corrected;
                        } else if(r.view)++fallback;
                        last_=r.when;
                        inverse_=inverse;
                        for(int j=0;j<r.box.rows;++j)
                            std::copy_n(mapped.pixels+j*mapped.stride,r.box.cols,pixels_.get()+j*r.box.cols);
                        patch_={r.box,pixels_.get(),r.box.cols,r.farMetres};
                    }
                }
                ctx_->Unmap(r.stage.Get(),0);
            }
            r.retire();
        }
        usable_=last_ && now>=last_ && now-last_<=90 &&
                std::abs(u-sample.u)<.12f && std::abs(v-sample.v)<.14f;
        return usable_ ? inverse_:-1;
    }
    // The world finishes before the final UI and the Nexus render
    // callback. Start the same bounded copy then, if a pick is active.
    void newWorld() noexcept {
        // A repeated world callback can supersede a frame that never
        // reached Present. Do not re-label its depth with a later pose.
        for(auto& r:slots_) if(r.serial>submitted) r.retire();
    }
    void begin(ID3D11Device* device,ID3D11Texture2D* buffer,uint64_t now,
               const PointerSample& pick,float farMetres,const DrawCamera::Ticket& view={}) {
        if(!pick.serial || pick.serial!=submitted+1) return;
        for(const auto& r:slots_) if(r.when && r.serial==pick.serial) return;
        if(copy(device,buffer,now,pick,farMetres,pick.serial,view)) ++prefetched;
    }
    void submit(ID3D11Device* device,ID3D11Texture2D* buffer,uint64_t now,const PointerSample& pick,float farMetres,const DrawCamera::Ticket& view={}) {
        if(!(pick.u>=0 && pick.u<1 && pick.v>=0 && pick.v<1)) return;
        if(submitted && received==submitted) {++early;return;}
        // If the GPU is still busy, use the final pick inside the same
        // rectangle for next frame. A large hand move can miss the patch.
        // Only that case has to replace the speculative copy.
        for(auto& r:slots_) if(r.when && r.serial==submitted) {
            const int x=int(pick.u*r.box.width)-r.box.left,y=int(pick.v*r.box.height)-r.box.top;
            if(r.view==view && device==device_.Get() && x>=0 && x<r.box.cols && y>=0 && y<r.box.rows) {
                r.pick=pick;
                ++retargeted;
                return;
            }
            r.retire();
        }
        copy(device,buffer,now,pick,farMetres,submitted,view);
    }
private:
    bool copy(ID3D11Device* device,ID3D11Texture2D* buffer,uint64_t now,const PointerSample& pick,
              float farMetres,uint64_t serial,const DrawCamera::Ticket& view) {
        const float u=pick.u,v=pick.v;
        if(!buffer || !device || !(u>=0 && u<1 && v>=0 && v<1 && farMetres>.08f)) return false;
        if(device!=device_.Get()) {
            clear();
            for(auto& r:slots_) r.stage.Reset();
            device_=device;
            device->GetImmediateContext(ctx_.ReleaseAndGetAddressOf());
        }
        D3D11_TEXTURE2D_DESC d{};
        buffer->GetDesc(&d);
        if(d.Format!=DXGI_FORMAT_R32_FLOAT || d.SampleDesc.Count!=1 || !d.Width || !d.Height) return false;
        if(!pixels_) {
            pixels_.reset(new(std::nothrow) float[PointerRect::maxSide*PointerRect::maxRows]);
            if(!pixels_) return false;
        }
        for(auto& r:slots_) if(!r.when) {
            if(!r.stage) {
                D3D11_TEXTURE2D_DESC desc{};
                desc.Width=PointerRect::maxSide;desc.Height=PointerRect::maxRows;
                desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
                desc.Format=DXGI_FORMAT_R32_FLOAT;
                desc.Usage=D3D11_USAGE_STAGING;
                desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
                if(FAILED(device->CreateTexture2D(&desc,nullptr,&r.stage))) return false;
            }
            r.box=pick.area(int(d.Width),int(d.Height));
            if(!r.box.cols || !r.box.rows) return false;
            const D3D11_BOX box{UINT(r.box.left),UINT(r.box.top),0,UINT(r.box.left+r.box.cols),
                                UINT(r.box.top+r.box.rows),1};
            ctx_->CopySubresourceRegion(r.stage.Get(),0,0,0,0,buffer,0,&box);
            r.serial=serial;r.pick=pick;r.view=view;
            r.when=now;r.farMetres=farMetres;
            return true;
        }
        return false;
    }
};

// One implementation for actual picks and the simulator's imaginary
// cursors. Only the caller can publish a field to the window.
template<class Aim> struct PointerPicker {
    Aim aim;
    PointerDepth depth;
    float inverse{-1};
    PointerContact contact{};
    int px{},py{};
    bool lastOrbit{};
    struct Hand {int x{},y{},width{},height{};} last;
    void clear() noexcept {aim.reset();depth.clear();contact={};lastOrbit=false;last={};}
    void prepare(const Bridge::PendingRay& world,uint64_t now,const float* avatar,
                 const float* arm,const PointerView& view,int x,int y) {
        if(!world.depth || x<0 || x>=last.width || y<0 || y>=last.height) return;
        const auto guess=aim.preview(now,world.camera,world.lens,avatar,arm,view);
        if(!guess.projection) return;
        const auto pixel=guess.pixel(x,y,last.width,last.height);
        const auto ray=PointerSample::capture(world.camera,world.lens,avatar,(x+.5f)/last.width,
            (y+.5f)/last.height,(pixel.x+.5f)/last.width,(pixel.y+.5f)/last.height,depth.submitted+1,arm);
        ComPtr<ID3D11Device> owner;
        world.depth->GetDevice(&owner);
        depth.begin(owner.Get(),world.depth,now,ray,world.farMetres,world.registration);
    }
    void hidden(ID3D11Device* device,const Bridge::PendingRay& world,uint64_t now,const float* avatar,
                const float* arm,bool orbit,const PointerView& headset) noexcept {
        contact={};
        if(!device || !world.depth || !avatar || !arm || !last.width || !last.height ||
           orbit!=lastOrbit || !headset.bounds.valid() || !aim.canFollow(now)) {
            aim.hidden(now);depth.clear();return;
        }
        // The desktop can cross a depth edge during a brief camera hold.
        // Follow the last hand position using the existing nonblocking
        // reads. Never use GW2's temporary recenter position as a pick.
        sample(device,world,now,avatar,true,arm,&headset,false);
    }
    PointerField update(ID3D11Device* device,const Bridge::PendingRay& world,uint64_t now,
                        const float* avatar,int x,int y,int width,int height,bool compensate,
                        const float* arm=nullptr,bool orbit=false,const PointerView* headset=nullptr) {
        if(orbit!=lastOrbit || width!=last.width || height!=last.height) clear();
        lastOrbit=orbit;
        last={x,y,width,height};
        return sample(device,world,now,avatar,compensate,arm,headset,true);
    }
private:
    PointerField sample(ID3D11Device* device,const Bridge::PendingRay& world,uint64_t now,
                        const float* avatar,bool compensate,const float* arm,
                        const PointerView* headset,bool visible) noexcept {
        const auto [x,y,width,height]=last;
        const float u=(x+.5f)/width,v=(y+.5f)/height;
        const auto was=aim.mapping().pixel(x,y,width,height);
        inverse=depth.collect(now,(was.x+.5f)/width,(was.y+.5f)/height);
        if(visible) aim.update(now,world.camera,world.lens,avatar,u,v,inverse,compensate,&depth.sample,arm,
                               depth.submitted,depth.patch(),headset);
        else {
            aim.hidden(now,world.camera,world.lens,avatar,arm,headset,inverse,&depth.sample,
                       depth.submitted,depth.patch());
            if(!aim.canFollow(now)) {depth.clear();return {};}
        }
        const auto mapping=aim.mapping();
        const auto pixel=mapping.pixel(x,y,width,height);
        px=pixel.x;py=pixel.y;
        contact=aim.contact();
        // pixel() preserves the physical endpoints, including the last
        // half-pixel. Snap only that axis to the endpoint's true centre.
        if(arm && contact.z && !mapping.projection) {
            if(x==0 || x==width-1) contact.x=u;
            if(y==0 || y==height-1) contact.y=v;
        }
        if(!contact.at(px,py,width,height)) contact={};
        const auto ray=PointerSample::capture(world.camera,world.lens,avatar,u,v,
                                              (px+.5f)/width,(py+.5f)/height,depth.submitted,arm);
        depth.submit(device,world.depth,now,ray,world.farMetres,world.registration);
        return mapping.field;
    }
};
using PointerPick=PointerPicker<PointerAim>;
} // namespace vr
