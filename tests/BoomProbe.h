#pragma once
#include "BoomClearance.h"
#ifdef GW2VR_FRAME_AUDIT
#include "MotionSources.h"
#endif
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Uses the headset device only. One 65x65 depth result can be outstanding.
// Neither the game thread nor an eye waits for readback. Never flush to poll.
class BoomProbe {
    template<class T> using Ptr=Microsoft::WRL::ComPtr<T>;
    Ptr<ID3D11Texture2D> depth_,staging_;
    Ptr<ID3D11DepthStencilView> target_;
    Ptr<ID3D11Query> fence_;
    BoomRay previous_{};
    BoomLimit limit_;
    BoomContact contact_;
    BoomField field_;
    float turnArc_{};
#ifdef GW2VR_FRAME_AUDIT
    audit::MotionSources::Depth evidence_;
#endif
    uint64_t last_{};
    unsigned scene_{};
    bool pending_{},failed_{};

    bool init(ID3D11Device* device) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=BoomRay::side;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_TYPELESS;
        d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
        D3D11_DEPTH_STENCIL_VIEW_DESC v{};
        v.Format=DXGI_FORMAT_D32_FLOAT;
        v.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&depth_)) ||
           FAILED(device->CreateDepthStencilView(depth_.Get(),&v,&target_))) return false;
        d.Usage=D3D11_USAGE_STAGING;
        d.BindFlags=0;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        return SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging_)) &&
               SUCCEEDED(device->CreateQuery(&q,&fence_));
    }
public:
    float turnArc() const noexcept {return turnArc_;}
    void reset() noexcept {
        turnArc_=0;
        field_.clear();previous_={};last_=0;limit_={};contact_={};scene_=0;
    }
    template<class World>
    bool update(ID3D11Device* device,ID3D11DeviceContext* ctx,World& world,
                const good_render::Camera& camera,WalkObserver& observer,bool history,
                uint64_t now,unsigned sequence,bool allowTurn=false) noexcept {
        turnArc_=0;
        const auto ray=BoomRay::from(camera,observer);
        if(!ray.length || !sequence) {reset();return false;}
        if(failed_) return false;
        try {
            if(!fence_ && !init(device)) {failed_=true;return false;}
            if(pending_) {
                const HRESULT ready=ctx->GetData(fence_.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
                if(ready==S_OK) {
                    pending_=false;
                    if(previous_.matches(ray) && now>=last_ && now-last_<=240) {
                        D3D11_MAPPED_SUBRESOURCE m{};
                        if(SUCCEEDED(ctx->Map(staging_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))) {
                            field_.read(previous_,m.pData,m.RowPitch,last_);
#ifdef GW2VR_FRAME_AUDIT
                            evidence_.read(previous_,last_,m.pData,m.RowPitch);
#endif
                            ctx->Unmap(staging_.Get(),0);
#ifdef GW2VR_FRAME_AUDIT
                            evidence_.save();
#endif
                        }
                    }
                } else if(FAILED(ready)) {failed_=true;return false;}
            }
            const float reach=field_.distance(ray,now);
            limit_.measured(contact_.observe(ray,reach,field_.stamp(),now),now);
            const float length=limit_.distance(ray.length,now);
#ifdef GW2VR_FRAME_AUDIT
            audit::MotionSources::path(now,ray,field_.stamp(),reach,length);
#endif
            const bool changed=!previous_.matches(ray);
            if(!pending_ && (changed || (sequence!=scene_ && now-last_>=72))) {
#ifdef GW2VR_FRAME_AUDIT
                FILE* out=nullptr;
                if(!fopen_s(&out,GW2VR_AUDIT_DIR "boom.tsv","a") && out) {
                    std::fprintf(out,"%llu %u %llu %.3f %.3f %.3f\n",now,sequence,last_?now-last_:0,
                        ray.length,reach,length);
                    std::fclose(out);
                }
#endif
                world.boomDepth(ctx,target_.Get(),BoomRay::side,ray.eye,history);
                ctx->CopyResource(staging_.Get(),depth_.Get());
                ctx->End(fence_.Get());
                pending_=true;last_=now;scene_=sequence;previous_=ray;
            }
            const bool contact=ray.shorten(camera,length,observer);
            if(contact && allowTurn) turnArc_=field_.turnArc(ray,length,now);
            return contact;
        } catch(...) {failed_=true;return false;}
    }
};
} // namespace vr
