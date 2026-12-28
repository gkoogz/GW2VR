#pragma once
#include "CaptureStorage.h"
#include "Bridge.h"
#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <vector>

namespace vr::audit {
// Optional bounded camera-depth recording for offline pointer replays.
// Half resolution in each direction, point sampled with the original float
// values. No color, UI or OS input. The serial joins to mouse-rays.tsv.
class PointerPlanes {
    struct Slot {
        ComPtr<ID3D11Texture2D> stage;
        unsigned id{};
        float farMetres{};
    } slots[3];
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Device> device;
    UINT width{},height{},step{2};
    uint64_t bytes{};
    static constexpr uint64_t limit=2400000000ull;
    bool tried{},stopped{};
    FILE* file{};
    std::vector<float> plane;
    bool begin(ID3D11Device* dev,D3D11_TEXTURE2D_DESC d) {
        if(tried) return false;
        tried=true;
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "pointer-planes")==INVALID_FILE_ATTRIBUTES) return false;
        if(d.Format!=DXGI_FORMAT_R32_FLOAT || d.SampleDesc.Count!=1 || d.MipLevels!=1 ||
           d.ArraySize!=1 || !d.Width || !d.Height || d.Width>4096 || d.Height>3072) return false;
        width=d.Width;height=d.Height;
        device=dev;
        device->GetImmediateContext(ctx.GetAddressOf());
        if(!ctx) return false;
        if(GetFileAttributesA(GW2VR_AUDIT_DIR "pointer-compact")!=INVALID_FILE_ATTRIBUTES)step=4;
        while((width/step)*(height/step)>1024u*1024u) ++step;
        d.BindFlags=d.MiscFlags=0;
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        for(auto& slot:slots)
            if(FAILED(device->CreateTexture2D(&d,nullptr,&slot.stage))) return false;
        plane.resize(size_t(width/step)*(height/step));
        return !fopen_s(&file,GW2VR_AUDIT_DIR "pointer-planes.bin","wb") && file;
    }
    void write(Slot& slot) noexcept {
        D3D11_MAPPED_SUBRESOURCE map{};
        const auto hr=ctx->Map(slot.stage.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&map);
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING) return;
        if(FAILED(hr)) {stopped=true;return;}
        auto dst=plane.data();
        for(UINT j=0;j<height/step;++j) {
            const auto* row=reinterpret_cast<const float*>(static_cast<const BYTE*>(map.pData)+size_t(j*step)*map.RowPitch);
            for(UINT i=0;i<width/step;++i) *dst++=row[i*step];
        }
        ctx->Unmap(slot.stage.Get(),0);
        const uint32_t head[]{0x31525047u,slot.id,width,height,step};
        bytes+=sizeof head+sizeof(float)*(1+plane.size());
        if(bytes>limit || !vr::audit::storage::reserve(sizeof head+sizeof(float)*(1+plane.size())) ||
           std::fwrite(head,sizeof head,1,file)!=1 ||
           std::fwrite(&slot.farMetres,sizeof(float),1,file)!=1 ||
           std::fwrite(plane.data(),sizeof(float),plane.size(),file)!=plane.size()) stopped=true;
        slot.id=0;
    }
public:
    ~PointerPlanes() {if(file) std::fclose(file);}
    void sample(ID3D11Device* dev,const Bridge::PendingRay& src,unsigned id) noexcept {
        if(stopped || !dev || !src.depth || !id || (tried && !file)) return;
        D3D11_TEXTURE2D_DESC d{};
        src.depth->GetDesc(&d);
        if(!file) {
            try {if(!begin(dev,d)) return;}
            catch(...) {stopped=true;return;}
        }
        if(device.Get()!=dev || width!=d.Width || height!=d.Height || d.Format!=DXGI_FORMAT_R32_FLOAT ||
           d.SampleDesc.Count!=1 || d.MipLevels!=1 || d.ArraySize!=1) {stopped=true;return;}
        auto& slot=slots[id%3];
        if(slot.id) write(slot);
        if(slot.id || stopped) return;
        ctx->CopyResource(slot.stage.Get(),src.depth);
        slot.id=id;slot.farMetres=src.farMetres;
    }
};
} // namespace vr::audit
