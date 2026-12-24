// Draws the names of a recorded game frame for one eye, with the shipped
// capture and compositor. The recordings hold GW2's own UI draws, never its
// letter textures: those are recovered from the picture.
//   NameShots cost <labels> [warp] [panels]    GPU time of the names, or of the whole interface, of both eyes
//   NameShots <recording without extension> <out.ppm> [x0 y0 x1 y1 scale] [right up forward] [cover] [black] [grey]
#include "HudDraw.h"
#include "HudExtract.h"
#include "TestDevice.h"
#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <limits>
#include <map>
#include <sstream>
#include <string>
#include <vector>
#pragma comment(lib,"gdi32.lib")
#pragma comment(lib,"user32.lib")

using namespace vr;
namespace {
using Texture=ComPtr<ID3D11Texture2D>;
using Target=ComPtr<ID3D11RenderTargetView>;
using View=ComPtr<ID3D11ShaderResourceView>;
using Pixels=std::vector<UINT>;
constexpr unsigned w=2560,h=1440;
ComPtr<ID3D11Device> d;
ComPtr<ID3D11DeviceContext> c;

Texture image(unsigned width,unsigned height,const void* data,unsigned pitch,DXGI_FORMAT format,Target* target=nullptr,View* view=nullptr) {
    D3D11_TEXTURE2D_DESC t{};t.Width=width;t.Height=height;t.ArraySize=t.SampleDesc.Count=t.MipLevels=1;t.Format=format;
    t.BindFlags=D3D11_BIND_SHADER_RESOURCE|(target?UINT(D3D11_BIND_RENDER_TARGET):0u);
    const D3D11_SUBRESOURCE_DATA init{data,pitch,0};
    Texture out;
    check(d->CreateTexture2D(&t,data?&init:nullptr,&out),"Image");
    if(view)check(d->CreateShaderResourceView(out.Get(),nullptr,view->GetAddressOf()),"Image view");
    if(target)check(d->CreateRenderTargetView(out.Get(),nullptr,target->GetAddressOf()),"Image target");
    return out;
}
struct Draw {
    UINT vlen{},vslen{},pslen{},stride{},first{},base{},topo{},count{},inst{},fmt{},fmt2{};
    std::vector<char> v,vs,ps;
    ComPtr<ID3D11Buffer> buffers[3];
    std::string page;
    bool range() const {return pslen==96 && count==6 && inst==1 && (stride==32 || stride==56 || stride==80);}
    bool load(std::ifstream& f,unsigned words) {
        if(!f.read(reinterpret_cast<char*>(&vlen),4*words))return false;
        if(words==9){fmt=stride==32?115:77;fmt2=stride==80?71:0;}
        const UINT binds[]{D3D11_BIND_VERTEX_BUFFER,D3D11_BIND_CONSTANT_BUFFER,D3D11_BIND_CONSTANT_BUFFER};
        std::vector<char>* to[]{&v,&vs,&ps};
        const UINT sizes[]{vlen,vslen,pslen};
        for(int i=0;i<3;++i)if(sizes[i]) {
            to[i]->resize(sizes[i]);f.read(to[i]->data(),sizes[i]);
            D3D11_BUFFER_DESC b{};b.ByteWidth=sizes[i];b.BindFlags=binds[i];
            const D3D11_SUBRESOURCE_DATA init{to[i]->data(),0,0};
            check(d->CreateBuffer(&b,&init,&buffers[i]),"Recorded buffer");
        }
        return bool(f);
    }
    void submit() const {
        const UINT offset=0;
        c->IASetVertexBuffers(0,1,buffers[0].GetAddressOf(),&stride,&offset);
        c->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY(topo));
        c->VSSetConstantBuffers(0,1,buffers[1].GetAddressOf());
        c->PSSetConstantBuffers(0,1,buffers[2].GetAddressOf());
        if(count==6 && inst==1)HudQuads::observe(c.Get(),first,INT(base));else HudQuads::boundary(c.Get());
    }
    // Where the text is on the screen and in its page.
    bool text(int (&to)[4],int (&from)[2],float& nearest,float& opacity) const {
        if(stride!=32 || !range())return false;
        float q[4][8],m[16],p[24];
        std::memcpy(q,v.data()+base*32,sizeof q);std::memcpy(m,vs.data(),sizeof m);std::memcpy(p,ps.data(),sizeof p);
        const float x=(1+m[3])*w/2,y=(1-m[7])*h/2,sx=m[0]*w/2,sy=m[5]*h/2;
        const float r[]{x+sx*q[0][0],y-sy*q[0][1],x+sx*q[3][0],y-sy*q[3][1]};
        for(int i=0;i<4;++i)to[i]=int(std::lround(r[i]));
        from[0]=int(std::lround(q[0][6]*256));from[1]=int(std::lround(q[0][7]*256));
        nearest=p[20]/p[7];opacity=p[3];
        return true;
    }
};
struct Patch {
    unsigned id{},x{},y{},w{},h{},format{};
    Pixels before,after;
    bool load(std::ifstream& f) {
        if(!f.read(reinterpret_cast<char*>(&id),24))return false;
        before.resize(size_t(w)*h);after.resize(before.size());
        f.read(reinterpret_cast<char*>(before.data()),4*before.size());f.read(reinterpret_cast<char*>(after.data()),4*after.size());
        return bool(f);
    }
};
Pixels lane(const std::string& name) {
    std::ifstream f(name,std::ios::binary);
    UINT head[3]{};f.read(reinterpret_cast<char*>(head),12);
    if(head[0]!=w || head[1]!=h)throw std::runtime_error("Recorded image is missing: "+name);
    Pixels out(w*h);f.read(reinterpret_cast<char*>(out.data()),4*out.size());
    return out;
}
// The least opaque letter that explains both pictures, as in HudExtract.hlsl.
uint16_t letter(UINT under,UINT printed,float opacity) {
    float a=0,b[3],p[3];
    for(int i=0;i<3;++i) {
        b[i]=((under>>(8*i))&255)/255.f;p[i]=((printed>>(8*i))&255)/255.f;
        const float s=p[i]-b[i];
        a=std::max(a,std::max(s/std::max(1-b[i],.004f),-s/std::max(b[i],.004f)));
    }
    if(a<2/255.f)return 0;
    a=std::min(a,1.f);
    unsigned out=unsigned(std::lround(15*std::min(1.f,a/opacity)))<<12;
    for(int i=0;i<3;++i)out|=unsigned(std::lround(15*std::clamp((p[i]-(1-a)*b[i])/a,0.f,1.f)))<<(4*i);
    return uint16_t(out);
}
// A name the game hid completely has no pixels to recover. Any other text of
// the same size shows as well where it would stand.
std::vector<uint16_t> written(int width,int height) {
    HDC dc=CreateCompatibleDC(nullptr);
    BITMAPINFO info{};info.bmiHeader={sizeof(BITMAPINFOHEADER),width,-height,1,32,BI_RGB};
    void* bits=nullptr;
    HBITMAP bmp=CreateDIBSection(dc,&info,DIB_RGB_COLORS,&bits,nullptr,0);
    SelectObject(dc,bmp);
    HFONT font=CreateFontW(-13,0,0,0,FW_BOLD,0,0,0,0,0,0,ANTIALIASED_QUALITY,0,L"Verdana");
    SelectObject(dc,font);SetBkMode(dc,TRANSPARENT);SetTextColor(dc,0xffffff);
    RECT r{0,0,width,height};
    DrawTextW(dc,width>70?L"(hidden 1)":L"(hid)",-1,&r,DT_CENTER|DT_VCENTER|DT_SINGLELINE);
    GdiFlush();
    const auto* s=static_cast<const UINT*>(bits);
    const auto ink=[&](int x,int y){return x<0 || y<0 || x>=width || y>=height?0:int(s[y*width+x]&255);};
    std::vector<uint16_t> out(size_t(width)*height);
    for(int y=0;y<height;++y)for(int x=0;x<width;++x) {
        int edge=0;
        for(int j=-1;j<=1;++j)for(int i=-1;i<=1;++i)edge=std::max(edge,ink(x+i,y+j));
        const unsigned k=unsigned(ink(x,y)*15/255);
        out[size_t(y)*width+x]=uint16_t((unsigned(edge*15/255)<<12)|(k<<8)|(k*3/4<<4)|(k/3));
    }
    DeleteDC(dc);DeleteObject(bmp);DeleteObject(font);
    return out;
}
// A crowd of names with a bar each, seen with the lens of a headset.
int cost(unsigned labels,bool software,bool panels) {
    const unsigned side=software?640:2560,turns=software?2:32;
    auto f=std::make_shared<HudFrame>();
    f->width=w;f->height=h;f->nameRows=h;f->namePass=true;f->letterWidth=512;f->letterRows=256;
    f->lens={1.1f,1.1f*h/w};f->generation=1;f->sequence=1;f->time=f->decodedMs=GetTickCount64();
    f->camera.front[2]=f->camera.up[1]=1;
    Pixels art(size_t(w)*f->rows());
    for(unsigned y=0;y<256;++y)for(unsigned x=0;x<512;++x)if((x+y)%5<3)art[size_t(2*h+y)*w+x]=0xffe0e0e0;
    for(unsigned i=0;i<labels;++i) {
        const unsigned x=350+210*(i/2%9),y=200+110*(i/18),bar=i&1;
        WorldCaption q{x,y+(bar?18:0),x+(bar?100:120),y+(bar?30:20),6+float(i)*.4f};
        q.isolated=true;q.kind=bar?WorldCaption::Kind::Fill:WorldCaption::Kind::Text;
        q.contact={x+60.f,y+30.f};q.sight.goal=1.5f;
        if(!bar)q.ink={uint16_t(i*7%380),uint16_t(i*13%230),1};
        q.band=1.27f;
        for(unsigned v=q.top;v<q.bottom;++v)std::fill_n(art.begin()+size_t(h+v)*w+q.left,q.right-q.left,0xffc0c0c0);
        f->labels.push_back(q);
    }
    f->nativeLabels=labels;
    if(panels) { // all of the screen half covered
        for(size_t i=0;i<size_t(w)*h;++i)art[i]=0x80402010;
        for(unsigned y=0;y<h;y+=4)for(unsigned x=0;x<w;x+=4)f->artwork.mark(x/4,y/4);
    }
    Sample sample;sample.hud=f;sample.info.cameraOnly=true;sample.info.width=w;sample.info.height=h;sample.info.generation=1;
    const auto texture=image(w,f->rows(),art.data(),4*w,DXGI_FORMAT_R8G8B8A8_UNORM,nullptr,&sample.hudColor);
    Target rt;View depth;
    const auto target=image(side,side,nullptr,0,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,&rt);
    std::vector<float> z(size_t(side)*side);
    for(size_t i=0;i<z.size();++i)z[i]=.08f/(4+float(i/7%60));
    const auto scenery=image(side,side,z.data(),4*side,DXGI_FORMAT_R32_FLOAT,nullptr,&depth);
    Settings s;s.gameHud=panels;s.worldLabels=true;s.nameSize=100;s.worldScale=1;
    HudDraw draw;
    ComPtr<ID3D11Query> clock,at[2];
    D3D11_QUERY_DESC q{D3D11_QUERY_TIMESTAMP_DISJOINT,0};
    check(d->CreateQuery(&q,&clock),"Clock");q.Query=D3D11_QUERY_TIMESTAMP;
    for(auto& t:at)check(d->CreateQuery(&q,&t),"Clock");
    for(unsigned mode=0;mode<3;++mode) {
        lab::nameCover=mode;
        std::vector<double> gpu,cpu;
        for(unsigned n=0;n<(software?20u:150u);++n) {
            f->time=f->decodedMs=GetTickCount64();
            const auto pair=draw.prepare(c.Get(),sample,s,f->time);
            if(!pair.names || pair.hud!=panels)throw std::runtime_error("Names were not accepted");
            LARGE_INTEGER from,to,rate;QueryPerformanceFrequency(&rate);
            c->Begin(clock.Get());c->End(at[0].Get());
            QueryPerformanceCounter(&from);
            // Sixteen pairs, one alone ends before the clock of the card rises.
            for(unsigned i=0;i<turns;++i) {
                Eye eye;eye.left=eye.down=-1.1f;eye.right=eye.up=1.1f;eye.position[0]=i&1?.032f:-.032f;
                const HudDraw::Scene scene{depth.Get(),eye,true};
                if(!draw.draw(c.Get(),rt.Get(),side,side,eye,eye,f->camera,pair,0,&scene))throw std::runtime_error("No names");
            }
            QueryPerformanceCounter(&to);
            c->End(at[1].Get());c->End(clock.Get());c->Flush();
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT freq{};UINT64 t[2]{};
            while(c->GetData(clock.Get(),&freq,sizeof freq,0)!=S_OK)Sleep(0);
            for(int i=0;i<2;++i)while(c->GetData(at[i].Get(),&t[i],sizeof t[i],0)!=S_OK)Sleep(0);
            if(freq.Disjoint || !freq.Frequency)continue;
            gpu.push_back(1000.*double(t[1]-t[0])/double(freq.Frequency)*2/turns);
            cpu.push_back(1000.*double(to.QuadPart-from.QuadPart)/double(rate.QuadPart)*2/turns);
        }
        if(gpu.empty())return 4;
        std::sort(gpu.begin(),gpu.end());std::sort(cpu.begin(),cpu.end());
        std::printf("%u labels, %u x %u, mode %u. Both eyes, GPU median %.4f, 95%% %.4f ms. CPU median %.4f ms.\n",labels,side,side,mode,
                    gpu[gpu.size()/2],gpu[gpu.size()*95/100],cpu[cpu.size()/2]);
    }
    return 0;
}
} // namespace

int main(int argc,char** argv) try {
    if(argc<3)return 2;
    if(!std::strcmp(argv[1],"cost")){
        const auto has=[&](const char* word){return std::any_of(argv+3,argv+argc,[&](const char* a){return !std::strcmp(a,word);});};
        return test::create(has("warp"),nullptr,0,&d,&c)?cost(unsigned(std::atoi(argv[2])),has("warp"),has("panels")):77;
    }
    const std::string prefix=argv[1];
    const auto number=[&](int i,float other){return argc>i?float(std::atof(argv[i])):other;};
    const float crop[]{number(3,0),number(4,0),number(5,w),number(6,h)},scale=number(7,1);
    const float step[]{number(8,0),number(9,0),number(10,0)};
    const unsigned cover=unsigned(number(11,1));
    const bool black=number(12,0)!=0,grey=number(13,0)!=0; // grey: pages without the colour of the text
    if(!test::create(false,nullptr,0,&d,&c))return 77;
    std::ifstream meta(prefix+".txt");
    std::string token;unsigned tick,width,height;float farPlane=0;
    good_render::Camera camera{};
    meta>>token>>token>>tick>>width>>height>>farPlane>>camera.aspect>>camera.fov;
    for(auto* p:{camera.position,camera.front,camera.up}){meta>>token>>token;for(int i=0;i<3;++i)meta>>p[i];}
    if(!meta || width!=w || height!=h)throw std::runtime_error("Unknown recording");
    // One line per draw with the textures it used.
    std::vector<std::string> pages;
    for(std::string line;std::getline(meta,line);) {
        if(line.empty() || line[0]<'0' || line[0]>'9')continue;
        std::istringstream words(line);std::string page;
        for(std::string q;words>>q;)if(page.empty() && q.find(':')!=q.npos)page=q;
        pages.push_back(page);
    }
    const bool still=std::ifstream(prefix+".depth").good(); // a whole frame, or only the pixels each draw changed
    std::ifstream draws(prefix+".native",std::ios::binary);
    std::vector<Draw> items;
    // The other kind leaves out the first line, a draw that is not part of the interface.
    for(const size_t skip=still?0:1;;) {
        Draw q;
        if(!q.load(draws,still?9:11))break;
        if(items.size()+skip<pages.size())q.page=pages[items.size()+skip];
        items.push_back(std::move(q));
    }
    Pixels world,hud;
    std::vector<float> z(size_t(w)*h,1);
    std::vector<Patch> patches;
    if(still) {
        world=lane(prefix+".world");hud=lane(prefix+".hud");
        const auto raw=lane(prefix+".depth");std::memcpy(z.data(),raw.data(),4*raw.size());
    } else {
        std::ifstream f(prefix+".patch",std::ios::binary);
        for(;;){Patch p;if(!p.load(f))break;patches.push_back(std::move(p));}
        world.assign(size_t(w)*h,0xff534031);hud=world;
        std::vector<char> known(world.size());
        for(auto& p:patches)for(unsigned y=0;y<p.h;++y)for(unsigned x=0;x<p.w;++x) {
            const size_t i=size_t(y+p.y)*w+x+p.x,k=size_t(y)*p.w+x;
            if(((p.before[k]^p.after[k])&0xffffff)==0)continue;
            if(!known[i]){known[i]=1;world[i]=p.before[k];}
            hud[i]=p.after[k];
        }
    }
    // Rebuild the letter pages.
    struct Page {std::vector<uint16_t> ink=std::vector<uint16_t>(256*256);View view;Texture texture;};
    std::map<std::string,Page> letters;
    struct Run {int to[4],from[2];float opacity;double hidden;std::vector<uint16_t> ink;std::string page;};
    std::vector<Run> runs;
    for(size_t j=0;j<items.size();++j) {
        Run r{};float nearest=0;
        if(!items[j].text(r.to,r.from,nearest,r.opacity))continue;
        const int W=r.to[2]-r.to[0],H=r.to[3]-r.to[1];
        r.page=items[j].page;r.ink.resize(size_t(W)*H);
        const Patch* own=nullptr;
        for(auto& p:patches)if(p.id==j+2)own=&p;
        for(int y=0;y<H;++y)for(int x=0;x<W;++x) {
            const int X=x+r.to[0],Y=y+r.to[1];
            if(X<0 || Y<0 || X>=int(w) || Y>=int(h))continue;
            const size_t i=size_t(Y)*w+X;
            if(still) {r.ink[size_t(y)*W+x]=letter(world[i],hud[i],r.opacity);r.hidden+=z[i]<nearest;}
            else if(own) {
                const int u=X-int(own->x),v=Y-int(own->y);
                if(u>=0 && v>=0 && u<int(own->w) && v<int(own->h))
                    r.ink[size_t(y)*W+x]=letter(own->before[size_t(v)*own->w+u],own->after[size_t(v)*own->w+u],r.opacity);
            }
        }
        r.hidden/=double(W)*H;
        runs.push_back(std::move(r));
    }
    for(auto& r:runs) {
        const int W=r.to[2]-r.to[0],H=r.to[3]-r.to[1];
        const std::vector<uint16_t>* ink=&r.ink;
        std::vector<uint16_t> other;
        if(r.hidden>.001) {
            ink=nullptr;
            for(auto& q:runs)if(q.hidden<=.001 && q.to[2]-q.to[0]==W && q.to[3]-q.to[1]==H)ink=&q.ink;
            if(!ink){other=written(W,H);ink=&other;}
        }
        auto& page=letters[r.page];
        for(int y=0;y<H;++y)for(int x=0;x<W;++x)
            if(r.from[0]+x<256 && r.from[1]+y<256)page.ink[size_t(r.from[1]+y)*256+r.from[0]+x]=(*ink)[size_t(y)*W+x];
    }
    if(grey)for(auto& [name,p]:letters)for(auto& v:p.ink) {
        const unsigned m=std::max({v&15u,(v>>4)&15u,(v>>8)&15u});
        v=uint16_t((v&0xf000)|(m<<8)|(m<<4)|m);
    }
    for(auto& [name,p]:letters)p.texture=image(256,256,p.ink.data(),512,DXGI_FORMAT_B4G4R4A4_UNORM,nullptr,&p.view);
    View art,mask;
    image(256,256,nullptr,0,DXGI_FORMAT_BC3_UNORM,nullptr,&art);
    image(256,256,nullptr,0,DXGI_FORMAT_BC1_UNORM,nullptr,&mask);
    Target base,output;View linear;
    auto scene=image(w,h,world.data(),4*w,DXGI_FORMAT_B8G8R8A8_UNORM,&base);
    auto target=image(w,h,world.data(),4*w,DXGI_FORMAT_B8G8R8A8_UNORM,&output);
    image(w,h,z.data(),4*w,DXGI_FORMAT_R32_FLOAT,nullptr,&linear);
    Bridge bridge;HudExtract extract;HudSource latest;
    good_render::Moment m{};
    m.context=c.Get();m.camera=&camera;m.z_far=farPlane;m.linear_depth=linear.Get();m.width=w;m.height=h;
    const auto put=[&](unsigned x,unsigned y,unsigned W,unsigned H,const Pixels& from) {
        const D3D11_BOX box{x,y,0,x+W,y+H,1};
        c->UpdateSubresource(target.Get(),0,&box,from.data()+size_t(y)*w+x,4*w,0);
    };
    lab::nameCover=cover;
    for(unsigned n=0;n<60 && !latest.color;++n) {
        const auto now=GetTickCount64();
        m.moment=good_render::MOMENT_WORLD_FINISHED;
        c->OMSetRenderTargets(1,base.GetAddressOf(),nullptr);
        bridge.onWorld(m);extract.observe(m,bridge,now);
        c->CopyResource(target.Get(),scene.Get());
        c->OMSetRenderTargets(1,output.GetAddressOf(),nullptr);
        Pixels pixels=world;
        for(size_t j=0;j<items.size();++j) {
            const auto& q=items[j];
            if(still && !q.range())continue;
            ID3D11ShaderResourceView* in[]{q.stride==32 && letters.count(q.page)?letters[q.page].view.Get():art.Get(),mask.Get()};
            c->PSSetShaderResources(0,2,in);
            q.submit();
            for(auto& p:patches)if(p.id==j+2) {
                for(unsigned y=0;y<p.h;++y)for(unsigned x=0;x<p.w;++x) {
                    const size_t k=size_t(y)*p.w+x;
                    if((p.before[k]^p.after[k])&0xffffff)pixels[size_t(y+p.y)*w+x+p.x]=p.after[k];
                }
                put(p.x,p.y,p.w,p.h,pixels);
            }
        }
        if(still) {
            for(auto& r:runs) {
                const unsigned l=unsigned(std::max(0,r.to[0])),t=unsigned(std::max(0,r.to[1]));
                put(l,t,std::min(int(w),r.to[2])-l,std::min(int(h),r.to[3])-t,hud);
            }
            HudQuads::boundary(c.Get());
            put(0,0,w,h,hud);
        }
        ID3D11ShaderResourceView* none[2]{};c->PSSetShaderResources(0,2,none);
        m.moment=good_render::MOMENT_BEFORE_WINDOWS;extract.observe(m,bridge,now);
        m.moment=good_render::MOMENT_UI_FINISHED;extract.observe(m,bridge,now);
        c->Flush();
        latest=extract.current(GetTickCount64(),bridge.generation());
        if(!latest.color)Sleep(2);
    }
    if(!latest.color)throw std::runtime_error("The recording gave no interface");
    const auto& f=*latest.layout;
    D3D11_TEXTURE2D_DESC desc{};latest.color->GetDesc(&desc);desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
    Texture copy;check(d->CreateTexture2D(&desc,nullptr,&copy),"Interface copy");c->CopyResource(copy.Get(),latest.color);
    Sample sample;sample.hud=latest.layout;sample.info.cameraOnly=true;sample.info.width=w;sample.info.height=h;sample.info.generation=f.generation;
    check(d->CreateShaderResourceView(copy.Get(),nullptr,&sample.hudColor),"Interface view");
    // What stands before this eye: the game's own surfaces, moved by depth.
    const unsigned W=unsigned(std::lround((crop[2]-crop[0])*scale)),H=unsigned(std::lround((crop[3]-crop[1])*scale));
    const float tx=f.lens.tanX,ty=f.lens.tanY;
    Pixels seen(size_t(w)*h,black?0xff000000u:0xff2a2018u);
    std::vector<float> depth(seen.size(),std::numeric_limits<float>::infinity());
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x) {
        const size_t i=size_t(y)*w+x;
        const float a=z[i]*farPlane,away=a-step[2];
        if(!still){if(!black)seen[i]=0xff31403au;continue;}
        if(!(away>.1f))continue;
        const float u=(((2*(x+.5f)/w-1)*tx*a-step[0])/(away*tx)+1)*w/2-.5f;
        const float v=(1-((1-2*(y+.5f)/h)*ty*a-step[1])/(away*ty))*h/2-.5f;
        const UINT p=world[i],rgb=0xff000000u|((p&255)<<16)|(p&0xff00)|((p>>16)&255);
        for(int j=0;j<2;++j)for(int k=0;k<2;++k) {
            const int X=int(std::floor(u))+k,Y=int(std::floor(v))+j;
            if(X<0 || Y<0 || X>=int(w) || Y>=int(h))continue;
            const size_t o=size_t(Y)*w+X;
            if(away<depth[o]){depth[o]=away;if(!black)seen[o]=rgb;}
        }
    }
    std::vector<float> eyeDepth(depth.size());
    size_t holes=0;
    for(size_t i=0;i<depth.size();++i) {
        // Sky stays empty, as in the eye.
        const bool known=still && std::isfinite(depth[i]);
        holes+=!known;
        eyeDepth[i]=known && depth[i]<.99f*farPlane?.08f/depth[i]:0;
    }
    Pixels backing(size_t(W)*H);
    for(unsigned y=0;y<H;++y)for(unsigned x=0;x<W;++x)
        backing[size_t(y)*W+x]=seen[size_t(std::min(h-1.f,crop[1]+(y+.5f)/scale))*w+size_t(std::min(w-1.f,crop[0]+(x+.5f)/scale))];
    Target rt;
    auto picture=image(W,H,backing.data(),4*W,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,&rt);
    View eyeView;
    auto eyeImage=image(w,h,eyeDepth.data(),4*w,DXGI_FORMAT_R32_FLOAT,nullptr,&eyeView);
    Eye eye;
    eye.position[0]=step[0];eye.position[1]=step[1];eye.position[2]=-step[2];
    eye.left=(2*crop[0]/w-1)*tx;eye.right=(2*crop[2]/w-1)*tx;eye.up=(1-2*crop[1]/h)*ty;eye.down=(1-2*crop[3]/h)*ty;
    Settings s;s.gameHud=false;s.worldLabels=true;s.nameSize=100;s.worldScale=1;
    HudDraw draw;
    const auto pair=draw.prepare(c.Get(),sample,s,f.decodedMs);
    if(!pair.names)throw std::runtime_error("Names were not accepted");
    Eye whole=eye;whole.left=-tx;whole.right=tx;whole.up=ty;whole.down=-ty;
    const HudDraw::Scene surroundings{eyeView.Get(),whole,true};
    draw.draw(c.Get(),rt.Get(),W,H,eye,eye,camera,pair,0,still?&surroundings:nullptr);
    picture->GetDesc(&desc);desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    Texture read;check(d->CreateTexture2D(&desc,nullptr,&read),"Readback");c->CopyResource(read.Get(),picture.Get());
    D3D11_MAPPED_SUBRESOURCE map{};check(c->Map(read.Get(),0,D3D11_MAP_READ,0,&map),"Readback");
    std::ofstream out(argv[2],std::ios::binary);
    out<<"P6\n"<<W<<' '<<H<<"\n255\n";
    for(unsigned y=0;y<H;++y) {
        const auto* row=static_cast<const char*>(map.pData)+size_t(map.RowPitch)*y;
        for(unsigned x=0;x<W;++x)out.write(row+4*x,3);
    }
    c->Unmap(read.Get(),0);
    unsigned kinds[8]{},whole2=0;
    for(auto& a:f.labels){++kinds[unsigned(a.kind)];whole2+=f.individual(a);}
    std::printf("%s: %zu draws, labels %zu (text %u with own letters %u, art %u, bars %u), empty eye depth %.1f%%.\n",prefix.c_str(),items.size(),
                f.labels.size(),kinds[0],whole2,kinds[1],kinds[2],100.*holes/depth.size());
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"%s\n",e.what());return 1;}
