// WARP only. Validate the bytes actually copied from each draw and the
// current D3D11.1 range, even when the buffer object's address is unchanged.
#define GW2VR_TEST_COPY_TIME
#ifndef GW2VR_TEST_CB_FACTS
#define GW2VR_TEST_CB_FACTS
#endif
#include "MaterialCapture.h"
#include "TestDevice.h"
#include "AuditName.h"
#include <algorithm>
#include <cstdio>
#include <stdexcept>

namespace vr {
struct ConstantFactsFixture {
    static void stale(ConstantFacts& facts) {
        facts.cell_[0].desc.ByteWidth=65536; // exercise fail-closed verification
    }
};
}
namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;

void expect(bool test,const char* reason) {if(!test)throw std::runtime_error(reason);}
void fixture(bool duplicate) {
    const auto output=audit::AuditName::table("root/","copytime",3);
    const auto switchName=audit::AuditName::control("root/","pacepick",3);
    expect(output && switchName && !std::strcmp(output.path(),"root/copytime-03.tsv") &&
           !std::strcmp(switchName.path(),"root/pacepick-03"),"control overwrote timeline path");
    char tooLong[270];std::memset(tooLong,'x',269);tooLong[269]=0;
    expect(!audit::AuditName::table(tooLong,"pace",3) && !audit::AuditName::control("","pace",2) &&
           !audit::AuditName::table("root/","pace",0),"unscoped or truncated audit path");
    {
        audit::HudResult result;
        expect(!result.get(1,55),"invented HUD result");
        result.put(1,55,1|8|16);
        expect(result.get(1,55)==25 && !result.get(2,55) && !result.get(1,54),
               "HUD result escaped its original run or picture");
        result.put(2,55,2);
        expect(!result.get(1,55) && result.get(2,55)==2,"late layout crossed take boundary");
        result.put(2,55+12288,3);
        expect(!result.get(2,55) && result.get(2,55+12288)==3,"HUD ring alias");
    }
    audit::PictureDelay delay;
    {
        audit::DisplayRelease slot;
        audit::CopyFrame f;
        double t=20.;
        unsigned clocks{},calls{};
        const auto draw=[&]{
            slot.admit(f,[&]{++clocks;return t;},[&]{++calls;t+=.0625;});
        };
        draw();expect(!clocks && !calls,"inactive draw read the clock");
        slot.signal(19.5);draw();draw();
        expect(calls==1 && clocks==2 && f.offers==1 && f.released==1 && f.lateUs==500 && f.flushUs==62,
               "release window must admit only one flush");
        slot.signal(t-1.501);draw();slot.signal(t+.125);draw();
        slot.signal(t);slot.signal(0.);draw();
        expect(calls==1 && f.offers==3 && f.released==1,"stale, future or cancelled flush");
        slot.signal(t-10);slot.signal(t-1.5);draw();
        expect(calls==2 && f.released==2,"last slot must replace earlier missed slots");
    }
    double clock=3.;
    unsigned slept=0,polled=0;
    const auto time=[&]{return clock;};
    const auto rest=[&](unsigned ms){clock+=ms;slept+=ms;};
    const auto busy=[] {return true;};
    expect(!delay.offer(5,time,rest,[]{return false;}) && !delay.offer(6,time,rest,busy) &&
           !delay.offer(0,time,rest,busy) && !slept,"offered a delay on available input or outside budget");
    expect(delay.offer(5,time,rest,[&]{return clock<5.;})==2 && slept==2,
           "did not stop on the first available lane");
    expect(delay.offer(5,time,[&](unsigned){clock+=6.;},busy)==1,"continued past oversleep");
    expect(delay.offer(3,time,[](unsigned){},busy)==3,"stalled timer loop");
    expect(!delay.offer(5,[]{return NAN;},rest,busy),"invalid clock permitted a delay");
    clock=3.;slept=0;
    delay.service(0,time,rest,[&]{++polled;});
    expect(!slept && !polled,"zero budget ran work");
    delay.service(5,time,rest,[&]{++polled;clock+=2.;});
    expect(slept==2 && polled==2 && clock==9.,"pickup time did not consume idle budget");
    delay.service(3,time,[&](unsigned){++slept;clock+=4.;},[&]{++polled;});
    expect(slept==3 && polled==2,"expired budget still started work");
    delay.service(4,time,[&](unsigned){++slept;},[&]{++polled;});
    expect(slept==7 && polled==6,"stalled clock spun indefinitely");
    expect(!delay.wait(4,28,100.) && delay.wait(4,28,118.)==10 &&
           !delay.wait(4,30,121.) && delay.wait(4,30,149.7)==1 &&
           !delay.wait(4,30,155.) && !delay.wait(4,30,NAN) && !delay.wait(4,30,158.),
           "short pacing leaked or delayed a slow frame");
    expect(!delay.wait(4,1,180.) && !delay.wait(4,1,180.2) && !delay.wait(4,29,190.) &&
           !delay.wait(4,29,193.),"flush-only control or unknown period throttled the game");
    expect(!delay.wait(5,22,200.) && delay.wait(5,22,215.)==7 &&
           !delay.wait(5,22,240.) && !delay.wait(5,0,250.) && !delay.wait(5,22,260.),
           "22 ms diagnostic accrued debt or leaked across a control");
    expect(!delay.wait(1,53,1000.) && delay.wait(1,53,1020.)==33 &&
           !delay.wait(1,53,1054.),"bad frame spacing");
    expect(!delay.wait(2,53,1010.) && !delay.wait(2,81,1025.) &&
           delay.wait(2,81,1036.5)==69 && !delay.wait(2,81,1024.) &&
           !delay.wait(2,1000,1027.) && !delay.wait(2,1000,1040.) &&
           !delay.wait(0,53,1041.) && !delay.wait(0,53,1042.),"bad clock, run or setting carried over");
    constexpr auto hz60=audit::PictureDelay::captureRate;
    expect(!delay.wait(1,hz60,2000.) && delay.wait(1,hz60,2011.)==4. &&
           std::abs(delay.wait(1,hz60,2013.)-(1000./60.-13.))<.00001 &&
           !delay.wait(1,hz60,2017.),"60 Hz budget, precision or upper bound changed");
    delay.last=2022.;
    expect(!delay.wait(1,hz60,2039.) && !delay.wait(2,hz60,2040.) &&
           !delay.wait(2,hz60,2039.) && !delay.wait(2,hz60,NAN) &&
           !delay.wait(2,hz60,2040.),"60 Hz trial accrued pacing debt");
    audit::copyFrame={};
    audit::copyFrame.twice=duplicate;
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11DeviceContext1> one;
    expect(test::create(true,nullptr,0,&gpu,&ctx) && SUCCEEDED(ctx.As(&one)),"WARP context");
    D3D11_FEATURE_DATA_D3D11_OPTIONS options{};
    expect(SUCCEEDED(gpu->CheckFeatureSupport(D3D11_FEATURE_D3D11_OPTIONS,&options,sizeof options)) &&
           options.ConstantBufferOffsetting,"D3D11.1 range bindings");
    auto material=std::make_unique<MaterialCapture>();
    const char source[]=R"(
        cbuffer A:register(b0) {float4 tint;}
        cbuffer B:register(b2) {float4 offset;}
        Texture2D<float4> image:register(t0);
        float4 main(float2 uv:TEXCOORD0):SV_Target {
            return image.Load(int3(uv,0))*tint+offset;
        }
    )";
    ComPtr<ID3DBlob> code;
    ComPtr<ID3D11PixelShader> ps;
    expect(SUCCEEDED(D3DCompile(source,sizeof(source)-1,"fixture",nullptr,nullptr,"main","ps_5_0",0,0,&code,nullptr)) &&
           SUCCEEDED(gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&ps)),
           "two-slot shader");
    material->program(ps.Get(),code->GetBufferPointer(),code->GetBufferSize());
    ctx->PSSetShader(ps.Get(),nullptr,0);
    D3D11_TEXTURE2D_DESC desc{};
    desc.Width=desc.Height=16;desc.MipLevels=2;desc.ArraySize=desc.SampleDesc.Count=1;
    desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM;desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11ShaderResourceView> view;
    expect(SUCCEEDED(gpu->CreateTexture2D(&desc,nullptr,&image)) &&
           SUCCEEDED(gpu->CreateShaderResourceView(image.Get(),nullptr,&view)),"pixel input");
    ctx->PSSetShaderResources(0,1,view.GetAddressOf());

    auto make=[&](UINT size) {
        D3D11_BUFFER_DESC d{};
        d.ByteWidth=size;d.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
        d.Usage=D3D11_USAGE_DYNAMIC;d.CPUAccessFlags=D3D11_CPU_ACCESS_WRITE;
        ComPtr<ID3D11Buffer> b;
        expect(SUCCEEDED(gpu->CreateBuffer(&d,nullptr,&b)),"dynamic buffer");
        return b;
    };
    auto overwrite=[&](ID3D11Buffer* b,int value) {
        D3D11_BUFFER_DESC d{};b->GetDesc(&d);
        D3D11_MAPPED_SUBRESOURCE mapped{};
        expect(SUCCEEDED(ctx->Map(b,0,D3D11_MAP_WRITE_DISCARD,0,&mapped)),"discard");
        std::memset(mapped.pData,value,d.ByteWidth);
        ctx->Unmap(b,0);
    };
    auto contents=[&](const ConstantReadback::Range& r,UINT n,uint8_t value) {
        D3D11_MAPPED_SUBRESOURCE mapped{};
        expect(r.page && r.bytes==n && !(r.offset%256) &&
               SUCCEEDED(ctx->Map(r.page,0,D3D11_MAP_READ,0,&mapped)),"staged range");
        const auto* data=static_cast<const uint8_t*>(mapped.pData)+r.offset;
        const bool good=std::all_of(data,data+n,[&](uint8_t x){return x==value;});
        ctx->Unmap(r.page,0);
        expect(good,"wrong constant bytes");
    };
    auto a=make(1024),b=make(2048);
    overwrite(a.Get(),0x11);overwrite(b.Get(),0x66);
    auto alias=[&] {
        ctx->PSSetConstantBuffers(0,1,a.GetAddressOf());
        ctx->PSSetConstantBuffers(2,1,a.GetAddressOf());
    };
    alias();
    ConstantReadback pages;
    auto collect=[&] {
        MaterialCapture::Pending pending;
        material->sample(ctx.Get(),pending,false,false,nullptr,&pages);
        return pending;
    };
    auto draw=[&] {
        auto owners=pages.facts.borrow(ctx.Get(),one,gpu);
        return collect();
    };
    cbFacts.arm(false);
    auto baseline=draw();
    expect(baseline.data && !cbFacts.pilot.draws && !cbFacts.control.draws,"unarmed path");
    cbFacts.arm(false,false,true);
    auto earlier=draw();
    overwrite(a.Get(),0x22);
    auto newer=draw();
    expect(earlier.data && newer.data && earlier.ranges[0].offset!=earlier.ranges[2].offset &&
           cbFacts.hits==2 && cbFacts.descriptors==4 && cbFacts.checked==6 && !cbFacts.wrong,
           "verified descriptor hits");
    contents(earlier.ranges[0],1024,0x11);contents(earlier.ranges[2],1024,0x11);
    contents(newer.ranges[0],1024,0x22);contents(newer.ranges[2],1024,0x22);
    const auto& frame=audit::copyFrame;
    expect(frame.copies==6 && frame.bytes==6144 && frame.pages==unsigned(duplicate) &&
           frame.duplicates==unsigned(duplicate)*6,"extra copy or wrong accounting");
    const auto tries=cbFacts.pilot.draws.load();
    expect(collect().data!=nullptr,"no owner fallback");
    {
        ComPtr<ID3D11DeviceContext1> none;
        auto owners=pages.facts.borrow(ctx.Get(),none,gpu);
        expect(collect().data!=nullptr,"missing context1 fallback");
    }
    expect(cbFacts.pilot.draws==tries,"stale invocation");

    cbFacts.arm(true);
    UINT first=16,count=16;
    one->PSSetConstantBuffers1(0,1,a.GetAddressOf(),&first,&count);
    expect(!draw().data,"accepted a nonzero start");
    first=0;
    one->PSSetConstantBuffers1(0,1,a.GetAddressOf(),&first,&count);
    expect(!draw().data,"accepted a short range");
    count=64;
    one->PSSetConstantBuffers1(0,1,a.GetAddressOf(),&first,&count);
    ctx->PSSetConstantBuffers(2,1,b.GetAddressOf());
    auto wider=draw();
    expect(wider.data!=nullptr,"failed full range");
    contents(wider.ranges[0],1024,0x22);contents(wider.ranges[2],2048,0x66);
    ID3D11Buffer* missing=nullptr;
    ctx->PSSetConstantBuffers(2,1,&missing);
    expect(!draw().data,"accepted a missing second buffer");
    alias();
    cbFacts.arm(false,true);
    const auto prior=cbFacts.pilot.draws.load();
    for(unsigned i=0;i<512;++i)expect(draw().data!=nullptr,"split changed acceptance");
    expect(cbFacts.control.draws>160 && cbFacts.pilot.draws>prior+160 &&
           cbFacts.pilot.draws+cbFacts.control.draws==prior+512 && !cbFacts.wrong && pages.count()>1,
           "split arms or page rollover");
    const auto latest=draw();
    contents(latest.ranges[2],1024,0x22);
    auto refs=[](ID3D11Buffer* p){p->AddRef();return p->Release();};
    const auto pinned=refs(a.Get());
    pages.reset();
    expect(refs(a.Get())+2==pinned,"descriptor pins outlived the page");
    cbFacts.arm(false,false,true);
    const auto hits=cbFacts.hits.load();
    expect(draw().data && cbFacts.hits==hits,"stale cache after reset");
    ConstantFactsFixture::stale(pages.facts);
    auto actual=draw();
    expect(actual.data && cbFacts.wrong==1 && !cbFacts.mode,"stale descriptor did not fail closed");
    contents(actual.ranges[0],1024,0x22);
    expect(frame.duplicates==(duplicate?frame.copies:0) && (duplicate?frame.pages>=2:!frame.pages),
           "copy trial skipped a page or retained the previous arm");
    pages.clear();ctx->ClearState();
    expect(SUCCEEDED(gpu->GetDeviceRemovedReason()),"WARP device lost");
}
} // namespace

int main(int argc,char** argv) try {
    const bool duplicate=argc==2 && !std::strcmp(argv[1],"--double");
    expect(argc==1 || duplicate,"invalid test arguments");
    fixture(duplicate);
    std::puts("Constant binding checks passed, including alias, discard, ranges, lifetime and rejection.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"ConstantFactsTests: %s\n",e.what());
    return 1;
}
