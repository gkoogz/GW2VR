#pragma once

// Offline fixture. Pass a dedicated immediate context, which is cleared on
// entry and exit. The observer sees exactly the bindings of the pending draw.
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstdint>

inline bool exerciseIndexed(ID3D11Device* device, ID3D11DeviceContext* ctx,
                            void (*inspect)(ID3D11DeviceContext*, UINT, UINT, INT)) {
    using Microsoft::WRL::ComPtr;
    if (!device || !ctx || !inspect || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
    ComPtr<ID3D11Device> owner;
    ctx->GetDevice(&owner);
    if (owner.Get()!=device) return false;
    struct Cleanup {
        ID3D11DeviceContext* context;
        ~Cleanup() { context->ClearState(); }
    } cleanup{ctx};
    ctx->ClearState();

    constexpr UINT width=640, height=360;
    D3D11_TEXTURE2D_DESC td{};
    td.Width=width;
    td.Height=height;
    td.ArraySize=td.MipLevels=td.SampleDesc.Count=1;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    td.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> color, depth, readback;
    ComPtr<ID3D11RenderTargetView> rtv;
    ComPtr<ID3D11DepthStencilView> dsv;
    if (FAILED(device->CreateTexture2D(&td,nullptr,&color)) ||
        FAILED(device->CreateRenderTargetView(color.Get(),nullptr,&rtv))) return false;
    td.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    td.Format=DXGI_FORMAT_D32_FLOAT;
    if (FAILED(device->CreateTexture2D(&td,nullptr,&depth)) ||
        FAILED(device->CreateDepthStencilView(depth.Get(),nullptr,&dsv))) return false;
    td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    td.BindFlags=0;
    td.Usage=D3D11_USAGE_STAGING;
    td.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    if (FAILED(device->CreateTexture2D(&td,nullptr,&readback))) return false;

    constexpr char source[]=R"(
        cbuffer View : register(b0) { row_major float4x4 projection; };
        float4 vs(float3 position : POSITION) : SV_Position {
            return mul(float4(position,1),projection);
        }
        float4 ps() : SV_Target { return float4(1,.5,.25,1); }
    )";
    ComPtr<ID3DBlob> vcode, pcode;
    ComPtr<ID3D11VertexShader> vs;
    ComPtr<ID3D11PixelShader> ps;
    if (FAILED(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"vs","vs_4_0",
                          D3DCOMPILE_ENABLE_STRICTNESS,0,&vcode,nullptr)) ||
        FAILED(D3DCompile(source,sizeof(source)-1,nullptr,nullptr,nullptr,"ps","ps_4_0",
                          D3DCOMPILE_ENABLE_STRICTNESS,0,&pcode,nullptr)) ||
        FAILED(device->CreateVertexShader(vcode->GetBufferPointer(),vcode->GetBufferSize(),nullptr,&vs)) ||
        FAILED(device->CreatePixelShader(pcode->GetBufferPointer(),pcode->GetBufferSize(),nullptr,&ps))) return false;
    const D3D11_INPUT_ELEMENT_DESC position{
        "POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0,0,D3D11_INPUT_PER_VERTEX_DATA,0};
    ComPtr<ID3D11InputLayout> layout;
    if (FAILED(device->CreateInputLayout(&position,1,vcode->GetBufferPointer(),
                                        vcode->GetBufferSize(),&layout))) return false;

    // Left-handed 90 degree vertical perspective, 0.1 to 100 m. Clip w = z = 2.
    constexpr float a=100.f/(100.f-.1f);
    constexpr float projection[]{9.f/16,0,0,0, 0,1,0,0, 0,0,a,1, 0,0,-.1f*a,0};
    constexpr float vertices[][3]{{-2.5f,-1.3f,2},{0,1.6f,2},{2.5f,-1.3f,2}};
    constexpr uint16_t indices[]{0,1,2};
    auto buffer=[&](UINT bind,const void* data,UINT size,ID3D11Buffer** result) {
        D3D11_BUFFER_DESC bd{};
        bd.ByteWidth=size;
        bd.BindFlags=bind;
        D3D11_SUBRESOURCE_DATA initial{data,0,0};
        return SUCCEEDED(device->CreateBuffer(&bd,&initial,result));
    };
    ComPtr<ID3D11Buffer> vb,ib,cb;
    if (!buffer(D3D11_BIND_VERTEX_BUFFER,vertices,sizeof(vertices),&vb) ||
        !buffer(D3D11_BIND_INDEX_BUFFER,indices,sizeof(indices),&ib) ||
        !buffer(D3D11_BIND_CONSTANT_BUFFER,projection,sizeof(projection),&cb)) return false;
    D3D11_RASTERIZER_DESC rs{};
    rs.FillMode=D3D11_FILL_SOLID;
    rs.CullMode=D3D11_CULL_NONE;
    rs.DepthClipEnable=TRUE;
    ComPtr<ID3D11RasterizerState> raster;
    if (FAILED(device->CreateRasterizerState(&rs,&raster))) return false;

    constexpr UINT stride=sizeof(vertices[0]), offset=0;
    constexpr D3D11_VIEWPORT view{0,0,float(width),float(height),0,1};
    constexpr float black[]{0,0,0,1};
    ctx->IASetInputLayout(layout.Get());
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    ctx->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,0);
    ctx->VSSetShader(vs.Get(),nullptr,0);
    ctx->VSSetConstantBuffers(0,1,cb.GetAddressOf());
    ctx->PSSetShader(ps.Get(),nullptr,0);
    ctx->RSSetState(raster.Get());
    ctx->RSSetViewports(1,&view);
    ctx->OMSetRenderTargets(1,rtv.GetAddressOf(),dsv.Get());
    ctx->ClearRenderTargetView(rtv.Get(),black);
    ctx->ClearDepthStencilView(dsv.Get(),D3D11_CLEAR_DEPTH,1,0);

    inspect(ctx,3,0,0);
    ctx->DrawIndexed(3,0,0);
    ctx->OMSetRenderTargets(0,nullptr,nullptr);
    ctx->CopyResource(readback.Get(),color.Get());
    D3D11_MAPPED_SUBRESOURCE mapped{};
    if (FAILED(ctx->Map(readback.Get(),0,D3D11_MAP_READ,0,&mapped))) return false;
    const auto* corner=static_cast<const uint8_t*>(mapped.pData);
    const auto* center=corner+(height/2)*mapped.RowPitch+4*(width/2);
    const bool ok=center[0]==255 && center[1]>=127 && center[1]<=128 && center[2]==64 && center[3]==255 &&
                  corner[0]==0 && corner[1]==0 && corner[2]==0 && corner[3]==255;
    ctx->Unmap(readback.Get(),0);
    return ok;
}

