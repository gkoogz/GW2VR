#include "ShadePool.h"
#include "TestDevice.h"
#include <stdexcept>

namespace {
using Microsoft::WRL::ComPtr;
using namespace vr::audit;
using Pool=ShadePool;
constexpr UINT width=113,height=97;
void require(bool condition,const char* why) {if(!condition)throw std::runtime_error(why);}
struct Picture {
    ComPtr<ID3D11ShaderResourceView> read;
    ComPtr<ID3D11UnorderedAccessView> write;
};
ComPtr<ID3D11Texture2D> image(ID3D11View* view) {
    ComPtr<ID3D11Resource> r;
    ComPtr<ID3D11Texture2D> t;
    view->GetResource(&r);
    require(SUCCEEDED(r.As(&t)),"wrong picture");
    return t;
}
// Synthetic inputs only. The host itself never reads a pixel back.
void check(ID3D11Device* d,ID3D11DeviceContext* c,ID3D11Texture2D* t,UINT bits) {
    D3D11_TEXTURE2D_DESC desc{};
    t->GetDesc(&desc);
    desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    ComPtr<ID3D11Texture2D> staging;
    require(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&staging)),"make readback");
    c->CopyResource(staging.Get(),t);
    D3D11_MAPPED_SUBRESOURCE m{};
    require(SUCCEEDED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"readback");
    bool matches=true;
    for(UINT y=0;y<desc.Height;++y) {
        auto* row=reinterpret_cast<const UINT*>(static_cast<const BYTE*>(m.pData)+y*m.RowPitch);
        for(UINT x=0;x<desc.Width;++x)if(row[x]!=bits)matches=false;
    }
    c->Unmap(staging.Get(),0);
    require(matches,"an old picture was overwritten or a new one was only partly filled");
}
void exercise(ID3D11Device* d,ID3D11DeviceContext* c) {
    Pool pool;
    auto request=[&](Picture& p,unsigned type=Pool::World,UINT w=width,UINT h=height) {
        return pool.acquire(c,d,w,h,type,p.read,p.write);
    };
    auto fill=[&](Picture& p,UINT k) {
        const float rgba[]{float(k&1),float((k>>1)&1),float((k>>2)&1),1};
        c->ClearUnorderedAccessViewFloat(p.write.Get(),rgba);
        check(d,c,image(p.read.Get()).Get(),0xff000000u|((k&1)?0xff:0u)|
              ((k&2)?0xff00:0u)|((k&4)?0xff0000:0u));
    };
    Picture extra;
    require(!request(extra) && !shadeStats.requests,"armed without a marker");
    shadeStats.enabled=true;
    require(!request(extra,Pool::World,8192,8192),"ignored memory limit");
    require(!request(extra,3) && !extra.read && !extra.write,"invalid kind mutated outputs");
    ComPtr<ID3D11DeviceContext> deferred;
    if(SUCCEEDED(d->CreateDeferredContext(0,&deferred)))
        require(!pool.acquire(deferred.Get(),d,width,height,Pool::World,extra.read,extra.write),"deferred queue");
    ComPtr<ID3D11Predicate> predicate;
    const D3D11_QUERY_DESC desc{D3D11_QUERY_OCCLUSION_PREDICATE,0};
    if(SUCCEEDED(d->CreatePredicate(&desc,&predicate))) {
        c->Begin(predicate.Get());c->End(predicate.Get());
        c->SetPredication(predicate.Get(),TRUE);
        require(!request(extra),"predicated output");
        c->SetPredication(nullptr,FALSE);
    }
    Picture current[8];
    for(UINT i=0;i<8;++i) {
        require(request(current[i]),"world issuance");
        fill(current[i],i);
    }
    require(!request(extra),"evicted a held world");

    // Four different consumers own the first four pictures. The renderer
    // keeps the canonical world, history can hold the decoded alias, and
    // a still-borrowed texture must not count as a free place either.
    auto delayed=current[0].read;
    auto pending=current[1].write;
    auto raw=image(current[2].read.Get());
    auto source=image(current[3].read.Get());
    D3D11_SHADER_RESOURCE_VIEW_DESC sr{};
    sr.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    sr.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;sr.Texture2D.MipLevels=1;
    ComPtr<ID3D11ShaderResourceView> alias;
    require(SUCCEEDED(d->CreateShaderResourceView(source.Get(),&sr,&alias)),"decoded alias");
    pool.alias(source.Get(),alias.Get());source.Reset();
    for(UINT i=0;i<4;++i)current[i]={};
    c->Flush();
    require(!request(extra),"borrowed storage reused");
    for(UINT i=0;i<4;++i) {
        if(i==0)delayed.Reset();
        if(i==1)pending.Reset();
        if(i==2)raw.Reset();
        if(i==3)alias.Reset();
        c->Flush();
        const auto hits=shadeStats.hits.load();
        require(request(current[i]) && shadeStats.hits==hits+1,"released world not reused");
        fill(current[i],7-i);
        if(raw)check(d,c,raw.Get(),0xff00ff00);
        if(alias)check(d,c,image(alias.Get()).Get(),0xff00ffff);
        require(!request(extra),"stale ticket or lost alias");
    }

    // The two effect banks are separate from each other and from history.
    for(unsigned type:{Pool::Layer,Pool::Depth}) {
        Picture a,b;
        require(request(a,type) && request(b,type) && !request(extra,type),"effect bank size");
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        a.read->GetDesc(&view);
        require(view.Format==(type==Pool::Depth?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM),
                "wrong effect format");
        a={};c->Flush();
        const auto hits=shadeStats.hits.load();
        require(request(a,type) && shadeStats.hits==hits+1,"effect reuse");
        const float ones[]{1,1,1,1};
        c->ClearUnorderedAccessViewFloat(a.write.Get(),ones);
        check(d,c,image(a.read.Get()).Get(),type==Pool::Depth?0x3f800000u:0xffffffffu);
    }
    require(request(extra,Pool::World,width+1,height+1),"resize");
    fill(extra,2);
    pool={};
    check(d,c,image(current[0].read.Get()).Get(),0xffffffffu);
    check(d,c,image(current[4].read.Get()).Get(),0xffff0000u);
    require(shadeStats.requests==shadeStats.hits+shadeStats.made+shadeStats.fallback &&
            shadeStats.bytes==6ull*width*height*4,"incoherent counters");
    std::printf("Private storage: %llu hits, %llu new, %llu skipped held slots, %llu bytes reused.\n",
        shadeStats.hits.load(),shadeStats.made.load(),shadeStats.busy.load(),shadeStats.bytes.load());
    require(SUCCEEDED(d->GetDeviceRemovedReason()),"device removed");
}
}
int main(int argc,char** argv) try {
    const bool warp=vr::test::software(argc,argv);
    ComPtr<ID3D11Device> d;
    ComPtr<ID3D11DeviceContext> c;
    if(!vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&d,&c) ||
       (!warp && !vr::test::hardware(d.Get())))return 77;
    exercise(d.Get(),c.Get());
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"ShadePool: %s\n",e.what());
    return 1;
}
