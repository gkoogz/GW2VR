// Quantitative stress check of the shipped EyeWarp using matched native
// left/right views of one instant. The opposite eye is the reference for
// this test only. Production never projects the other eye into the image.
// No game, runtime or image output. Pass sight-*.bin files by explicit path.
// --by-eye emits raw counts per reference view, without file names or times.
// --steps checks tiny movements both at the original eye and after a shift.
#include "EyeWarp.h"
#include <DirectXPackedVector.h>
#include <fstream>
#include <vector>
#include <array>
#include <string>
#include <stdexcept>
#include <cmath>
#include <cstdio>
#include <algorithm>
#include <cstring>

namespace {
using Microsoft::WRL::ComPtr;
using namespace vr;
void require(bool ok) {if(!ok)throw std::runtime_error("Invalid stereo sample or unsuccessful graphics operation");}
struct Frame {
    EyeExtent size;
    Eye native,shown;
    std::vector<uint32_t> color;
    std::vector<uint16_t> depth;
    void read(std::istream& f) {
        unsigned clear=0;
        f>>size.width>>size.height>>clear;
        require(size.valid() && size.width<=1900 && size.height<=1900 && clear<=1);
        for(Eye* e:{&native,&shown}) {
            for(auto& x:e->position) f>>x;
            for(auto& x:e->orientation) f>>x;
            f>>e->left>>e->right>>e->down>>e->up;
        }
        require(f.good() && f.get()=='\n');
        const unsigned n=size.width*size.height;
        color.resize(n);depth.resize(n);
        f.read(reinterpret_cast<char*>(color.data()),4*n);
        f.read(reinterpret_cast<char*>(depth.data()),2*n);
        // The second depth controls name occlusion, not the world image.
        if(clear) f.ignore(2*n);
        require(f.good());
    }
};
struct Image {
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> view;
};
struct Device {
    ComPtr<ID3D11Device> d;ComPtr<ID3D11DeviceContext> c;
    EyeWarp warp;
    Device() {
        require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_HARDWARE,nullptr,0,nullptr,0,
                                           D3D11_SDK_VERSION,&d,nullptr,&c)));
        require(warp.init(d.Get()));
    }
    Image image(EyeExtent size,DXGI_FORMAT format,const void* src=nullptr,unsigned stride=4) {
        Image result;
        D3D11_TEXTURE2D_DESC t{};
        t.Width=size.width;t.Height=size.height;t.Format=format;
        t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;
        D3D11_SUBRESOURCE_DATA pixels{src,stride*t.Width,0};
        require(SUCCEEDED(d->CreateTexture2D(&t,src?&pixels:nullptr,&result.texture)));
        require(SUCCEEDED(d->CreateRenderTargetView(result.texture.Get(),nullptr,&result.target)));
        require(SUCCEEDED(d->CreateShaderResourceView(result.texture.Get(),nullptr,&result.view)));
        return result;
    }
    template<class T> std::vector<T> read(const Image& from) {
        static_assert(sizeof(T)==4);
        D3D11_TEXTURE2D_DESC t{};from.texture->GetDesc(&t);
        std::vector<T> data(size_t(t.Width)*t.Height);
        t.Usage=D3D11_USAGE_STAGING;t.BindFlags=0;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        require(SUCCEEDED(d->CreateTexture2D(&t,nullptr,&staging)));
        c->CopyResource(staging.Get(),from.texture.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        require(SUCCEEDED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)));
        for(unsigned y=0;y<t.Height;++y)
            std::memcpy(data.data()+y*t.Width,static_cast<const char*>(m.pData)+y*m.RowPitch,t.Width*4);
        c->Unmap(staging.Get(),0);
        return data;
    }
};
struct Score {
    uint64_t count{},wrong{},depthWrong{},stamp{},sky{},covered{},edge{},edgeBad{},unknown{};
    uint64_t holes{},eroded{},leaks{},bleed{};
    uint64_t large{},severe{},skyColor{},edge64{};
    double total{};
    static void header() {
        std::puts("pair\tsource\treference\tpixels\tcolor32\tdepth5\tnear\tsky\tnearOverSky\tedges\tedge32"
                  "\tunknown\tholes\teroded\tleaks\tflat32\tcolor64\tflat64\tsky64\tedge64\tsumChannelErrors");
    }
    void row(int pair,int source) const {
        require(count>0);
        std::printf("%d\t%d\t%d",pair,source,1-source);
        for(auto n:{count,wrong,depthWrong,stamp,sky,covered,edge,edgeBad,unknown,holes,eroded,leaks,
                    bleed,large,severe,skyColor,edge64})
            std::printf("\t%llu",static_cast<unsigned long long>(n));
        std::printf("\t%.0f\n",total);
    }
    void report() const {
        require(count>0 && edge>0);
        std::printf("pixels %llu, color MAE %.4f, >32 %.3f%%, depth >5%% %.3f%%, near stamp %.4f%%, "
                    "sky stamp %.4f%%, edge >32 %.3f%%, unknown %llu\n"
                    "missing near %.4f%%, distant near %.4f%%, distant missing %.4f%%, color spill %.4f%%\n",
            count,total/(3.*count),100.*wrong/count,100.*depthWrong/count,100.*stamp/count,
            100.*covered/std::max(1.,double(sky)),100.*edgeBad/edge,unknown,100.*holes/count,100.*leaks/count,100.*eroded/count,100.*bleed/count);
    }
};
void compare(Device& gpu,const Frame& a,const Frame& b,DXGI_FORMAT fmt,Score& score,bool turnOnly) {
    const auto color=gpu.image(a.size,fmt,a.color.data());
    const auto depth=gpu.image(a.size,DXGI_FORMAT_R16_FLOAT,a.depth.data(),2);
    const auto nearTiles=gpu.image(EyeWarp::tiles(a.size),DXGI_FORMAT_R32_FLOAT);
    const auto output=gpu.image(b.size,fmt);
    const auto z=gpu.image(b.size,DXGI_FORMAT_R32_FLOAT);
    require(gpu.warp.summarize(gpu.c.Get(),depth.view.Get(),a.size,nearTiles.target.Get()));
    const EyeWarp::Picture source{color.view.Get(),depth.view.Get(),nearTiles.view.Get(),a.size,a.native,nullptr,true};
    auto requested=b.native;
    // The old fallback retained the new rotation with the original eye
    // position. Score against exactly the same reference and overlap.
    if(turnOnly)std::copy_n(a.native.position,3,requested.position);
    require(gpu.warp.draw(gpu.c.Get(),output.target.Get(),b.size.width,b.size.height,requested,source,z.target.Get()));
    const auto rgb=gpu.read<uint32_t>(output);
    const auto reached=gpu.read<float>(z);
    using DirectX::PackedVector::XMConvertHalfToFloat;
    EyeWarp::Constants k{};
    require(EyeWarp::constants(b.native,b.size.width,b.size.height,a.native,a.size,k,true));
    const unsigned w=b.size.width,h=b.size.height;
    // Score only the binocular overlap. Use reference depth, independently
    // of the warp result. A missing pixel inside the overlap still counts.
    for(unsigned y=1;y+1<h;++y)for(unsigned x=1;x+1<w;++x) {
        const auto i=y*w+x;
        const float ref=XMConvertHalfToFloat(b.depth[i]);
        require(std::isfinite(ref) && std::isfinite(reached[i]));
        const float tx=b.native.left+(b.native.right-b.native.left)*((x+.5f)/w);
        const float ty=b.native.up+(b.native.down-b.native.up)*((y+.5f)/h);
        const auto ray=[&](int j){return k.across[j]*tx+k.up[j]*ty-k.back[j];};
        const float forward=-ray(2)-ref*k.limits[3]*k.back[3];
        if(!(forward>.01f))continue;
        const float u=(ray(0)+ref*k.limits[3]*k.across[3])/forward;
        const float v=(ray(1)+ref*k.limits[3]*k.up[3])/forward;
        if(u<a.native.left+.015f || u>a.native.right-.015f || v<a.native.down+.015f || v>a.native.up-.015f) continue;
        float edge=0;
        for(auto offset:{1,-1,int(w),-int(w)})edge=std::max(edge,std::abs(ref-XMConvertHalfToFloat(b.depth[i+offset])));
        int peak=0;
        for(int shift=0;shift<24;shift+=8) {
            const int delta=std::abs(int((rgb[i]>>shift)&255)-int((b.color[i]>>shift)&255));
            score.total+=delta;peak=std::max(peak,delta);
        }
        ++score.count;
        score.wrong+=peak>32;
        score.large+=peak>64;
        score.depthWrong+=std::abs(ref-reached[i])>ref*.05f+1.e-5f;
        const bool nearer=reached[i]>ref*1.15f+.0001f;
        const bool farther=ref>reached[i]*1.15f+.0001f;
        score.stamp+=nearer;score.holes+=farther;
        // Separate a single sample of edge aliasing from an extended
        // silhouette. Require a clear 5x5 footprint in the reference eye.
        if((nearer || farther || peak>32) && x>=2 && y>=2 && x+2<w && y+2<h) {
            float lo=ref,hi=ref;
            for(unsigned row=y-2;row<=y+2;++row)for(unsigned col=x-2;col<=x+2;++col) {
                float z0=XMConvertHalfToFloat(b.depth[row*w+col]);
                lo=std::min(lo,z0);hi=std::max(hi,z0);
            }
            score.leaks+=reached[i]>hi*1.15f+.0001f;
            score.eroded+=lo>reached[i]*1.15f+.0001f;
            const bool flat=hi<lo*1.15f+.0001f;
            score.bleed+=peak>32 && flat;
            score.severe+=peak>64 && flat;
        }
        if(ref==0) {++score.sky;score.covered+=reached[i]>.0001f;score.skyColor+=peak>64;}
        if(edge>.1f*ref+.0001f){++score.edge;score.edgeBad+=peak>32;score.edge64+=peak>64;}
        score.unknown+=reached[i]<0;
    }
}

// Sample the same scene through a moving lens window. Adjacent output
// positions are separated by 1/8 of a reference pixel. No predicted view,
// interpolation of two game frames or assumed motion of a character enters
// this check. A large step is a warning, not proof of a visual defect.
void steps(Device& gpu,const Frame& a,const Frame& b,DXGI_FORMAT fmt,int pair,int side) {
    const auto color=gpu.image(a.size,fmt,a.color.data());
    const auto depth=gpu.image(a.size,DXGI_FORMAT_R16_FLOAT,a.depth.data(),2);
    const auto tiles=gpu.image(EyeWarp::tiles(a.size),DXGI_FORMAT_R32_FLOAT);
    require(gpu.warp.summarize(gpu.c.Get(),depth.view.Get(),a.size,tiles.target.Get()));
    const EyeWarp::Picture source{color.view.Get(),depth.view.Get(),tiles.view.Get(),a.size,a.native,nullptr,true};
    require(std::min(a.size.width,b.size.width)>2 && std::min(a.size.height,b.size.height)>2);
    const unsigned w=std::min({576u,a.size.width-2,b.size.width-2});
    const unsigned h=std::min({576u,a.size.height-2,b.size.height-2});
    const auto dst=gpu.image({w,h},fmt);
    constexpr unsigned intervals=8;
    for(bool displaced:{false,true})for(bool vertical:{false,true}) {
        const auto& ref=displaced?b:a;
        const unsigned left=(ref.size.width-w)/2,top=(ref.size.height-h)/3;
        const auto dx=(ref.native.right-ref.native.left)/float(ref.size.width);
        const auto dy=(ref.native.down-ref.native.up)/float(ref.size.height);
        std::array<std::vector<uint32_t>,intervals+1> views;
        for(unsigned step=0;step<=intervals;++step) {
            auto to=ref.native;
            const float f=float(step)/intervals;
            to.left=ref.native.left+(float(left)+(vertical?0:f))*dx;
            to.up=ref.native.up+(float(top)+(vertical?f:0))*dy;
            to.right=to.left+float(w)*dx;
            to.down=to.up+float(h)*dy;
            require(gpu.warp.draw(gpu.c.Get(),dst.target.Get(),w,h,to,source));
            views[step]=gpu.read<uint32_t>(dst);
        }
        unsigned steep=0,snap=0,large=0,reverse=0,steady=0,flash=0,strong=0,sum=0,changed=0;
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
            const unsigned i=y*w+x,j=(y+top)*ref.size.width+x+left,k=j+(vertical?ref.size.width:1u);
            int truth=0,peak=0,excess=0,error=0;
            for(int shift=0;shift<24;shift+=8) {
                const auto level=[&](uint32_t rgb){return int((rgb>>shift)&255);};
                const int first=level(views[0][i]);
                const int start=level(ref.color[j]),end=level(ref.color[k]);
                truth=std::max(truth,std::abs(end-start));
                error=std::max(error,std::abs(first-start));
                int last=first,variation=0;
                for(unsigned t=1;t<=intervals;++t) {
                    const int at=level(views[t][i]);
                    const int diff=std::abs(at-last);
                    variation+=diff;
                    peak=std::max(peak,diff);
                    last=at;
                }
                excess=std::max(excess,variation-std::abs(last-first));
            }
            steep+=truth>64;snap+=peak>32;large+=peak>64;reverse+=excess>64;
            steady+=truth<=4;flash+=truth<=4 && peak>32;strong+=truth<=4 && peak>64;
            sum+=unsigned(peak);changed+=error>4;
        }
        std::printf("%d\t%d\t%d\t%d\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\n",
            pair,side,int(displaced),int(vertical),w*h,steep,snap,large,reverse,steady,flash,strong,sum,changed);
    }
}
} // namespace
int main(int argc,char** argv) try {
    bool turnOnly=false,byEye=false,subpixel=false;
    int start=1;
    for(;start<argc && !std::strncmp(argv[start],"--",2);++start) {
        if(!std::strcmp(argv[start],"--turn-only") && !turnOnly)turnOnly=true;
        else if(!std::strcmp(argv[start],"--by-eye") && !byEye)byEye=true;
        else if(!std::strcmp(argv[start],"--steps") && !subpixel)subpixel=true;
        else return 2;
    }
    if(start==argc || (subpixel && (byEye || turnOnly)))return 2;
    Device gpu;
    Score all;
    if(byEye)Score::header();
    if(subpixel)std::puts("pair\tsource\tdisplaced\tvertical\tpixels\tcontrast64\tstep32\tstep64\texcess64"
                          "\tsteady\tflash32\tflash64\tsumPeak\tstartError4");
    for(int n=start;n<argc;++n) {
        std::ifstream f(argv[n],std::ios::binary);
        std::string magic;unsigned version=0,kind=0;double at=0;
        f>>magic>>version>>kind>>at;
        require(magic=="GW2STEREO" && version==1 &&
                (kind==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB || kind==DXGI_FORMAT_R8G8B8A8_UNORM_SRGB));
        Frame a,b;
        a.read(f);b.read(f);
        std::string end;
        require(bool(f>>end) && end=="END");
        for(int side=0;side<2;++side) {
            if(subpixel) {
                steps(gpu,side?b:a,side?a:b,DXGI_FORMAT(kind),n-start+1,side);
                continue;
            }
            Score one;
            compare(gpu,side?b:a,side?a:b,DXGI_FORMAT(kind),byEye?one:all,turnOnly);
            if(byEye)one.row(n-start+1,side);
        }
    }
    if(!byEye && !subpixel) {
        std::printf("%u pairs, both directions, ",unsigned(argc-start));
        all.report();
    }
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
