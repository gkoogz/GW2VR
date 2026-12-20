#include "ShadowBridge.h"
#include <iostream>

using Microsoft::WRL::ComPtr;
int main() {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
              &dev,nullptr,&ctx))) return 1;
    D3D11_TEXTURE2D_DESC td{};
    td.Width=2048;td.Height=1024;td.MipLevels=td.ArraySize=td.SampleDesc.Count=1;
    td.BindFlags=D3D11_BIND_DEPTH_STENCIL;td.Format=DXGI_FORMAT_D32_FLOAT;
    ComPtr<ID3D11Texture2D> depth;
    ComPtr<ID3D11DepthStencilView> z;
    if(FAILED(dev->CreateTexture2D(&td,nullptr,&depth)) ||
       FAILED(dev->CreateDepthStencilView(depth.Get(),nullptr,&z))) return 2;
    D3D11_BUFFER_DESC bd{};
    const std::array<float,90> vertices{5,2,6,3,8,5,8,5,4,3,4,3,7,9,7,6,6,5,9};
    const std::array<uint16_t,12> indices{0,2,4,2,1,0,1,2,3,1,3,4};
    const std::array<float,16> constants{1,2,3,4};
    bd.ByteWidth=sizeof(vertices);bd.Usage=D3D11_USAGE_IMMUTABLE;bd.BindFlags=D3D11_BIND_VERTEX_BUFFER;
    D3D11_SUBRESOURCE_DATA initial{vertices.data(),0,0};
    ComPtr<ID3D11Buffer> vb,ib,cb;
    if(FAILED(dev->CreateBuffer(&bd,&initial,&vb))) return 3;
    bd.ByteWidth=sizeof(indices);bd.BindFlags=D3D11_BIND_INDEX_BUFFER;initial.pSysMem=indices.data();
    if(FAILED(dev->CreateBuffer(&bd,&initial,&ib))) return 4;
    bd.ByteWidth=sizeof(constants);bd.BindFlags=D3D11_BIND_CONSTANT_BUFFER;initial.pSysMem=constants.data();
    if(FAILED(dev->CreateBuffer(&bd,&initial,&cb))) return 5;
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    UINT stride=36,offset=0;
    ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    ctx->IASetIndexBuffer(ib.Get(),DXGI_FORMAT_R16_UINT,0);
    ctx->VSSetConstantBuffers(0,1,cb.GetAddressOf());
    vr::ShadowBridge capture;
    capture.begin();
    auto lookup=[](auto*,auto*,vr::Snapshot& s) {s.layout.push_back({"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT});};
    D3D11_VIEWPORT vp{0,0,1024,1024,0,1};
    ctx->RSSetViewports(1,&vp);
    capture.sample(ctx.Get(),6,0,1,lookup); // no DSV
    ctx->OMSetRenderTargets(0,nullptr,z.Get());
    capture.sample(ctx.Get(),6,6,1,lookup);
    vp.TopLeftX=1024;
    ctx->RSSetViewports(1,&vp);
    capture.sample(ctx.Get(),6,6,1,lookup); // same slice in second cascade
    capture.sample(ctx.Get(),6,0,1,lookup); // same count, different slice
    const auto a=capture.match(vb.Get(),ib.Get(),36,12,36,6,2);
    const auto b=capture.match(vb.Get(),ib.Get(),36,0,36,6,2);
    if(!a || !b || a==b || capture.match(vb.Get(),ib.Get(),36,12,36,6,4)) return 6;
    D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
    ComPtr<ID3D11Query> done;
    if(FAILED(dev->CreateQuery(&q,&done))) return 7;
    ctx->End(done.Get());ctx->Flush();
    auto until=GetTickCount64()+2000;
    while(ctx->GetData(done.Get(),nullptr,0,0)!=S_OK) {
        if(GetTickCount64()>until) return 8;
        Sleep(1);
    }
    std::vector<vr::Snapshot> out;
    capture.read(ctx.Get(),out);
    if(out.size()!=3 || out[0].cascade!=1 || out[1].cascade!=2 || out[2].cascade!=2 ||
       out[0].shadowId!=a || out[1].shadowId!=a || out[2].shadowId!=b) return 9;
    if(out[0].indices!=std::vector<uint32_t>{0,1,2,0,2,3} || out[0].vb.size()!=4*stride ||
       std::memcmp(out[0].vb.data(),vertices.data()+18,4*stride) || out[0].cb.size()!=sizeof(constants) ||
       std::memcmp(out[0].cb.data(),constants.data(),sizeof(constants))) return 10;
    if(capture.match(vb.Get(),ib.Get(),36,12,36,6,2)) return 11;
    std::cout<<capture.report(out,{out[0]})<<'\n';
    capture.begin();
    auto regular=[](auto*,auto*,vr::Snapshot& s) {
        s.vs=std::make_shared<vr::Program>();
        s.layout.push_back({"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT});
    };
    auto instanced=[&](auto* vs,auto* il,vr::Snapshot& s) {
        regular(vs,il,s);
        s.layout.push_back({"TEXCOORD",1,DXGI_FORMAT_R32G32B32A32_FLOAT,0,1,1});
    };
    // Exercise the extra stream quota outside the original first 80. One
    // duplicate index range does not consume a second extended slot.
    stride=28;
    ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    for(unsigned i=0;i<80;++i) capture.sample(ctx.Get(),6,6,1,regular);
    for(UINT value:{28u,32u,40u,44u,56u,56u,36u}) {
        stride=value;
        ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
        capture.sample(ctx.Get(),6,0,1,regular);
    }
    // Base vertex and the instance range are deliberately independent.
    UINT step=16,io=4;
    ctx->IASetVertexBuffers(1,1,vb.GetAddressOf(),&step,&io);
    capture.sample(ctx.Get(),6,0,1,instanced,2,2);
    capture.sample(ctx.Get(),6,0,1,instanced,1,1);
    capture.sample(ctx.Get(),6,0,1,instanced,1,UINT_MAX); // invalid range
    capture.sample(ctx.Get(),6,0,1,instanced,UINT_MAX,0); // budget
    capture.sample(ctx.Get(),6,0,1,regular,2,0); // bad slot layout
    ctx->End(done.Get());ctx->Flush();
    until=GetTickCount64()+2000;
    while(ctx->GetData(done.Get(),nullptr,0,0)!=S_OK) {
        if(GetTickCount64()>until) return 12;
        Sleep(1);
    }
    out.clear();
    capture.read(ctx.Get(),out);
    if(out.size()!=88 || out[85].stride!=36 || out[85].extendedShadow) return 13;
    for(unsigned i=0;i<85;++i) if(out[i].extendedShadow!=(i>=80)) return 14;
    if(!out[86].extendedShadow || out[86].instanceCount!=2 || out[86].instanceStride!=16 ||
       out[86].instances.size()!=32 || std::memcmp(out[86].instances.data(),vertices.data()+9,32) ||
       out[87].instances.size()!=16 || std::memcmp(out[87].instances.data(),vertices.data()+5,16)) return 15;
    if(out[85].shadowId!=out[86].shadowId || out[86].shadowId!=out[87].shadowId) return 16;
    std::cout<<capture.report(out,{out[85]})<<'\n';

    // Wide capture includes unusual strides and whole b0 buffers, preserving
    // multiple placements of one slice. A small depth pass gets its own fit.
    std::array<UINT,16384> big{};
    big.back()=123456;
    initial.pSysMem=big.data();
    bd.ByteWidth=sizeof(big);
    ComPtr<ID3D11Buffer> large;
    if(FAILED(dev->CreateBuffer(&bd,&initial,&large))) return 17;
    ctx->VSSetConstantBuffers(0,1,large.GetAddressOf());
    capture.begin(true);
    stride=60;
    ctx->IASetVertexBuffers(0,1,vb.GetAddressOf(),&stride,&offset);
    for(unsigned j=0;j<82;++j) capture.sample(ctx.Get(),6,0,1,regular);
    for(unsigned j=0;j<150;++j) capture.sample(ctx.Get(),6,0,1,instanced,2,2);
    capture.sample(ctx.Get(),6,0,1,instanced,UINT_MAX,0);
    capture.sample(ctx.Get(),6,0,1,regular,2,2);
    capture.sample(ctx.Get(),6,UINT_MAX,1,regular);
    // Previous tile had x=1024. Use a second atlas for the third view.
    vp.TopLeftX=0;
    ctx->RSSetViewports(1,&vp);
    capture.sample(ctx.Get(),6,0,1,regular);
    ComPtr<ID3D11DepthStencilView> other;
    ComPtr<ID3D11Texture2D> otherDepth;
    if(FAILED(dev->CreateTexture2D(&td,nullptr,&otherDepth)) ||
       FAILED(dev->CreateDepthStencilView(otherDepth.Get(),nullptr,&other))) return 18;
    ctx->OMSetRenderTargets(0,nullptr,other.Get());
    capture.sample(ctx.Get(),6,0,1,regular);
    vp.Width=vp.Height=512;
    ctx->RSSetViewports(1,&vp);
    capture.sample(ctx.Get(),6,0,1,regular);
    ctx->End(done.Get());ctx->Flush();
    until=GetTickCount64()+3000;
    while(ctx->GetData(done.Get(),nullptr,0,0)!=S_OK) {
        if(GetTickCount64()>until) return 19;
        Sleep(1);
    }
    out.clear();
    capture.read(ctx.Get(),out);
    if(out.size()!=235 || out[79].extendedShadow || !out[80].extendedShadow ||
       out[231].instanceCount!=2 || out[232].cascade!=2 || out[233].cascade!=3 ||
       out[234].cascade!=4 || out[234].extendedShadow) return 20;
    for(const auto& s:out) if(s.shadowId!=out[0].shadowId || s.cb.size()!=sizeof(big) ||
       std::memcmp(s.cb.data(),big.data(),sizeof(big))) return 21;
    const auto report=capture.report(out,{});
    std::cout<<report<<'\n';
    if(report.find("512 staged 1")==std::string::npos || report.find("large b0 staged 235")==std::string::npos ||
       report.find("layout 1 | budget 1")==std::string::npos ||
       report.find("stride 60=235/238")==std::string::npos) return 22;
    capture.begin();
    capture.sample(ctx.Get(),6,0,1,regular);
    if(capture.match(vb.Get(),ib.Get(),60,0,60,6,2)) return 23;
    capture.clear();
}
