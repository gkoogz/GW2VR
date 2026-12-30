#pragma once
// A single left eye, depth and coverage only. The display thread reserves
// all four files before posting one request to the world renderer.
#if !defined(GW2VR_MOTION_AUDIT) || !defined(GW2VR_CAPTURE_ROOT)
#error "Only in the storage-guarded motion host"
#endif
#include <atomic>
#include <cstdio>
#include <d3d11.h>
#include <DirectXMath.h>
#include "View.h"
#include "MotionDesk.h"
#include "IntakeAudit.h"
#include "SceneDemand.h"
#include <wrl/client.h>

namespace vr::audit::motion {
inline std::atomic<int> reference{-1};
inline std::atomic<bool> wide{},swivel{},spaced{},overlap{};
inline std::atomic<bool> singleLead{};
inline SceneDemand::Link capturePlan;
inline std::atomic<bool> onDemand{};
inline std::atomic<unsigned> delayedStarts{};
inline std::atomic<bool> slotBudget{};
inline std::atomic<unsigned> serviceMode{},serviceRuns{};
inline std::atomic<bool> pollPairs{},freshPace{};
inline std::atomic<bool> surplus{},phaseCapture{},highSupply{},sustainedSupply{},displaySupply{};
inline std::atomic<unsigned> supplyOpen{},supplyEarly{},phaseStarts{};
inline std::atomic<unsigned> eventPairs{},eventWakes{},freshStarts{};
inline std::atomic<bool> prebuildStreams{};
inline std::atomic<bool> fineClock{};
inline std::atomic<bool> importFirst{};
inline std::atomic<bool> widerSupply{};
inline std::atomic<bool> prepareAhead{};
inline std::atomic<bool> prepareLate{};
// Cost controls. Size changes only affect the worker, keeping display and HUD fixed.
inline std::atomic<bool> fixedPixels{},halfPixels{},onArrival{},captureAlone{},matchedLight{};
inline std::atomic<bool> independentPace{};
inline std::atomic<bool> quietWait{};
inline std::atomic<unsigned> marginMs{},marginTried{},marginNew{},marginOld{};
inline std::atomic<bool> fitBuild{};
inline std::atomic<unsigned> fitRefused{};
inline std::atomic<unsigned> sampledSize{},suppressed{},fallbackRedraws{},emptyEyes{};
#ifdef GW2VR_TEST_LIGHT_CARRY
inline std::atomic<bool> carryLightPilot{};
inline thread_local bool controlEye{};
inline std::atomic<unsigned> carryEligible{},carryGeneral{},carryOpaque{},carryFallback{},carryFailed{},carryBytes{};
#endif
inline std::atomic<unsigned long long> timeGain{}, timeHold{};
inline std::atomic<unsigned long long> streamRequests{},streamHits{},streamCreateUs{};
// Measurement only. For one synthetic session draw two known viewpoints
// of the very same game packet. Their relative position is chosen to cover
// the measured turn residuals (Fixed, then larger Orbit translations).
// The second view is reference data, never a warp input to the first.
inline void setReference(const Eye& left,Eye& right) noexcept {
    using namespace DirectX;
    if(matchedLight){right=left;return;}
    int k=reference.load();
    if(k<0 || k>=6)return;
    constexpr float shifts[][6]{
        { .001f,.002f,0, .3f,-.4f,.1f},
        {-.004f,.003f,-.001f,-.55f,.45f,-.2f},
        { .006f,-.004f,.001f,2.f,-1.f,.3f},
        {-.11f,.06f,.004f,-.45f,.22f,-.3f},
        { .36f,-.08f,.015f,1.5f,-.35f,.1f},
        {-.65f,.09f,.025f,-2.7f,.38f,.2f}};
    // Measured late pivot corrections through the old 1.5 metre cutoff.
    // Keep the pivot on a 14 m arm when generating reference poses.
    constexpr float arc[]{1.25f,-1.488f,1.51f,-1.88f,2.05f,-2.68f};
    // Sample the residual of a turn starting at the desk instead of
    // the headset. Include the previous 45 cm limit and the new end.
    constexpr float movement[]{.08f,-.24f,.45f,-.7f,.87f,-1.f};
    const float x=swivel.load()?movement[k]:arc[k];
    const float delta[]{x,0,std::sqrt(196.f-x*x)-14.f,XMConvertToDegrees(std::asin(x/14.f)),0,0};
    const float* d=(wide.load()||swivel.load())?delta:shifts[k];
    auto q=XMVectorSet(left.orientation[0],left.orientation[1],left.orientation[2],left.orientation[3]);
    auto r=XMQuaternionRotationRollPitchYaw(XMConvertToRadians(d[4]),XMConvertToRadians(d[3]),XMConvertToRadians(d[5]));
    auto move=XMVector3Rotate(XMVectorSet(d[0],d[1],d[2],0),q);
    auto turn=XMQuaternionNormalize(XMQuaternionMultiply(r,q));
    for(unsigned j=0;j<3;++j)right.position[j]=left.position[j]+XMVectorGetByIndex(move,j);
    for(unsigned j=0;j<4;++j)right.orientation[j]=XMVectorGetByIndex(turn,j);
}
// Approximate breakdown of the last scene accepted by the rendering
// worker. Samples are for throughput attribution, never synchronization.
struct ImportCosts {
    std::atomic<float> programs{},buffers{},images{},blocks{},waiting{},joining{};
    std::atomic<double> finished{};
    std::atomic<unsigned> draws{},creates{},tiles{},recycled{},failedTiles{},tileBytes{};
    std::atomic<unsigned> ixEligible{},ixHits{},ixPacked{},ixUploads{},ixFallback{},ixPages{},ixBytes{},ixKept{};
    template<class Native>
    void sample(const Native& picture) noexcept {
        programs=float(picture.programMs());buffers=float(picture.bufferMs());
        images=float(picture.imageMs());blocks=float(picture.blockMs());
        draws=unsigned(picture.count());creates=picture.bufferCreates();
        tiles=unsigned(picture.blockImports());recycled=unsigned(picture.blockReuses());
        failedTiles=unsigned(picture.blockFailures());tileBytes=unsigned(picture.blockBytes());
        const auto& r=picture.residentIndices();
        ixEligible=unsigned(r.eligible);ixHits=unsigned(r.hits);ixPacked=unsigned(r.packed);
        ixUploads=unsigned(r.uploads);ixFallback=unsigned(r.fallback);ixPages=unsigned(r.pages);
        ixBytes=unsigned(r.uploadBytes);ixKept=unsigned(r.retainedBytes);
    }
};
inline ImportCosts costs;
struct Layers {
    static inline std::atomic<unsigned> requested{};
    static constexpr unsigned maxSide=1900;
    static constexpr uint64_t budget=4*(4096+4ull*maxSide*maxSide);
    unsigned id{};
    void save(ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* view,const char* layer) const noexcept {
        if(!id || !view) return;
        using Microsoft::WRL::ComPtr;
        ComPtr<ID3D11Resource> src;
        ComPtr<ID3D11Texture2D> tex,copy;
        ComPtr<ID3D11Device> device;
        view->GetResource(&src);
        if(!src || FAILED(src.As(&tex)))return;
        D3D11_TEXTURE2D_DESC d{};
        tex->GetDesc(&d);
        if(!d.Width || !d.Height || d.Width>maxSide || d.Height>maxSide ||
           d.SampleDesc.Count!=1 || d.MipLevels!=1 || d.ArraySize!=1 ||
           !(d.Format==DXGI_FORMAT_R32_TYPELESS || d.Format==DXGI_FORMAT_R32_FLOAT ||
             d.Format==DXGI_FORMAT_R32_UINT))return;
        ctx->GetDevice(&device);
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.MiscFlags=d.BindFlags=0;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&copy)))return;
        ctx->CopyResource(copy.Get(),src.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        if(FAILED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&data)))return;
        char path[MAX_PATH]{};
        FILE* file=nullptr;
        if(sprintf_s(path,GW2VR_AUDIT_DIR "depth-%02u-%s.bin",id,layer)>0 &&
           !fopen_s(&file,path,"wbx") && file) {
            bool ok=std::fprintf(file,"%u %u %u\n",d.Width,d.Height,unsigned(d.Format))>0;
            const auto* row=static_cast<const unsigned char*>(data.pData);
            for(unsigned y=0;ok && y<d.Height;++y)
                ok=std::fwrite(row+data.RowPitch*y,4,d.Width,file)==d.Width;
            std::fclose(file);
        }
        ctx->Unmap(copy.Get(),0);
    }
};
} // namespace vr::audit::motion
