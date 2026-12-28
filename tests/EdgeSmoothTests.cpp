// Edge smoothing of a finished eye picture. Synthetic pictures on the
// software adapter by default. By hand:
//   EdgeSmoothTests --file IN.ppm OUT.ppm [DEPTH.f32]   smooths a saved eye picture on the graphics card
//   EdgeSmoothTests --cost IN.ppm [DEPTH.f32]           times it there (ms per pair, cheapest and median of 5 rounds)
//   EdgeSmoothTests --windows                          binary native windows in, filtered windows out (no scratch files)
#include "EdgeSmooth.h"
#include "TestDevice.h"
#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <fcntl.h>
#include <io.h>
#include <fstream>
#include <string>
#include <vector>

using Microsoft::WRL::ComPtr;
namespace {
using Pixels=std::vector<uint32_t>;
void need(bool ok,const char* what) {
    if(!ok) throw std::runtime_error(what);
}
double linear(unsigned v) {
    const double c=v/255.;
    return c<=.04045 ? c/12.92 : std::pow((c+.055)/1.055,2.4);
}
struct Bench {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    vr::EdgeSmooth smooth;
    explicit Bench(bool warp) {
        need(vr::test::create(warp,nullptr,0,&device,&ctx),"No device");
    }
    struct Picture {
        ComPtr<ID3D11Texture2D> texture;
        ComPtr<ID3D11RenderTargetView> target;
        UINT w{},h{};
    };
    ComPtr<ID3D11ShaderResourceView> depth(const std::vector<float>& z,UINT w,UINT h) {
        need(z.size()>=size_t(w)*h,"Missing depth");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R32_FLOAT;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{z.data(),4*w,0};
        ComPtr<ID3D11Texture2D> image;
        ComPtr<ID3D11ShaderResourceView> view;
        need(SUCCEEDED(device->CreateTexture2D(&d,&data,&image)) &&
             SUCCEEDED(device->CreateShaderResourceView(image.Get(),nullptr,&view)),"No depth guide");
        return view;
    }
    Picture picture(const Pixels& rgba,UINT w,UINT h,DXGI_FORMAT format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
        Picture p;
        p.w=w;p.h=h;
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=1;d.Format=format;d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        const D3D11_SUBRESOURCE_DATA data{rgba.data(),w*4,0};
        need(SUCCEEDED(device->CreateTexture2D(&d,&data,&p.texture)) &&
             SUCCEEDED(device->CreateRenderTargetView(p.texture.Get(),nullptr,&p.target)),"No picture");
        return p;
    }
    Pixels read(const Picture& p) {
        D3D11_TEXTURE2D_DESC d{};
        p.texture->GetDesc(&d);
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> staging;
        need(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&staging)),"No staging picture");
        ctx->CopyResource(staging.Get(),p.texture.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        need(SUCCEEDED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"No readback");
        Pixels out(size_t(p.w)*p.h);
        for(UINT y=0;y<p.h;++y) std::memcpy(out.data()+size_t(y)*p.w,static_cast<const char*>(m.pData)+size_t(y)*m.RowPitch,p.w*4);
        ctx->Unmap(staging.Get(),0);
        return out;
    }
    Pixels run(const Pixels& in,UINT w,UINT h,bool expected=true,DXGI_FORMAT format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB) {
        auto p=picture(in,w,h,format);
        need(smooth.apply(ctx.Get(),p.target.Get())==expected,expected?"The picture was refused":"A picture that cannot be smoothed was accepted");
        ComPtr<ID3D11RenderTargetView> bound;
        ctx->OMGetRenderTargets(1,&bound,nullptr);
        need(!bound,"A render target stayed bound");
        for(UINT i=0;i<3;++i) {
            ComPtr<ID3D11ShaderResourceView> view;
            ctx->PSGetShaderResources(i,1,&view);
            need(!view,"An input stayed bound");
        }
        return read(p);
    }
};
constexpr UINT W=320,H=200;
uint32_t grey(unsigned v) {return 0xff000000u|v|(v<<8)|(v<<16);}
// A straight edge from (0,start) with the given rise per pixel. `upright`
// swaps the axes. Below the line (or right of it) the picture is bright.
struct Slope {
    double start,rise;
    bool upright;
    unsigned dark,bright;
    double line(double along) const {return start+rise*along;}
    Pixels draw() const {
        Pixels p(W*H);
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const double along=(upright?y:x)+.5,across=(upright?x:y)+.5;
            p[y*W+x]=grey(across>line(along)?bright:dark);
        }
        return p;
    }
    // Share of the pixel on the bright side of the true line.
    double cover(UINT x,UINT y) const {
        double inside=0;
        for(int i=0;i<16;++i) {
            const double along=(upright?y:x)+(i+.5)/16,across=upright?x:y;
            inside+=std::clamp(across+1-line(along),0.,1.);
        }
        return inside/16;
    }
    // Mean distance from the truly covered picture in linear light, over
    // the pixels within two of the line, and the share of the steps of the
    // staircase that got an in-between value on at least one side.
    void measure(const Pixels& p,double& error,double& softened) const {
        const double lo=linear(dark),hi=linear(bright);
        double sum=0;
        unsigned n=0,steps=0,soft=0;
        const UINT length=upright?H:W;
        for(UINT a=8;a+8<length;++a) {
            // The first bright pixel of this column. The hard picture
            // steps where that changes.
            const int row=int(std::floor(line(a+.5)+.5));
            for(int b=row-2;b<=row+2;++b) {
                const UINT x=upright?UINT(b):a,y=upright?a:UINT(b);
                sum+=std::abs(linear(p[y*W+x]&255)-(lo+(hi-lo)*cover(x,y)));
                ++n;
            }
            if(int(std::floor(line(a+1.5)+.5))!=row) {
                ++steps;
                bool between=false;
                for(int side=0;side<2;++side) for(int b=row-2;b<=row+2;++b) {
                    const UINT x=upright?UINT(b):a+side,y=upright?a+side:UINT(b);
                    const unsigned v=p[y*W+x]&255;
                    between|=v>std::min(dark,bright)+10 && v+10<std::max(dark,bright);
                }
                soft+=between;
            }
        }
        error=sum/n;softened=steps?double(soft)/steps:0;
    }
};
void synthetic(Bench& b) {
    // Nothing to smooth: flat, a gentle ramp, a texture whose steps stay
    // under the limit, a bright picture up to its border, a level line
    // one pixel thick and a square with level and upright sides only.
    {
        Pixels flat(W*H,grey(235)),ramp(W*H),grain(W*H),line(W*H,grey(200)),box(W*H,grey(40));
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            ramp[y*W+x]=grey(30+(x+y)*180/(W+H));
            grain[y*W+x]=grey(120+((x*7+y*13)%5)*4);
            if(y==77) line[y*W+x]=grey(20);
            if(x>=100 && x<180 && y>=60 && y<140) box[y*W+x]=grey(230);
        }
        need(b.run(flat,W,H)==flat,"A flat picture changed");
        need(b.run(ramp,W,H)==ramp,"A gentle ramp changed");
        need(b.run(grain,W,H)==grain,"A fine texture changed");
        need(b.run(line,W,H)==line,"A level line one pixel thick changed");
        need(b.run(box,W,H)==box,"A square with level and upright sides changed");
    }
    // Staircases at several slopes, both ways round and both directions.
    double worst=0,least=1;
    for(const Slope s:{Slope{60.3,.11,false,30,220},Slope{120.7,-.23,false,30,220},Slope{30.2,.47,false,220,40},
                       Slope{90.4,.09,true,30,220},Slope{200.6,-.31,true,200,60},Slope{70.5,.05,false,90,200}}) {
        const auto in=s.draw();
        const auto out=b.run(in,W,H);
        double before,after,stepsBefore,stepsAfter;
        s.measure(in,before,stepsBefore);
        s.measure(out,after,stepsAfter);
        unsigned outside=0,changed=0,astray=0;
        const unsigned lo=std::min(s.dark,s.bright),hi=std::max(s.dark,s.bright);
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const unsigned v=out[y*W+x]&255;
            outside+=v<lo || v>hi;
            if(out[y*W+x]!=in[y*W+x]) {
                ++changed;
                const double along=(s.upright?y:x)+.5,across=(s.upright?x:y)+.5;
                astray+=std::abs(across-s.line(along))>2;
            }
        }
        std::printf("Edge rising %+.2f%s: distance from the true edge %.4f -> %.4f, steps softened %.0f%% -> %.0f%%, %u pixels written.\n",
                    s.rise,s.upright?" (upright)":"",before,after,100*stepsBefore,100*stepsAfter,changed);
        need(!outside,"Smoothing left the range of the two colours");
        need(!astray,"A pixel away from the edge changed");
        need(stepsAfter>=.95,"Steps of a staircase stayed hard");
        worst=std::max(worst,after/before);least=std::min(least,stepsAfter);
    }
    need(worst<=.5,"A smoothed edge is not twice as close to the true edge");
    // A picture whose format cannot be read as colour is left alone.
    {
        const auto in=Slope{60.3,.11,false,30,220}.draw();
        need(b.run(in,W,H,false,DXGI_FORMAT_R8G8B8A8_UNORM)==in,"A refused picture changed");
        need(b.smooth.count().failed==1,"The refusal was not counted");
    }
    // Another size after the first.
    {
        Pixels little(64*48,grey(30));
        for(UINT y=0;y<48;++y) for(UINT x=0;x<64;++x) if(y+.5>20.2+.2*(x+.5)) little[y*64+x]=grey(220);
        auto p=b.picture(little,64,48);
        need(b.smooth.apply(b.ctx.Get(),p.target.Get()) && b.read(p)!=little,"A second size was not smoothed");
    }
    std::printf("PASS: edge smoothing. Worst remaining distance %.0f%% of the hard edge.\n",100*worst);
}
unsigned encoded(double v) {
    v=std::clamp(v,0.,1.);
    return unsigned(std::lround(255*(v<=.0031308?12.92*v:1.055*std::pow(v,1/2.4)-.055)));
}
// A world drawn at 40 % of the eye and enlarged, as a dynamic resolution
// level does. Smoothed after the enlargement, as it was, against smoothed
// before it. The enlargement is the one of the eye renderer: linear light,
// between four pixels, with a mild cubic weight.
void enlarged(Bench& b) {
    constexpr UINT w=128,h=80;
    constexpr double scale=2.5;
    static_assert(UINT(w*scale)==W && UINT(h*scale)==H);
    auto enlarge=[&](const Pixels& low) {
        Pixels out(W*H);
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const double px=(x+.5)/scale-.5,py=(y+.5)/scale-.5;
            const double fx=std::floor(px),fy=std::floor(py);
            auto weight=[](double a) {return a+.38*(a*a*(3-2*a)-a);};
            const double ax=weight(px-fx),ay=weight(py-fy);
            auto at=[&](double u,double v) {
                const UINT cx=UINT(std::clamp(u,0.,double(w-1))),cy=UINT(std::clamp(v,0.,double(h-1)));
                return linear(low[cy*w+cx]&255);
            };
            const double top=at(fx,fy)*(1-ax)+at(fx+1,fy)*ax,bottom=at(fx,fy+1)*(1-ax)+at(fx+1,fy+1)*ax;
            out[y*W+x]=grey(encoded(top*(1-ay)+bottom*ay));
        }
        return out;
    };
    for(const double rise:{.11,.31,.47}) {
        // In pixels of the low picture. Bright below the line.
        auto line=[&](double along) {return 11.3+rise*along;};
        constexpr unsigned dark=30,bright=230;
        Pixels low(w*h);
        for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) low[y*w+x]=grey(y+.5>line(x+.5)?bright:dark);
        const auto after=b.run(enlarge(low),W,H),before=enlarge(b.run(low,w,h)),hard=enlarge(low);
        // Distance from the truly covered eye picture in linear light,
        // over the pixels within four of the line.
        auto error=[&](const Pixels& p) {
            double sum=0;
            unsigned n=0;
            for(UINT x=24;x+24<W;++x) {
                const int row=int(std::floor(scale*line((x+.5)/scale)));
                for(int y=row-4;y<=row+4;++y) {
                    double inside=0;
                    for(int i=0;i<16;++i) inside+=std::clamp(y+1-scale*line((x+(i+.5)/16)/scale),0.,1.);
                    sum+=std::abs(linear(p[UINT(y)*W+x]&255)-(linear(dark)+(linear(bright)-linear(dark))*inside/16));
                    ++n;
                }
            }
            return sum/n;
        };
        // How far the middle of the edge lies from the true line, in
        // pixels of the eye: the height of what is left of the staircase.
        auto wander=[&](const Pixels& p) {
            const double middle=.5*(linear(dark)+linear(bright));
            double sum=0;
            unsigned n=0;
            for(UINT x=24;x+24<W;++x) {
                const double truth=scale*line((x+.5)/scale);
                for(int y=int(truth)-6;y<=int(truth)+6;++y) {
                    const double above=linear(p[UINT(y-1)*W+x]&255),here=linear(p[UINT(y)*W+x]&255);
                    if(above<middle && here>=middle) {
                        const double at=y-.5+(middle-above)/(here-above);
                        sum+=(at-truth)*(at-truth);
                        ++n;
                        break;
                    }
                }
            }
            return n?std::sqrt(sum/n):99.;
        };
        const double e0=error(hard),e1=error(after),e2=error(before);
        const double s0=wander(hard),s1=wander(after),s2=wander(before);
        std::printf("Enlarged 2.5 times, slope %.2f: edge off the true line by %.2f px hard, %.2f smoothed after, %.2f smoothed before."
                    " Distance from a perfectly sharp edge %.4f, %.4f, %.4f.\n",rise,s0,s1,s2,e0,e1,e2);
        need(s2<.7*s0 && s2<.7*s1,"Smoothing before the enlargement left the staircase");
        need(e2<1.3*e0,"Smoothing before the enlargement blurred the edge");
    }
}
Pixels load(const char* name,UINT& w,UINT& h) {
    std::ifstream file(name,std::ios::binary);
    std::string magic;
    unsigned max=0;
    file>>magic>>w>>h>>max;
    need(file && file.get()=='\n' && magic=="P6" && max==255 && w && h && w<=8192 && h<=8192,"Not an RGB picture");
    std::vector<unsigned char> raw(size_t(w)*h*3);
    need(bool(file.read(reinterpret_cast<char*>(raw.data()),raw.size())),"Short picture");
    Pixels p(size_t(w)*h);
    for(size_t i=0;i<p.size();++i) p[i]=0xff000000u|raw[i*3]|(raw[i*3+1]<<8)|(raw[i*3+2]<<16);
    return p;
}
}
// A moving subpixel cutout must exchange light with its two neighbours.
// A texture painted on an unbroken plane must not be touched. No camera
// history is available. All decisions must come from this eye alone.
// A one-code change on a soft corner used to flip the entire run,
// and a tiny depth change could turn off the line contribution at once.
// Exercise both switches as continuous ramps in both directions.
void continuity(Bench& b) {
    constexpr UINT side=48;
    int contrastStep=0,depthStep=0;
    for(bool upright:{false,true}) for(bool depthRamp:{false,true}) {
        auto index=[&](int x,int y){return upright?y+side*x:x+side*y;};
        Pixels base(side*side,grey(30));
        for(int y=0;y<side;++y) for(int x=0;x<side;++x)
            if(y>24 || (x>=24 && y==24)) base[index(x,y)]=grey(200);
        std::vector<float> z(side*side,.01f);
        Pixels previous;
        bool activated=false;
        for(int step=0;step<=(depthRamp?80:170);++step) {
            if(depthRamp) z[index(24,24)]=.01f*(1+.0002f*step);
            else base[index(24,24)]=grey(30+step);
            auto p=b.picture(base,side,side);
            auto guide=b.depth(z,side,side);
            need(b.smooth.apply(b.ctx.Get(),p.target.Get(),guide.Get()),"Missing edge guide");
            auto out=b.read(p);
            for(int y=22;y<=26;++y) for(int x=13;x<=35;++x) {
                int i=int(index(x,y));
                int v=int(out[i]&255);
                need(v>=29 && v<=201 && (out[i]>>24)==255,"Invalid energy or alpha at an edge");
                if(x==21 && y==24 && v>40) activated=true;
                if(previous.empty()) continue;
                int& peak=depthRamp?depthStep:contrastStep;
                peak=std::max(peak,std::abs(v-int(previous[i]&255)));
            }
            previous=std::move(out);
        }
        need(activated,"Corner test lost its staircase");
    }
    std::printf("Largest response to one code and to a small change in depth: %d, %d\n",contrastStep,depthStep);
    need(contrastStep<=7 && depthStep<=6,"A small change made a whole run switch suddenly");
}
void strands(Bench& b) {
    constexpr UINT w=128,h=96;
    for(bool vertical:{true,false}) {
        auto index=[&](int x,int y) {return vertical?x+w*y:y+w*x;};
        Pixels pixels(w*h,0xff383838u);
        std::vector<float> z(w*h,.008f);
        for(int line=0;line<96;++line) {
            pixels[index(26,line)]=pixels[index(48,line)]=pixels[index(75,line)]=0xff949494u;
            z[index(26,line)]=.0088f;
            z[index(75,line)]=0;
        }
        auto run=[&](UINT width) {
            auto p=b.picture(pixels,w,h);
            auto depth=b.depth(z,width,h);
            need(b.smooth.apply(b.ctx.Get(),p.target.Get(),depth.Get()),"Could not guide the edge filter");
            return b.read(p);
        };
        auto baseline=b.run(pixels,w,h);
        need(run(w-1)==baseline,"Mismatched guide affected the picture");
        auto out=run(w);
        int i=index(26,40);
        need((out[i]&255)<137 && (out[i]&255)>95,"Narrow cutout left hard or erased");
        need(out[index(25,40)]==out[index(27,40)],"Biased depth coverage");
        double energy=0,reference=0;
        for(int x=23;x<30;++x) {
            int j=index(x,40);
            energy+=linear(out[j]&255);reference+=linear(pixels[j]&255);
            need((out[j]>>24)==255,"Changed opacity during coverage resolve");
        }
        need(std::abs(energy-reference)<.01,"Narrow cutout lost energy");
        for(int x=38;x<92;++x)
            need(out[index(x,42)]==baseline[index(x,42)],"Altered a painted line or sky");
        // After the blade leaves the view the ground is uninterrupted.
        for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x)
            z[y*w+x]=.006f+.00002f*x+.00006f*y;
        need(run(w)==baseline,"Filtered a slope or reused a previous eye");
        // Four-way crossings may remove variation above the sampling
        // limit. They must never reverse the bright and dark phases.
        for(UINT y=0;y<h;++y) for(UINT x=0;x<w;++x) {
            const bool lit=(x+y)%2==0;
            pixels[y*w+x]=lit?0xff949494u:0xff383838u;
            z[y*w+x]=lit?.0088f:.008f;
        }
        auto mesh=run(w);
        auto bright=mesh[w*46+46]&255,dark=mesh[w*46+47]&255;
        need(bright>=dark && bright-dark<=2,"Crossing coverage inverted the checker");
    }
    std::puts("PASS: current eye coverage, energy, textures, slopes, sky and resize.");
}
int main(int argc,char** argv) try {
    const std::string command=argc>1?argv[1]:"";
    if(command=="--windows") {
        // Same layout as PassTrace: four 96 by 96 pixel windows per record.
        // Tests ignore the outer margin of each quadrant. Read exactly one
        // frame at a time. No history, scaling, or intermediate JPEG files.
        constexpr UINT side=192,n=side*side;
        need(_setmode(_fileno(stdin),_O_BINARY)!=-1 && _setmode(_fileno(stdout),_O_BINARY)!=-1,"Binary pipes");
        Bench b(false);
        Pixels image(n);
        std::vector<float> depth(n);
        for(;;) {
            const size_t bytes=std::fread(image.data(),1,n*sizeof(uint32_t),stdin);
            if(!bytes && std::feof(stdin)) break;
            need(bytes==n*sizeof(uint32_t) && std::fread(depth.data(),sizeof(float),n,stdin)==n,"Short window record");
            auto p=b.picture(image,side,side);
            auto guide=b.depth(depth,side,side);
            need(b.smooth.apply(b.ctx.Get(),p.target.Get(),guide.Get()),"Window refused");
            auto out=b.read(p);
            need(std::fwrite(out.data(),sizeof(uint32_t),n,stdout)==n && !std::fflush(stdout),"Write failed");
        }
        return 0;
    }
    if(command=="--file" || command=="--cost") {
        const int usual=command=="--file"?4:3;
        need(argc==usual || argc==usual+1,"Usage: --file IN.ppm OUT.ppm [depth.f32] | --cost IN.ppm [depth.f32]");
        Bench b(false);
        need(vr::test::hardware(b.device.Get()),"No graphics card");
        UINT w=0,h=0;
        const auto in=load(argv[2],w,h);
        ComPtr<ID3D11ShaderResourceView> guide;
        if(argc>usual) {
            std::vector<float> z(size_t(w)*h);
            std::ifstream stream(argv[usual],std::ios::binary);
            need(stream.read(reinterpret_cast<char*>(z.data()),z.size()*sizeof(float)) &&
                 stream.peek()==std::char_traits<char>::eof(),"Invalid eye depth length");
            guide=b.depth(z,w,h);
        }
        if(command=="--file") {
            auto p=b.picture(in,w,h);
            need(b.smooth.apply(b.ctx.Get(),p.target.Get(),guide.Get()),"The picture was refused");
            const auto out=b.read(p);
            size_t changed=0;
            for(size_t i=0;i<in.size();++i) changed+=in[i]!=out[i];
            std::ofstream file(argv[3],std::ios::binary);
            file<<"P6\n"<<w<<' '<<h<<"\n255\n";
            for(auto pixel:out) file.write(reinterpret_cast<const char*>(&pixel),3);
            need(bool(file),"Could not save");
            std::printf("%u x %u, %zu pixels written (%.2f%%).\n",w,h,changed,100.*changed/in.size());
            return 0;
        }
        // Two pictures stand for the two eyes. The clock stops when the
        // card has finished, so this is the work of one pair.
        auto left=b.picture(in,w,h),right=b.picture(in,w,h),fresh=b.picture(in,w,h);
        D3D11_QUERY_DESC q{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> done;
        need(SUCCEEDED(b.device->CreateQuery(&q,&done)),"No query");
        auto wait=[&] {
            b.ctx->End(done.Get());
            BOOL finished=FALSE;
            while(b.ctx->GetData(done.Get(),&finished,sizeof finished,0)!=S_OK || !finished) {}
        };
        std::vector<double> rounds;
        for(int round=0;round<6;++round) {
            const int pairs=40;
            double copies=0,total=0;
            for(int smooth=0;smooth<2;++smooth) {
                wait();
                const auto start=std::chrono::steady_clock::now();
                for(int i=0;i<pairs;++i) for(auto* p:{&left,&right}) {
                    // Every pair starts from the hard picture again.
                    b.ctx->CopyResource(p->texture.Get(),fresh.texture.Get());
                    if(smooth) need(b.smooth.apply(b.ctx.Get(),p->target.Get(),guide.Get()),"The picture was refused");
                }
                wait();
                const double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count()/pairs;
                (smooth?total:copies)=ms;
            }
            if(round) rounds.push_back(total-copies);
        }
        std::sort(rounds.begin(),rounds.end());
        std::printf("%u x %u: smoothing one pair costs %.3f ms at best, %.3f ms in the middle of 5 rounds.\n",
                    w,h,rounds.front(),rounds[rounds.size()/2]);
        return 0;
    }
    const bool warp=vr::test::software(argc,argv);
    Bench b(warp);
    if(!warp && !vr::test::hardware(b.device.Get())) {std::puts("SKIP: no graphics card.");return 0;}
    synthetic(b);
    strands(b);
    continuity(b);
    enlarged(b);
    return 0;
} catch(const std::exception& e) {
    std::printf("FAIL: %s\n",e.what());
    return 3;
}
