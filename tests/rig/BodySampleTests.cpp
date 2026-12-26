// WARP, no game or headset. Feed the rig genuine left eye clip matrices with
// an asymmetric lens, two draws of interest and an unrelated third draw.
#include "BodySample.h"
#include "Observer.h"
#include <cstdio>
#include <vector>
using Microsoft::WRL::ComPtr;
int main() {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    if(FAILED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,&device,nullptr,&ctx))) return 1;
    vr::Eye eye;eye.left=-1.47f;eye.right=1.02f;eye.down=-1.55f;eye.up=.90f;eye.position[0]=-.032f;
    const float lens[]{eye.left,eye.right,eye.down,eye.up};
    const auto view=vr::ClipSource::perspective({1.85f,.97f},39.3700787f,1,20000);
    float matrix[16]{};
    if(!vr::eyePointMatrix(view,eye,matrix)) return 2;
    vr::PoseStreams streams;
    streams.reserve(1,24);streams.reserve(2,1800);streams.reserve(3,72);streams.riders(2);
    if(!streams.prepare(device.Get())) return 3;
    streams.begin(true);
    for(auto i:{1,2,3}) streams.emit(ctx.Get(),uint8_t(i),true);
    ctx->SOSetTargets(0,nullptr,nullptr);
    streams.begin(false);
    for(auto i:{3,2,1}) streams.emit(ctx.Get(),uint8_t(i),false);
    ctx->SOSetTargets(0,nullptr,nullptr);
    unsigned listed=0;
    streams.playerRanges([&](ID3D11Buffer* stream,UINT tag,UINT first,UINT count){
        ++listed;
        std::vector<float> data(count*4);
        for(unsigned i=0;i<count;++i) {
            const float x=float(tag)+.7f, y=i<count/2?.2f:-.6f, z=4.f+float(i%2)*3.f;
            const float clip[]{x*view.unitsPerMeter/view.lens.tanX,y*view.unitsPerMeter/view.lens.tanY,1.f,z*view.unitsPerMeter};
            for(unsigned j=0;j<4;++j) for(unsigned k=0;k<4;++k) data[4*i+j]+=clip[k]*matrix[4*k+j];
        }
        const D3D11_BOX box{first*16,0,0,(first+count)*16,1,1};
        ctx->UpdateSubresource(stream,0,&box,data.data(),0,0);
    });
    if(listed!=2) return 4;
    rig::BodyRead read;read.record(ctx.Get(),&streams);
    // The next eye's stream, a held picture and a different scene cannot
    // alter a measurement that is in flight or retain it into a later take.
    streams.begin(false);
    streams.playerRanges([&](auto...){++listed;});
    if(listed!=2) return 5;
    ComPtr<ID3D11Query> done;
    D3D11_QUERY_DESC query{D3D11_QUERY_EVENT,0};
    if(FAILED(device->CreateQuery(&query,&done))) return 6;
    ctx->End(done.Get());ctx->Flush();
    const auto start=GetTickCount64();
    HRESULT hr{};
    while((hr=ctx->GetData(done.Get(),nullptr,0,0))==S_FALSE && GetTickCount64()-start<5000) Sleep(1);
    if(hr!=S_OK) return 7;
    rig::BodySample out;
    read.finish(ctx.Get(),lens,out);
    if(out.count!=2) return 8;
    for(unsigned i=0;i<out.count;++i) {
        const auto& e=out.part[i];
        if(e.tag!=1+i || e.size!=(i?1800:24)) return 9;
        for(unsigned k=0;k<2;++k) {
            const auto& p=e.patch[k];
            if(std::abs(p.x-(1.732f+i))>1.e-4f || std::abs(p.y-(k?-.6f:.2f))>1.e-4f || std::abs(p.z-5.5f)>1.e-4f) return 10;
        }
    }
    read.record(ctx.Get(),nullptr);read.finish(ctx.Get(),lens,out);
    if(out.count) return 11;
    const float none[]{0,0,0,0};
    if(rig::BodyRead::centre(none,1,lens,out.part[0].patch[0])) return 12;
    std::puts("Player tags, projection, both patches and stale reads checked.");
    return 0;
}
