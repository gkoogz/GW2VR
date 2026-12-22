#pragma once
#include <d3d11.h>
#include <wrl/client.h>
#include <stdexcept>

namespace vr::test {
// Fixtures that compare two asynchronous paths on the same simulated
// tick need CPU-visible data. On some devices a completed event query
// still leaves the staging reads busy. Queue one last staging copy and
// verify its serial before calling the actual nonblocking consumers.
// This helper is only for standalone tests.
class ReadbackMarker {
    Microsoft::WRL::ComPtr<ID3D11Texture2D> serial_,read_;
    UINT value_{};
public:
    explicit ReadbackMarker(ID3D11Device* device){
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_UINT;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&serial_)))
            throw std::runtime_error("Create readback marker");
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&read_)))
            throw std::runtime_error("Create marker staging texture");
    }
    void wait(ID3D11DeviceContext* ctx){
        ++value_;
        ctx->UpdateSubresource(serial_.Get(),0,nullptr,&value_,sizeof(value_),0);
        ctx->CopyResource(read_.Get(),serial_.Get());
        ctx->Flush();
        const auto deadline=GetTickCount64()+3000;
        for(;;){
            D3D11_MAPPED_SUBRESOURCE data{};
            auto hr=ctx->Map(read_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&data);
            if(SUCCEEDED(hr)){
                const auto value=*static_cast<const UINT*>(data.pData);
                ctx->Unmap(read_.Get(),0);
                if(value!=value_)throw std::runtime_error("Readback marker returned a stale serial");
                return;
            }
            if(hr!=DXGI_ERROR_WAS_STILL_DRAWING || GetTickCount64()>=deadline)
                throw std::runtime_error("Readback marker did not complete");
            Sleep(1);
        }
    }
};
} // namespace vr::test
