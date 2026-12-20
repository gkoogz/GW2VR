#include "IndexedProbe.h"
#include "DrawHost.h"
#include "DrawCensus.h"
#include "VertexSignature.h"
#include <iostream>

namespace {
vr::IndexedProbe probe;
vr::DrawCensus census;
void inspect(ID3D11DeviceContext* ctx, UINT count,UINT first,INT base) {
    census.inspect(ctx,count,first,base,[](ID3D11VertexShader*) { return true; });
    probe.inspect(ctx,count,first,base,[](ID3D11VertexShader*) { return true; });
}
}
int main(int argc,char**) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    const auto driver = argc>2 ? D3D_DRIVER_TYPE_HARDWARE : D3D_DRIVER_TYPE_WARP;
    auto hr=D3D11CreateDevice(nullptr,driver,nullptr,argc>1?D3D11_CREATE_DEVICE_SINGLETHREADED:0,nullptr,0,
        D3D11_SDK_VERSION,&device,nullptr,&ctx);
    if (hr==DXGI_ERROR_UNSUPPORTED && argc>2) return 77;
    if (FAILED(hr)) return 1;
    constexpr char src[]="cbuffer mat : register(b0) { float4x4 transform; }; "
        "float4 main(float4 p : POSITION) : SV_Position { return mul(p,transform); }";
    ComPtr<ID3DBlob> code;
    if(FAILED(D3DCompile(src,sizeof(src)-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&code,nullptr)) ||
        !vr::acceptsSimpleVS(code->GetBufferPointer(),code->GetBufferSize()) ||
        vr::acceptsSimpleVS(nullptr,0)) return 2;
    if(!probe.init(device.Get(),640,360)) return 3;
    if(!census.init(device.Get(),640,360)) return 6;
    census.poll(ctx.Get());
    if(!exerciseIndexed(device.Get(),ctx.Get(),inspect)) return 4;
    if(census.selected()!=1) return 7;
    ctx->Flush();
    for(int i=0; i<100 && !probe.completed(); ++i) {
        Sleep(1);
        probe.poll(ctx.Get());
    }
    std::cout << probe.report() << std::endl;
    // w=2. Two 0.0625 clip units times half-width / w yields a 16-pixel separation.
    return probe.shifted()==1 && std::abs(probe.displacement()-16.)<.02 ? 0 : 5;
}
