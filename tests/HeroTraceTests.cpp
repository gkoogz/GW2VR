#include "HeroTrace.h"
#include "TestDevice.h"
#include <d3dcompiler.h>
#include <cstdio>
#include <memory>
#include <stdexcept>

namespace {
using namespace vr::hero;
void require(bool ok,const char* reason){if(!ok)throw std::runtime_error(reason);}
void check(HRESULT hr){require(SUCCEEDED(hr),"D3D11 test setup");}
struct View {
    Ptr<ID3D11Texture2D> surface;
    Ptr<ID3D11RenderTargetView> rt;
    Ptr<ID3D11ShaderResourceView> ink;
    Ptr<ID3D11DepthStencilView> z;
    View(ID3D11Device* d,U w,U h,bool depth=false){
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w;desc.Height=h;desc.ArraySize=desc.SampleDesc.Count=desc.MipLevels=1;
        desc.Format=depth?DXGI_FORMAT_R24G8_TYPELESS:DXGI_FORMAT_B8G8R8A8_UNORM;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE|(depth?D3D11_BIND_DEPTH_STENCIL:D3D11_BIND_RENDER_TARGET);
        check(d->CreateTexture2D(&desc,nullptr,&surface));
        if(depth){
            D3D11_DEPTH_STENCIL_VIEW_DESC v{};
            v.Format=DXGI_FORMAT_D24_UNORM_S8_UINT;v.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;
            check(d->CreateDepthStencilView(surface.Get(),&v,&z));
        }else{
            check(d->CreateRenderTargetView(surface.Get(),nullptr,&rt));
            check(d->CreateShaderResourceView(surface.Get(),nullptr,&ink));
        }
    }
};
}
int main(int argc,char** argv)try{
    using namespace vr::hero;
    const bool wire=argc==3 && !std::strcmp(argv[2],"--wire");
    if(wire)--argc;
    require(vr::test::software(argc,argv),"This fixture runs on WARP only");
    Ptr<ID3D11Device> d;Ptr<ID3D11DeviceContext> c;
    require(vr::test::create(true,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&d,&c),"WARP");
    View scene(d.Get(),1280,768),model(d.Get(),448,640),z(d.Get(),448,640,true),ui(d.Get(),1280,768);
    auto f=std::make_unique<Frame>();
    const char shader[]=R"(Texture2D t:register(t0);float4 main():SV_Target{return t.Load(int3(0,0,0));})";
    Ptr<ID3DBlob> blob;
    check(D3DCompile(shader,sizeof(shader)-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&blob,nullptr));
    Ptr<ID3D11PixelShader> ps;
    check(d->CreatePixelShader(blob->GetBufferPointer(),blob->GetBufferSize(),nullptr,&ps));
    c->PSSetShader(ps.Get(),nullptr,0);
    auto set=[&](View& target,View* depth=nullptr) {
        D3D11_TEXTURE2D_DESC desc{};target.surface->GetDesc(&desc);
        const D3D11_VIEWPORT vp{0,0,float(desc.Width),float(desc.Height),0,1};
        c->RSSetViewports(1,&vp);
        c->OMSetRenderTargets(1,target.rt.GetAddressOf(),depth?depth->z.Get():nullptr);
    };
    auto observe=[&](bool open,U n){
        c->ClearState();c->PSSetShader(ps.Get(),nullptr,0);
        f->reset(n,(n-1)*1250);
        set(scene);f->draw(c.Get(),3,345);f->boundary(c.Get(),3,false);
        if(open){
            set(model,&z);f->draw(c.Get(),3,8730);f->draw(c.Get(),3,510);
            Ptr<ID3D11RenderTargetView> left;Ptr<ID3D11DepthStencilView> depth;
            c->OMGetRenderTargets(1,&left,&depth);
            require(left==model.rt && depth==z.z,"Study changed the targets");
        }
        set(ui);f->boundary(c.Get(),4,false);
        if(open)c->PSSetShaderResources(0,1,model.ink.GetAddressOf());
        f->draw(c.Get(),3,6);f->boundary(c.Get(),5,false);f->draw(c.Get(),3,9);
        f->finish(16);
        if(wire){
            auto hex=[](const void* p,size_t count) {
                auto bytes=static_cast<const unsigned char*>(p);
                for(size_t i=0;i<count;++i)std::printf("%02x",unsigned(bytes[i]));
            };
            std::printf("sample ");
            hex(&f->h,sizeof(f->h));
            hex(f->surfaces,sizeof(Frame::Surface)*f->h.surfaces);
            hex(f->runs,sizeof(Frame::Run)*f->h.runs);
            std::putchar('\n');
        }
        require(!f->h.flags && f->h.runs==(open?3u:2u) && f->h.draws==(open?4u:2u),"Frame or run boundary");
        if(!open){require(f->runs[1].key.source[0].id==0 && f->h.surfaces==2,"Old consumer leaked");return;}
        const auto& a=f->runs[1];const auto& b=f->runs[2].key;
        require(a.key.depth && (a.key.depthState&3)==3 && a.key.h==640 && a.key.w==448 &&
                a.maximum==8730 && a.total==9240 && a.first==2 && a.last==3,"Model or depth state");
        require(a.key.rt && b.source[0].id==a.key.rt && b.source[0].sub==0 && b.rt==f->h.color[5] &&
                a.key.phase==4 && b.phase==5,"Lost an ordered edge");
        Ptr<ID3D11ShaderResourceView> keep;c->PSGetShaderResources(0,1,&keep);
        require(keep==model.ink,"Changed the game's sampling state");
    };
    observe(false,1);observe(true,2);observe(false,3);
    f->reset(4,0);f->boundary(c.Get(),4,false);f->boundary(c.Get(),3,false);f->finish(500);
    require((f->h.flags&(Frame::BadOrder|Frame::Incomplete|Frame::Slow))==
            (Frame::BadOrder|Frame::Incomplete|Frame::Slow),"Bad sample admitted");
    f->reset(5,0);f->boundary(c.Get(),4,true);f->draw(c.Get(),3,55);
    require(f->h.flags&Frame::Map && !f->h.draws,"Map recorded");
    f->reset(6,0);f->h.draws=Frame::maxDraws;f->draw(c.Get(),3,6);
    require(f->h.flags&Frame::Overflow && !f->h.runs,"Run overflow");
    c->ClearState();ps.Reset();blob.Reset();
    std::printf("PASS: same-frame writer, two meshes, shader binding, window, close, interruption. Maximum %u bytes/frame.\n",Frame::ceiling);
    return 0;
}catch(const std::exception& e){std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
