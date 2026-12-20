#include "AuxiliaryPasses.h"
#include <iostream>
#include <memory>
using Microsoft::WRL::ComPtr;
int main() {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
              &dev,nullptr,&ctx))) return 1;
    D3D11_TEXTURE2D_DESC td{};
    td.Width=384;td.Height=128;td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
    td.BindFlags=D3D11_BIND_DEPTH_STENCIL;td.Format=DXGI_FORMAT_D32_FLOAT;
    ComPtr<ID3D11Texture2D> depth,color;
    ComPtr<ID3D11DepthStencilView> z;
    if(FAILED(dev->CreateTexture2D(&td,nullptr,&depth)) ||
       FAILED(dev->CreateDepthStencilView(depth.Get(),nullptr,&z))) return 2;
    ctx->OMSetRenderTargets(0,nullptr,z.Get());
    td.BindFlags=D3D11_BIND_SHADER_RESOURCE;td.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    ComPtr<ID3D11ShaderResourceView> srv;
    if(FAILED(dev->CreateTexture2D(&td,nullptr,&color)) ||
       FAILED(dev->CreateShaderResourceView(color.Get(),nullptr,&srv))) return 3;
    ctx->PSSetShaderResources(3,1,srv.GetAddressOf());
    D3D11_BUFFER_DESC bd{};
    const std::array<UINT,20000> data{};
    bd.ByteWidth=sizeof(data);bd.Usage=D3D11_USAGE_IMMUTABLE;bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA initial{data.data(),0,0};
    ComPtr<ID3D11Buffer> vb,ib;
    if(FAILED(dev->CreateBuffer(&bd,&initial,&vb))) return 4;
    bd.BindFlags=D3D11_BIND_INDEX_BUFFER;
    if(FAILED(dev->CreateBuffer(&bd,&initial,&ib))) return 5;
    UINT stride=16,offset=0;
    ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    ctx->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,0);
    auto study=std::make_unique<passcensus::AuxiliaryPasses>();
    study->reset();
    if(!study->begin()) return 6;
    auto add=[&](UINT n,UINT first,UINT target,bool full,INT base=0) {
        study->observe(ctx.Get(),n,first,base,false,4,target,1,128,128,full,target!=0,true,true,true);
    };
    add(33375,3,0,false);
    add(33375,3,0,false); // same cascade family, counted once
    add(4206,0,2,false);
    add(4206,1,2,false); // same size, different stream slice
    add(4206,0,3,true);
    const float old[]={0,0,0},front[]={0,0,1},next[]={3,0,4},back[]={0,0,-1};
    study->world(old,front);
    if(!study->begin()) return 7;
    offset=stride;
    ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    ctx->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,6);
    add(33375,0,3,true,-1); // equivalent offsets and signed base
    study->world(next,back);
    auto report=study->report();
    std::cout<<report<<'\n';
    for(const auto* pattern:{
            "intervals 2 | indexed stream families 3",
            "depth resource 384x128 | writes 1 | draws 2",
            "yaw 180 | distance m 5 | world 1",
            "depth-only | seen 1 | absent full-color 1 | of those immutable 1 | b0 1 | texture 0 | in another full-color frame 1",
            "other-color | seen 2 | absent full-color 1 | of those immutable 1 | b0 1 | texture 1",
            "hint 1 | indices 33375 | stride 16 | immutable 1 | depth-only 1 | b0 1 | texture 0",
            "hint 1 | indices 33375 | stride 16 | immutable 1 | full-color 2 | b0 2 | texture 2"})
        if(report.find(pattern)==std::string::npos) {std::cerr<<"Missing "<<pattern<<'\n';return 8;}
    for(UINT i=2;i<10;++i) if(!study->begin()) return 9;
    if(study->begin()) return 10;
    study->reset();
    if(study->report().find("intervals 0 | indexed stream families 0")==std::string::npos) return 11;
    if(!study->begin()) return 12;
    // Use resource tokens in non-numeric order. Count both Z policies on
    // one RT only once, and distinguish matching counts at different offsets.
    add(6144,0,0,false);
    add(6144,0,81,true);
    study->observe(ctx.Get(),6144,0,0,true,4,81,2,128,128,true,true,true,false,true);
    add(1440,0,81,true);
    add(5184,0,81,true);
    add(1302,0,81,true);
    add(16734,0,81,true);
    add(16734,0,7,true);
    add(1440,0,7,true);
    add(2394,0,7,true);
    add(1440,0,37,true);
    add(5184,1,37,true);
    add(1302,0,37,true);
    add(2394,0,37,true);
    add(6144,0,56,false); // off-size colour is not a full-screen target
    bd.Usage=D3D11_USAGE_DEFAULT;
    ComPtr<ID3D11Buffer> mutableIB;
    if(FAILED(dev->CreateBuffer(&bd,&initial,&mutableIB))) return 13;
    ctx->IASetIndexBuffer(mutableIB.Get(),DXGI_FORMAT_R16_UINT,6);
    add(25170,0,37,true); // mutable streams excluded
    if(!study->begin()) return 14;
    ctx->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,6);
    add(6144,0,37,true);
    add(6144,0,81,true);
    report=study->report();
    std::cout<<report<<'\n';
    for(const auto* pattern:{
            "overlap 0 | RT 81 | immutable 5 | unique among color 2 | shared RT 7 2 | shared RT 37 2 | absent later 2 | absent last 3 | of absent writing 3 | of absent without depth pass 2",
            "6144=1/1/0 1440=1/0/0 5184=1/1/1 1302=1/0/0 16734=1/1/1",
            "overlap 0 | RT 7 | immutable 3 | unique among color 0 | shared RT 37 2 | absent later 1 | absent last 1",
            "overlap 0 | RT 37 | immutable 4 | unique among color 1",
            "overlap 1 | RT 37 | immutable 1 | unique among color 0 | shared RT 81 1 | absent later 0 | absent last 0"})
        if(report.find(pattern)==std::string::npos) {std::cerr<<"Missing "<<pattern<<'\n';return 15;}
    return 0;
}
