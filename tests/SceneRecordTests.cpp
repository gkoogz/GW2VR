#define GW2VR_TEST_SKY_RECORDER 1
#include "SceneRecord.h"
#include "rig/SurfaceLine.h"
#include <stdexcept>
#include <cstdio>
using namespace vr;
namespace fs=std::filesystem;
static void expect(bool ok,const char* what){if(!ok) throw std::runtime_error(what);}
int main() try {
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    expect(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                      &dev,nullptr,&ctx)),"Software D3D unavailable");
    auto tex=[&](DXGI_FORMAT f,uint32_t value,unsigned columns=17){
        expect(columns && columns<=17,"Test texture width");
        std::array<uint32_t,17*3> pixels;
        pixels.fill(value);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=columns;d.Height=3;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Format=f;
        D3D11_SUBRESOURCE_DATA input{pixels.data(),columns*4,0};
        ComPtr<ID3D11Texture2D> t;ComPtr<ID3D11ShaderResourceView> out;
        expect(SUCCEEDED(dev->CreateTexture2D(&d,&input,&t)) &&
               SUCCEEDED(dev->CreateShaderResourceView(t.Get(),nullptr,&out)),"Test texture");
        return out;
    };
    Sample light{};
    light.info.sequence=15;light.info.generation=14;light.info.capturedMs=1005;
    light.info.width=17;light.info.height=3;light.info.zFar=150;
    light.info.camera.front[2]=1;light.info.camera.up[1]=1;
    light.info.lens={1,.6f};light.separated=true;
    light.depth=tex(DXGI_FORMAT_R32_FLOAT,0x3f800000u);
    light.world=tex(DXGI_FORMAT_B8G8R8A8_UNORM,0xff456789u);
    light.auditSource=tex(DXGI_FORMAT_B8G8R8A8_UNORM,0xff123456u);
    light.color=tex(DXGI_FORMAT_R8G8B8A8_UNORM,0xffffffffu); // must never enter recording
    auto left=tex(DXGI_FORMAT_R8G8B8A8_UNORM,0xff0000ffu);
    auto right=tex(DXGI_FORMAT_R8G8B8A8_UNORM,0xffff0000u);
    auto root=fs::temp_directory_path()/("test-geometry-pair-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    expect(fs::create_directory(root),"Test directory");
    auto q=std::make_shared<study::Requests>(root);
    study::Recorder r;
    Eye e{};
    auto begin=[&](unsigned i,uint64_t time,bool eligible=true) {
        e.position[0]=i?.032f:-.032f;
        r.begin(ctx.Get(),q,light,e,i,eligible,6,time);
    };
    begin(0,700);
    expect(!r.active() && fs::is_empty(root),"Unrequested capture");
    auto arm=[&](const char* s,uint64_t t){
        {std::ofstream out(root/"geometry.once");out<<s<<"\n";}
        q->serve(t);
    };
    arm("other",710);
    expect(!q->pending(),"Unknown recipe accepted");
    arm("up",1000);
    begin(0,1005);
    expect(!r.active() && q->pending(),"Sky trigger at the horizon");
    light.info.camera.front[1]=.5f;
    begin(0,1006,false);
    expect(!r.active() && q->pending(),"Menu capture");
    light.info.capturedMs=999;
    begin(0,1007);
    expect(!r.active() && q->pending(),"Stale scene");
    light.info.capturedMs=1005;
    begin(0,1010);
    expect(r.active(),"Failed to arm");
    const auto coveredInput=tex(DXGI_FORMAT_R32_FLOAT,0x3ef00000u);
    const auto nativeInput=tex(DXGI_FORMAT_R32_FLOAT,0x3e800000u);
    const auto readerInput=tex(DXGI_FORMAT_R32_FLOAT,0x3e000000u);
    study::Recorder::SurfaceInputs witness{light.info,coveredInput,nativeInput,readerInput,1.0001f,-.05f,.5f};
    ++witness.info.sequence;
    expect(!witness.matches(light.info),"Another scene supplied coverage");
    --witness.info.sequence;
    ++witness.info.generation;
    expect(!witness.matches(light.info),"Another map supplied coverage");
    --witness.info.generation;
    ++witness.info.capturedMs;
    expect(!witness.matches(light.info),"A reused scene number supplied coverage");
    --witness.info.capturedMs;
    r.surfaces(ctx.Get(),witness,17,3);
    r.copy(ctx.Get(),left.Get(),"native",true);
    auto reduced=tex(DXGI_FORMAT_R8G8B8A8_UNORM,0xff00ff00u,9);
    r.copy(ctx.Get(),reduced.Get(),"composed");
    // A different value per face and mip catches swapped faces and
    // mismatched subresource indexing. No pixels may be uninitialised.
    for(bool time:{true,false}) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=256;d.MipLevels=9;d.ArraySize=6;d.SampleDesc.Count=1;
        d.Format=time?DXGI_FORMAT_R32G32B32A32_FLOAT:DXGI_FORMAT_R16G16B16A16_FLOAT;
        d.MiscFlags=D3D11_RESOURCE_MISC_TEXTURECUBE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        ComPtr<ID3D11Texture2D> t;ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&t)) &&
               SUCCEEDED(dev->CreateShaderResourceView(t.Get(),nullptr,&view)),"Test sky");
        for(unsigned level=3;level<=5;++level)for(unsigned face=0;face<6;++face) {
            const auto w=256>>level;
            const UINT pitch=w*(time?16:8);
            std::vector<uint8_t> values(size_t(w)*pitch,uint8_t(level*8+face));
            ctx->UpdateSubresource(t.Get(),D3D11CalcSubresource(level,face,d.MipLevels),nullptr,values.data(),pitch,0);
        }
        r.sky(ctx.Get(),view.Get(),!time); // reject wrong format
        r.sky(ctx.Get(),view.Get(),time);
    }
    r.end(ctx.Get(),left.Get(),0);
    begin(1,1010);r.end(ctx.Get(),right.Get(),1);
    ctx->Flush();
    for(unsigned n=0;n<2000 && q->state.load()==study::State::Drawing;++n) {
        begin(0,1011+n);Sleep(1);
    }
    expect(q->state.load()==study::State::Ready,"Pair did not drain");
    q->serve(3100);
    auto output=root/"pair-1000";
    auto matches=[&](const char* file,unsigned a,unsigned b,unsigned c,unsigned columns=17) {
        std::ifstream in(output/file,std::ios::binary);
        std::string line;
        for(auto& word:std::array<std::string,3>{"P6",std::to_string(columns)+" 3","255"}) if(!std::getline(in,line) || line!=word) return false;
        for(unsigned i=0;i<3*columns;i++) if(in.get()!=int(a) || in.get()!=int(b) || in.get()!=int(c)) return false;
        return in.get()==EOF;
    };
    const auto depthIs=[&](const char* name,float target){
        std::ifstream in(output/name,std::ios::binary);
        for(int i=0;i<3*17;++i) {
            float p=0;
            if(!in.read(reinterpret_cast<char*>(&p),sizeof(p)) || p!=target) return false;
        }
        return in.get()==EOF;
    };
    float scale=0,bias=0,end=0;
    std::ifstream projection(output/"surface.tsv");
    expect((projection>>scale>>bias>>end) && scale==1.0001f && bias==-.05f && end==.5f,
        "Coverage took the converted clip planes");
    projection.close();
    expect(depthIs("00-0-coverage.f32",.46875f) && depthIs("00-0-linked.f32",.25f) &&
           depthIs("00-0-readers.f32",.125f),"Wrong surface input or stale row padding");
    expect(fs::exists(output/"complete") && !fs::exists(output/"00-0-color.ppm") &&
           fs::file_size(output/"00-0-depth.f32")==204 &&
           matches("00-0-world.ppm",0x12,0x34,0x56) && matches("00-0-clean.ppm",0x45,0x67,0x89) &&
           matches("00-0-composed.ppm",0,255,0,9) &&
           matches("00-0-final.ppm",255,0,0) && matches("00-1-final.ppm",0,0,255),"Channel or surface mismatch");
    for(bool time:{true,false})for(unsigned level=3;level<=5;++level) {
        auto name=std::string(time?"sky-age-":"sky-light-")+std::to_string(level)+(time?".f32":".f16");
        std::ifstream in(output/name,std::ios::binary);
        const auto side=256u>>level;
        for(unsigned face=0;face<6;++face)for(unsigned n=0;n<side*side*(time?16u:8u);++n)
            expect(in.get()==int(level*8+face),"Sky subresource changed");
        expect(in.get()==EOF,"Sky staging padding");
    }
    arm("pair",4000);
    light.info.capturedMs=4001;
    begin(0,4010);r.end(ctx.Get(),left.Get(),0);
    ++light.info.generation;begin(1,4011);
    expect(!r.active() && q->state.load()==study::State::Failed,"Cross-map pair");
    q->serve(4050);
    expect(fs::exists(root/"pair-4000"/"incomplete") && !fs::exists(root/"pair-4000"/"00-0-world.ppm"),"Published partial image");
    arm("pair",5000);q->serve(35001);
    expect(!q->pending() && fs::exists(root/"pair-5000"/"incomplete"),"Unbounded pending request");
    {
        // Change the source target twice between captured draws. A
        // different target (e.g. another UI or temporary) is invisible.
        study::SurfaceLine line;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=5;d.Height=4;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11RenderTargetView> rt;
        expect(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&t)) &&
               SUCCEEDED(dev->CreateRenderTargetView(t.Get(),nullptr,&rt)),"Surface target");
        auto next=[&](unsigned value,uint64_t tick) {
            {std::ofstream file(root/"surface-line.once");file<<value<<"\n";}
            line.serve(root,tick);
        };
        next(1000,40000);
        expect(!line.interested(),"Invalid request");
        next(500,41000);
        expect(line.interested(),"Pending surface request");
        auto sample=[&](UINT count) {
            line.before(ctx.Get(),5,4,reinterpret_cast<uintptr_t>(rt.Get()),{777,11,9},count,ledger::Surface);
        };
        sample(400);
        ctx->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
        auto change=[&](unsigned value) {
            std::array<unsigned,5> bits;bits.fill(value);
            D3D11_BOX row{0,2,0,5,3,1};
            ctx->UpdateSubresource(t.Get(),0,&row,bits.data(),20,0);
        };
        const float zero[]={0,0,0,1};
        ctx->ClearRenderTargetView(rt.Get(),zero);
        // An early blend can be followed by many solid draws. Only
        // the final interval, from the replacement colour baseline,
        // may be measured. An abandoned overflow is harmless as well.
        change(0xffabcdef);
        for(unsigned i=0;i<2049;++i) sample(99);
        line.retire();
        line.retire();
        change(0xffff0000);sample(38);
        change(0xff00ff00);sample(57);
        change(0xff0000ff);line.seal(ctx.Get());
        ctx->ClearRenderTargetView(rt.Get(),zero);
        ctx->Flush();
        const auto out=root/"line-41000";
        for(unsigned i=0;i<1500 && !fs::exists(out/"complete");++i) {
            line.poll(ctx.Get());
            line.serve(root,41001+i);
            if(i>1) Sleep(1);
        }
        expect(fs::exists(out/"complete"),"Line never read back");
        {
            std::ifstream rgb(out/"surface.ppm",std::ios::binary);
            std::string header;
            std::getline(rgb,header);expect(header=="P6","Scan image");
            std::getline(rgb,header);expect(header=="5 3","Scan height");
            std::getline(rgb,header);expect(header=="255","Scan intensity");
            for(int row=0;row<3;++row) for(int col=0;col<5;++col) for(int ch=0;ch<3;++ch)
                expect(rgb.get()==(ch==row?255:0),"Scan content");
            expect(rgb.get()==EOF,"Scan padding");
        }
        next(200,45000);
        sample(91);line.poll(ctx.Get());line.serve(root,45100);
        expect(fs::exists(root/"line-45000"/"incomplete"),"Interrupted pass");
        next(100,45500);
        sample(12);line.retire();line.seal(ctx.Get());line.serve(root,45600);
        expect(fs::exists(root/"line-45500"/"incomplete"),"Empty final interval");
        next(0,46000);
        line.serve(root,76000);
        expect(fs::exists(root/"line-46000"/"incomplete"),"Expired scan");
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
    }
    fs::remove_all(root);
    std::puts("SceneRecord passed, idle and map safety, expiry, private source and distinct eye pixels.");
    return 0;
} catch(const std::exception& e){std::fprintf(stderr,"SceneRecord failed, %s\n",e.what());return 1;}
