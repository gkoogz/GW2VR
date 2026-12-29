// The guarded display experiment belongs to EyeWarpTests only.
#include "WarpCover.h"
#include <d3dcompiler.h>

namespace vr {
bool WarpCover::initialize(ID3D11Device* device) noexcept {
    *this={};
    if(!device)return false;
    // Same screen-space pixel shader as the unmasked triangle. Six
    // vertices cover an exact integer rectangle in the logical output.
    constexpr char source[]=R"(
cbuffer Clip : register(b0) { float4 ranges[64]; }
float4 screen(uint i:SV_VertexID):SV_Position {
    float4 r=ranges[i/6];
    uint n=i%6;
    return float4((n==1 || n==4 || n==5) ? r.z : r.x,
                  (n==2 || n==3 || n==5) ? r.w : r.y,0,1);
}
)";
    Microsoft::WRL::ComPtr<ID3DBlob> code;
    if(FAILED(D3DCompile(source,sizeof(source)-1,"WarpCover",nullptr,nullptr,"screen","vs_5_0",
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,nullptr)))return false;
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth=sizeof(Shape::clips);
    desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    for(auto& e:perEye_) if(FAILED(device->CreateBuffer(&desc,nullptr,&e.clips)))return false;
    return SUCCEEDED(device->CreateVertexShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&program_));
}
} // namespace vr
