// Timing on the same opaque pre-HUD input, at its actual capture size.
// Default: wall time for a warmed WARP eye, excluding shader creation,
// file reads, initial uploads, measurement and readback. With --gpu,
// measure the shared lighting work and one eye separately with timestamps.
// With --gpu the last column is the second eye of the same capture, which
// reuses the sky work of the first. A pair is the sum of both columns.
// --all-sky first looks around, so the sky memory covers all directions.
// --gpu-spaced isolates successive eyes by two seconds, including warmup.
// Neither mode measures a complete game frame or headset FPS.
// GW2VR_COST_OPTICS=1 isolates one fresh source separation and two
// independent final resolves of the recorded left image. This omits
// geometry and optional live coverage lists. Never treat it as a pair
// of images observed in the headset.
// Environment: GW2VR_SWITCH_OFF=<live switch> runs with that switch off,
// GW2VR_COST_HASH=1 prints hashes of the first and last lit eyes on stderr,
// GW2VR_COST_DUMP=<file> also writes its pixels.
// GW2VR_COST_PIXELS=1 counts the pixel programs the card ran for one eye,
// GW2VR_COST_COMBINED=1 lights with the general program (no water or glass).
// GW2VR_COST_REPEAT=1 times the second pair of a scene: the first, which may
// leave something for the others, is drawn before the clock starts.
// GW2VR_COST_SCENERY=0,1,2 uses the shipping direct, per-scene or adaptive
// lighting path. GW2VR_COST_AGE sets the interval in ms. GW2VR_COST_TURN
// (degrees), MOVE (metres) and LENS (left,right,down,up[,degrees]) exercise
// motion using the handover/light-tool recorded depth interpolation.
// --compare runs both lighting programs on the same input in alternating
// order. --combined forces the ordinary water path as a negative control.
// --level 1..3 shades only the circle of that dynamic resolution level
// (DynamicLevels.h); its world size is given with --scale. --save writes the
// last eye as shown in the headset, every fourth pixel, as a PPM file.
// GW2VR_COST_FLOW=1 allows temporal reprojection between equal-pose timed
// samples by advancing their capture times by 32 ms per source scene.
// GW2VR_COST_INCIDENT=1 also binds the recorded G-buffer, lamps,
// shadow atlas, previous exposures and surface directions. Report
// separately from the original unlit-input benchmark. As before, each
// column shades the recorded left view, to separate the cost of reuse.
#define GW2VR_TEST_MIRROR_INPUTS
#define GW2VR_COMPARE_LIGHTING
#define GW2VR_SKY_AUDIT
#if defined(GW2VR_TEST_SPARSE_LIGHT) && defined(GW2VR_FIXED_SHADERS)
// The generated lighting table is private to this executable. Only for
// --sparse-auto, the lens vertex shader fetches the same 64 rectangles
// from a CS output instead of a CPU-created immutable constant buffer.
// The reference path and every pixel and recovery program stay as baked.
#include <d3d11.h>
#include <d3dcompiler.h>
#include <wrl/client.h>
#include <cstring>
#include <new>
#include <stdexcept>
#define lighting originalLighting
#include "FixedStereoShaders.h"
#undef lighting
namespace vr::baked {
inline bool automaticCover{};
inline Microsoft::WRL::ComPtr<ID3DBlob> lighting(const char* name,const char* profile) {
    if(!automaticCover || std::strcmp(name,"lensVS") || std::strcmp(profile,"vs_5_0"))
        return originalLighting(name,profile);
    static constexpr char source[]=R"hlsl(
Texture2D<float4> bands:register(t8);
float4 lensVS(uint id:SV_VertexID):SV_Position {
    float4 r=bands.Load(int3(id/6,0,0));
    uint tri=id%6,j=tri%3;
    float2 st=float2(j&1,j>>1);
    if(tri>=3)st=1-st;
    return float4(lerp(r.xy,r.zw,st)*float2(2,-2)+float2(-1,1),0,1);
}
)hlsl";
    Microsoft::WRL::ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(source,sizeof(source)-1,"GPU cover",nullptr,nullptr,name,profile,
                         D3DCOMPILE_ENABLE_STRICTNESS|D3DCOMPILE_OPTIMIZATION_LEVEL3,0,&code,&errors)))
        throw std::runtime_error(errors?static_cast<const char*>(errors->GetBufferPointer()):"GPU cover VS");
    return code;
}
}
#endif
#include "LitStereo.h"
#include "DynamicLevels.h"
#include "OcclusionTrial.h"
#ifdef GW2VR_TEST_SPARSE_LIGHT
#include "ShaderCache.h"
#include "GazeLightCost.h"
#endif
#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <memory>
#include <sstream>
#include <stdexcept>
#include <vector>
#ifdef GW2VR_TEST_SPARSE_LIGHT
#include "ShaderCache.h"
#endif

namespace {
using namespace vr;
using Clock=std::chrono::steady_clock;
void require(bool ok,const char* reason) {if(!ok) throw std::runtime_error(reason);}
#ifdef GW2VR_TEST_SPARSE_LIGHT
#include "SparseLight.h"
#include "SparseLightRecover.h"
#include "ResidualLight.h"
#include "LightCompletion.h"
#if __has_include("LightPartition.h")
#include "LightPartition.h"
#define GW2VR_COST_HAS_PARTITION
#endif
#endif
std::istringstream row(const char* name,unsigned id,bool stereo) {
    std::ifstream f(name);
    for(std::string line;std::getline(f,line);) {
        std::istringstream s(line);
        unsigned pose,eye;
        if(s>>pose && pose==id && (!stereo || ((s>>eye) && !eye))) return s;
    }
    throw std::runtime_error("Missing eye metadata");
}
struct Cost {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Query> done;
    ComPtr<ID3D11Query> interval,stamp[5];
    LitStereo candidate;
    std::unique_ptr<LitStereo> general;
    LevelRim rim;
    unsigned level{};
    const bool skyCheck=std::getenv("GW2VR_COST_SKY")!=nullptr;
    bool occlusion{},optics{};
#ifdef GW2VR_TEST_SPARSE_LIGHT
    gaze_cost::Comparison gaze;
    bool sparse{},sparseAuto{},sparseRecover{},sparseTaps{},residual{},queue{},partition{},sparseFailed{};
#endif
    std::string save;
    explicit Cost(bool hardware) {
        check(D3D11CreateDevice(nullptr,hardware?D3D_DRIVER_TYPE_HARDWARE:D3D_DRIVER_TYPE_WARP,nullptr,
            hardware?0u:UINT(D3D11_CREATE_DEVICE_PREVENT_INTERNAL_THREADING_OPTIMIZATIONS),nullptr,0,D3D11_SDK_VERSION,
            &device,nullptr,&ctx),"Lighting device");
        if(std::getenv("GW2VR_COST_META")) {
            ComPtr<IDXGIDevice> dx;
            ComPtr<IDXGIAdapter> gpu;
            DXGI_ADAPTER_DESC info{};
            check(device.As(&dx),"DXGI device");
            check(dx->GetAdapter(&gpu),"DXGI adapter");
            check(gpu->GetDesc(&info),"DXGI adapter description");
            std::fprintf(stderr,"adapter %04x:%04x memory %llu level %x\n",info.VendorId,
                         info.DeviceId,static_cast<unsigned long long>(info.DedicatedVideoMemory),
                         static_cast<unsigned>(device->GetFeatureLevel()));
        }
        candidate.init(device.Get());
        D3D11_QUERY_DESC d{D3D11_QUERY_EVENT};
        check(device->CreateQuery(&d,&done),"completion query");
        if(hardware) {
            d.Query=D3D11_QUERY_TIMESTAMP_DISJOINT;
            check(device->CreateQuery(&d,&interval),"timing interval");
            d.Query=D3D11_QUERY_TIMESTAMP;
            for(auto& q:stamp) check(device->CreateQuery(&d,&q),"GPU timestamp");
        }
    }
    void finish() {
        ctx->End(done.Get());
        ctx->Flush();
        const auto limit=Clock::now()+std::chrono::seconds(20);
        for(;;) {
            auto hr=ctx->GetData(done.Get(),nullptr,0,D3D11_ASYNC_GETDATA_DONOTFLUSH);
            if(hr==S_OK) return;
            require(hr==S_FALSE && Clock::now()<limit,"device completion");
            SwitchToThread();
        }
    }
    ComPtr<ID3D11Texture2D> texture(UINT w,UINT h,DXGI_FORMAT fmt,UINT bind,const void* pixels=nullptr) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.SampleDesc.Count=d.ArraySize=1;d.BindFlags=bind;d.Format=fmt;
        D3D11_SUBRESOURCE_DATA initial{pixels,w*4};
        ComPtr<ID3D11Texture2D> tex;
        check(device->CreateTexture2D(&d,pixels?&initial:nullptr,&tex),"timing texture");
        return tex;
    }
    ComPtr<ID3D11ShaderResourceView> srv(ID3D11Texture2D* tex,DXGI_FORMAT fmt) {
        D3D11_SHADER_RESOURCE_VIEW_DESC d{};
        d.ViewDimension=D3D11_SRV_DIMENSION_TEXTURE2D;d.Texture2D.MipLevels=1;d.Format=fmt;
        ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateShaderResourceView(tex,&d,&view),"timing input");return view;
    }
    // Recreate the selected world pixel centres in the archived
    // geometry and its matching depth. This measures shader work. It
    // cannot reproduce the subpixel visibility of a fresh raster.
    template<class T>
    static void selectCentres(std::vector<T>& input,unsigned w,unsigned h,unsigned side) {
        if(!side)return;
        require(w==h && side<=w,"Expected a square, equal or larger recorded eye");
        for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x){
            const unsigned i=(2*x+1)*w/(2*side),j=(2*y+1)*h/(2*side);
            input[y*side+x]=input[j*w+i];
        }
    }
    // A/B readback is opt-in, local to this executable and outside the
    // timestamp interval. Include alpha and the exact reversed depth bits.
    std::vector<uint32_t> image(ID3D11Texture2D* source) {
        D3D11_TEXTURE2D_DESC d{};
        source->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        d.BindFlags=d.MiscFlags=0;
        ComPtr<ID3D11Texture2D> copy;
        check(device->CreateTexture2D(&d,nullptr,&copy),"comparison surface");
        const size_t words=d.Format==DXGI_FORMAT_R32G32B32A32_FLOAT?4:1;
        std::vector<uint32_t> data(size_t(d.Width)*d.Height*words);
        ctx->CopyResource(copy.Get(),source);
        finish();
        D3D11_MAPPED_SUBRESOURCE m{};
        check(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m),"comparison read");
        for(UINT y=0;y<d.Height;++y)
            std::memcpy(data.data()+y*d.Width*words,static_cast<const uint8_t*>(m.pData)+size_t(y)*m.RowPitch,d.Width*4*words);
        ctx->Unmap(copy.Get(),0);
        return data;
    }
    static uint64_t pixelHash(const std::vector<uint32_t>& pixels) noexcept {
        uint64_t result=1469598103934665603ull;
        for(uint32_t v:pixels) {result^=v;result*=1099511628211ull;}
        return result;
    }
    void run(unsigned id,unsigned count,unsigned world,unsigned display,bool spaced,bool compare,bool combined,bool allSky) {
        std::string prefix=(id<10?"0":"")+std::to_string(id)+"-0-";
        Sample scene{};
        scene.separated=true;
        auto& s=scene.info;
        int mode;
        auto a=row("eyes.tsv",id,true),b=row("camera.tsv",id,false);
        Eye eye{};
        a>>s.sequence>>s.width>>s.height>>s.zFar>>s.lens.tanX>>s.lens.tanY>>scene.effectSlope>>scene.effectOffset;
        for(auto& q:eye.orientation) a>>q;
        for(auto& p:eye.position) a>>p;
        a>>eye.left>>eye.right>>eye.down>>eye.up>>mode;
        b>>s.camera.position[1];
        for(unsigned i=0;i<3;i++) b>>s.camera.front[i];
        for(unsigned i=0;i<3;i++) b>>s.camera.up[i];
        b>>s.camera.position[0]>>s.camera.position[2]>>s.capturedMs;
        require(a && b && mode>=4 && mode<=6 && s.capturedMs && s.sequence,"incomplete timed pose");
        const auto* cover=rim.select(DynamicLevel::of(level),eye.left,eye.right,eye.down,eye.up,nullptr);
#ifdef GW2VR_TEST_SPARSE_LIGHT
        sparse_light::Pixels fixture; // original upload bytes, no GPU readback to construct the edits
#endif
        std::fprintf(stderr,"level %u shades %.1f %% of the eye\n",level,cover?100*cover->fraction:100.f);
        auto color=[&](const char* file,UINT& w,UINT& h,DXGI_FORMAT fmt) {
            std::ifstream f(prefix+file,std::ios::binary);std::string magic;
            unsigned x=0,y=0,maximum=0;
            f>>magic>>x>>y>>maximum;
            require(f && f.get()=='\n' && maximum==255 && magic=="P6" && x && y && x<=4096 && y<=4096 &&
                    (!w || x==w) && (!h || y==h),"colour input");
            w=x;h=y;
            std::vector<uint8_t> pixels(size_t(w)*h*3);
            require(bool(f.read(reinterpret_cast<char*>(pixels.data()),pixels.size())),"short colour");
            std::vector<uint32_t> rgba(size_t(w)*h);
            for(size_t i=0;i<rgba.size();i++)
                rgba[i]=0xff000000u|pixels[i*3]|(pixels[i*3+1]<<8)|(pixels[i*3+2]<<16);
            if(fmt==DXGI_FORMAT_R8G8B8A8_TYPELESS) {
                ComPtr<ID3D11UnorderedAccessView> uav;
                require(LitStereo::incidentTexture(device.Get(),w,h,scene.world,uav,rgba.data()),"incident texture");
                return ComPtr<ID3D11Texture2D>{};
            }
            selectCentres(rgba,w,h,world);
#ifdef GW2VR_TEST_SPARSE_LIGHT
            if(sparseAuto) {
                if(!std::strcmp(file,"native.ppm")) fixture.c=rgba;
                if(!std::strcmp(file,"eye-directions.ppm")) fixture.n=rgba;
            }
#endif
            return texture(world?world:w,world?world:h,fmt,D3D11_BIND_SHADER_RESOURCE,rgba.data());
        };
        auto depth=[&](const char* file,UINT w,UINT h,DXGI_FORMAT fmt,unsigned select=0) {
            std::ifstream f(prefix+file,std::ios::binary);
            std::vector<float> d(size_t(w)*h);
            require(bool(f.read(reinterpret_cast<char*>(d.data()),d.size()*sizeof(float))),"short depth");
            selectCentres(d,w,h,select);
#ifdef GW2VR_TEST_SPARSE_LIGHT
            if(sparseAuto && !std::strcmp(file,"native-depth.f32")) {
                fixture.z.resize(d.size());
                std::memcpy(fixture.z.data(),d.data(),d.size()*sizeof(float));
            }
#endif
            return texture(select?select:w,select?select:h,fmt,D3D11_BIND_SHADER_RESOURCE,d.data());
        };
        constexpr auto rgb=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        constexpr auto zf=DXGI_FORMAT_R32_FLOAT;
        constexpr auto bits=DXGI_FORMAT_R32_TYPELESS;
        if(optics) {
            require(!occlusion && !world && !display && !compare && !allSky && !level && save.empty(),
                    "Measure optics at original capture size on its own");
            constexpr auto code=DXGI_FORMAT_R8G8B8A8_UNORM;
            scene.separated=false;
            auto source=[&](const char* file){return srv(color(file,s.width,s.height,code).Get(),code);};
            scene.world=source("world.ppm");
            scene.opaqueColor=source("before.ppm");
            scene.surfaceColor=source("after.ppm");
            scene.depth=srv(depth("depth.f32",s.width,s.height,zf).Get(),zf);
            UINT w=0,h=0;
            auto previous=srv(color("composed.ppm",w,h,rgb).Get(),rgb);
            auto output=texture(w,h,rgb,D3D11_BIND_RENDER_TARGET);
            ComPtr<ID3D11RenderTargetView> target;
            check(device->CreateRenderTargetView(output.Get(),nullptr,&target),"Optics result");
            for(unsigned step=0;step<count+2;step++) {
                if(spaced) Sleep(2000);
                Sample frame=scene;
                frame.info.sequence+=step;
                frame.info.capturedMs+=step*33;
                finish();
                const auto start=Clock::now();
                if(interval) {ctx->Begin(interval.Get());ctx->End(stamp[0].Get());}
                require(candidate.separate(ctx.Get(),frame) && frame.displayCurve,"Optical separation");
                require(bool(frame.displayBloom)==switches::eyeBloom.on(),"Missing optical fit");
                if(interval) ctx->End(stamp[1].Get());
                for(unsigned j=0;j<2;++j) {
                    candidate.resolveWorld(ctx.Get(),target.Get(),w,h,previous.Get(),w,h,frame.displayCurve.Get(),
                                           frame.displayBloom.Get(),eye,s.lens);
                    if(interval) ctx->End(stamp[2+j].Get());
                    if(!step && !j && std::getenv("GW2VR_COST_HASH"))
                        std::fprintf(stderr,"first pose %u color %016llx depth none\n",id,
                                     static_cast<unsigned long long>(pixelHash(image(output.Get()))));
                }
                if(interval) ctx->End(interval.Get());
                finish();
                if(step<2) continue;
                if(!interval) {
                    const auto ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
                    std::printf("%u,%u,%u,%u,%.4f\n",id,w,h,step-2,ms);
                } else {
                    D3D11_QUERY_DATA_TIMESTAMP_DISJOINT clock{};
                    require(ctx->GetData(interval.Get(),&clock,sizeof clock,0)==S_OK && !clock.Disjoint && clock.Frequency,
                            "Interrupted optical clock");
                    UINT64 t[4]{};
                    for(unsigned j=0;j<4;++j)
                        require(ctx->GetData(stamp[j].Get(),&t[j],sizeof(t[j]),0)==S_OK && (!j || t[j]>=t[j-1]),
                                "Unavailable optical stamp");
                    const double k=1000./double(clock.Frequency);
                    std::printf("%u,%u,%u,%u,%.4f,%.4f,%.4f\n",id,w,h,step-2,(t[1]-t[0])*k,(t[2]-t[1])*k,(t[3]-t[2])*k);
                }
            }
            // Only the first warm-up and the end of the run use readback.
            if(std::getenv("GW2VR_COST_HASH"))
                std::fprintf(stderr,"hash pose %u color %016llx depth none\n",id,
                             static_cast<unsigned long long>(pixelHash(image(output.Get()))));
            return;
        }
        color("clean.ppm",s.width,s.height,DXGI_FORMAT_R8G8B8A8_TYPELESS);
        scene.depth=srv(depth("depth.f32",s.width,s.height,zf).Get(),zf);
        UINT w=0,h=0;
        auto native=color("native.ppm",w,h,rgb);
        auto nz=depth("native-depth.f32",w,h,bits,world);
        // A recorded picture between its pixels, for the pictures of an earlier eye. Depth
        // is reciprocal, so it is flat on a plane. Across an outline: false, the caller
        // takes the nearest pixel. The nearest everywhere would shift flat ground by half
        // a pixel, and where two fall on one leave a grid that no real picture has.
        const bool rough=std::getenv("GW2VR_COST_ROUGH")!=nullptr;
        const auto between=[rough](const std::vector<uint32_t>& px,const std::vector<uint32_t>& dz,UINT side,UINT rows,
                                   float u,float v,uint32_t& colour,float& d) {
            const int i=int(std::floor(u)),j=int(std::floor(v));
            if(rough || i<0 || j<0 || i+1>=int(side) || j+1>=int(rows)) return false;
            const float fx=u-i,fy=v-j,share[4]{(1-fx)*(1-fy),fx*(1-fy),(1-fx)*fy,fx*fy};
            float z4[4],sum=0,lo=1e9f,hi=0,rgb[3]{};
            for(int n=0;n<4;++n) {
                const size_t at=size_t(j+(n>>1))*side+i+(n&1);
                std::memcpy(&z4[n],&dz[at],4);
                sum+=share[n]*z4[n];lo=std::min(lo,z4[n]);hi=std::max(hi,z4[n]);
                for(int k=0;k<3;++k) rgb[k]+=share[n]*float(px[at]>>(8*k)&255);
            }
            if(!(lo>0) || hi>lo*1.05f) return false;
            d=sum;colour=0xff000000u;
            for(int k=0;k<3;++k) colour|=uint32_t(rgb[k]+.5f)<<(8*k);
            return true;
        };
        if(const char* lens=std::getenv("GW2VR_COST_LENS")) {
            float l,r,b,t,out=0;
            require(std::sscanf(lens,"%f,%f,%f,%f,%f",&l,&r,&b,&t,&out)>=4 && l<r && b<t,"lens: left,right,down,up tangents[,degrees turned to the left]");
            const float half=.5f*out*.0174533f,qy=std::sin(half),qw=std::cos(half),co=std::cos(2*half),si=std::sin(2*half);
            const float o[4]{eye.orientation[0],eye.orientation[1],eye.orientation[2],eye.orientation[3]};
            const float now[4]{o[0]*qw-o[2]*qy,o[1]*qw+o[3]*qy,o[2]*qw+o[0]*qy,o[3]*qw-o[1]*qy};
            const UINT side=world?world:w,rows=world?world:h;
            const auto px=image(native.Get()),dz=image(nz.Get());
            std::vector<uint32_t> shown(size_t(side)*rows,0xff000000u);
            std::vector<float> deep(size_t(side)*rows);
            size_t empty=0;
            for(UINT y=0;y<rows;++y) for(UINT x=0;x<side;++x) {
                const float a=l+(r-l)*(x+.5f)/side,e=t+(b-t)*(y+.5f)/rows,dx=co*a-si,ahead=si*a+co;
                const float u=(dx/ahead-eye.left)/(eye.right-eye.left)*side-.5f,v=(eye.up-e/ahead)/(eye.up-eye.down)*rows-.5f;
                const int i=int(std::floor(u+.5f)),j=int(std::floor(v+.5f));
                if(!(ahead>.05f) || i<0 || j<0 || i>=int(side) || j>=int(rows)) {++empty;continue;}
                const size_t to=size_t(y)*side+x,from=size_t(j)*side+i;
                float d;std::memcpy(&d,&dz[from],4);
                shown[to]=px[from];
                between(px,dz,side,rows,u,v,shown[to],d);
                deep[to]=d*ahead;
            }
            std::fprintf(stderr,"lens %s: %.1f %% of it was not recorded\n",lens,100.*double(empty)/double(deep.size()));
            native=texture(side,rows,rgb,D3D11_BIND_SHADER_RESOURCE,shown.data());
            nz=texture(side,rows,bits,D3D11_BIND_SHADER_RESOURCE,deep.data());
            std::copy(now,now+4,eye.orientation);
            eye.left=l;eye.right=r;eye.down=b;eye.up=t;
        }
        const float turn=std::getenv("GW2VR_COST_TURN")?float(std::atof(std::getenv("GW2VR_COST_TURN")))*.0174533f:0.f;
        Eye earlier=eye;
        ComPtr<ID3D11Texture2D> nativeThen,nzThen;
        if(turn!=0) {
            // Eye axes: x right, y up, z backward. The turn is about the eye's own y.
            const float half=.5f*turn,qy=std::sin(half),qw=std::cos(half);
            const auto* o=eye.orientation;
            const float was[4]{o[0]*qw-o[2]*qy,o[1]*qw+o[3]*qy,o[2]*qw+o[0]*qy,o[3]*qw-o[1]*qy};
            std::copy(was,was+4,earlier.orientation);
            const UINT side=world?world:w,rows=world?world:h;
            const auto px=image(native.Get()),dz=image(nz.Get());
            std::vector<uint32_t> then(size_t(side)*rows,0xff000000u);
            std::vector<float> thenZ(size_t(side)*rows);
            const float c=std::cos(turn),sn=std::sin(turn);
            for(UINT y=0;y<rows;++y) for(UINT x=0;x<side;++x) {
                const float a=eye.left+(eye.right-eye.left)*(x+.5f)/side,b=eye.up+(eye.down-eye.up)*(y+.5f)/rows;
                // The direction (a,b,-1) of the earlier eye in the axes of the recorded one.
                const float dx=c*a-sn,dz1=-sn*a-c;
                if(!(dz1<-.05f)) continue;
                const float u=dx/-dz1,v=b/-dz1;
                const int i=int(std::floor((u-eye.left)/(eye.right-eye.left)*side)),j=int(std::floor((eye.up-v)/(eye.up-eye.down)*rows));
                if(i<0 || j<0 || i>=int(side) || j>=int(rows)) continue;
                float d;std::memcpy(&d,&dz[size_t(j)*side+i],4);
                then[size_t(y)*side+x]=px[size_t(j)*side+i];
                between(px,dz,side,rows,(u-eye.left)/(eye.right-eye.left)*side-.5f,(eye.up-v)/(eye.up-eye.down)*rows-.5f,then[size_t(y)*side+x],d);
                thenZ[size_t(y)*side+x]=d*-dz1; // the axial distance is that much shorter
            }
            nativeThen=texture(side,rows,rgb,D3D11_BIND_SHADER_RESOURCE,then.data());
            nzThen=texture(side,rows,bits,D3D11_BIND_SHADER_RESOURCE,thenZ.data());
        }
        const float back=std::getenv("GW2VR_COST_MOVE")?float(std::atof(std::getenv("GW2VR_COST_MOVE"))):0.f;
        if(back>0) {
            require(turn==0,"turn or move, not both");
            // The eye's own backward axis in the axes of the capture.
            const auto* q=eye.orientation;
            const float axis[3]{2*(q[0]*q[2]+q[3]*q[1]),2*(q[1]*q[2]-q[3]*q[0]),1-2*(q[0]*q[0]+q[1]*q[1])};
            for(int k=0;k<3;++k) earlier.position[k]+=back*axis[k];
            const UINT side=world?world:w,rows=world?world:h;
            const auto px=image(native.Get()),dz=image(nz.Get());
            std::vector<uint32_t> then(size_t(side)*rows,0xff000000u);
            std::vector<float> thenZ(size_t(side)*rows);
            // Everything gets smaller, so no surface tears. The sky stays where it is.
            for(int pass=0;pass<2;++pass) for(UINT y=0;y<rows;++y) for(UINT x=0;x<side;++x) {
                const size_t from=size_t(y)*side+x;
                float d;std::memcpy(&d,&dz[from],4);
                if(!(d>0)) {if(!pass) then[from]=px[from];continue;}
                if(!pass) continue;
                const float a=eye.left+(eye.right-eye.left)*(x+.5f)/side,b=eye.up+(eye.down-eye.up)*(y+.5f)/rows;
                const float away=.08f/d,scale=away/(away+back);
                const int i=int(std::floor((a*scale-eye.left)/(eye.right-eye.left)*side)),j=int(std::floor((eye.up-b*scale)/(eye.up-eye.down)*rows));
                if(i<0 || j<0 || i>=int(side) || j>=int(rows)) continue;
                const size_t to=size_t(j)*side+i;
                if(d*scale>thenZ[to]) {thenZ[to]=d*scale;then[to]=px[from];}
            }
            // GW2VR_COST_ROUGH=1 leaves the nearest pixels, to see what they do.
            if(!rough) for(UINT y=0;y<rows;++y) for(UINT x=0;x<side;++x) {
                const size_t to=size_t(y)*side+x;
                if(!(thenZ[to]>0)) continue;
                const float a=eye.left+(eye.right-eye.left)*(x+.5f)/side,b=eye.up+(eye.down-eye.up)*(y+.5f)/rows;
                float reach=.08f/thenZ[to]-back,d=0;
                uint32_t colour=0;
                bool whole=reach>.01f;
                for(int k=0;k<6 && whole;++k) {
                    const float grow=(reach+back)/reach;
                    whole=between(px,dz,side,rows,(a*grow-eye.left)/(eye.right-eye.left)*side-.5f,
                                  (eye.up-b*grow)/(eye.up-eye.down)*rows-.5f,colour,d);
                    if(whole) reach=.08f/d;
                }
                if(whole) {thenZ[to]=.08f/(reach+back);then[to]=colour;}
            }
            nativeThen=texture(side,rows,rgb,D3D11_BIND_SHADER_RESOURCE,then.data());
            nzThen=texture(side,rows,bits,D3D11_BIND_SHADER_RESOURCE,thenZ.data());
        }
        auto ref=color("reference.ppm",w,h,rgb);
        auto rz=srv(depth("reference-depth.f32",w,h,zf,world).Get(),zf);
        if(world)w=h=world;
        const bool scaled=display && world<display;
        auto rt=texture(w,h,rgb,D3D11_BIND_RENDER_TARGET|(scaled?UINT(D3D11_BIND_SHADER_RESOURCE):0u));
        ComPtr<ID3D11ShaderResourceView> lower;
        ComPtr<ID3D11RenderTargetView> output;
        ComPtr<ID3D11Texture2D> eyeTarget;
        if(scaled){
            lower=srv(rt.Get(),rgb);
            eyeTarget=texture(display,display,rgb,D3D11_BIND_RENDER_TARGET);
            check(device->CreateRenderTargetView(eyeTarget.Get(),nullptr,&output),"display target");
        }
        auto z=texture(w,h,bits,D3D11_BIND_DEPTH_STENCIL|D3D11_BIND_SHADER_RESOURCE);
        auto in=srv(z.Get(),zf);
        ComPtr<ID3D11RenderTargetView> target;
        check(device->CreateRenderTargetView(rt.Get(),nullptr,&target),"timing target");
        D3D11_DEPTH_STENCIL_VIEW_DESC desc{};
        desc.ViewDimension=D3D11_DSV_DIMENSION_TEXTURE2D;desc.Format=DXGI_FORMAT_D32_FLOAT;
        ComPtr<ID3D11DepthStencilView> depthTarget;
        check(device->CreateDepthStencilView(z.Get(),&desc,&depthTarget),"timing DSV");
        if(compare && !general) {
            general=std::make_unique<LitStereo>();
            general->init(device.Get());
            general->useGeneralLighting=!skyCheck;
#ifdef GW2VR_TEST_SPARSE_LIGHT
            if(gaze.active())general->useGeneralLighting=false;
#endif
            if(skyCheck)general->serialSkyControl(device.Get());
        }
        const bool incident=std::getenv("GW2VR_COST_INCIDENT")!=nullptr;
        ShineInput inputs[2]{};
        ComPtr<ID3D11ShaderResourceView> directions,refDirections;
        if(incident) {
            require(!world && !display && !allSky && !nativeThen,
                    "incident timing requires an unscaled capture at the original pose");
            constexpr auto normal=DXGI_FORMAT_R8G8B8A8_UNORM;
            if(std::filesystem::exists(prefix+"eye-directions.ppm"))
                directions=srv(color("eye-directions.ppm",w,h,normal).Get(),normal);
            if(std::filesystem::exists(prefix+"reference-directions.ppm"))
                refDirections=srv(color("reference-directions.ppm",w,h,normal).Get(),normal);
            const auto sourceNormals=prefix+"normal-bgra.bgra";
            auto load=[&](LitStereo& light,ShineInput& input) {
                require(light.replayInputs.load(device.Get(),s,prefix+"incident.bin",input,
                        std::filesystem::exists(sourceNormals)?sourceNormals:""),
                        "incident file does not match this lighting capture");
                if(!occlusion && std::filesystem::exists(prefix+"lights.bin"))
                    require(light.replayLights.load(device.Get(),s,w,h,prefix+"lights.bin"),
                            "history does not match this lighting capture");
            };
            load(candidate,inputs[0]);
            if(compare) load(*general,inputs[1]);
            if(inputs[0].normals) scene.observerLight=true;
            std::fprintf(stderr,"incident inputs, lamps %d, eye/source/replayed directions %d/%d/%d, history %d\n",
                         !!inputs[0].light,!!directions,!!inputs[0].normals,!!refDirections,
                         !occlusion && std::filesystem::exists(prefix+"lights.bin"));
        }
        auto measure=[&](LitStereo& light) {
            bool submitted=false;
            require(light.measureReference(ctx.Get(),target.Get(),w,h,scene,[&](auto* view,const auto&){
                submitted=true;
                ComPtr<ID3D11Resource> t;view->GetResource(&t);
                ctx->CopyResource(t.Get(),ref.Get());
                return LitStereo::ReferenceBuffers(rz.Get(),refDirections.Get());
            },inputs[&light==&candidate?0:1]) && submitted,"missing or reused timing reference");
            if(incident && inputs[0].light && switches::trueLight.on())
                require(light.usesTrueLight(),"measured light did not include recorded lamps");
        };
        if(!interval) {
            measure(candidate);
            if(compare) measure(*general);
        }
        // GW2VR_COST_COMBINED=1: the general program, as in a scene without water or glass.
        if(std::getenv("GW2VR_COST_COMBINED")) combined=true;
        const auto layer=!combined && (incident?candidate.replayInputs.glass():
                                                std::filesystem::exists(prefix+"refracted-depth.f32"))
            ?LitStereo::Layer::OpaqueBeforeRefraction:LitStereo::Layer::Combined;
        const unsigned choices=compare?2:1;
#ifdef GW2VR_TEST_SPARSE_LIGHT
        if(gaze.active()) {
            require(compare && interval && !occlusion && !scaled && !sparse && !residual && !allSky &&
                    !skyCheck && !level && save.empty() && !nativeThen,"Gaze trial requires ordinary --gpu --compare");
            gaze.prepare(device.Get(),candidate,layer==LitStereo::Layer::OpaqueBeforeRefraction);
        }
#endif
        if(allSky) {
            const auto game=s.camera;
            constexpr float looks[][2]={{0,0},{1.05f,0},{2.09f,0},{3.14f,0},{4.19f,0},{5.24f,0},{0,1.4f},{1.57f,1.4f},{0,-1.4f},{1.57f,-1.4f},
                                       {.5f,.8f},{1.55f,.8f},{2.6f,.8f},{3.6f,.8f},{4.7f,.8f},{5.7f,.8f},{.5f,-.8f},{1.55f,-.8f},{2.6f,-.8f},{3.6f,-.8f},{4.7f,-.8f},{5.7f,-.8f}};
            for(auto& a:looks) {
                const float c=std::cos(a[1]),t=std::sin(a[1]);
                s.camera.front[0]=std::sin(a[0])*c;s.camera.front[1]=t;s.camera.front[2]=std::cos(a[0])*c;
                s.camera.up[0]=-std::sin(a[0])*t;s.camera.up[1]=c;s.camera.up[2]=-std::cos(a[0])*t;
                ++s.sequence;s.capturedMs+=100;
                for(unsigned q=0;q<choices;++q) {
                    auto& light=q?*general:candidate;
                    ctx->OMSetRenderTargets(0,nullptr,nullptr);
                    ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
                    require(light.draw(ctx.Get(),target.Get(),w,h,eye,scene,in.Get(),true,false,true,false,true,
                        depthTarget.Get(),true,0,layer),"look around");
                    finish();
                }
            }
            s.camera=game;s.capturedMs+=2000;
        }
        std::vector<uint32_t> colorControl,depthControl,skyControl;
#ifdef GW2VR_TEST_SPARSE_LIGHT
        const bool verifyGaze=std::getenv("GW2VR_COST_GAZE_VERIFY")!=nullptr;
        require(!verifyGaze || gaze.active(),"Gaze verification needs a gaze trial");
        std::vector<uint32_t> firstColor,firstDepth;
        if(verifyGaze) std::fprintf(stderr,"Checking both calls at every step. No timing samples.\n");
#endif
        const auto parameter=[](const char* key,unsigned fallback) {
            const char* value=std::getenv(key);
            return value?unsigned(std::stoul(value)):fallback;
        };
        const auto rate=scenery::lightingRate(parameter("GW2VR_COST_SCENERY",0));
        const unsigned age=parameter("GW2VR_COST_AGE",28);
        const bool repeat=std::getenv("GW2VR_COST_REPEAT")!=nullptr;
        const bool continuous=std::getenv("GW2VR_COST_FLOW")!=nullptr;
#ifdef GW2VR_TEST_SPARSE_LIGHT
        if(sparse) {
            require(!occlusion && !compare && !allSky && !level && !scaled && !nativeThen && !repeat &&
                    !continuous && !spaced && save.empty() && rate==scenery::LightingRate::EveryFrame &&
                    !switches::lightMemory.on(),"sparse needs frozen inputs with direct lighting");
            if(interval) measure(candidate);
            const bool stress=parameter("GW2VR_SPARSE_STRESS",0)!=0;
            if(residual) {
                require(!world && !display && (!!directions==!fixture.n.empty()),"Use original residual attachments");
#ifdef GW2VR_COST_HAS_PARTITION
                if(partition)sparseFailed=!light_partition::run(*this,id,count,w,h,scene,eye,layer,fixture);
                else
#endif
                if(std::getenv("GW2VR_COST_COMPLETION"))sparseFailed=!light_completion::run(*this,id,count,w,h,scene,eye,layer,fixture);
                else sparseFailed=!residual_light::run(*this,id,count,w,h,scene,eye,layer,fixture,queue);
            } else if(sparseRecover) {
                require(!world && !display && (!!directions==!fixture.n.empty()),"Use original recovered attachments");
                sparseFailed=!sparse_light::recover::run(*this,id,count,w,h,scene,eye,layer,fixture,stress,sparseTaps);
            } else {
                sparseFailed=!sparse_light::run(*this,id,count,w,h,scene,eye,layer,native.Get(),nz.Get(),directions.Get(),
                                               parameter("GW2VR_SPARSE_GUARD",64),parameter("GW2VR_SPARSE_HALO",32),
                                               sparseAuto?&fixture:nullptr,stress);
            }
            return;
        }
#endif
        require(!nativeThen || (repeat && interval),"simulated motion needs a repeated pair and GPU timing");
        require(rate==scenery::LightingRate::EveryFrame || (interval && !compare),"scenery needs --gpu without --compare");
        // Deliberately outside the profiler. Test in memory, without writing pictures.
        if(occlusion) {
            require(interval && incident && !nativeThen && w==h && !world && !display && !allSky && !level &&
                    !compare && count>=3 && save.empty() && !repeat && rate==scenery::LightingRate::EveryFrame,
                    "occlusion needs --gpu with original incident samples, continuous input and at least 3 steps");
            auto& light=candidate;
            light.replayInputs.useLiveHistory();
            auto bytes=[&](ID3D11ShaderResourceView* view) {
                ComPtr<ID3D11Resource> t;ComPtr<ID3D11Texture2D> tex;
                view->GetResource(&t);check(t.As(&tex),"read original challenge input");
                return image(tex.Get());
            };
            const auto original=bytes(scene.world.Get()),clearDepth=bytes(scene.depth.Get());
            auto render=[&] {
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
                ++s.sequence;s.capturedMs+=32;
                measure(light);
                light.selectCover(0,nullptr);
                require(light.draw(ctx.Get(),target.Get(),w,h,eye,scene,in.Get(),true,false,true,false,true,
                            depthTarget.Get(),true,0,layer,{}, {},directions.Get()),"challenge lighting");
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                return image(rt.Get());
            };
            const auto reference=render(),eyeDepth=image(nz.Get());
            // 0 is a static control, 5 is a slow crossing and 23 is a rapid one.
            for(int delta:{0,5,23}) {
                audit::OcclusionTrial trial(w,s.width,s.height);
                trial.select(eye,s.lens,s.zFar,eyeDepth,clearDepth,reference);
                ++s.generation;s.capturedMs+=5000;
                for(unsigned n=0;n<count;++n) {
                    auto pixels=original,distance=clearDepth;
                    trial.mask(pixels,distance,s.zFar,delta);
                    ComPtr<ID3D11UnorderedAccessView> uav;
                    require(LitStereo::incidentTexture(device.Get(),s.width,s.height,scene.world,uav,pixels.data()),"challenge source");
                    scene.depth=srv(texture(s.width,s.height,zf,D3D11_BIND_SHADER_RESOURCE,distance.data()).Get(),zf);
                    trial.observe(render(),distance,s.zFar);
                }
                trial.report(id,delta);
            }
            return;
        }
        auto& stats=scenery::lightCounts;
        stats.reprojected=stats.recorded=0;stats.probes=0;
        for(unsigned step=0;step<(count+2)*choices;++step) {
            const unsigned i=step/choices,order=step%choices;
            const uint64_t beginTime=1000+i*500;
            const scenery::SceneryLight::Request current{rate,beginTime+(repeat?age:0)};
            const bool control=compare && order==(i&1u);
            auto& light=control ? *general : candidate;
#ifdef GW2VR_TEST_SPARSE_LIGHT
            if(gaze.active())gaze.bind(ctx.Get(),i);
#endif
            // Outside the measured region. Never queue a run's worth of
            // eyes or spin the CPU between individual offline samples.
            if(spaced) Sleep(compare?250:2000);
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
            finish();
            const auto start=Clock::now();
            if(interval) {
                // Equal preparation in both arms. Running a reference
                // only before the first shader biased hardware timings
                // even with alternating A/B order and a paced workload.
                // Separate temporal histories advance exactly once per
                // iteration. Both receive the same source sequence.
                if(!order) {
                    ++s.sequence;
                    if(continuous) s.capturedMs+=32;
                }
                ctx->Begin(interval.Get());
                ctx->End(stamp[0].Get());
                measure(light);
                if(repeat) for(unsigned side=0;side<2;++side) {
                    light.selectCover(side,cover);
                    if(nativeThen) {
                        ctx->OMSetRenderTargets(0,nullptr,nullptr);
                        ctx->CopyResource(rt.Get(),nativeThen.Get());ctx->CopyResource(z.Get(),nzThen.Get());
                    }
                    require(light.draw(ctx.Get(),target.Get(),w,h,earlier,scene,in.Get(),true,false,true,false,true,
                        depthTarget.Get(),true,side,layer,{},{rate,beginTime},directions.Get()),"first pair of the scene");
                    ctx->OMSetRenderTargets(0,nullptr,nullptr);
                    ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
                }
                ctx->End(stamp[1].Get());
            }
            light.selectCover(0,cover);
            require(light.draw(ctx.Get(),target.Get(),w,h,eye,scene,in.Get(),true,false,true,false,true,
                depthTarget.Get(),true,0,layer,{},current,directions.Get()) && light.denseActive(),"timed shading");
            if(scaled)light.resolveWorld(ctx.Get(),output.Get(),display,display,lower.Get(),w,h,nullptr);
            if(interval) {
                ctx->End(stamp[2].Get());
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                // Fresh caches, before any other view or history has been used
                // for this input. The second warm-up and all samples stay free
                // of CPU readback. Both views use the same recorded pose.
                if(!step && !compare && std::getenv("GW2VR_COST_HASH"))
                    std::fprintf(stderr,"first pose %u color %016llx depth %016llx\n",id,
                        static_cast<unsigned long long>(pixelHash(image(rt.Get()))),
                        static_cast<unsigned long long>(pixelHash(image(z.Get()))));
#ifdef GW2VR_TEST_SPARSE_LIGHT
                if(verifyGaze) {
                    auto c=image(rt.Get()),depths=image(z.Get());
                    if(!order) {firstColor=std::move(c);firstDepth=std::move(depths);}
                    else {
                        require(depths==firstDepth,"Gaze trial changed first-call depth");
                        gaze.check(eye,w,h,c,firstColor);
                    }
                }
#endif
                ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
                ctx->End(stamp[4].Get()); // Exclude the tool's own two copies from the second eye.
                light.selectCover(1,cover);
                require(light.draw(ctx.Get(),target.Get(),w,h,eye,scene,in.Get(),true,false,true,false,true,
                    depthTarget.Get(),true,1,layer,{},current,directions.Get()),"second eye");
                if(scaled)light.resolveWorld(ctx.Get(),output.Get(),display,display,lower.Get(),w,h,nullptr);
                ctx->End(stamp[3].Get());
                ctx->End(interval.Get());
            }
            finish();
            double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
            if(compare) {
                const bool expected=(!control || skyCheck
#ifdef GW2VR_TEST_SPARSE_LIGHT
                    || gaze.active()
#endif
                    ) && layer==LitStereo::Layer::OpaqueBeforeRefraction;
                require(light.usedOpaqueLighting==expected,"unexpected lighting program");
                if(skyCheck) {
                    std::vector<uint32_t> v;
                    light.appendSkyHistory([&](ID3D11ShaderResourceView* view,unsigned rows) {
                        ComPtr<ID3D11Resource> r;
                        ComPtr<ID3D11Texture2D> t;
                        view->GetResource(&r);
                        check(r.As(&t),"sky readback");
                        D3D11_TEXTURE2D_DESC d{};
                        t->GetDesc(&d);
                        require(d.Format==DXGI_FORMAT_R32G32B32A32_FLOAT && rows<=d.Height,"sky layout");
                        auto data=image(t.Get());
                        v.insert(v.end(),data.begin(),data.begin()+size_t(d.Width)*rows*4);
                    });
                    if(!order)skyControl=std::move(v);
                    else {
                        size_t changed=0,first=v.size();
                        require(v.size()==skyControl.size(),"sky history shape mismatch");
                        for(size_t k=0;k<v.size();++k) if(v[k]!=skyControl[k]) {
                            if(!changed)first=k;
                            ++changed;
                        }
                        if(changed)std::fprintf(stderr,"sample %u sky mismatch %zu/%zu first=%zu hex=%08x/%08x\n",
                            i,changed,v.size(),first,v[first],skyControl[first]);
                        require(!changed,"sky data mismatch");
                        if(i==count+1) {
                            std::fprintf(stderr,"sky comparison, %u gathers, %u angular fields, %zu words identical\n",
                                         light.gathers,light.fields,v.size());
                            require(light.fields && v.size(),"no angular sky tested");
                        }
                    }
                }
                if(!i || i==count+1
#ifdef GW2VR_TEST_SPARSE_LIGHT
                   || verifyGaze
#endif
                ) {
                    auto c=image(rt.Get()),depths=image(z.Get());
                    if(scaled) {
                        auto displayPixels=image(eyeTarget.Get());
                        c.insert(c.end(),displayPixels.begin(),displayPixels.end());
                    }
                    if(!order) {colorControl=std::move(c);depthControl=std::move(depths);}
                    else {
                        const bool equal=c==colorControl && depths==depthControl;
                        std::fprintf(stderr,"pose %u, %u x %u, %s, %s, color %s, depth %s\n",
                            id,w,h,layer==LitStereo::Layer::OpaqueBeforeRefraction?"before refraction":"combined",
                            !i?"first":i==count+1?"last":"intermediate",c==colorControl?"equal":"different",depths==depthControl?"equal":"different");
#ifdef GW2VR_TEST_SPARSE_LIGHT
                        if(gaze.active()) {
                            require(depths==depthControl,"Gaze trial changed depth");
                            gaze.check(eye,w,h,c,colorControl);
                        } else
#endif
                            require(equal,"lighting comparison mismatch");
                    }
                }
            }
#ifdef GW2VR_TEST_SPARSE_LIGHT
            if(verifyGaze) continue;
#endif
            if(i<2) continue;
            if(compare) std::printf("%s,%u,",control?"control":"candidate",unsigned(light.usedOpaqueLighting));
            if(!interval) {
                std::printf("%u,%u,%u,%u,%.4f\n",id,w,h,i-2,ms);
                continue;
            }
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};
            require(ctx->GetData(interval.Get(),&freq,sizeof(freq),0)==S_OK && !freq.Disjoint && freq.Frequency,
                    "unreliable GPU clock");
            UINT64 t[5]{};
            for(unsigned k=0;k<5;++k)
                require(ctx->GetData(stamp[k].Get(),&t[k],sizeof(t[k]),0)==S_OK,"missing GPU timestamp");
            require(t[0]<=t[1] && t[1]<=t[2] && t[2]<=t[4] && t[4]<=t[3],"nonmonotonic GPU clock");
            const double scale=1000./double(freq.Frequency);
            std::printf("%u,%u,%u,%u,%.4f,%.4f,%.4f\n",id,w,h,i-2,double(t[1]-t[0])*scale,
                        double(t[2]-t[1])*scale,double(t[3]-t[4])*scale);
        }
        if(rate!=scenery::LightingRate::EveryFrame)
            std::fprintf(stderr,"scenery recorded %u read %u accepted %d per mille\n",stats.recorded.load(),
                         stats.reprojected.load(),stats.coverage(stats.probes.load()));
        // Optional, offline only. Examine a disagreement at the exact
        // world depth and material of this sample, before lighting. This
        // never enters the timed interval or the headset build.
        if(const char* out=std::getenv("GW2VR_COST_INPUTS")) {
            std::ofstream file(out,std::ios::binary);
            for(auto* input:{native.Get(),nz.Get()}) {
                const auto bytes=image(input);
                file.write(reinterpret_cast<const char*>(bytes.data()),std::streamsize(bytes.size()*4));
            }
            require(file.good(),"writing material and depth");
        }
        // GW2VR_COST_HASH: one line on stderr that names the lit picture of
        // the last eye, so that two builds or two switch states can be
        // compared exactly. GW2VR_COST_DUMP: its pixels, four bytes each.
        if(std::getenv("GW2VR_COST_HASH")) {
            const auto px=image(rt.Get());
            const auto colour=pixelHash(px),depth=pixelHash(image(z.Get()));
            std::fprintf(stderr,"hash pose %u color %016llx depth %016llx\n",id,
                         static_cast<unsigned long long>(colour),static_cast<unsigned long long>(depth));
            if(const char* out=std::getenv("GW2VR_COST_DUMP")) {
                std::ofstream f(out,std::ios::binary);
                f.write(reinterpret_cast<const char*>(px.data()),std::streamsize(px.size()*4));
            }
        }
        // GW2VR_COST_PIXELS: how often the card ran a pixel program for one
        // more lit eye (all its passes). The difference between two switch
        // states is what the switch adds or takes away, whatever the card's
        // speed at the moment.
        if(std::getenv("GW2VR_COST_PIXELS")) {
            D3D11_QUERY_DESC q{D3D11_QUERY_PIPELINE_STATISTICS,0};
            ComPtr<ID3D11Query> counted;
            check(device->CreateQuery(&q,&counted),"pipeline statistics");
            {
                // The same eye of a scene whose see-through pass was not
                // captured: there the two passes have nothing to gain, so the
                // count must not depend on the switch.
                Sample plain=scene;
                plain.separated=false;
                ctx->OMSetRenderTargets(0,nullptr,nullptr);
                ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
                candidate.selectCover(0,cover);
                ctx->Begin(counted.Get());
                require(candidate.draw(ctx.Get(),target.Get(),w,h,eye,plain,in.Get(),true,false,true,false,true,
                    depthTarget.Get(),true,0,layer,{},{},directions.Get()),"counted shading, unseparated");
                ctx->End(counted.Get());
                D3D11_QUERY_DATA_PIPELINE_STATISTICS n{};
                while(ctx->GetData(counted.Get(),&n,sizeof n,0)!=S_OK) Sleep(1);
                std::fprintf(stderr,"pixel programs run for one eye of pose %u, scene not separated: %llu (%.3f of its %u x %u pixels)\n",id,
                             static_cast<unsigned long long>(n.PSInvocations),double(n.PSInvocations)/(double(w)*h),w,h);
            }
            ctx->OMSetRenderTargets(0,nullptr,nullptr);
            ctx->CopyResource(rt.Get(),native.Get());ctx->CopyResource(z.Get(),nz.Get());
            candidate.selectCover(0,cover);
            ctx->Begin(counted.Get());
            require(candidate.draw(ctx.Get(),target.Get(),w,h,eye,scene,in.Get(),true,false,true,false,true,
                depthTarget.Get(),true,0,layer,{},{},directions.Get()),"counted shading");
            ctx->End(counted.Get());
            D3D11_QUERY_DATA_PIPELINE_STATISTICS n{};
            while(ctx->GetData(counted.Get(),&n,sizeof n,0)!=S_OK) Sleep(1);
            std::fprintf(stderr,"pixel programs run for one eye of pose %u: %llu (%.3f of its %u x %u pixels)\n",id,
                         static_cast<unsigned long long>(n.PSInvocations),double(n.PSInvocations)/(double(w)*h),w,h);
        }
        if(!save.empty()) {
            auto* shown=scaled?eyeTarget.Get():rt.Get();
            D3D11_TEXTURE2D_DESC d{};
            shown->GetDesc(&d);
            const auto pixels=image(shown);
            std::ofstream out(save,std::ios::binary);
            out<<"P6\n"<<d.Width/4<<' '<<d.Height/4<<"\n255\n";
            for(UINT y=0;y<d.Height/4;++y) for(UINT x=0;x<d.Width/4;++x) {
                const uint32_t c=pixels[size_t(y*4+1)*d.Width+x*4+1];
                const char rgb8[3]{char(c),char(c>>8),char(c>>16)};
                out.write(rgb8,3);
            }
            require(bool(out),"picture not written");
        }
    }
};
}
int main(int argc,char** argv) try {
    const bool spaced=argc>1 && std::string(argv[1])=="--gpu-spaced";
    const bool hardware=spaced || (argc>1 && std::string(argv[1])=="--gpu");
    int start=hardware?2:1;
#ifdef GW2VR_TEST_SPARSE_LIGHT
    const bool omitMatched=argc>start && std::string(argv[start])=="--omit-matched";
    const bool omitAll=argc>start && std::string(argv[start])=="--omit-all";
    const bool fine=argc>start && std::string(argv[start])=="--fine-gain";
    const std::string arm=argc>start?argv[start]:"";
    const bool detail=arm=="--detail-off" || arm=="--detail-unroll" || arm=="--detail-zero" ||
        arm=="--surface";
    const bool partition=fine || omitMatched || omitAll || detail || arm=="--partition";
#ifndef GW2VR_COST_HAS_PARTITION
    require(!partition,"Build with the LightPartition harness");
#else
    if(detail) {
        require(!std::getenv("GW2VR_SPARSE_STRESS"),"No stress with the detail experiment");
        using light_partition::Detail;
        light_partition::detail=arm=="--detail-off"?Detail::None:arm=="--detail-unroll"?Detail::Unroll:Detail::SkipZero;
        if(arm=="--surface")light_partition::detail=Detail::Surface;
    }
    if(omitMatched || omitAll || fine) {
        require(!std::getenv("GW2VR_SPARSE_STRESS"),"No stress with this first pass trial");
        light_partition::omit=fine?light_partition::Bound::Fine:omitAll?light_partition::Bound::All:light_partition::Bound::Matched;
    }
#endif
    const bool queue=argc>start && std::string(argv[start])=="--residual-pack";
    const bool residual=partition || queue || (argc>start && std::string(argv[start])=="--residual");
    const bool sparseTaps=argc>start && std::string(argv[start])=="--sparse-taps";
    const bool sparseRecover=sparseTaps || (argc>start && std::string(argv[start])=="--sparse-recover");
    const bool sparseAuto=residual || sparseRecover || (argc>start && std::string(argv[start])=="--sparse-auto");
    const bool sparse=sparseAuto || (argc>start && std::string(argv[start])=="--sparse");
#ifdef GW2VR_FIXED_SHADERS
    vr::baked::automaticCover=sparseAuto && !sparseRecover && !residual;
#else
    require(!sparseAuto,"GPU mask trial requires the fixed lighting table");
#endif
    bool sparseFailed=false;
    if(sparse) ++start;
#endif
    const bool occlusion=hardware && argc>start && std::string(argv[start])=="--occlusion";
    if(occlusion) {
        require(!spaced && std::getenv("GW2VR_COST_INCIDENT"),"occlusion needs --gpu and GW2VR_COST_INCIDENT=1");
        ++start;
    }
    const bool compare=argc>start && std::string(argv[start])=="--compare";
    if(compare) ++start;
    const bool combined=compare && argc>start && std::string(argv[start])=="--combined";
    if(combined) ++start;
    if(std::getenv("GW2VR_COST_SKY"))require(hardware && compare,"sky comparison needs --gpu --compare");
    const bool allSky=(!compare || std::getenv("GW2VR_COST_SKY")) && argc>start && std::string(argv[start])=="--all-sky";
    if(allSky) ++start;
    unsigned world=0,display=0,level=0;
    std::string save;
    if(argc>=start+2 && std::string(argv[start])=="--level") {
        level=std::stoul(argv[start+1]);require(level<DynamicLevel::count,"level 0 through 3");
        start+=2;
    }
    if(argc>=start+2 && std::string(argv[start])=="--save") {save=argv[start+1];start+=2;}
    if(argc>=start+3 && std::string(argv[start])=="--scale") {
        world=std::stoul(argv[start+1]);display=std::stoul(argv[start+2]);
        require(256<=world && world<=display && display<=4096,"Invalid square eye sizes");
        start+=3;
    }
    if(argc<start+2) throw std::runtime_error("LightingCost [--gpu|--gpu-spaced] [--occlusion] [--compare [--combined]] [--all-sky] [--level 0..3] [--save picture.ppm] [--scale worldSide displaySide] repeats pose [pose ...] in a capture folder");
    DWORD_PTR mask{},all{};
    if(!hardware) require(GetProcessAffinityMask(GetCurrentProcess(),&mask,&all) && mask &&
                          SetProcessAffinityMask(GetCurrentProcess(),mask&(~mask+1)),"single worker");
    auto repeats=std::stoul(argv[start]);require(repeats>0 && repeats<=30,"use 1 through 30 repeats");
    // GW2VR_SWITCH_OFF=name: the cost with one live switch off (src/LiveSwitch.h).
    // Several with commas between them.
    if(const char* off=std::getenv("GW2VR_SWITCH_OFF")) {
        std::istringstream names(off);
        for(std::string name;std::getline(names,name,',');) require(LiveSwitch::set(name.c_str(),false),"no live switch of that name");
    }
    std::unique_ptr<Cost> app;
    const bool separate=std::getenv("GW2VR_COST_INCIDENT")!=nullptr;
    const bool optics=std::getenv("GW2VR_COST_OPTICS")!=nullptr;
#ifdef GW2VR_TEST_SPARSE_LIGHT
    if(sparse) {
        require(!optics && !compare && !occlusion && !std::getenv("GW2VR_COST_LENS"),
                "Use LightingCost [--gpu] --sparse|--sparse-auto|--sparse-recover|--sparse-taps|--residual|--residual-pack|--partition repeats pose ...");
#ifdef GW2VR_COST_HAS_PARTITION
        if(partition)light_partition::header();
        else
#endif
        if(residual && std::getenv("GW2VR_COST_COMPLETION"))light_completion::header();
        else if(residual)residual_light::header(queue);
        else if(sparseRecover)sparse_light::recover::header(sparseTaps);
        else sparse_light::header(sparseAuto);
    } else {
#endif
    if(compare) std::printf("variant,specialized,");
    if(occlusion)std::puts("pose,step,metres,samples,triples,pulses_per_10k,mean_pulse,max_pulse,total,mean_error,wrong_per_10k,hidden,hidden_error,hidden_wrong,clear,clear_error,clear_wrong,reveal,reveal_error,reveal_wrong,steps,mean_step,steps_per_10k,peak_step,slow_triples,slow_per_10k,mean_slow");
    else if(optics && hardware) std::puts("pose,width,height,repeat,separation_gpu_ms,resolve_gpu_ms,repeat_resolve_gpu_ms");
    else std::puts(hardware?"pose,width,height,repeat,reference_gpu_ms,eye_gpu_ms,second_eye_gpu_ms":"pose,width,height,repeat,ms");
#ifdef GW2VR_TEST_SPARSE_LIGHT
    }
#endif
    for(int i=start+1;i<argc;++i) {
        auto pose=std::stoul(argv[i]);require(pose<100,"pose");
        // Each tape owns a single capture. Do not accidentally apply
        // an earlier pose's lights, haze or screen-space observations.
        if(separate || optics) app.reset();
#ifdef GW2VR_TEST_SPARSE_LIGHT
        if(sparse) app.reset();
#endif
        if(!app) app=std::make_unique<Cost>(hardware);
#ifdef GW2VR_TEST_SPARSE_LIGHT
        app->sparse=sparse;app->sparseAuto=sparseAuto;app->sparseRecover=sparseRecover;app->sparseTaps=sparseTaps;
        app->residual=residual;app->queue=queue;app->partition=partition;
#endif
        app->level=level;app->save=save;app->occlusion=occlusion;app->optics=optics;
        app->run(pose,repeats,world,display,spaced,compare,combined,allSky);
#ifdef GW2VR_TEST_SPARSE_LIGHT
        sparseFailed|=app->sparseFailed;
#endif
    }
#ifdef GW2VR_TEST_SPARSE_LIGHT
    if(sparseFailed) return 2;
#endif
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
