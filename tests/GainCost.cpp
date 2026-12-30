// Offline replay of one neutral measurement. Run inside a recorded series:
// GainCost --gpu [--plain] 12 0 7      or    GainCost --warp [--plain] 1 0
// GainCost --compile checks the baked programs without creating a device.
// Add --focus to time only the baked general and scheduled shaders.
// Add --columns for the baked compute variant and completion-fenced timings.
// Only the three half-float outputs of the neutral stage are compared.
// Replays use recorded buffers; they do not time neutral geometry or a pair.
#include <d3d11.h>
#include "GainColumns.h"
namespace vr::audit {void probeGain(ID3D11DeviceContext*,const char*,ID3D11PixelShader*,ID3D11PixelShader*,const columns::Dispatch*);}
#define GW2VR_TEST_GAIN_COST
#define GW2VR_TEST_MIRROR_INPUTS
#define GW2VR_TEST_SPARSE_LIGHT // read-only access to the source for compilation checks
#include "LitStereo.h"
#include <d3d11shader.h>
#include "../tools/ShaderCache.h"
#include <algorithm>
#include <array>
#include <chrono>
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

constexpr const char* names[]{"general","batch4","rows","source","source4","sourceRows"};
constexpr size_t arms=std::size(names)+1;
struct Program {const char* label;ComPtr<ID3D11PixelShader> ps;};
using Programs=std::vector<Program>;
Programs compile(ID3D11Device* device,bool focus,bool cooperative) {
    static_assert(!LitStereo::reuseGainRows(0,3036));
    static_assert(!LitStereo::reuseGainRows(1440,2699));
    static_assert(LitStereo::reuseGainRows(1440,2700));
    static_assert(!LitStereo::reuseGainRows(2160,3036));
    static_assert(!columns::prefer(0,1821) && !columns::prefer(1023,1024));
    static_assert(columns::prefer(1024,1024) && columns::prefer(1821,1821));
    static_assert(columns::prefer(4096,4096) && !columns::prefer(4096,4097));
    require(LiveSwitch::set("batched-gain",false),"Missing gain path selector");
    require(switches::gainRows.on(),"Missing production row selector");
    Programs shaders;
    for(size_t k=0;k<(focus?3u:std::size(names));++k) {
        ComPtr<ID3DBlob> code,error;
        if(k<3)code=baked::lighting(k==2?"measureRowGain":k==1?"measureNeutralGain":"measureGain","ps_5_0");
        else {
            const auto* src=LitStereo::sparseShaderSource();
            const D3D_SHADER_MACRO batched[]={{"BATCHED_GAIN","1"},{nullptr,nullptr}};
            const D3D_SHADER_MACRO rows[]={{"BATCHED_GAIN","1"},{"ROW_GAIN","1"},{nullptr,nullptr}};
            const auto* defines=k==5?rows:k==4?batched:nullptr;
            if(FAILED(vr::cache::exact(src,std::strlen(src),"LitStereo",defines,nullptr,"measureGain","ps_5_0",
                    D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&error)))
                throw std::runtime_error(error?static_cast<const char*>(error->GetBufferPointer()):"compile gain");
        }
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
    if(cooperative) {
        const auto code=baked::lighting("measureColumns","cs_5_0");
        ComPtr<ID3D11ShaderReflection> info;
        check(D3DReflect(code->GetBufferPointer(),code->GetBufferSize(),IID_PPV_ARGS(&info)),"column reflection");
        UINT cols{},rows{},slices{};
        info->GetThreadGroupSize(&cols,&rows,&slices);
        require(cols==32 && rows==8 && slices==1,"wrong neutral thread group");
        shaders.push_back({"columns",{}});
    }
    return shaders;
}

// Probe the actual bound pixel program, render targets, viewport, scene
// inputs, shadows, light masks and calibrated haze. Use the same three
// textures for all programs, including the optional compute dispatch.
struct Pilot {
    ID3D11Device* dev;
    ID3D11DeviceContext* ctx;
    Programs shaders;
    ComPtr<ID3D11PixelShader> selected;
    const columns::Dispatch* work{};
    unsigned rounds;
    bool hardware,incident,called{},failed{};
    unsigned pose{},receiver{};
    UINT width{},height{};
    ComPtr<ID3D11RenderTargetView> rt[3];
    ComPtr<ID3D11Texture2D> source[3],stage[3];
    ID3D11RenderTargetView* targets[3]{};
    using Words=std::array<std::vector<uint16_t>,3>;
    Words expected;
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
        ctx->PSGetShader(&selected,nullptr,nullptr);
        // Compare to the actual objects owned by this renderer. A separate
        // CreatePixelShader on identical bytes may return another object.
        const bool rows=LitStereo::reuseGainRows(p.sourceH,UINT(p.size[1]));
        require(selected && selected.Get()==shaders[rows?2:0].ps.Get(),"unexpected neutral gain PS");
        ctx->OMGetRenderTargets(3,targets,nullptr);
        for(int i=0;i<3;++i)rt[i].Attach(targets[i]);
        for(int i=0;i<3;++i) {
            require(rt[i]!=nullptr,"missing gain attachment");
            ComPtr<ID3D11Resource> r;
            rt[i]->GetResource(&r);
            if(work) {
                ComPtr<ID3D11Resource> out;
                work->outputs[i]->GetResource(&out);
                require(out.Get()==r.Get(),"cooperative output does not match pixel target");
            }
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
        if(!shaders[k].ps) {
            work->issue(ctx);
            ctx->OMSetRenderTargets(3,targets,nullptr);
            return;
        }
        ctx->PSSetShader(shaders[k].ps.Get(),nullptr,0);
        ctx->Draw(3,0);
    }
    Words read(size_t k) {
        const float fill=k?12.f:-12.f;
        const float clear[]{fill,fill,fill,fill};
        for(auto* target:targets)ctx->ClearRenderTargetView(target,clear);
        if(shaders[k].ps) {
            draw(k);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
        } else {
            // Enter with the actual pixel targets still bound. Verify
            // the compute handoff outside the timed loop, before readback.
            ctx->OMSetRenderTargets(3,targets,nullptr);
            work->issue(ctx);
            ID3D11RenderTargetView* held[3]{};
            ctx->OMGetRenderTargets(3,held,nullptr);
            bool empty=true;
            for(auto* rt:held)if(rt){rt->Release();empty=false;}
            require(empty,"cooperative lighting kept an output target bound");
        }
        auto data=fields();
        ctx->OMSetRenderTargets(3,targets,nullptr);
        return data;
    }
    Words fields() {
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
    using Timings=std::array<std::vector<double>,arms>;
    // Alternating PS and CS with adjacent timestamp queries reported
    // sub-microsecond dispatches followed by slow unrelated draws on one
    // driver. Force consumption of all outputs and drain each group here.
    // These are wall times per job including amortized handoff cost.
    void isolated(Timings& times) {
        Query fence;
        D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
        check(dev->CreateQuery(&d,&fence),"gain completion");
        const auto complete=[&] {
            const D3D11_BOX texel{0,0,0,1,1,1};
            for(int i=0;i<3;++i)
                ctx->CopySubresourceRegion(stage[i].Get(),0,0,0,0,source[i].Get(),0,&texel);
            ctx->End(fence.Get());
            ctx->Flush();
            const auto until=GetTickCount64()+5000;
            BOOL done=FALSE;
            while(!done) {
                const HRESULT rc=ctx->GetData(fence.Get(),&done,sizeof done,D3D11_ASYNC_GETDATA_DONOTFLUSH);
                require(SUCCEEDED(rc) && GetTickCount64()<until,"gain completion timed out");
                if(!done)SwitchToThread();
            }
        };
        const auto used=shaders.size();
        for(int n=0;n<2;++n)for(size_t k=0;k<used;++k) {draw(k);complete();}
        using Clock=std::chrono::steady_clock;
        constexpr unsigned samples=5;
        for(unsigned r=0;r<rounds;++r)for(size_t i=0;i<used;++i) {
            const size_t k=(((r&1)?used-1-i:i)+r/2)%used;
            const auto before=Clock::now();
            for(unsigned j=0;j<samples;++j)draw(k);
            complete();
            times[k].push_back(std::chrono::duration<double,std::micro>(Clock::now()-before).count()/samples);
        }
    }
    void run() {
        require(!called,"unexpected second gain draw");called=true;
        inspect();
        expected=read(0);
        const auto& baseline=expected;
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
        Timings times;
        if(hardware && work)isolated(times);
        else if(hardware) {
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
        // A no-op or partly written final draw must not pass by leaving
        // the result of the last timed program on the three attachments.
        const float sentinel[]{-12,12,-12,12};
        for(auto* target:targets)ctx->ClearRenderTargetView(target,sentinel);
        ctx->PSSetShader(selected.Get(),nullptr,0);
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

// Synthetic coverage sweep only. Keep all original source, lighting and
// game inputs. Resample material, normal and depth from one receiver grid
// onto the requested one with identical point sampling. No files written.
template<class T>
std::vector<T> pointGrid(const std::vector<T>& input,UINT w,UINT h,UINT side) {
    require(w && h && side && side<=4096 && input.size()==size_t(w)*h,"receiver grid outside test bounds");
    std::vector<T> out(size_t(side)*side);
    for(UINT y=0;y<side;++y) {
        const size_t row=size_t((2*y+1)*h/(2*side))*w;
        for(UINT x=0;x<side;++x)
            out[size_t(y)*side+x]=input[row+(2*x+1)*w/(2*side)];
    }
    return out;
}

// Same archived inputs as LightingCost in GW2VR_COST_INCIDENT mode.
// Lighting history and live geometry are not inputs to this one pass.
void replay(Pilot& trial,LitStereo& light,bool fixture=false,bool noAmbientWrite=false) {
    auto* dev=trial.dev;
    auto* ctx=trial.ctx;
    const auto id=trial.pose;
    const std::string prefix=(id<10?"0":"")+std::to_string(id)+"-0-";
    auto a=fixture?std::istringstream("1 257 144 100 1 .6 0 0"):metadata("eyes.tsv",id,true);
    auto b=fixture?std::istringstream("0 0 0 1 0 1 0 0 0 1000"):metadata("camera.tsv",id,false);
    Sample scene{};
    scene.separated=true;
    auto& f=scene.info;
    a>>f.sequence>>f.width>>f.height>>f.zFar>>f.lens.tanX>>f.lens.tanY>>scene.effectSlope>>scene.effectOffset;
    b>>f.camera.position[1];
    for(int k=0;k<3;++k)b>>f.camera.front[k];
    for(int k=0;k<3;++k)b>>f.camera.up[k];
    b>>f.camera.position[0]>>f.camera.position[2]>>f.capturedMs;
    require(a && b && f.width && f.height && f.sequence && f.capturedMs,"incomplete pose");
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
    const auto depth=[&](const char* file,UINT w,UINT h,UINT side=0) {
        std::vector<float> z(size_t(w)*h);
        if(fixture) {
            for(UINT y=0;y<h;++y)for(UINT x=0;x<w;++x) {
                const float metres=((x/23+y/19)&1)?10.f:8.f;
                z[size_t(y)*w+x]=side?.08f/metres:metres/f.zFar;
            }
        } else {
            std::ifstream input(prefix+file,std::ios::binary);
            require(input.read(reinterpret_cast<char*>(z.data()),z.size()*4) &&
                input.peek()==std::char_traits<char>::eof(),"bad or missing depth");
        }
        if(side) {z=pointGrid(z,w,h,side);w=h=side;}
        return view(texture(w,h,DXGI_FORMAT_R32_FLOAT,D3D11_BIND_SHADER_RESOURCE,z.data()).Get());
    };
    ComPtr<ID3D11UnorderedAccessView> ignored;
    const auto paint=[&](const char* file,UINT& w,UINT& h,unsigned seed) {
        if(!fixture)return picture(prefix+file,w,h);
        w=f.width;h=f.height;
        std::vector<uint32_t> color(size_t(w)*h);
        for(auto& p:color) {
            seed=seed*1664525u+1013904223u;
            p=0xff404040u|(seed&0x00bfbfbfu);
        }
        return color;
    };
    const auto clean=paint("clean.ppm",f.width,f.height,23);
    require(LitStereo::incidentTexture(dev,f.width,f.height,scene.world,ignored,clean.data()),"incident texture");
    scene.depth=depth("depth.f32",f.width,f.height);
    UINT w=0,h=0;
    auto neutral=paint("reference.ppm",w,h,17);
    const auto z=depth("reference-depth.f32",w,h,trial.receiver);
    UINT captureW=w,captureH=h;
    if(trial.receiver) {
        neutral=pointGrid(neutral,w,h,trial.receiver);
        w=h=trial.receiver;
    }
    constexpr auto format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    auto reference=texture(w,h,format,D3D11_BIND_SHADER_RESOURCE,neutral.data());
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
            auto encoded=picture(replay,captureW,captureH);
            if(trial.receiver)encoded=pointGrid(encoded,captureW,captureH,trial.receiver);
            directions=view(texture(w,h,DXGI_FORMAT_R8G8B8A8_UNORM,D3D11_BIND_SHADER_RESOURCE,encoded.data()).Get());
        }
    }
    current=&trial;
    const bool measured=light.measureReference(ctx,target.Get(),w,h,scene,[&](auto* rt,const auto&){
        if(noAmbientWrite)light.omitAmbientWriteForTest();
        ComPtr<ID3D11Resource> r;
        rt->GetResource(&r);
        ctx->CopyResource(r.Get(),reference.Get());
        return LitStereo::ReferenceBuffers(z.Get(),directions.Get());
    },input);
    current=nullptr;
    require(measured && trial.called && light.usesTrueLight()==trial.incident,"gain replay did not exercise requested lighting");
    require(light.measuredWithColumns()==(!noAmbientWrite && columns::prefer(w,h)),"wrong neutral measurement path");
    require(trial.fields()==trial.expected,"selected path changed a final field");
    ctx->ClearState();
}
} // namespace
void vr::audit::probeGain(ID3D11DeviceContext* ctx,const char* source,
                          ID3D11PixelShader* general,ID3D11PixelShader* rows,const columns::Dispatch* work) {
    require(current && current->ctx==ctx && !std::strcmp(source,LitStereo::sparseShaderSource()),"unexpected gain hook");
    require(general && rows && general!=rows,"missing program on the renderer");
    current->shaders[0].ps=general;
    current->shaders[2].ps=rows;
    if(!current->shaders.back().ps) {
        require(work && work->valid(),"missing cooperative dispatch");
        current->work=work;
    }
    current->run();
}
int main(int argc,char** argv) try {
    int start=1;
    bool hardware=false,warp=false,compileOnly=false,plain=false,focus=false,cooperative=false;
    unsigned receiver{};
    for(;start<argc;++start) {
        const auto arg=argv[start];
        if(!std::strcmp(arg,"--focus"))focus=true;
        else if(!std::strcmp(arg,"--columns"))cooperative=true;
        else if(!std::strcmp(arg,"--receiver") && start+1<argc) {
            receiver=std::stoul(argv[++start]);
            require(receiver>=256 && receiver<=4096,"invalid receiver size");
        }
        else if(!std::strcmp(arg,"--plain"))plain=true;
        else if(!std::strcmp(arg,"--compile"))compileOnly=true;
        else if(!std::strcmp(arg,"--gpu"))hardware=true;
        else if(!std::strcmp(arg,"--warp"))warp=true;
        else break;
    }
    require(int(hardware)+int(warp)+int(compileOnly)==1 &&
            (compileOnly?(!plain && argc==start):argc>start+1),
        "Usage: GainCost [--focus] [--columns] (--compile | --gpu|--warp [--plain] [--receiver pixels] rounds pose [pose ...])");
    if(compileOnly) {compile(nullptr,focus,cooperative);return 0;}
    const auto rounds=std::stoul(argv[start]);
    require(rounds && rounds<=1000,"invalid number of rounds");
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    check(D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,nullptr,0,
        nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx),"gain device");
    const auto shaders=compile(dev.Get(),focus,cooperative);
    std::puts("pose,variant,grid_w,grid_h,active,gain_words_changed,ambient_words_changed,surface_words_changed,rounds,median_us,p90_us");
    bool failed=false;
    for(int i=start+1;i<argc;++i) {
        LitStereo light;
        light.init(dev.Get());
        if(!std::strcmp(argv[i],"fixture")) {
            require(!receiver,"fixture already varies receiver dimensions");
            // Reuse one renderer through both size boundaries. Drop one
            // UAV only in the pixel-only benchmark, then resize again.
            for(UINT side:{269u,270u,271u,382u,1024u,1023u,1025u,1024u}) {
                Pilot trial(dev.Get(),ctx.Get(),shaders,rounds,hardware,false,side);
                trial.receiver=side;
                replay(trial,light,true,!cooperative && side==1025);
                failed|=trial.failed;
            }
            continue;
        }
        const auto pose=std::stoul(argv[i]);
        require(pose<100,"invalid pose");
        Pilot trial(dev.Get(),ctx.Get(),shaders,rounds,hardware,!plain,pose);
        trial.receiver=receiver;
        replay(trial,light);
        failed|=trial.failed;
    }
    return failed?2:0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"GainCost: %s\n",e.what());
    return 1;
}
