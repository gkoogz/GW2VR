#include <d3d11_4.h>
#include "TestDevice.h"
#include "TextureWrites.h"
#include "../src/host/Abi.h"
#include "../src/host/Hooks.h"
#include <array>
#include <thread>

using Microsoft::WRL::ComPtr;
namespace wt=vr::texture;
extern "C" AddonDefinition_t* GetAddonDef() {return nullptr;}
#define CHECK(x) do {if(!(x)) {std::fprintf(stderr,"line %d failed %s\n",__LINE__,#x);return 1;}} while(0)

static int exercise(bool warp) {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> c;
    if(!vr::test::create(warp,nullptr,0,&gpu,&c) || (!warp && !vr::test::hardware(gpu.Get())))return 77;
    ComPtr<ID3D11DeviceContext1> one;
    CHECK(SUCCEEDED(c.As(&one)));
    CHECK(gw2vr::hooks::init()==MH_OK);
    AddonAPI_t api{};
    CHECK(!wt::listen(&api,c.Get()));
    api.MinHook_Create=[](void* t,void* d,void** o){return EMHStatus(gw2vr::hooks::create(t,d,o));};
    api.MinHook_Remove=[](void* t){return EMHStatus(gw2vr::hooks::remove(t));};
    api.MinHook_Enable=[](void* t){return EMHStatus(gw2vr::hooks::enable(t));};
    api.MinHook_Disable=[](void* t){return EMHStatus(gw2vr::hooks::disable(t));};
    struct Cleanup {AddonAPI_t& api;~Cleanup(){wt::close(&api);}} cleanup{api};
    auto partial=api;
    static int creates{};
    partial.MinHook_Create=[](void* t,void* d,void** o){
        return ++creates==5?MH_ERROR_UNSUPPORTED_FUNCTION:EMHStatus(gw2vr::hooks::create(t,d,o));
    };
    CHECK(!wt::listen(&partial,c.Get()) && creates==5);
    CHECK(wt::listen(&api,c.Get()));
    CHECK(!wt::start(c.Get()));
    wt::counts.requested=true;
    CHECK(wt::start(c.Get()));
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=64;d.ArraySize=1;d.MipLevels=4;d.Format=DXGI_FORMAT_BC1_UNORM;
    d.SampleDesc.Count=1;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> a,b;
    CHECK(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&a)));
    CHECK(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&b)));
    const auto current=[&]{return wt::version(c.Get(),a.Get(),d,8);};
    const auto other=[&]{return wt::version(c.Get(),b.Get(),d,8);};
    CHECK(!wt::version(c.Get(),a.Get(),d,16));
    auto illegal=d;illegal.MiscFlags=D3D11_RESOURCE_MISC_SHARED;
    CHECK(!wt::version(c.Get(),a.Get(),illegal,8));
    illegal=d;illegal.BindFlags|=D3D11_BIND_UNORDERED_ACCESS;
    CHECK(!wt::version(c.Get(),a.Get(),illegal,8));
    illegal=d;illegal.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
    CHECK(!wt::version(c.Get(),a.Get(),illegal,8));
    std::array<BYTE,2048> data{};
    c->UpdateSubresource(a.Get(),0,nullptr,data.data(),128,0);
    auto rev=current();auto untouched=other();
    CHECK(rev && untouched && rev.same(current()) && !rev.same(untouched));
    auto written=[&]{
        const auto now=current();
        if(!now || now.epoch!=rev.epoch || now.resource!=rev.resource || now.write<=rev.write)return false;
        rev=now;return untouched.same(other());
    };
    c->UpdateSubresource(a.Get(),3,nullptr,data.data(),16,0);CHECK(written());
    D3D11_BOX rect{4,4,0,8,8,1};
    c->UpdateSubresource(a.Get(),0,&rect,data.data(),8,0);CHECK(written());
    c->CopySubresourceRegion(a.Get(),0,8,8,0,b.Get(),0,&rect);CHECK(written());
    c->CopyResource(a.Get(),b.Get());CHECK(written());
    one->UpdateSubresource1(a.Get(),0,&rect,data.data(),8,0,0);CHECK(written());
    one->CopySubresourceRegion1(a.Get(),0,8,8,0,b.Get(),0,&rect,0);CHECK(written());
    one->DiscardResource(a.Get());CHECK(written());
    ComPtr<ID3D11ShaderResourceView> view;
    CHECK(SUCCEEDED(gpu->CreateShaderResourceView(a.Get(),nullptr,&view)));
    one->DiscardView(view.Get());CHECK(written());
    one->DiscardView1(view.Get(),nullptr,0);CHECK(written());
    ComPtr<ID3D11DeviceContext> deferred;
    ComPtr<ID3D11CommandList> commands;
    CHECK(SUCCEEDED(gpu->CreateDeferredContext(0,&deferred)));
    deferred->UpdateSubresource(a.Get(),0,nullptr,data.data(),128,0);
    CHECK(SUCCEEDED(deferred->FinishCommandList(FALSE,&commands)));
    CHECK(rev.same(current()) && untouched.same(other()));
    c->ExecuteCommandList(commands.Get(),TRUE);
    CHECK(!rev.same(current()) && !untouched.same(other()) && wt::counts.lists);
    rev=current();
    for(int i=0;i<8;++i)wt::frame();
    CHECK(!rev.same(current()) && wt::counts.expired>=2);
    rev=current();
    CHECK(wt::start(c.Get()) && !rev.same(current()));
    std::thread foreign([&]{c->CopyResource(a.Get(),b.Get());});
    foreign.join();
    CHECK(!current() && wt::counts.foreign==1);
    CHECK(wt::start(c.Get()) && current());
    wt::stop();
    CHECK(!current() && SUCCEEDED(gpu->GetDeviceRemovedReason()));
    std::printf("Source revisions passed. %llu observed invalidations, %llu list barriers, %llu bytes peak.\n",
                wt::counts.invalidated.load(),wt::counts.lists.load(),wt::counts.peak.load());
    return 0;
}
int main(int argc,char** argv){return exercise(vr::test::software(argc,argv));}
