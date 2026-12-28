// Fixed-forward calibration camera. Only geometry inside the forward
// frustum at each stop is admitted. The uncropped control is never cached.
#include "Scene.h"
#include "NativeStereo.h"
#include "EyeMetrics.h"
#include <d3dcompiler.h>
#include <cmath>
#include <cstdio>
#ifdef GW2VR_SIM_WALK
#include "WalkTelemetry.h"
namespace fake {
float yaw{};
float currentYaw() { return yaw; }
}
#endif

namespace {
using namespace vr;
using Microsoft::WRL::ComPtr;
using Vertex=Scene::CalibrationVertex;
constexpr unsigned W=896,H=800;
constexpr Lens lens{1.12f,.80f};
void expect(bool ok,const char* message) { if(!ok) throw std::runtime_error(message); }
std::vector<uint8_t> bytes(const void* data,size_t n) {
    const auto* first=static_cast<const uint8_t*>(data);
    return {first,first+n};
}
std::vector<uint8_t> shader(const char* code,const char* profile) {
    ComPtr<ID3DBlob> compiled,errors;
    if(FAILED(D3DCompile(code,strlen(code),nullptr,nullptr,nullptr,"main",profile,
       D3DCOMPILE_ENABLE_STRICTNESS,0,&compiled,&errors)))
        throw std::runtime_error(errors ? static_cast<const char*>(errors->GetBufferPointer()) : "Shader failed");
    return bytes(compiled->GetBufferPointer(),compiled->GetBufferSize());
}
struct World {
    const std::vector<Vertex> vertices=Scene::calibrationMesh();
    std::shared_ptr<Program> vs=std::make_shared<Program>();
    std::shared_ptr<Material> material=std::make_shared<Material>();
    ClipSource projection=ClipSource::perspective(lens,1,.055f,400.f);
    World() {
        vs->code=shader(R"(
         cbuffer Params:register(b0){float4 pos;float4 projection;}
         struct V{float4 clip:SV_Position;float3 tint:COLOR;float3 n:NORMAL;float3 p:TEXCOORD;};
         V main(float3 p:POSITION,float3 n:NORMAL,float3 tint:COLOR){
            float3 a=p-pos.xyz;float w=-a.z;
            V v;v.clip=float4(a.xy*projection.xy,w*projection.z+projection.w,w);
            v.tint=tint;v.n=n;v.p=p;return v;
         })","vs_5_0");
        auto& ps=*(material->program=std::make_shared<PixelProgram>());
        ps.textures=1;
        ps.code=shader(R"(
         Texture2D<float4> stone:register(t0);
         float4 main(float4 clip:SV_Position,float3 tint:COLOR,float3 n:NORMAL,float3 p:TEXCOORD):SV_Target{
            float3 base=tint*tint;
            if(tint.r<0){
               float2 q=p.xz*float2(1.34,2.5);q.x+=.5*fmod(floor(q.y),2);
               float2 f=abs(frac(q)-.5);
               base=stone.Load(int3((int2)floor(q)&3,0)).rgb;
               base*=1-.5*smoothstep(.47,.50,max(f.x,f.y));
               float r=abs(length(p.xz)-1.32);
               if(r<.2)base=r<.15?float3(.03,.20,.23):float3(.9,.5,.12);
            }
            float k=.48+.67*abs(dot(n,normalize(float3(-.68,.97,.38))));
            float fog=.55*(1-exp(-.015*max(0,length(p)-8)));
            return float4(lerp(base*k,float3(.51,.73,.9),fog),1);
         })","ps_5_0");
        auto& tex=*(material->textures[0]=std::make_shared<TransientImage>());
        tex.format=DXGI_FORMAT_R8G8B8A8_UNORM;
        tex.w=tex.h=4;tex.pitch=16;
        for(unsigned i=0;i<16;++i) {
            unsigned x=(i*13)%25;
            tex.pixels.insert(tex.pixels.end(),{uint8_t(146+x),uint8_t(111+x),uint8_t(81+x),255});
        }
    }
    std::unique_ptr<NativeStereo> build(ID3D11Device* dev,const good_render::Camera& cam,bool all=false) {
        const float p[]={cam.position[0],cam.position[1],-cam.position[2],0,
                         1/lens.tanX,1/lens.tanY,projection.zScale,projection.zBias};
        Snapshot s;s.vs=vs;s.material=material;s.cb=bytes(p,sizeof(p));
        s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0},
                  {"NORMAL",0,DXGI_FORMAT_R32G32B32_FLOAT,12},
                  {"COLOR",0,DXGI_FORMAT_R32G32B32_FLOAT,24}};
        s.stride=sizeof(Vertex);
        auto outside=[&](const Vertex& v) {
            const float x=v.xyz[0]-p[0],y=v.xyz[1]-p[1],z=p[2]-v.xyz[2];
            return int(z<.055f) | ((x<-lens.tanX*z)<<1) | ((x>lens.tanX*z)<<2) |
                   ((y<-lens.tanY*z)<<3) | ((y>lens.tanY*z)<<4);
        };
        std::vector<Vertex> selected;
        for(size_t i=0;i<vertices.size();i+=3) {
            if(!all && (outside(vertices[i])&outside(vertices[i+1])&outside(vertices[i+2]))) continue;
            for(size_t k=i;k<i+3;++k) {
                s.indices.push_back(UINT(selected.size()));selected.push_back(vertices[k]);
            }
        }
        s.vb=bytes(selected.data(),selected.size()*sizeof(Vertex));
        SurfaceMesh m;m.parts.push_back({0,projection});
        auto result=std::make_unique<NativeStereo>();
        result->init(dev,{s},m);
        expect(result->count()==1,"No material for calibration geometry");
        return result;
    }
};
} // namespace

int main() try {
#ifdef GW2VR_CAPTURE_ROOT
    if(auto error=vr::audit::storage::begin(GW2VR_CAPTURE_ROOT,GW2VR_SIM_EYE_PAIRS))
        throw std::runtime_error(error);
#endif
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
#ifdef GW2VR_SIM_WALK
    const auto driver=D3D_DRIVER_TYPE_WARP;
#else
    const auto driver=D3D_DRIVER_TYPE_HARDWARE;
#endif
    if(FAILED(D3D11CreateDevice(nullptr,driver,nullptr,0,nullptr,0,D3D11_SDK_VERSION,
                                 &dev,nullptr,&ctx)) || dev->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) return 77;
    World world;
    std::unique_ptr<NativeStereo> live;
    good_render::Camera prev{};
    uint64_t last=1000;
    for(int i=0;i<=20;++i) {
        good_render::Camera camera{};
        camera.front[2]=camera.up[1]=1;
        camera.position[0]=.85f;camera.position[1]=1.62f;camera.position[2]=-5.f+.5f*i;
        const auto t=1000+100*i;
        auto incoming=world.build(dev.Get(),camera);
        if(live) expect(incoming->rollAngles(*live,prev,last,camera,t),"Lost walking history");
        prev=camera;last=t;live=std::move(incoming);
    }
    expect(live->rollingViews()==2,"Expected two geometry keyframes");
    auto truth=world.build(dev.Get(),prev,true);
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> target;
    D3D11_TEXTURE2D_DESC d{};d.Width=W;d.Height=H;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.BindFlags=D3D11_BIND_RENDER_TARGET;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    expect(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&texture)) &&
           SUCCEEDED(dev->CreateRenderTargetView(texture.Get(),nullptr,&target)),"Target creation");
#ifdef GW2VR_SIM_WALK
    WalkTelemetry samples;
    std::string log;
    expect(WalkTelemetry::number(31,8)==-1 && WalkTelemetry::number(40,360)==132 &&
           WalkTelemetry::number(35,359)==-1 && WalkTelemetry::number(26,90)==26,
           "Late or missing angle mislabelled");
    for(int k : {0,6}) {
        auto key=std::to_string(100+k);
        fake::yaw=k*3.14159265f/6;
        for(unsigned side=0;side<2;++side) {
            Eye eye;
            eye.orientation[1]=std::sin(fake::yaw*.5f);eye.orientation[3]=std::cos(fake::yaw*.5f);
            eye.position[0]=(k==6?-1.f:1.f)*(side?.032f:-.032f);
            eye.right=1.12f;eye.left=-1.12f;eye.up=1;eye.down=-1;
            samples.start(ctx.Get(),target.Get(),W,H,*live,31,side,log);
            live->draw(ctx.Get(),target.Get(),W,H,eye,false,true,false,true);
            samples.finish(ctx.Get(),target.Get(),*live,side,1,true,{},monotonicMs(),last,31,log);
            EyeMetrics reference;
            reference.read(ctx.Get(),target.Get(),side);
            reference.record(k,side);
        }
        // Poll in the same order as a running session, with no new requests.
        const auto stop=GetTickCount64()+5000;
        const auto marker="Walk files "+key+" | complete";
        while(GetTickCount64()<stop && log.find(marker)==std::string::npos) {
            samples.start(ctx.Get(),target.Get(),W,H,*live,25,0,log);
            Sleep(1);
        }
        expect(log.find(marker)!=std::string::npos,"Asynchronous output did not complete");
        for(const auto* side:{"-L","-R"}) {
            auto ppm=[&](std::string id) {
                std::ifstream f(std::string(GW2VR_SIM_EYE_PAIRS)+"pose"+id+side+".ppm",std::ios::binary);
                expect(f.good(),"No eye image");
                return std::string(std::istreambuf_iterator<char>(f),{});
            };
            expect(ppm(key)==ppm(std::to_string(k)),"Asynchronous eye changed RGB");
            std::ifstream f(std::string(GW2VR_SIM_EYE_PAIRS)+"depth"+key+side+".bin",std::ios::binary);
            std::vector<float> z(size_t(W)*H*2);
            expect(bool(f.read(reinterpret_cast<char*>(z.data()),std::streamsize(z.size()*sizeof(float)))),"Depth file");
            size_t improved=0;
            for(size_t i=0;i<W*H;++i) {
                const float primary=z[i],combined=z[i+W*H];
                expect(combined>=primary && combined<=1.f && primary>=0.f,"Invalid native depth");
                if(combined>primary*1.02f) ++improved;
            }
            if(k==6) expect(improved>1000,"No retained rear geometry");
        }
    }
    std::puts("PASS: WARP matched asynchronous eye colors, compared native depths before/after history.");
#else
    for(int i=0;i<12;++i) {
        const auto a=i*3.14159265f/6;
        const auto sn=std::sin(a),cs=std::cos(a);
        for(unsigned side=0;side<2;++side) {
            Eye eye;
            eye.orientation[1]=-std::sin(a*.5f);eye.orientation[3]=std::cos(a*.5f);
            const auto ipd=side?.032f:-.032f;
            eye.position[0]=cs*ipd;eye.position[2]=sn*ipd;
            eye.right=1.12f;eye.left=-1.12f;eye.up=1;eye.down=-1;
            for(int pass=0;pass<3;++pass) {
                auto& renderer=pass==2?*truth:*live;
                renderer.draw(ctx.Get(),target.Get(),W,H,eye,false,true,false,pass!=0);
                expect(renderer.submission().merged==(pass==1?2u:0u),"Unexpected retained draws");
#ifdef GW2VR_SIM_EYE_PAIRS
                EyeMetrics metric;metric.read(ctx.Get(),target.Get(),side);metric.record(pass*12+i,side);
#endif
            }
        }
    }
    std::puts("PASS: 10 m walk, fixed direction, two previous views, 12 stereo headings with and without history and full-scene control.");
#endif
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
