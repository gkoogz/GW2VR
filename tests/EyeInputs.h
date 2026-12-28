#pragma once
#include "CaptureStorage.h"
#ifdef GW2VR_EYE_AUDIT
#include <d3d11.h>
#include <wrl/client.h>
#include <cstdio>
#include <vector>

namespace vr::lab {
// One private diagnostic on an explicit request. Only already-rendered,
// single-sample full viewport attachments are eligible. No synchronous Map.
class EyeInputs {
    using Texture=Microsoft::WRL::ComPtr<ID3D11Texture2D>;
    Texture planes[3];
    bool waiting{};
    bool writeFailed{};
    unsigned attempts{};
    const bool enabled=GetFileAttributesA(GW2VR_AUDIT_DIR "inputs/go")!=INVALID_FILE_ATTRIBUTES &&
        GetFileAttributesA(GW2VR_AUDIT_DIR "inputs/complete")==INVALID_FILE_ATTRIBUTES;
public:
    void request(ID3D11DeviceContext* ctx) {
        if(!enabled || waiting || attempts>=3) return;
        D3D11_VIEWPORT vp{};
        UINT count=1;
        ctx->RSGetViewports(&count,&vp);
        if(count!=1 || vp.Width>4096 || vp.Height>4096 || vp.Width<640 || vp.Height<360) return;
        Microsoft::WRL::ComPtr<ID3D11Device> dev;
        ctx->GetDevice(&dev);
        Texture src[3],read[3];
        for(unsigned i=0;i<3;i++) {
            Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> v;
            ctx->PSGetShaderResources(10+i*2,1,&v);
            if(!v) return;
            Microsoft::WRL::ComPtr<ID3D11Resource> res;
            v->GetResource(&res);
            if(FAILED(res.As(&src[i]))) return;
            D3D11_TEXTURE2D_DESC d{};
            src[i]->GetDesc(&d);
            if(d.ArraySize!=1 || d.SampleDesc.Count!=1 || d.MipLevels!=1 ||
               vp.Width!=d.Width || vp.Height!=d.Height || !(d.BindFlags&D3D11_BIND_RENDER_TARGET) ||
               d.Format!=(i==1?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_B8G8R8A8_UNORM)) return;
            d.Usage=D3D11_USAGE_STAGING;
            d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            d.BindFlags=d.MiscFlags=0;
            if(FAILED(dev->CreateTexture2D(&d,nullptr,&read[i]))) return;
        }
        for(unsigned i=0;i<3;i++) {
            planes[i]=read[i];
            ctx->CopyResource(read[i].Get(),src[i].Get());
        }
        ++attempts;
        waiting=true;
    }
    void poll(ID3D11DeviceContext* ctx) {
        if(!waiting) return;
        for(unsigned i=0;i<3;++i) {
            if(!planes[i]) continue;
            D3D11_TEXTURE2D_DESC d{};
            planes[i]->GetDesc(&d);
            std::vector<BYTE> row(d.Width*3);
            D3D11_MAPPED_SUBRESOURCE image{};
            if(FAILED(ctx->Map(planes[i].Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&image))) return;
            const char* paths[]={GW2VR_AUDIT_DIR "inputs/t10.ppm",GW2VR_AUDIT_DIR "inputs/t12.f32",GW2VR_AUDIT_DIR "inputs/t14.ppm"};
            FILE* fp=nullptr;
            if(!writeFailed && vr::audit::storage::reserve(4096+4ull*d.Width*d.Height) && !fopen_s(&fp,paths[i],"wb") && fp) {
                if(i!=1) std::fprintf(fp,"P6\n%u %u\n255\n",d.Width,d.Height);
                for(unsigned y=0;y<d.Height;++y) {
                    auto* pixels=static_cast<const BYTE*>(image.pData)+y*image.RowPitch;
                    if(i==1) std::fwrite(pixels,d.Width*4,1,fp);
                    else {
                        for(unsigned x=0;x<d.Width;++x)
                            for(unsigned c=0;c<3;++c) row[x*3+c]=pixels[x*4+2-c];
                        std::fwrite(row.data(),row.size(),1,fp);
                    }
                }
                writeFailed=std::ferror(fp)!=0;
                if(std::fclose(fp)) writeFailed=true;
            } else writeFailed=true;
            ctx->Unmap(planes[i].Get(),0);
            planes[i].Reset();
        }
        waiting=false;
        attempts=3;
        if(writeFailed || vr::audit::storage::stopped()) return;
        FILE* file=nullptr;
        if(!fopen_s(&file,GW2VR_AUDIT_DIR "inputs/complete","wb") && file) std::fclose(file);
    }
};
}
#endif
