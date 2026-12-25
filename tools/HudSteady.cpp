// Separates the interface of a recorded game frame with the shipped capture
// and writes the result, so the same interface can be put over other scenery
// and separated again. Opacity that follows the scenery is flicker and fringe.
//   HudSteady <pictures without extension>[,<more pictures>...] <recording without extension> <out.raw> [warp]
// The pictures are .world, .hud (before the windows) and .ui, the recording
// gives .depth and .txt. The result is the whole premultiplied sheet, RGBA.
// Several pictures are the frames of one session in their order, 25 ms
// apart, and the result is the sheet of the last.
// tools/hud_steady.py drives it.
#include "HudExtract.h"
#include "TestDevice.h"
#include <algorithm>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <string>
#include <vector>

using namespace vr;
namespace {
using Texture=ComPtr<ID3D11Texture2D>;
using Pixels=std::vector<UINT>;
ComPtr<ID3D11Device> d;
ComPtr<ID3D11DeviceContext> c;
unsigned w,h;
Pixels lane(const std::string& name,UINT* format=nullptr) {
    std::ifstream f(name,std::ios::binary);
    UINT head[3]{};f.read(reinterpret_cast<char*>(head),12);
    if(!f || head[0]<64 || head[1]<64 || head[0]>4096 || head[1]>4096 || (w && (head[0]!=w || head[1]!=h)))
        throw std::runtime_error("Recorded image is missing: "+name);
    w=head[0];h=head[1];if(format)*format=head[2];
    Pixels out(size_t(w)*h);f.read(reinterpret_cast<char*>(out.data()),4*out.size());
    if(!f)throw std::runtime_error("Recorded image is short: "+name);
    return out;
}
Texture image(const void* data,DXGI_FORMAT format,ComPtr<ID3D11RenderTargetView>* target,ComPtr<ID3D11ShaderResourceView>* view) {
    D3D11_TEXTURE2D_DESC t{};t.Width=w;t.Height=h;t.ArraySize=t.SampleDesc.Count=t.MipLevels=1;t.Format=format;
    t.BindFlags=D3D11_BIND_SHADER_RESOURCE|(target?UINT(D3D11_BIND_RENDER_TARGET):0u);
    const D3D11_SUBRESOURCE_DATA init{data,4*w,0};
    Texture out;
    check(d->CreateTexture2D(&t,&init,&out),"Image");
    if(view)check(d->CreateShaderResourceView(out.Get(),nullptr,view->GetAddressOf()),"Image view");
    if(target)check(d->CreateRenderTargetView(out.Get(),nullptr,target->GetAddressOf()),"Image target");
    return out;
}
}
int main(int argc,char** argv) try {
    if(argc<4){std::puts("HudSteady <pictures> <recording> <out.raw> [warp]");return 2;}
    std::vector<std::string> frames;
    for(std::string all=argv[1];;) {
        const auto comma=all.find(',');
        frames.push_back(all.substr(0,comma));
        if(comma==std::string::npos)break;
        all.erase(0,comma+1);
    }
    const std::string pictures=frames[0],recording=argv[2];
    if(!test::create(argc>4 && !std::strcmp(argv[4],"warp"),nullptr,0,&d,&c))return 77;
    UINT format=0;
    auto world=lane(pictures+".world",&format),hud=lane(pictures+".hud"),ui=lane(pictures+".ui");
    const auto raw=lane(recording+".depth");
    const auto colour=format==DXGI_FORMAT_R8G8B8A8_UNORM || format==DXGI_FORMAT_R8G8B8A8_TYPELESS ?
        DXGI_FORMAT_R8G8B8A8_UNORM:DXGI_FORMAT_B8G8R8A8_UNORM;
    std::ifstream meta(recording+".txt");
    std::string token;unsigned tick,width,height;float farPlane=0;
    good_render::Camera camera{};
    meta>>token>>token>>tick>>width>>height>>farPlane>>camera.aspect>>camera.fov;
    for(auto* p:{camera.position,camera.front,camera.up}){meta>>token>>token;for(int i=0;i<3;++i)meta>>p[i];}
    if(!meta || width!=w || height!=h || !(farPlane>0))throw std::runtime_error("Unknown recording");
    ComPtr<ID3D11RenderTargetView> base,output;ComPtr<ID3D11ShaderResourceView> linear;
    auto scene=image(world.data(),colour,&base,nullptr);
    auto target=image(world.data(),colour,&output,nullptr);
    image(raw.data(),DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
    Bridge bridge;HudExtract extract;HudSource latest;
    good_render::Moment m{};
    m.context=c.Get();m.camera=&camera;m.z_far=farPlane;m.linear_depth=linear.Get();m.width=w;m.height=h;
    // One dispatch for each frame, as in the game. A sheet is read back
    // during the dispatch after its own, so the last frame is shown once more
    // and the result is the sheet of its first showing.
    D3D11_QUERY_DESC event{D3D11_QUERY_EVENT,0};
    ComPtr<ID3D11Query> done;check(d->CreateQuery(&event,&done),"Query");
    // What the end of the interface costs the card in each frame: the copy of
    // the finished picture and the one dispatch that separates the interface.
    D3D11_QUERY_DESC stamp{D3D11_QUERY_TIMESTAMP,0},steady{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    ComPtr<ID3D11Query> from,to,whole;
    check(d->CreateQuery(&stamp,&from),"Query");check(d->CreateQuery(&stamp,&to),"Query");check(d->CreateQuery(&steady,&whole),"Query");
    std::vector<double> cost;
    uint64_t now=1000;
    unsigned submitted=0;
    for(size_t frame=0;frame<=frames.size();++frame) {
        if(frame && frame<frames.size()) {
            world=lane(frames[frame]+".world");hud=lane(frames[frame]+".hud");ui=lane(frames[frame]+".ui");
            c->UpdateSubresource(scene.Get(),0,nullptr,world.data(),4*w,0);
        }
        now+=25;++submitted;
        m.moment=good_render::MOMENT_WORLD_FINISHED;
        c->OMSetRenderTargets(1,base.GetAddressOf(),nullptr);
        bridge.onWorld(m);extract.observe(m,bridge,now);
        c->OMSetRenderTargets(1,output.GetAddressOf(),nullptr);
        c->UpdateSubresource(target.Get(),0,nullptr,hud.data(),4*w,0);
        m.moment=good_render::MOMENT_BEFORE_WINDOWS;extract.observe(m,bridge,now);
        c->UpdateSubresource(target.Get(),0,nullptr,ui.data(),4*w,0);
        c->Flush();
        c->Begin(whole.Get());c->End(from.Get());
        m.moment=good_render::MOMENT_UI_FINISHED;extract.observe(m,bridge,now);
        c->End(to.Get());c->End(whole.Get());
        c->End(done.Get());
        BOOL finished=FALSE;
        for(unsigned n=0;n<5000 && c->GetData(done.Get(),&finished,sizeof finished,0)!=S_OK;++n)Sleep(1);
        UINT64 a=0,b=0;D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
        if(c->GetData(from.Get(),&a,sizeof a,0)==S_OK && c->GetData(to.Get(),&b,sizeof b,0)==S_OK &&
           c->GetData(whole.Get(),&clock,sizeof clock,0)==S_OK && !clock.Disjoint && clock.Frequency && b>=a)
            cost.push_back(1000.*double(b-a)/double(clock.Frequency));
        latest=extract.current(now,bridge.generation());
    }
    if(!latest.color || latest.layout->sequence!=frames.size())throw std::runtime_error("The recording gave no interface");
    const auto& f=*latest.layout;
    D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Texture read;check(d->CreateTexture2D(&desc,nullptr,&read),"Readback");c->CopyResource(read.Get(),latest.color);
    D3D11_MAPPED_SUBRESOURCE map{};check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&map),"Readback");
    std::ofstream out(argv[3],std::ios::binary);
    const UINT head[]{desc.Width,desc.Height,f.extraRows,UINT(f.separateWindows)};
    out.write(reinterpret_cast<const char*>(head),sizeof head);
    // Only the fixed interface and the windows. Names have their own rows.
    const unsigned rows=h+f.extraRows;
    for(unsigned y=0;y<rows;++y)out.write(static_cast<const char*>(map.pData)+size_t(map.RowPitch)*y,4*size_t(desc.Width));
    c->Unmap(read.Get(),0);
    std::printf("%u x %u, %u rows of windows, separate %u, modal %u, %u dispatches.\n",desc.Width,rows,f.extraRows,unsigned(f.separateWindows),unsigned(f.modal),submitted);
    if(!cost.empty()) {
        std::printf("End of the interface on the card, ms per frame in order:");
        for(const auto v:cost)std::printf(" %.3f",v);
        std::sort(cost.begin(),cost.end());
        std::printf(". Cheapest %.3f, median %.3f of %zu.\n",cost.front(),cost[cost.size()/2],cost.size());
    }
    return out?0:1;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
