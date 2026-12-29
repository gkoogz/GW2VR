// Offline replay of one neutral measurement. Run inside a recorded series:
// GainCost --gpu [--plain] 12 0 7      or    GainCost --warp [--plain] 1 0
// GainCost --compile checks the source variants without creating a device.
// Add --focus to keep only production, source, split4 and serialMath4.
// Only the three half-float outputs and only this PS draw are compared.
// Replays use recorded buffers; they do not time neutral geometry or a pair.
#include <d3d11.h>
namespace vr::audit {void probeGain(ID3D11DeviceContext*,const char*);}
#define GW2VR_TEST_GAIN_COST
#define GW2VR_TEST_MIRROR_INPUTS
#define GW2VR_TEST_SPARSE_LIGHT // read-only access to the joined HLSL for --compile
#include "LitStereo.h"
#include <d3d11shader.h>
#include "../tools/ShaderCache.h"
#include <algorithm>
#include <array>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <stdexcept>
#include <string>
#include <vector>

namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
void require(bool test,const char* why) {if(!test)throw std::runtime_error(why);}

size_t locate(const std::string& s,const char* word,size_t from=0) {
    const size_t i=s.find(word,from);
    if(i==std::string::npos)throw std::runtime_error(std::string("Gain source missing: ")+word);
    return i;
}
void change(std::string& s,const char* old,const std::string& replacement) {
    const auto i=locate(s,old);
    require(s.find(old,i+1)==std::string::npos,"ambiguous gain source edit");
    s.replace(i,std::strlen(old),replacement);
}

enum class Variant { Source, Neutral, Slope, Ahead, Batch, Split, SplitBatch, SerialMath4 };
constexpr const char* names[]{"production","source","neutral","slope","ahead","batch","split","split4","serialMath4"};
constexpr size_t arms=std::size(names);
std::string variant(Variant kind) {
    const std::string full=LitStereo::sparseShaderSource();
    if(kind==Variant::Source)return full;
    const auto begin=locate(full,"LightingFit measureGain("),end=locate(full,"float2 depthSlope(",begin);
    auto s=full.substr(begin,end-begin);
    // The hook verifies an identity pose and a neutral pass. Keep source
    // pixel centres, z scaling, perspective divide and integer truncation.
    change(s,"const bool neutral=(flags&512u)==0;","const bool neutral=true;");
    change(s,"if((flags&512u)==0 && count>=8)","if(count>=8)");
    // serialMath4 alters the load and anchor schedule only. Leave both
    // original projection and distance expressions in the generated source.
    if(kind!=Variant::SerialMath4) {
        change(s,"float3 r=sourceToEye(at,depth*zFar);",R"(
        float2 neutralSlope=((float2(at)+.5)/sourceSize*float2(2,-2)+float2(-1,1))*lens;
        float3 r=float3(neutralSlope,-1)*(depth*zFar);)");
        // gameDistance uses the opposite Y convention. Length squares Y.
        if(kind!=Variant::Neutral)
            change(s,"gameDistance(at,depth)","(length(float3(neutralSlope,1))*depth*zFar)");
    }

    const bool split4=kind==Variant::SplitBatch || kind==Variant::SerialMath4;
    if(kind==Variant::Split || split4) {
        // Four light anchors are accumulated independently of exposure,
        // in original order. Repeat only their visibility tests, outside
        // the 64-iteration loop, to shorten the lifetime of light registers.
        const auto ray=locate(s,"float2 offset=neutral?");
        const auto stop=locate(s,"float3 lit=linearColor(src);",ray);
        const auto work=locate(s,"[branch] if(checked && (i==18 || i==21 || i==42 || i==45)) {");
        const auto inside=locate(s,"barePlain+=raw;",work);
        const auto last=locate(s,"owned+=1;",inside)+std::strlen("owned+=1;");
        const auto closing=locate(s,"}",last)+1;
        const auto solve=R"(
    [branch] if(checked) {
        [loop] for(int j=0;j<4;++j) {
            int i=18+(j&1)*3+(j>>1)*24;
            )"+s.substr(ray,stop-ray)+R"(
            float3 shown=trueSeen.Load(int3(at,0)).rgb;
            )"+s.substr(inside,last-inside)+R"(
        }
    }
    )";
        s.erase(work,closing-work);
        s.insert(locate(s,"exposure/=count;"),solve);
    }
    const auto loop=locate(s,"[loop] for(int i=0;i<(neutral?64:16);++i)");
    const auto read=locate(s,"float depth=sourceDepth.Load(int3(at,0));",loop);
    const auto after=read+std::strlen("float depth=sourceDepth.Load(int3(at,0));");
    if(kind==Variant::Ahead) {
        // Maintain just one extra ray. Cover the latency of its two
        // independent loads with processing of the preceding ray.
        s.replace(loop,after-loop,R"(
    int2 aheadAt=int2((floor(p.xy)+.0625)*sourceSize/grid);
    float aheadZ=sourceDepth.Load(int3(aheadAt,0));
    bool aheadMixed=mixedTexel(aheadAt);
    [loop] for(int i=0;i<64;++i) {
        int2 at=aheadAt;
        float depth=aheadZ;
        bool excluded=aheadMixed;
        int n=min(i+1,63);
        float2 offset=(float2(n&7,n>>3)+.5)*.125;
        aheadAt=int2((floor(p.xy)+offset)*sourceSize/grid);
        aheadZ=sourceDepth.Load(int3(aheadAt,0));
        aheadMixed=mixedTexel(aheadAt);)");
        change(s,"|| mixedTexel(at)) continue;","|| excluded) continue;");
    }
    if(kind==Variant::Batch || split4) {
        // Groups of four stay in one eight-pixel row. Load four depth
        // and mix values together, but never reassociate a running sum.
        s.replace(loop,after-loop,R"(
    [loop] for(int base=0;base<64;base+=4) {
        int4 xs;int y=0;float4 depths,excluded;
        [unroll] for(int k=0;k<4;++k) {
            int n=base+k;
            float2 offset=(float2(n&7,n>>3)+.5)*.125;
            int2 a=int2((floor(p.xy)+offset)*sourceSize/grid);
            xs[k]=a.x;y=a.y;
            depths[k]=sourceDepth.Load(int3(a,0));
            excluded[k]=mixedPixels.Load(int3(a,0));
        }
        [loop] for(int j=0;j<4;++j) {
            int i=base+j;
            int2 at=int2(xs.x,y);
            float depth=depths.x;
            bool mixedThis=excluded.x>.5;
            xs=xs.yzwx;depths=depths.yzwx;excluded=excluded.yzwx;)");
        constexpr auto match="|| mixedTexel(at)) continue;";
        s.replace(locate(s,match,loop),std::strlen(match),"|| mixedThis) continue;");
        s.insert(locate(s,"if(count<3) return fit;"),"}\n    ");
    }
    return full.substr(0,begin)+s+full.substr(end);
}

struct Program {const char* label;ComPtr<ID3D11PixelShader> ps;};
using Programs=std::vector<Program>;
Programs compile(ID3D11Device* device,bool focus) {
    Programs shaders{{names[0],{}}}; // actual production PS, filled by inspect()
    for(size_t k=1;k<arms;++k) {
        const auto kind=static_cast<Variant>(k-1);
        if(focus && kind!=Variant::Source && kind!=Variant::SplitBatch && kind!=Variant::SerialMath4)continue;
        const auto src=variant(kind);
        ComPtr<ID3DBlob> code,error;
        if(FAILED(vr::cache::exact(src.data(),src.size(),"LitStereo",nullptr,nullptr,"measureGain","ps_5_0",
                D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
            throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"compile gain");
        ComPtr<ID3D11ShaderReflection> info;
        check(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&info)),"gain reflection");
        D3D11_SHADER_DESC desc{};
        check(info->GetDesc(&desc),"gain program");
        require(desc.OutputParameters==3,"expected three gain outputs");
        std::fprintf(stderr,"%s: %u instruction slots, %u temporary registers, %u texture loads\n",
            names[k],desc.InstructionCount,desc.TempRegisterCount,desc.TextureLoadInstructions);
        shaders.push_back({names[k],{}});
        if(device)check(device->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&shaders.back().ps),"gain PS");
    }
    return shaders;
}

// Probe the actual bound pixel program, render targets, viewport, scene
// inputs, shadows, light masks and calibrated haze. Change only PS and OM.
struct Pilot {
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    Programs shaders;
    unsigned rounds;
    bool hardware,incident,called{},failed{};
    unsigned pose{};
    UINT width{},height{};
    ComPtr<ID3D11RenderTargetView> rt[3];
    ComPtr<ID3D11Texture2D> source[3],stage[3];
    ID3D11RenderTargetView* targets[3]{};
    using Words=std::array<std::vector<uint16_t>,3>;
    Pilot(ID3D11Device* d,ID3D11DeviceContext* c,const Programs& ps,unsigned n,bool gpu,bool lit,unsigned id)
       :dev(d),ctx(c),shaders(ps),rounds(n),hardware(gpu),incident(lit),pose(id){}
    void inspect() {
        ComPtr<ID3D11Predicate> pred;
        BOOL value{};
        ctx->GetPredication(&pred,&value);
        require(!pred,"predicated reference draw");
        ComPtr<ID3D11Buffer> params,copy;
        ctx->PSGetConstantBuffers(0,1,&params);
        require(params!=nullptr,"missing gain constants");
        D3D11_BUFFER_DESC b{};
        params->GetDesc(&b);
        struct Params {float q[4],origin[3],farZ,tangents[4],lens[2],size[2];UINT sourceW,sourceH,flags,mode;};
        static_assert(sizeof(Params)==80);
        require(b.ByteWidth>=sizeof(Params),"short gain constants");
        b.Usage=D3D11_USAGE_STAGING;b.BindFlags=b.MiscFlags=0;b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(dev->CreateBuffer(&b,nullptr,&copy),"gain validation buffer");
        ctx->CopyResource(copy.Get(),params.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m),"gain constants read");
        Params p;
        std::memcpy(&p,m.pData,sizeof p);
        ctx->Unmap(copy.Get(),0);
        require(p.q[0]==0 && p.q[1]==0 && p.q[2]==0 && p.q[3]==1 &&
            p.origin[0]==0 && p.origin[1]==0 && p.origin[2]==0 && !(p.flags&512) && p.mode==1 &&
            p.sourceW && p.sourceH && p.lens[0]>0 && p.lens[1]>0 && p.farZ>0 &&
            p.tangents[0]==-p.lens[0] && p.tangents[1]==p.lens[0] &&
            p.tangents[2]==-p.lens[1] && p.tangents[3]==p.lens[1],"not the neutral camera");
        for(UINT slot:{0u,1u,2u,10u,43u,45u,46u,47u}) {
            if(!incident && (slot==43 || slot==45 || slot==46))continue;
            ComPtr<ID3D11ShaderResourceView> input;
            ctx->PSGetShaderResources(slot,1,&input);
            require(input!=nullptr,"missing source, depth, mixed visibility or lighting inputs");
        }
        ctx->PSGetShader(&shaders[0].ps,nullptr,nullptr);
        require(shaders[0].ps!=nullptr,"missing production gain PS");
        ctx->OMGetRenderTargets(3,targets,nullptr);
        for(int i=0;i<3;++i)rt[i].Attach(targets[i]);
        for(int i=0;i<3;++i) {
            require(rt[i]!=nullptr,"missing gain attachment");
            ComPtr<ID3D11Resource> r;
            rt[i]->GetResource(&r);
            check(r.As(&source[i]),"gain attachment texture");
            D3D11_TEXTURE2D_DESC d{};source[i]->GetDesc(&d);
            if(i==0){width=d.Width;height=d.Height;}
            require(d.Format==DXGI_FORMAT_R16G16B16A16_FLOAT && d.Width==width && d.Height==height &&
                d.SampleDesc.Count==1 && d.ArraySize==1 && d.MipLevels==1 && width==(UINT(p.size[0])+7)/8 &&
                height==(UINT(p.size[1])+7)/8,"gain attachment format or dimensions");
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            check(dev->CreateTexture2D(&d,nullptr,&stage[i]),"gain readback");
        }
    }
    void draw(size_t k) {
        ctx->PSSetShader(shaders[k].ps.Get(),nullptr,0);
        ctx->Draw(3,0);
    }
    Words read(size_t k) {
        const float fill=k?12.f:-12.f;
        const float clear[]{fill,fill,fill,fill};
        for(auto* target:targets)ctx->ClearRenderTargetView(target,clear);
        draw(k);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        for(int i=0;i<3;++i)ctx->CopyResource(stage[i].Get(),source[i].Get());
        Words data;
        for(int i=0;i<3;++i) {
            data[i].resize(size_t(width)*height*4);
            D3D11_MAPPED_SUBRESOURCE m{};
            check(ctx->Map(stage[i].Get(),0,D3D11_MAP_READ,0,&m),"gain field readback");
            for(UINT y=0;y<height;++y)std::memcpy(data[i].data()+size_t(y)*width*4,
                static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,size_t(width)*8);
            ctx->Unmap(stage[i].Get(),0);
        }
        ctx->OMSetRenderTargets(3,targets,nullptr);
        return data;
    }
    using Query=ComPtr<ID3D11Query>;
    template<class T> T wait(ID3D11Query* q) {
        T result{};
        const auto limit=GetTickCount64()+30000;
        for(;;) {
            const HRESULT hr=ctx->GetData(q,&result,sizeof result,0);
            if(hr==S_OK)return result;
            require(hr==S_FALSE && GetTickCount64()<limit,"failed or timed out waiting for timestamps");
            Sleep(1);
        }
    }
    void run() {
        require(!called,"unexpected second gain draw");called=true;
        inspect();
        const auto baseline=read(0);
        unsigned active=0;
        for(size_t j=3;j<baseline[0].size();j+=4)if(baseline[0][j]&0x7fff)++active;
        require(active>0,"no valid gain receivers");
        const size_t used=shaders.size();
        unsigned differences[arms][3]{};
        for(size_t k=1;k<used;++k) {
            const auto result=read(k);
            for(int field=0;field<3;++field)for(size_t j=0;j<baseline[field].size();++j) {
                if(baseline[field][j]==result[field][j])continue;
                if(!differences[k][field]++)std::fprintf(stderr,
                    "pose %u %s first difference: field %d (%zu,%zu).%zu %04x vs %04x\n",
                    pose,shaders[k].label,field,(j/4)%width,(j/4)/width,j%4,
                    unsigned(baseline[field][j]),unsigned(result[field][j]));
                failed=true;
            }
        }
        std::array<std::vector<double>,arms> times;
        if(hardware) {
            Query interval,stamp[arms+1];
            D3D11_QUERY_DESC d{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
            check(dev->CreateQuery(&d,&interval),"gain disjoint query");
            d.Query=D3D11_QUERY_TIMESTAMP;
            for(size_t k=0;k<=used;++k)check(dev->CreateQuery(&d,&stamp[k]),"gain timestamp");
            for(int n=0;n<2;++n)for(size_t k=0;k<used;++k)draw(k);
            for(unsigned r=0,retry=0;r<rounds;) {
                std::array<size_t,arms> order{};
                for(size_t k=0;k<used;++k)order[k]=(((r&1)?used-1-k:k)+r/2)%used;
                ctx->Begin(interval.Get());
                ctx->End(stamp[0].Get());
                for(size_t k=0;k<used;++k){draw(order[k]);ctx->End(stamp[k+1].Get());}
                ctx->End(interval.Get());
                const auto window=wait<D3D11_QUERY_DATA_TIMESTAMP_DISJOINT>(interval.Get());
                if(window.Disjoint || !window.Frequency) {
                    require(++retry<4,"repeated disjoint timestamps");continue;
                }
                auto t=wait<UINT64>(stamp[0].Get());
                for(size_t k=0;k<used;++k) {
                    const auto next=wait<UINT64>(stamp[k+1].Get());
                    require(next>=t,"gain timestamp reversed");
                    times[order[k]].push_back(double(next-t)*1.e6/double(window.Frequency));
                    t=next;
                }
                ++r;
            }
        }
        ctx->PSSetShader(shaders[0].ps.Get(),nullptr,0); // original draw immediately follows
        for(size_t k=0;k<used;++k) {
            auto& t=times[k];
            std::sort(t.begin(),t.end());
            std::printf("%u,%s,%u,%u,%u,%u,%u,%u,%zu,",pose,shaders[k].label,width,height,active,
                differences[k][0],differences[k][1],differences[k][2],t.size());
            if(t.empty())std::puts(",");
            else std::printf("%.4f,%.4f\n",(t[(t.size()-1)/2]+t[t.size()/2])*.5,t[(t.size()*9+9)/10-1]);
        }
    }
};
Pilot* current{};

std::istringstream metadata(const char* file,unsigned id,bool perEye) {
    std::ifstream in(file);
    for(std::string line;std::getline(in,line);) {
        std::istringstream row(line);
        unsigned frame,eye;
        if(row>>frame && frame==id && (!perEye || (row>>eye && !eye)))return row;
    }
    throw std::runtime_error("missing pose metadata");
}
std::vector<uint32_t> picture(const std::string& path,UINT& w,UINT& h) {
    std::ifstream f(path,std::ios::binary);
    std::string kind;
    unsigned x,y,max;
    require(f>>kind>>x>>y>>max && f.get()=='\n' && kind=="P6" && max==255 &&
        x && x<=4096 && y && y<=4096 && (!w || x==w) && (!h || y==h),"bad or missing PPM");
    w=x;h=y;
    std::vector<uint8_t> rgb(size_t(w)*h*3);
    require(bool(f.read(reinterpret_cast<char*>(rgb.data()),rgb.size())),"short PPM");
    std::vector<uint32_t> rgba(size_t(w)*h);
    for(size_t i=0;i<rgba.size();++i)rgba[i]=0xff000000u|rgb[i*3]|(rgb[i*3+1]<<8)|(rgb[i*3+2]<<16);
    return rgba;
}

// Same archived inputs as LightingCost in GW2VR_COST_INCIDENT mode.
// Lighting history and live geometry are not inputs to this one pass.
void replay(Pilot& trial) {
    auto* dev=trial.dev;
    auto* ctx=trial.ctx;
    const auto id=trial.pose;
    const std::string prefix=(id<10?"0":"")+std::to_string(id)+"-0-";
    auto a=metadata("eyes.tsv",id,true),b=metadata("camera.tsv",id,false);
    Sample scene{};
    scene.separated=true;
    auto& f=scene.info;
    a>>f.sequence>>f.width>>f.height>>f.zFar>>f.lens.tanX>>f.lens.tanY>>scene.effectSlope>>scene.effectOffset;
    b>>f.camera.position[1];
    for(int k=0;k<3;++k)b>>f.camera.front[k];
    for(int k=0;k<3;++k)b>>f.camera.up[k];
    b>>f.camera.position[0]>>f.camera.position[2]>>f.capturedMs;
    require(a && b && f.width && f.height && f.sequence && f.capturedMs,"incomplete pose");
    LitStereo light;
    light.init(dev);
    const auto texture=[&](UINT w,UINT h,DXGI_FORMAT format,UINT flags,const void* pixels=nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.Format=format;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.BindFlags=flags;
        D3D11_SUBRESOURCE_DATA initial{pixels,w*4,0};
        ComPtr<ID3D11Texture2D> tex;
        check(dev->CreateTexture2D(&d,pixels?&initial:nullptr,&tex),"replay texture");
        return tex;
    };
    const auto view=[&](ID3D11Texture2D* tex) {
        ComPtr<ID3D11ShaderResourceView> result;
        check(dev->CreateShaderResourceView(tex,nullptr,&result),"replay view");
        return result;
    };
    const auto depth=[&](const char* file,UINT w,UINT h) {
        std::ifstream input(prefix+file,std::ios::binary);
        std::vector<float> z(size_t(w)*h);
        require(input.read(reinterpret_cast<char*>(z.data()),z.size()*4) &&
            input.peek()==std::char_traits<char>::eof(),"bad or missing depth");
        return view(texture(w,h,DXGI_FORMAT_R32_FLOAT,D3D11_BIND_SHADER_RESOURCE,z.data()).Get());
    };
    ComPtr<ID3D11UnorderedAccessView> ignored;
    const auto clean=picture(prefix+"clean.ppm",f.width,f.height);
    require(LitStereo::incidentTexture(dev,f.width,f.height,scene.world,ignored,clean.data()),"incident texture");
    scene.depth=depth("depth.f32",f.width,f.height);
    UINT w=0,h=0;
    const auto neutral=picture(prefix+"reference.ppm",w,h);
    constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    auto reference=texture(w,h,format,D3D11_BIND_SHADER_RESOURCE,neutral.data());
    const auto z=depth("reference-depth.f32",w,h);
    auto output=texture(w,h,format,D3D11_BIND_RENDER_TARGET);
    ComPtr<ID3D11RenderTargetView> target;
    check(dev->CreateRenderTargetView(output.Get(),nullptr,&target),"gain replay target");
    ShineInput input;
    ComPtr<ID3D11ShaderResourceView> directions;
    if(trial.incident) {
        const auto normals=prefix+"normal-bgra.bgra",replay=prefix+"reference-directions.ppm";
        require(light.replayInputs.load(dev,f,prefix+"incident.bin",input,
                std::filesystem::exists(normals)?normals:"") && input.light && input.lamps,"incident inputs missing or mismatched");
        scene.observerLight=input.normals!=nullptr;
        if(std::filesystem::exists(replay)) {
            const auto encoded=picture(replay,w,h);
            directions=view(texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,encoded.data()).Get());
        }
    }
    current=&trial;
    const bool measured=light.measureReference(ctx,target.Get(),w,h,scene,[&](auto* rt,const auto&){
        ComPtr<ID3D11Resource> r;
        rt->GetResource(&r);
        ctx->CopyResource(r.Get(),reference.Get());
        return LitStereo::ReferenceBuffers(z.Get(),directions.Get());
    },input);
    current=nullptr;
    require(measured && trial.called && light.usesTrueLight()==trial.incident,"gain replay did not exercise requested lighting");
    ctx->ClearState();
}
} // namespace
void vr::audit::probeGain(ID3D11DeviceContext* ctx,const char* source) {
    require(current && current->ctx==ctx && !std::strcmp(source,LitStereo::sparseShaderSource()),"unexpected gain hook");
    current->run();
}
int main(int argc,char** argv) try {
    int start=1;
    bool hardware=false,warp=false,compileOnly=false,plain=false,focus=false;
    for(;start<argc;++start) {
        const auto arg=argv[start];
        if(!std::strcmp(arg,"--focus"))focus=true;
        else if(!std::strcmp(arg,"--plain"))plain=true;
        else if(!std::strcmp(arg,"--compile"))compileOnly=true;
        else if(!std::strcmp(arg,"--gpu"))hardware=true;
        else if(!std::strcmp(arg,"--warp"))warp=true;
        else break;
    }
    require(int(hardware)+int(warp)+int(compileOnly)==1 &&
            (compileOnly?(!plain && argc==start):argc>start+1),
        "Usage: GainCost [--focus] (--compile | --gpu|--warp [--plain] rounds pose [pose ...])");
    if(compileOnly) {compile(nullptr,focus);return 0;}
    const auto rounds=std::stoul(argv[start]);
    require(rounds && rounds<=1000,"invalid number of rounds");
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    check(D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,nullptr,0,
        nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx),"gain device");
    const auto shaders=compile(dev.Get(),focus);
    std::puts("pose,variant,grid_w,grid_h,active,gain_words_changed,ambient_words_changed,surface_words_changed,rounds,median_us,p90_us");
    bool failed=false;
    for(int i=start+1;i<argc;++i) {
        const auto pose=std::stoul(argv[i]);
        require(pose<100,"invalid pose");
        Pilot trial(dev.Get(),ctx.Get(),shaders,rounds,hardware,!plain,pose);
        replay(trial);
        failed|=trial.failed;
    }
    return failed?2:0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"GainCost: %s\n",e.what());
    return 1;
}
