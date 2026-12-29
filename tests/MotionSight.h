#pragma once
// One bounded, separate quality trial. The only texture inputs come from
// the world device, before labels, the pointer, HUD or any desktop panes.
// No swap chain, panel, game backbuffer, window or XR target is accepted.
#include "MotionAuditRun.h"
#include "WorldThread.h"
#include <wrl/client.h>

namespace vr::audit::motion {
struct Sight {
    static constexpr double checks[]{6.,10.85,13.4,16.7,21.1,24.8};
    unsigned next{};
    bool enabled{};
    double rotation{},displacement{};
    unsigned outside{},safety{};
    void start() noexcept {
        char path[MAX_PATH]{};
        enabled=sprintf_s(path,GW2VR_AUDIT_DIR "sight-%02u",take)>0 &&
            GetFileAttributesA(path)!=INVALID_FILE_ATTRIBUTES;
    }
    void inspect(const WorldPair& pair,const Eye (&shown)[2]) noexcept {
        rotation=displacement=0;outside=safety=0;
        for(unsigned i=0;i<2;++i) {
            const auto& from=pair.seat.placed[i];
            const auto& to=shown[i];
            float dot=0,d=0;
            for(int k=0;k<4;++k)dot+=from.orientation[k]*to.orientation[k];
            for(int k=0;k<3;++k) {
                const float step=from.position[k]-to.position[k];d+=step*step;
            }
            rotation=std::max(rotation,114.591559*std::acos(std::min(1.f,std::abs(dot))));
            displacement=std::max(displacement,1000.*std::sqrt(d));
            // Coverage of distant rays, using the actual asymmetric views.
            // This reports an upper bound on missing directions, not a
            // count of black pixels or a headset visibility mask.
            auto lens=from;
            lens.left=pair.seats[i].left;lens.right=pair.seats[i].right;
            lens.down=pair.seats[i].down;lens.up=pair.seats[i].up;
            auto at=to;
            std::copy_n(lens.position,3,at.position);
            EyeWarp::Constants k{};
            if(!EyeWarp::constants(at,32,32,lens,pair.size.eye[i],k)) continue;
            for(int y=0;y<32;++y)for(int x=0;x<32;++x) {
                const float tx=to.left+(to.right-to.left)*(x+.5f)/32;
                const float ty=to.down+(to.up-to.down)*(y+.5f)/32;
                const auto dir=[&](int b){return tx*k.across[b]+ty*k.up[b]-k.back[b];};
                const float z=-dir(2);
                if(z<=0 || dir(0)<z*lens.left || dir(0)>z*lens.right ||
                   dir(1)<z*lens.down || dir(1)>z*lens.up) {
                    ++outside;
                    if(x>=2 && x<30 && y>=2 && y<30) ++safety;
                }
            }
        }
    }
    // Slow, synchronous reads are deliberate and restricted to the separate
    // sight trial. Its timings are never performance evidence.
    static bool copy(ID3D11Device* device,ID3D11DeviceContext* ctx,FILE* out,
                     const WorldPair::Image& src,EyeExtent size,DXGI_FORMAT format,unsigned bytes) noexcept {
        using Microsoft::WRL::ComPtr;
        ComPtr<ID3D11Texture2D> shared,staging;
        if(!src.shared || FAILED(device->OpenSharedResource(src.shared,IID_PPV_ARGS(&shared)))) return false;
        D3D11_TEXTURE2D_DESC d{};shared->GetDesc(&d);
        if(d.Width!=size.width || d.Height!=size.height || d.Format!=format ||
           d.SampleDesc.Count!=1 || d.ArraySize!=1 || d.MipLevels!=1) return false;
        d.Usage=D3D11_USAGE_STAGING;d.MiscFlags=d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&staging)))return false;
        ctx->CopyResource(staging.Get(),shared.Get());
        D3D11_MAPPED_SUBRESOURCE row{};
        if(FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&row))) return false;
        const auto* p=static_cast<const unsigned char*>(row.pData);
        bool ok=true;
        for(unsigned y=0;y<size.height && ok;++y)
            ok=std::fwrite(p+y*row.RowPitch,bytes,size.width,out)==size.width;
        ctx->Unmap(staging.Get(),0);return ok;
    }
    void sample(ID3D11Device* device,ID3D11DeviceContext* ctx,const WorldPair& pair,const Eye (&shown)[2]) noexcept {
        inspect(pair,shown);
        if(!enabled || next>=std::size(checks) || seconds<checks[next]) return;
        if(pair.format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB && pair.format!=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB) return;
        enabled=false;
        if(reference.load()>=0) reference=int(next+1);
        uint64_t bytes=4096;
        for(auto size:pair.size.eye) {
            if(size.width>1900 || size.height>1900 || !size.valid())return;
            bytes+=8ull*size.width*size.height;
        }
        if(!storage::reserve(bytes))return;
        char path[MAX_PATH]{};
        if(sprintf_s(path,GW2VR_AUDIT_DIR "sight-%02u-%02u.bin",take,++next)<0)return;
        FILE* out=nullptr;
        if(fopen_s(&out,path,"wbx") || !out)return;
        const auto pose=[&](const Eye& p) {
            for(auto value:p.position) std::fprintf(out,"%.9g ",value);
            for(auto value:p.orientation) std::fprintf(out,"%.9g ",value);
            std::fprintf(out,"%.9g %.9g %.9g %.9g\n",p.left,p.right,p.down,p.up);
        };
        // A matched control and a trial are deliberately co-located.
        // Use distinct magic so stereo tools cannot count them by accident.
        bool ok=std::fprintf(out,"%s 1 %u %.6f\n",matchedLight.load()?"GW2MATCH":"GW2STEREO",
                             unsigned(pair.format),seconds)>0;
        for(unsigned i=0;i<2 && ok;++i) {
            const auto& side=pair.eye[i];const auto size=pair.size.eye[i];
            auto p=pair.seat.placed[i];const auto& lens=pair.seats[i];
            p.left=lens.left;p.right=lens.right;p.down=lens.down;p.up=lens.up;
            std::fprintf(out,"%u %u %d\n",size.width,size.height,int(side.clear));
            pose(p);pose(shown[i]);
            ok=copy(device,ctx,out,side.color,size,pair.format,4) &&
               copy(device,ctx,out,side.depth,size,DXGI_FORMAT_R16_FLOAT,2) &&
               (!side.clear || copy(device,ctx,out,side.solid,size,DXGI_FORMAT_R16_FLOAT,2));
        }
        if(ok)ok=std::fwrite("END",1,3,out)==3;
        enabled=std::fclose(out)==0 && ok;
    }
};
} // namespace vr::audit::motion
