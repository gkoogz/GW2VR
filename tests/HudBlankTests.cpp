// Compile the same cs entry twice, as in BakeHud. No HWND, game, XR runtime
// or captured textures. Both arms carry their own complete proof history.
#include "TestDevice.h"
#include <d3dcompiler.h>
#include <algorithm>
#include <array>
#include <iterator>
#include <numeric>
#include <cstdint>
#include <filesystem>
#include <vector>

namespace {
using Microsoft::WRL::ComPtr;
using Texture=ComPtr<ID3D11Texture2D>;
using Program=ComPtr<ID3D11ComputeShader>;
using Device=ID3D11Device;
using Context=ID3D11DeviceContext;
void check(bool ok,const char* what) {if(!ok)throw std::runtime_error(what);}
Program compile(Device* d,const std::filesystem::path& path,bool trial,bool witness=false) {
    const D3D_SHADER_MACRO defs[]={{"GW2VR_TEST_HUD_BLANK","1"},
        {witness?"GW2VR_VERIFY_HUD_BRANCH":nullptr,witness?"1":nullptr},{nullptr,nullptr}};
    ComPtr<ID3DBlob> code,error;
    const UINT flags=D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3;
    const auto hr=D3DCompileFromFile(path.c_str(),trial?defs:nullptr,nullptr,"cs","cs_5_0",flags,0,&code,&error);
    if(error)std::fwrite(error->GetBufferPointer(),1,error->GetBufferSize(),stderr);
    check(SUCCEEDED(hr),"HudExtract compile");
    Program out;
    check(SUCCEEDED(d->CreateComputeShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&out)),"create cs");
    return out;
}
struct Image {
    Texture tex;
    ComPtr<ID3D11ShaderResourceView> srv;
    ComPtr<ID3D11UnorderedAccessView> uav;
    void make(Device* d,UINT w,UINT h,DXGI_FORMAT format,UINT bind) {
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=w;desc.Height=h;desc.Format=format;desc.BindFlags=bind;
        desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        check(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&tex)),"texture");
        if(bind&D3D11_BIND_SHADER_RESOURCE)check(SUCCEEDED(d->CreateShaderResourceView(tex.Get(),nullptr,&srv)),"srv");
        if(bind&D3D11_BIND_UNORDERED_ACCESS)check(SUCCEEDED(d->CreateUnorderedAccessView(tex.Get(),nullptr,&uav)),"uav");
    }
};
struct Read {
    Context* ctx;
    Texture stage;
    D3D11_MAPPED_SUBRESOURCE map{};
    Read(Device* d,Context* c,const Image& image):ctx(c) {
        D3D11_TEXTURE2D_DESC desc{};image.tex->GetDesc(&desc);
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(SUCCEEDED(d->CreateTexture2D(&desc,nullptr,&stage)),"readback");
        ctx->CopyResource(stage.Get(),image.tex.Get());
        check(SUCCEEDED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&map)) && map.pData,"map");
    }
    const uint8_t* row(UINT y) const {
        return static_cast<const uint8_t*>(map.pData)+size_t(y)*map.RowPitch;
    }
    ~Read() {ctx->Unmap(stage.Get(),0);}
};
enum Bits : UINT {same=1,mask=2,panels=4,names=8,resume=16,compass=32,full=64,stats=128,letters=256<<8};
enum Scene {empty,art,threshold,fade,windowOnly,onePixel,oneName,oneWindow};
struct Frame {UINT flags;Scene scene;};
struct Params {UINT w,h;float range;UINT flags;};


// Batch all timestamps before reading any. The outer interval includes the
// ordinary sheet clear and bindings; the inner interval is just Dispatch.
// No source uploads, parity copies or staging maps are measured.
struct Stamps {
    ComPtr<ID3D11Query> clear,begin,end;
};
template<class Draw> void measure(Device* d,Context* c,const char* label,Draw draw) {
    auto query=[&](D3D11_QUERY type) {
        const D3D11_QUERY_DESC desc{type,0};
        ComPtr<ID3D11Query> q;
        check(SUCCEEDED(d->CreateQuery(&desc,&q)),"GPU timer");
        return q;
    };
    constexpr UINT arms[]{0,1,1,0,1,0,0,1};
    constexpr UINT count=48;
    auto disjoint=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
    Stamps stamps[count];
    for(auto& s:stamps) {
        s.clear=query(D3D11_QUERY_TIMESTAMP);
        s.begin=query(D3D11_QUERY_TIMESTAMP);
        s.end=query(D3D11_QUERY_TIMESTAMP);
    }
    for(UINT i=0;i<4;++i)draw(arms[i],nullptr);
    c->Begin(disjoint.Get());
    // Two draws per block, alternating ABBA and BAAB.
    for(UINT i=0;i<count;++i)draw(arms[(i/2)%8],&stamps[i]);
    c->End(disjoint.Get());
    c->Flush();
    const auto deadline=GetTickCount64()+30000;
    auto read=[&](ID3D11Query* q,auto& value) {
        HRESULT hr;
        while((hr=c->GetData(q,&value,sizeof(value),D3D11_ASYNC_GETDATA_DONOTFLUSH))==S_FALSE) {
            check(GetTickCount64()<deadline,"GPU query timeout");
            Sleep(1);
        }
        check(hr==S_OK,"GPU query result");
    };
    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
    read(disjoint.Get(),clock);
    check(!clock.Disjoint && clock.Frequency,"disjoint timestamps");
    std::vector<double> dispatch[2],overall[2];
    const double us=1e6/double(clock.Frequency);
    for(UINT i=0;i<count;++i) {
        const auto& s=stamps[i];
        UINT64 a{},b{},end{};
        read(s.clear.Get(),a);read(s.begin.Get(),b);read(s.end.Get(),end);
        check(a<=b && b<=end,"nonmonotonic timestamps");
        const UINT arm=arms[(i/2)%8];
        dispatch[arm].push_back(double(end-b)*us);
        overall[arm].push_back(double(end-a)*us);
    }
    for(UINT arm=0;arm<2;++arm) {
        auto report=[&](const char* part,std::vector<double>& values) {
            std::sort(values.begin(),values.end());
            const auto n=values.size();
            const double mean=std::accumulate(values.begin(),values.end(),0.)/double(n);
            std::printf("GPU us 2560x1440 %-16s %-8s %-22s n=%zu mean=%.2f median=%.2f p95=%.2f\n",
                label,arm?"blank":"stock",part,n,mean,(values[n/2-1]+values[n/2])/2,values[(95*n-1)/100]);
        };
        report("dispatch",dispatch[arm]);
        report("clear+bind+dispatch",overall[arm]);
    }
}

void series(Device* d,Context* c,const Program (&program)[2],UINT w,UINT h,bool scaled,bool timing=false,
            ID3D11ComputeShader* witness=nullptr,bool bgra=false) {
    const UINT sw=scaled?w*3/4:w,sh=scaled?h*3/4:h;
    const UINT gw=(w+3)/4,gh=(h+3)/4;
    const UINT normal=(scaled?0u:UINT(same))|mask|panels|names|resume|full|stats;
    std::vector<Frame> frames{{normal,empty},{normal,art},{normal,art},{normal,threshold},
        {normal|compass|letters,empty},{normal|compass|letters,art},{normal&~resume,art},
        {normal&~full,windowOnly},{normal&~full,art},{normal,fade},{normal,empty},
        {normal&same,empty},{normal&same,art}};
    if(witness) {
        if(w*h>1024*1024) {
            // Keep a continuous history through a HUD change and a clear.
            frames={{normal,empty},{normal|letters|compass,art},{normal,oneName},
                    {normal,oneWindow},{normal,empty}};
        } else {
            frames.insert(frames.end(),{{normal,oneName},{normal&~resume,oneName},
                {normal,onePixel},{normal,oneWindow},{normal&~panels,onePixel},
                {normal&~full,oneWindow},{normal&~mask,oneName},{normal,empty}});
        }
    }
    std::array<Image,10> sources;
    std::array<std::vector<UINT>,10> pixels;
    for(UINT i=0;i<sources.size();++i) {
        const bool world=i==0 || i==2 || i==3;
        const UINT width=world?sw:w,height=world?sh:h;
        const auto format=bgra && i!=3 && i!=9?DXGI_FORMAT_B8G8R8A8_UNORM:DXGI_FORMAT_R8G8B8A8_UNORM;
        sources[i].make(d,width,height,i==2?DXGI_FORMAT_R32_FLOAT:format,D3D11_BIND_SHADER_RESOURCE);
        pixels[i].resize(size_t(width)*height);
    }
    struct Outputs {Image ink,grid,proof[2];} out[2];
    const float seed[4]{1,2,3,4},clear[4]{};
    for(auto& a:out) {
        a.ink.make(d,w,3*h+256,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_UNORDERED_ACCESS);
        a.grid.make(d,gw,2*gh,DXGI_FORMAT_R32_UINT,D3D11_BIND_UNORDERED_ACCESS);
        for(auto& p:a.proof) {
            p.make(d,3*gw,gh,DXGI_FORMAT_R16G16B16A16_FLOAT,D3D11_BIND_UNORDERED_ACCESS|D3D11_BIND_SHADER_RESOURCE);
            c->ClearUnorderedAccessViewFloat(p.uav.Get(),seed);
        }
    }
    ComPtr<ID3D11Buffer> params,dial;
    D3D11_BUFFER_DESC cb{};
    cb.BindFlags=D3D11_BIND_CONSTANT_BUFFER;cb.ByteWidth=sizeof(Params);
    check(SUCCEEDED(d->CreateBuffer(&cb,nullptr,&params)),"params");
    // A valid lower right minimap, including its unchanged dark interior.
    float transform[15][4]{};
    transform[0][0]=2.f/w;transform[1][1]=2.f/h;
    transform[0][3]=1-160.f/w;transform[1][3]=-1;
    transform[3][3]=1;transform[4][0]=80;transform[5][1]=72;
    cb.ByteWidth=sizeof(transform);
    check(SUCCEEDED(d->CreateBuffer(&cb,nullptr,&dial)),"compass");
    c->UpdateSubresource(dial.Get(),0,nullptr,transform,0,0);
    D3D11_SAMPLER_DESC sampler{};
    sampler.Filter=D3D11_FILTER_MIN_MAG_LINEAR_MIP_POINT;
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.MaxAnisotropy=1;sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
    ComPtr<ID3D11SamplerState> linear;
    check(SUCCEEDED(d->CreateSamplerState(&sampler,&linear)),"linear");
    c->CSSetSamplers(0,1,linear.GetAddressOf());
    unsigned long long compared=0,skipped=0,observed=0;
    for(UINT step=0;step<std::size(frames);++step) {
        const auto [flags,scene]=frames[step];
        const UINT write=step&1;
        const Params k{w,h,4096.f,flags};
        c->UpdateSubresource(params.Get(),0,nullptr,&k,0,0);
        ID3D11Buffer* constants[]{params.Get(),(flags&compass)?dial.Get():nullptr};
        c->CSSetConstantBuffers(0,2,constants);
        for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x) {
            const UINT at=y*w+x,random=(at+step*747796405u)*2654435761u;
            const bool adversarial=scene==onePixel || scene==oneName || scene==oneWindow;
            const UINT bg=scene==empty || scene==threshold || scaled || adversarial?0xff606060u:0xff000000u|(random&0xffffff);
            if(x<sw && y<sh) {
                const UINT z=y*sw+x;
                pixels[0][z]=bg;
                const float depth=scene==empty?.5f:float(random%1024)/1023;
                std::memcpy(&pixels[2][z],&depth,sizeof(depth));
                pixels[3][z]=scene==empty || (random&7)==0?5u<<24:0;
            }
            // Names alone produce no measured change relative to beneath().
            // A resumed name can also cross paint inserted between the runs.
            const bool first=scene==art && x%93<13 && y%49<4;
            const bool second=scene==art && x%89<19 && y%47<5;
            const UINT printed=first?bg^0xffffff:bg;
            const UINT prior=second && (x&1)?0xff33cc77:printed;
            const UINT next=second?prior^0xfe8e35:prior;
            pixels[5][at]=bg;pixels[6][at]=printed;pixels[7][at]=prior;pixels[8][at]=next;
            pixels[9][at]=x%5==0 && y%7==0?0x80406020:0;
            UINT fixed=(flags&resume)?next:(flags&names)?printed:bg;
            if(scene==art && ((x<65 && y>60 && y<77) || (x==w-1 && y==h-1) ||
                (y>h*7/8 && x>w/4 && x<3*w/4) || (x>w*7/8 && y<h/3)))fixed=0xff1212cau;
            if(scene==threshold)fixed+=((x/4)%6)*0x10101;
            if(scene==fade)fixed=0xff000000|((bg&0xfefefe)>>1);
            UINT after=fixed;
            if(scene==art && x>60 && x<111 && y>57 && y<73)after=0xff80cc30;
            if(scene==threshold)after+=((y/4)%4)*0x10101;
            if(scene==windowOnly){
                if(y<20)fixed^=0xffffff;
                // First partial tile. Changes above the cut, below it, then both.
                const UINT start=h-(h+2)/3;
                if(y/4==start/4 && x<12){
                    fixed=0xff202020u;
                    const bool change=x<4 ? y<start:x<8 ? y>=start:true;
                    after=change?0xffbfbfbfu:fixed;
                }
            }
            // Each possible address in a 4x4, each RGB channel, and the
            // last real pixel of an incomplete edge cell. A name or a
            // late control may exactly match the final composited color.
            const UINT tile=(x/4)+(y/4)*gw;
            if(adversarial && (((x&3)+4*(y&3))==tile%16 || (x==w-1 && y==h-1))) {
                const UINT delta=((tile/16)%7)<<(8*((tile/112)%3));
                if(scene==onePixel)fixed=after=bg+delta;
                if(scene==oneWindow)after=bg+delta;
                if(scene==oneName) {
                    fixed=after=bg+delta;
                    if((flags&resume) && (tile&16))pixels[8][at]=after;
                    else pixels[6][at]=after;
                }
            }
            pixels[1][at]=after;pixels[4][at]=fixed;
        }
        const UINT required[]{0,0,0,mask,panels,names,names,resume,resume,letters};
        ID3D11ShaderResourceView* inputs[11]{};
        for(UINT i=0;i<sources.size();++i) {
            if(required[i] && !(flags&required[i]))continue;
            const UINT width=i==0 || i==2 || i==3?sw:w;
            c->UpdateSubresource(sources[i].tex.Get(),0,nullptr,pixels[i].data(),4*width,0);
            inputs[i]=sources[i].srv.Get();
        }
        const auto draw=[&](UINT arm,const Stamps* stamps,ID3D11ComputeShader* probe=nullptr) {
            auto& a=out[arm];
            const UINT sentinel[4]{0x12345678};
            if(!stamps)c->ClearUnorderedAccessViewUint(a.grid.uav.Get(),sentinel);
            if(stamps)c->End(stamps->clear.Get());
            c->ClearUnorderedAccessViewFloat(a.ink.uav.Get(),clear);
            inputs[10]=step?a.proof[1-write].srv.Get():nullptr;
            ID3D11UnorderedAccessView* dest[]{a.ink.uav.Get(),a.grid.uav.Get(),a.proof[write].uav.Get()};
            c->CSSetShader(probe?probe:program[arm].Get(),nullptr,0);
            c->CSSetShaderResources(0,11,inputs);
            c->CSSetUnorderedAccessViews(0,3,dest,nullptr);
            if(stamps)c->End(stamps->begin.Get());
            c->Dispatch((w+63)/64,(h+63)/64,1);
            if(stamps)c->End(stamps->end.Get());
            ID3D11ShaderResourceView* emptyInputs[11]{};
            ID3D11UnorderedAccessView* emptyOutputs[3]{};
            c->CSSetShaderResources(0,11,emptyInputs);
            c->CSSetUnorderedAccessViews(0,3,emptyOutputs,nullptr);
        };
        draw(0,nullptr);draw(1,nullptr);
        const auto compare=[&](const char* pass,const Image& a,const Image& b,UINT bytes) {
            D3D11_TEXTURE2D_DESC desc{};a.tex->GetDesc(&desc);
            Read left(d,c,a),right(d,c,b);
            for(UINT y=0;y<desc.Height;++y) {
                const auto* p=left.row(y);
                const auto* q=right.row(y);
                if(std::memcmp(p,q,desc.Width*bytes)) {
                    UINT x=0;while(x<desc.Width*bytes && p[x]==q[x])++x;
                    std::fprintf(stderr,"%ux%u step %u %s texel %u,%u byte %u, %u vs %u\n",
                        w,h,step,pass,x/bytes,y,x%bytes,unsigned(p[x]),unsigned(q[x]));
                    throw std::runtime_error("pixel mismatch");
                }
                compared+=desc.Width*bytes;
            }
            if(scene==windowOnly && !(flags&full) && a.tex==out[0].grid.tex) {
                const UINT start=h-(h+2)/3,row=start/4,kept=4*(4-start%4);
                for(UINT i=0;i<3;++i){
                    UINT cell=0,meta=0;
                    std::memcpy(&cell,left.row(row)+4*i,4);
                    std::memcpy(&meta,left.row(row+gh)+4*i,4);
                    check(((meta>>21)&31u)==(i?kept:0u),"Window votes above the short strip");
                    check(bool(cell&(1u<<30))==(i>0 || start%4!=0),"Short strip changed game ownership");
                }
            }
            // Empty artwork must still report the actual actor and depth.
            if(!step && a.tex==out[0].grid.tex) {
                UINT cell=0;std::memcpy(&cell,left.row(0),4);
                check(cell==(0x20000000u|0x6800u),"blank depth or actor");
                std::memcpy(&cell,left.row(gh),4);check(!cell,"blank metadata");
            }
        };
        compare("ink",out[0].ink,out[1].ink,4);
        compare("grid",out[0].grid,out[1].grid,4);
        compare("history",out[0].proof[write],out[1].proof[write],8);
        if(witness) {
            // The witness never supplies input to a later comparison.
            // It reads the same old proof and writes only to the spare arm.
            draw(1,nullptr,witness);
            Read result(d,c,out[1].grid);
            size_t hits=0;
            for(UINT y=0;y<gh;++y)for(UINT x=0;x<gw;++x) {
                UINT cell=0;std::memcpy(&cell,result.row(y)+x*4,4);
                hits+=cell==0xffffffffu;
            }
            if(!(flags&full) && (flags&panels))check(hits==0,"shortcut on a short window strip");
            if(scene==empty && !(flags&compass) && !(flags&letters))
                check(hits==size_t(gw)*gh,"empty cell coverage");
            if(scene==oneName || scene==oneWindow || scene==onePixel)
                check(hits<size_t(gw)*gh,"all changed cells disappeared");
            skipped+=hits;
            observed+=size_t(gw)*gh;
            // The instrumented shader must not influence next frame's proof.
            draw(1,nullptr);
        }
        // Reuse these exact inputs and the same read-only proof source.
        // The alternate proof target is written identically on each pass.
        if(timing) {
            const char* label=step==0?"empty":step==2?"bars+names":step==3?"thresholds":
                step==5?"glyphs+map":step==7?"partial-window":step==9?"dense-fade":nullptr;
            if(label)measure(d,c,label,draw);
        }
    }
    c->ClearState();
    std::printf("HUD blank %ux%u scaled=%u, %zu frames, %llu identical bytes\n",
                w,h,unsigned(scaled),std::size(frames),compared);
    if(witness)std::printf("HUD coverage BGRA=%u skipped %llu of %llu valid cells\n",unsigned(bgra),skipped,observed);
}
}
int main(int argc,char** argv) try {
    if(argc<2)throw std::runtime_error("Expected HudExtract.hlsl [--timing | [--coverage] [--warp]]");
    const bool coverage=argc>=3 && std::strcmp(argv[2],"--coverage")==0;
    const bool timing=argc==3 && std::strcmp(argv[2],"--timing")==0;
    const int shift=coverage?2:1;
    const bool warp=!timing && vr::test::software(argc-shift,argv+shift);
    ComPtr<Device> d;
    ComPtr<Context> c;
    check(vr::test::create(warp,nullptr,0,&d,&c) && d->GetFeatureLevel()>=D3D_FEATURE_LEVEL_11_0,"D3D11 device");
    if(!warp)check(vr::test::hardware(d.Get()),"hardware device");
    const Program program[]{compile(d.Get(),argv[1],false),compile(d.Get(),argv[1],true)};
    if(coverage) {
        const Program witness=compile(d.Get(),argv[1],true,true);
        for(bool bgra:{false,true})for(bool scaled:{false,true})
            series(d.Get(),c.Get(),program,385,323,scaled,false,witness.Get(),bgra);
        for(const auto [w,h]:{std::pair{1080u,1080u},std::pair{1920u,1080u},
                std::pair{3440u,1440u},std::pair{3840u,2160u}})
            series(d.Get(),c.Get(),program,w,h,false,false,witness.Get(),w==3440);
        return 0;
    }
    series(d.Get(),c.Get(),program,321,273,false);
    series(d.Get(),c.Get(),program,319,265,true);
    if(timing)series(d.Get(),c.Get(),program,2560,1440,false,true);
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"HudBlankTests %s\n",e.what());
    return 1;
}
