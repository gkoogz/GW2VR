#pragma once
#include "ReferenceCounts.h"
#include "SourceComparison.h"
#include "NativeStereo.h"
#include "../src/PlainView.h"
#include <chrono>

namespace vr::audit {
// One private slot, owned by the world worker. No eyes, history,
// display images or player extrapolation are touched here. A new
// packet invalidates the token even when the allocator reuses a mesh.
class SceneReference {
    using Counts=ReferenceCounts;
    using Clock=std::chrono::steady_clock;
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Texture2D> image_;
    Ptr<ID3D11ShaderResourceView> view_;
    Ptr<ID3D11RenderTargetView> target_;
    Ptr<ID3D11ShaderResourceView> depth_,direction_;
    SourceComparison comparison_;
    const NativeStereo* owner_{};
    Clock::time_point ready_{},sample_{};
    uint64_t generation_{},sequence_{},stamp_{};
    unsigned packet_{},visit_{},map_{},width_{},height_{};
    float neutral_{};
    Lens lens_{};
    DXGI_FORMAT format_{};
    bool normals_{},surfaces_{};
    bool used_{};
    static Counts::Value us(Clock::time_point from,Clock::time_point to) noexcept {
        return static_cast<Counts::Value>(std::chrono::duration_cast<std::chrono::microseconds>(to-from).count());
    }
public:
    void cancel() noexcept {
        if(owner_ && !used_)earlyReference.add(Counts::Invalid);
        owner_=nullptr;
        packet_=visit_=0;
        depth_.Reset();direction_.Reset();comparison_.cancel();
    }
    void retire(ID3D11DeviceContext* ctx) noexcept {
        comparison_.poll(ctx,[](unsigned j,const SourceComparison::Result& r) noexcept {
            if(r.error) {earlyReference.add(Counts::Errors);return;}
            earlyReference.add(j==0?Counts::Colors:j==1?Counts::Depths:Counts::Normals,r.pixels);
            earlyReference.add(j==0?Counts::BadColors:j==1?Counts::BadDepths:Counts::BadNormals,r.different);
            earlyReference.add(Counts::BadLabels,r.tags);
        });
    }
    bool claim(unsigned id) noexcept {
        if(!id || visit_==id)return false;
        visit_=id;
        earlyReference.add(Counts::Ready);
        return true;
    }
    // Early test draws use only the captured projection. Retain the exact
    // material, depth, pose ownership and optional normals of this packet.
    bool render(ID3D11Device* device,ID3D11DeviceContext* ctx,NativeStereo& scene,
                const FrameInfo& info,unsigned id,unsigned w,unsigned h,DXGI_FORMAT format,
                float intensity,bool normals) noexcept try {
        if(!id || id!=visit_ || !info.lens.valid() || !info.sequence || !info.capturedMs ||
           !w || !h || w>2048 || h>2048 ||
           (format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB))
            return false;
        earlyReference.add(Counts::Eligible);
        const auto start=Clock::now();
        if(earlyReference.mode!=2 &&
            (comparison_.busy() || (sample_.time_since_epoch().count() && start-sample_<std::chrono::milliseconds(700))))
            return false;
        sample_=start;
        earlyReference.add(Counts::Started);
        if(!image_ || width_!=w || height_!=h || format_!=format) {
            if(!makeLightMaterial(device,w,h,format,image_,view_,target_)) {
                earlyReference.add(Counts::Failed);return false;
            }
            width_=w;height_=h;format_=format;
        }
        neutralLight_.intensity(intensity);
        Eye source{};
        source.left=-info.lens.tanX;source.right=info.lens.tanX;
        source.down=-info.lens.tanY;source.up=info.lens.tanY;
        ID3D11ShaderResourceView* normal=nullptr;
        // Review 1 leaves surfaces as the builder supplied them. Review
        // 4 repeats the draw at the normal boundary as a positive control.
        surfaces_=earlyReference.mode==1 || earlyReference.mode==4 ?
                  scene.referenceSurfaces():true;
        depth_=scene.drawPending(ctx,target_.Get(),w,h,source,&neutralLight_,normals?&normal:nullptr,surfaces_);
        direction_=normal;
        ctx->Flush();
        ready_=Clock::now();
        earlyReference.add(Counts::EarlyUs,us(start,ready_));
        if(!depth_) {earlyReference.add(Counts::Failed);return false;}
        generation_=info.generation;sequence_=info.sequence;stamp_=info.capturedMs;map_=info.map;
        lens_=info.lens;neutral_=neutralLight_.value();normals_=normals;
        packet_=id;owner_=&scene;used_=false;
        earlyReference.add(Counts::Issued);
        return true;
    } catch(...) {earlyReference.add(Counts::Failed);return false;}

    // Called only from the ordinary reference callback. Full preparation,
    // lighting and selection still happen once, at the real view boundary.
    bool match(ID3D11DeviceContext* ctx,const NativeStereo& scene,const FrameInfo& info,unsigned id,
               ID3D11RenderTargetView* actual,unsigned w,unsigned h,float light,bool normals) noexcept {
        if(used_ || owner_!=&scene || !depth_ || id!=packet_ || !actual ||
           w!=width_ || h!=height_ || normals!=normals_ || light!=neutral_ ||
           sequence_!=info.sequence || stamp_!=info.capturedMs || map_!=info.map || generation_!=info.generation ||
           lens_.tanX!=info.lens.tanX || lens_.tanY!=info.lens.tanY)return false;
        D3D11_RENDER_TARGET_VIEW_DESC d{};actual->GetDesc(&d);
        if(d.Format!=format_)return false;
        used_=true;
        if(earlyReference.mode!=1 && scene.referenceSurfaces()!=surfaces_) {
            earlyReference.add(Counts::Invalid);return false;
        }
        earlyReference.add(Counts::Accepted);
        earlyReference.add(Counts::IssuedLeadUs,us(ready_,Clock::now()));
        if(earlyReference.mode!=2) {
            if(!comparison_.capture(ctx,true,target_.Get(),depth_.Get(),direction_.Get()))
                earlyReference.add(Counts::Errors);
            return false;
        }
        Ptr<ID3D11Resource> resource;
        actual->GetResource(&resource);
        Ptr<ID3D11Texture2D> target;
        if(!resource || FAILED(resource.As(&target)))return false;
        D3D11_TEXTURE2D_DESC dst{},src{};
        target->GetDesc(&dst);image_->GetDesc(&src);
        if(dst.Width!=src.Width || dst.Height!=src.Height || dst.Format!=src.Format ||
           dst.ArraySize!=1 || dst.MipLevels!=1 || dst.SampleDesc.Count!=1)return false;
        ctx->CopyResource(target.Get(),image_.Get());
        earlyReference.add(Counts::Reused);
        return true;
    }
    void verify(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* color,ID3D11ShaderResourceView* z,
                ID3D11ShaderResourceView* normals) noexcept {
        if(!comparison_.saved())return;
        if(comparison_.capture(ctx,false,color,z,normals))earlyReference.add(Counts::Tested);
        else earlyReference.add(Counts::Errors);
    }
    ID3D11ShaderResourceView* depth() const {return depth_.Get();}
    ID3D11ShaderResourceView* normals() const {return direction_.Get();}
private:
    NeutralLight neutralLight_;
};
} // namespace vr::audit
