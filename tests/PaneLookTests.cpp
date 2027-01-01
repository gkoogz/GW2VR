// The look of windows and their row: painter, movement of the row and pictures
// for a person. Software devices and invented windows only.
#include "panes/PaneLook.h"
#include "panes/PaneText.h"
#include "LitStereo.h"
#include "Scene.h"
#include "TestDevice.h"
#include <objidl.h>
#include <wincodec.h>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <stdexcept>
#include <string>
#include <vector>
namespace Gdiplus {using std::min;using std::max;}
#pragma warning(push)
#pragma warning(disable:4458)
#include <gdiplus.h>
#pragma warning(pop)
#pragma comment(lib,"gdiplus.lib")

using namespace vr;
using namespace vr::pane;
using Microsoft::WRL::ComPtr;
namespace {
constexpr float rad=HudPlacement::rad;
void expect(bool ok,const char* message) {if(!ok)throw std::runtime_error(message);}

struct Gpu{
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    Gpu() {expect(vr::test::create(true,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&ctx),"No software device");}
};
struct Image{
    unsigned w{},h{};
    std::vector<uint8_t> rgba;
    const uint8_t* at(unsigned x,unsigned y) const {return &rgba[4*(size_t(y)*w+x)];}
};
struct Eyeful{                                               // one eye image
    Gpu& gpu;
    unsigned w,h;
    ComPtr<ID3D11Texture2D> texture;
    ComPtr<ID3D11RenderTargetView> view;
    Eyeful(Gpu& g,unsigned width,unsigned height):gpu(g),w(width),h(height) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(gpu.device->CreateTexture2D(&d,nullptr,&texture)) &&
               SUCCEEDED(gpu.device->CreateRenderTargetView(texture.Get(),nullptr,&view)),"Eye target");
    }
    void clear(float r,float g,float b,float a=1) {
        const float c[]{r,g,b,a};
        gpu.ctx->ClearRenderTargetView(view.Get(),c);
    }
    Image read() {
        D3D11_TEXTURE2D_DESC d{};texture->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING;d.BindFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> copy;
        expect(SUCCEEDED(gpu.device->CreateTexture2D(&d,nullptr,&copy)),"Readback");
        gpu.ctx->CopyResource(copy.Get(),texture.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(gpu.ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Map readback");
        Image out{w,h,std::vector<uint8_t>(size_t(w)*h*4)};
        for(unsigned y=0;y<h;++y)
            std::memcpy(out.rgba.data()+size_t(y)*w*4,static_cast<uint8_t*>(m.pData)+size_t(y)*m.RowPitch,size_t(w)*4);
        gpu.ctx->Unmap(copy.Get(),0);
        return out;
    }
};
Eye look(float yaw,float pitch,float x) {
    // Yaw to the right and pitch up in degrees, the eye x metres right of the seat.
    const float y=-yaw*rad*.5f,p=pitch*rad*.5f;
    Eye e;
    e.orientation[0]=std::sin(p)*std::cos(y);e.orientation[1]=std::cos(p)*std::sin(y);
    e.orientation[2]=-std::sin(p)*std::sin(y);e.orientation[3]=std::cos(p)*std::cos(y);
    e.position[0]=x*std::cos(yaw*rad);e.position[2]=x*std::sin(yaw*rad);
    e.left=e.down=-1.4f;e.right=e.up=1.4f;                   // about a Steam Frame
    return e;
}
struct Pair{Eye left,right;
    Pair(float yaw,float pitch):left(look(yaw,pitch,-.032f)),right(look(yaw,pitch,.032f)) {}
    View view(unsigned width) const {return View::from(left,right,1,width);}
};
// Where a point of the seat lands in an eye image, by hand.
bool project(const Eye& e,Point p,unsigned size,float& u,float& v) {
    const auto* q=e.orientation;
    const float x=q[0],y=q[1],z=q[2],w=q[3],d[]{p.x-e.position[0],p.y-e.position[1],-p.z-e.position[2]};
    const float side=d[0]*(1-2*(y*y+z*z))+d[1]*2*(x*y+w*z)+d[2]*2*(x*z-w*y);
    const float rise=d[0]*2*(x*y-w*z)+d[1]*(1-2*(x*x+z*z))+d[2]*2*(y*z+w*x);
    const float ahead=-(d[0]*2*(x*z+w*y)+d[1]*2*(y*z-w*x)+d[2]*(1-2*(x*x+y*y)));
    if(!(ahead>.05f))return false;
    u=(side/ahead-e.left)/(e.right-e.left)*size;
    v=(e.up-rise/ahead)/(e.up-e.down)*size;
    return true;
}

// ------------------------------------------------------------------ tests
void testRoomEye() {
    Gpu gpu;
    PanePainter painter;
    expect(painter.init(gpu.device.Get()),"Eye shader");
    constexpr unsigned n=512;
    Eyeful rt(gpu,n,n);
    const auto button=Pane::window(-.56f,-.48f,2.5f,4.4f,1,0);
    for(float side:{-.032f,.032f})for(bool open:{false,true})for(bool hot:{false,true}) {
        auto eye=look(button.yaw/rad,button.pitch()/rad,side);
        eye.left=eye.down=-.13f;eye.right=eye.up=.13f;
        float x,y;
        expect(project(eye,button.point(.5f,.5f),n,x,y),"Disc visibility");
        rt.clear(0,0,0,0);
        painter.begin(gpu.ctx.Get(),rt.view.Get(),n,n,eye,1);
        painter.eyeButton(button,open,hot,false);
        painter.end();
        const auto ink=rt.read();
        unsigned pixels=0,coloured=0;
        double cx=0,cy=0;
        for(unsigned v=0;v<n;++v)for(unsigned u=0;u<n;++u) {
            const auto p=ink.at(u,v);
            if(p[3]>128) {++pixels;cx+=u+.5;cy+=v+.5;}
            if(p[0]>230 && (open?p[1]>180:p[1]<140))++coloured;
        }
        expect(pixels>17000 && pixels<19000 && coloured>800,"Missing eye graphic or incorrect colour");
        expect(std::abs(cx/pixels-x)<.4 && std::abs(cy/pixels-y)<.4,"Icon is off its ray target");
        // The slash crosses the pupil, the ordinary eye leaves it open.
        expect((ink.at(unsigned(x),unsigned(y))[0]<110)==open,"Slash in wrong state");
    }
}
void testPlaces() {
    Gpu gpu;
    PanePainter painter;
    expect(painter.init(gpu.device.Get()),"The painter could not be prepared");
    constexpr unsigned n=1600;
    Eyeful eye(gpu,n,n);
    float worst=0,uneven=0;
    unsigned marks=0;
    for(float yaw:{0.f,90.f,180.f})for(float curve:{0.f,.4f,1.f})for(float scale:{1.f,2.5f}) {
        Pair pair(yaw,-6);
        for(auto* e:{&pair.left,&pair.right})for(auto& p:e->position)p/=scale;
        const auto pane=Pane::window((yaw+8)*rad,-10*rad,1.9f,50,1.6f,curve);
        for(float x:{-24.f,0.f,23.f})for(float y:{-17.f,3.f,14.f}) {
            float v[2]{};
            for(int i=0;i<2;++i) {
                auto e=i?pair.right:pair.left;
                eye.clear(0,0,0);
                painter.begin(gpu.ctx.Get(),eye.view.Get(),n,n,e,scale);
                Quad q{&pane,x,y,.6f,.6f,.6f};
                painter.draw(q);
                painter.end();
                const auto image=eye.read();
                double a=0,b=0,sum=0;
                for(unsigned r=0;r<n;++r)for(unsigned c=0;c<n;++c)if(const double k=image.at(c,r)[3]==255?image.at(c,r)[1]:0;k>0) {
                    a+=k*(c+.5);b+=k*(r+.5);sum+=k;
                }
                expect(sum>0,"A mark is missing");
                float u;
                for(auto& p:e.position)p*=scale;
                expect(project(e,pane.point(.5f+x/pane.width(),.5f-y/pane.height()),n,u,v[i]),"Mark behind the head");
                worst=std::max(worst,float(std::hypot(a/sum-u,b/sum-v[i])));
                v[i]=float(b/sum);
                ++marks;
            }
            uneven=std::max(uneven,std::abs(v[0]-v[1]));
        }
    }
    std::printf("%u marks: at most %.2f px beside Pane::point, %.3f px higher in one eye.\n",marks,worst,uneven);
    expect(worst<1 && uneven<.1f,"Drawing and geometry disagree");
}
void settle(Switcher& s,const View& view,int refreshes=90) {for(int i=0;i<refreshes;++i)s.tick(view,1u<<30,.011f);}
std::vector<Entry> entries(std::initializer_list<float> shapes) {
    std::vector<Entry> list;
    for(float a:shapes) {list.emplace_back();list.back().aspect=a;}
    return list;
}
float widthOf(const Switcher& s,const std::vector<Entry>& list,unsigned i) {
    return Switcher::height*std::clamp(list[i].aspect,Switcher::slim,Switcher::broad)*(1+Switcher::grown*s.chosen(i));
}
void testCover() {
    Gpu gpu;
    PanePainter painter;
    expect(painter.init(gpu.device.Get()),"The painter could not be prepared");
    constexpr unsigned n=900;
    Eyeful eye(gpu,n,n);
    for(float pitch:{0.f,25.f})for(unsigned windows:{0u,1u,3u,12u}) {
        const Pair pair(0,pitch);
        const auto view=pair.view(n);
        Switcher s;
        s.open(std::vector<Entry>(windows),false,view,1000,false);
        s.step(windows>3?6:0);
        settle(s,view);
        Item items[maxTiles+1];
        Dressed dressed[maxTiles+1];
        const unsigned count=s.items(items,.4f,1.5f);
        expect(count && items[count-1].whole==Part::Panel,"The strip behind the cards is missing");
        for(unsigned i=0;i<count;++i)dressed[i].item=&items[i];
        // Over an opening of the keyboard view, where alpha is 0.
        eye.clear(0,0,0,0);
        painter.begin(gpu.ctx.Get(),eye.view.Get(),n,n,pair.left,1);
        drawSwitcher(painter,s,dressed,count,{});
        painter.end();
        const auto image=eye.read();
        const auto dark=s.area(1.5f);
        const int full=int(std::lround(255*veil(look::shade)));
        unsigned cards=0,area=0;
        for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x) {
            Sight sight;
            const auto& e=pair.left;
            sight.from={e.position[0],e.position[1],-e.position[2]};
            const float a=(x+.5f)/n*2.8f-1.4f,b=1.4f-(y+.5f)/n*2.8f,c=std::cos(pitch*rad),d=std::sin(pitch*rad);
            direction({a,b*c+d,c-b*d},sight.yaw,sight.pitch);
            const int alpha=image.at(x,y)[3];
            float u,v,range,inside=-1e9f;
            for(unsigned i=0;i+1<count;++i)if(items[i].place.meets(sight,u,v,range))
                inside=std::max(inside,std::min((.5f-std::abs(u-.5f))*items[i].place.width(),(.5f-std::abs(v-.5f))*items[i].place.height()));
            if(inside>.5f) {expect(alpha==255,"A card has a hole");++cards;continue;}
            if(inside>-.5f)continue;
            // Between and around the cards: one even darkness, never added up.
            expect(dark.pane.meets(sight,u,v,range),"The dark area ends in view");
            const float dx=std::abs((u-.5f)*dark.pane.width()-dark.x)-dark.halfWidth,dy=std::abs((.5f-v)*dark.pane.height()-dark.y)-dark.halfHeight;
            if(std::max(dx,dy)<-.5f) {expect(std::abs(alpha-full)<=1,"The dark area is uneven");++area;}
            else if(std::max(dx,dy)>dark.soft+.5f)expect(!alpha,"The dark area has no end");
            else expect(alpha<=full+1,"The dark adds up");
        }
        expect(area>100 && (cards>2000)==(windows>0),"Row or dark area is missing");
    }
    ComPtr<ID3D11ShaderResourceView> bound;
    gpu.ctx->PSGetShaderResources(0,1,&bound);
    expect(!bound,"An image was left bound");
}
void testMovement() {
    const auto view=Pair(0,0).view(2125);
    const auto list=entries({1.6f,1.45f,2.4f,.4f,1.6f,1.78f,1.6f,1,1.6f,1.6f,1.6f,1.6f});
    Switcher s;
    // A tap.
    s.open(list,false,view,1000,false);
    for(uint64_t t=1000;t<1149;t+=11) {s.tick(view,t,.011f);expect(!s.visible(),"A short tap showed the row");}
    expect(s.selected()==0 && s.active(),"The first window was not chosen");
    s.close(1149);s.tick(view,1160,.011f);
    expect(!s.visible() && !s.active() && s.selected()==-1,"The row came after a tap");
    // Start: 10 % of the screen left of the middle, in order, even gaps.
    for(const auto& hud:{HudPlacement::fit(16.f/9,100,HudPlacement::defaultDrop),HudPlacement::fit(16.f/9,80,50,0)}) {
        s=Switcher{};
        s.open(list,false,view,2000,true,&hud);s.tick(view,2000,.011f);
        expect(s.visible(),"The pinned row waited");
        float yaw,pitch;
        direction(Pane::hud(hud).point(.4f,.5f),yaw,pitch);
        expect(std::abs(s.at(0)-.5f*widthOf(s,list,0)-yaw/rad)<.01f,"The row starts at the wrong place");
    }
    const auto even=[&] {
        for(unsigned i=1;i<s.count();++i)
            expect(std::abs(s.at(i)-s.at(i-1)-.5f*(widthOf(s,list,i)+widthOf(s,list,i-1))-Switcher::gap)<.001f,"The gaps differ");
    };
    s=Switcher{};s.open(list,false,view,2000,true);settle(s,view);
    even();
    // The highlight walks, then the row does.
    const float left=s.at(0)-.5f*widthOf(s,list,0);
    s.step(1);settle(s,view);even();
    expect(s.selected()==1 && s.at(1)<Switcher::rest && std::abs(s.at(0)-.5f*widthOf(s,list,0)-left)<.001f,"The row moved too early");
    for(unsigned i=2;i<12;++i) {
        s.step(1);settle(s,view);even();
        expect(s.selected()==int(i) && std::abs(s.at(i)-Switcher::rest)<.001f && s.chosen(i)==1,"The chosen card left its place");
    }
    // From the last to the first in one smooth movement, with uneven refreshes.
    auto a=s,b=s;
    a.step(1);b.step(1);
    expect(a.selected()==0,"The last one does not lead to the first");
    float last=b.at(0);
    const float refresh=1.f/80,dark=a.area(1.5f).x-a.area(1.5f).halfWidth;
    float edge=dark;
    for(int i=0;i<60;++i) {
        for(int k=0;k<3;++k)a.tick(view,3000,refresh);
        b.tick(view,3000,2*refresh);b.tick(view,3000,refresh);
        const float now=b.at(0);
        expect(now>=last-1e-3f && now<=left+.5f*widthOf(b,list,0)+1e-3f,"The row moved back or too far");
        expect(std::abs(now-a.at(0))<.02f,"Uneven refreshes moved the row unevenly");
        const auto area=b.area(1.5f);
        expect(area.halfHeight==s.area(1.5f).halfHeight && area.soft==s.area(1.5f).soft && area.x-area.halfWidth>=edge-1e-3f,"The dark area pulses");
        edge=area.x-area.halfWidth;last=now;
        if(i==15)expect(std::abs(now-left-.5f*widthOf(b,list,0))<1,"The way back took longer than 0.6 s");
    }
    a.step(-1);
    expect(a.selected()==11,"The first one does not lead to the last");
    for(int i=0;i<100;++i) {a.step(1);a.tick(view,3000,.011f);}
    expect(a.selected()==(11+100)%12,"Many quick steps lost the count");
    // The game first, leaving, empty.
    s.open(std::vector<Entry>(3),true,view,5000,true);
    expect(s.count()==4 && s.selected()==0,"The game is not the first card");
    s.select(2);expect(s.selected()==2,"Card not chosen");
    s.close(6000);
    Item items[maxTiles+1];
    s.tick(view,6000,.011f);
    const unsigned leaving=s.items(items,.4f,1.5f);
    expect(leaving && items[0].inert && items[leaving-1].inert,"A leaving row still takes clicks");
    settle(s,view,14);
    expect(!s.visible() && !s.items(items,.4f,1.5f),"The row did not leave");
    s.open({},false,view,7000,true);s.step(1);settle(s,view,9);
    expect(s.selected()==-1 && s.items(items,.4f,1.5f)==1,"An empty row broke");
    // It stays while he looks around, then glides after him.
    s.open(list,false,view,8000,true);s.tick(view,8000,.011f);
    settle(s,Pair(20,0).view(2125),100);
    expect(std::abs(s.middle(1.5f).yaw)<.001f,"A small turn moved the row");
    s.tick(Pair(60,0).view(2125),8000,.011f);
    expect(s.middle(1.5f).yaw<5*rad,"The row jumped");
    settle(s,Pair(60,-70).view(2125),150);
    const auto at=s.middle(1.5f);
    expect(std::abs(at.yaw-60*rad)<2.1f*rad && std::abs(at.pitch()+20*rad)<2.1f*rad,"The row did not follow, or went to the knees");
}
// What the pointer finds is what the player sees.
void testTiles() {
    Gpu gpu;
    PanePainter painter;
    expect(painter.init(gpu.device.Get()),"The painter could not be prepared");
    constexpr unsigned n=1000;
    Eyeful eye(gpu,n,n);
    float worst=0;
    for(float pitch:{-20.f,0.f,25.f})for(float curve:{0.f,.4f,1.f})for(int steps:{0,1,5}) {
        const Pair pair(30,pitch);
        const auto view=pair.view(n);
        Switcher s;
        s.open(std::vector<Entry>(40),false,view,1000,true);
        s.step(steps);settle(s,view);
        Item items[maxTiles+1];
        const unsigned count=s.items(items,curve,1.5f);
        expect(count>=5 && count<=maxTiles+1 && int(items[0].id)==steps+1,"Cards in view are missing");
        unsigned next[2]{},last=0;
        for(unsigned i=0;i+1<count;++i)last=std::max(last,unsigned(items[i].id));
        expect(s.ahead(items,count,next)==2 && next[0]==last && next[1]==last+1,"The wrong pictures are fetched ahead");
        pane::Scene scene;
        scene.count=uint8_t(count);
        std::copy_n(items,count,scene.items);
        // The chosen card alone in white, as drawn, against its place.
        const auto& pane=items[0].place;
        eye.clear(0,0,0);
        painter.begin(gpu.ctx.Get(),eye.view.Get(),n,n,pair.left,1);
        painter.draw({&pane,0,0,.5f*pane.width(),.5f*pane.height()});
        painter.end();
        const auto image=eye.read();
        for(float v:{.01f,.5f,.99f})for(float u:{.01f,.5f,.99f}) {
            const auto p=pane.point(u,v);
            Sight at;
            direction(p,at.yaw,at.pitch);
            const auto h=hit(scene,at);
            expect(h.id==items[0].id && h.part==Part::Tile,"The pointer misses a card");
            worst=std::max({worst,std::abs(h.u-u)*pane.width(),std::abs(h.v-v)*pane.height()});
            float x,y;
            if(project(pair.left,p,n,x,y) && x>1 && y>1 && x<n-1 && y<n-1)
                expect(image.at(unsigned(x),unsigned(y))[1]>200,"A card is drawn beside its place");
        }
        for(unsigned i=0;i+1<count;++i) {
            Sight at;
            direction(items[i].place.point(.5f,.5f),at.yaw,at.pitch);
            expect(hit(scene,at).id==items[i].id,"The pointer finds another card");
            // Half way to the next card, and on the title.
            direction(items[i].place.point(1+.5f*Switcher::gap/items[i].place.width(),.5f),at.yaw,at.pitch);
            expect(hit(scene,at).part==Part::Panel,"A click between two cards reaches the game");
        }
        Sight title;
        direction(pane.point(.5f,1+Switcher::titleAt/pane.height()),title.yaw,title.pitch);
        expect(hit(scene,title).part==Part::Panel,"A click on the title reaches the game");
    }
    std::printf("Cards for the pointer: at most %.4f du beside the drawn ones.\n",worst);
    expect(worst<.01f,"Pointer and picture disagree about a card");
}

// --------------------------------------------------------------- pictures
// Invented windows. Nothing here comes from this PC's desktop.
struct Art{
    Gpu& gpu;
    ULONG_PTR token{};
    std::vector<ComPtr<ID3D11ShaderResourceView>> kept;
    explicit Art(Gpu& g):gpu(g) {
        const Gdiplus::GdiplusStartupInput in;
        expect(Gdiplus::GdiplusStartup(&token,&in,nullptr)==Gdiplus::Ok,"GDI+");
    }
    ~Art() {kept.clear();Gdiplus::GdiplusShutdown(token);}
    Picture paint(unsigned w,unsigned h,const std::function<void(Gdiplus::Graphics&)>& draw) {
        Gdiplus::Bitmap map(INT(w),INT(h),PixelFormat32bppPARGB);
        {
            Gdiplus::Graphics g(&map);
            g.SetSmoothingMode(Gdiplus::SmoothingModeAntiAlias);
            g.SetTextRenderingHint(Gdiplus::TextRenderingHintAntiAliasGridFit);
            draw(g);
        }
        Gdiplus::BitmapData data{};
        const Gdiplus::Rect all(0,0,INT(w),INT(h));
        expect(map.LockBits(&all,Gdiplus::ImageLockModeRead,PixelFormat32bppPARGB,&data)==Gdiplus::Ok,"Bitmap");
        std::vector<uint32_t> pixels(size_t(w)*h);
        for(unsigned y=0;y<h;++y)std::memcpy(&pixels[size_t(y)*w],static_cast<uint8_t*>(data.Scan0)+size_t(y)*data.Stride,size_t(w)*4);
        map.UnlockBits(&data);
        auto p=keep(feed::finish(w,h,pixels.data()));
        p.width=w;p.height=h;
        return p;
    }
    Picture keep(const feed::Bitmap& map) {
        ComPtr<ID3D11ShaderResourceView> view;
        expect(feed::upload(gpu.device.Get(),map,&view),"Texture");
        kept.push_back(view);
        Picture p;
        p.view=view.Get();p.width=map.width;p.height=map.height;
        return p;
    }
    static void write(Gdiplus::Graphics& g,const std::wstring& text,float x,float y,float size,DWORD argb,bool bold=false,float room=0) {
        const Gdiplus::FontFamily family(L"Segoe UI");
        const Gdiplus::Font font(&family,size,bold?Gdiplus::FontStyleBold:Gdiplus::FontStyleRegular,Gdiplus::UnitPixel);
        const Gdiplus::SolidBrush brush{Gdiplus::Color(argb)};
        const Gdiplus::StringFormat format(Gdiplus::StringFormat::GenericTypographic());
        if(room>0)g.DrawString(text.c_str(),-1,&font,Gdiplus::RectF(x,y,room,4000),&format,&brush);
        else g.DrawString(text.c_str(),-1,&font,Gdiplus::PointF(x,y),&format,&brush);
    }
    Picture text(const std::wstring& words,float pixels,float maxWidth) {
        feed::Bitmap map;
        expect(feed::letters(words,pixels,maxWidth,map),"Letters");
        return keep(map);
    }
    static void fill(Gdiplus::Graphics& g,DWORD argb,float x,float y,float w,float h,float r=0) {
        const Gdiplus::SolidBrush brush{Gdiplus::Color(argb)};
        if(!(r>0)) {g.FillRectangle(&brush,x,y,w,h);return;}
        Gdiplus::GraphicsPath path;
        path.AddArc(x,y,2*r,2*r,180,90);path.AddArc(x+w-2*r,y,2*r,2*r,270,90);
        path.AddArc(x+w-2*r,y+h-2*r,2*r,2*r,0,90);path.AddArc(x,y+h-2*r,2*r,2*r,90,90);
        path.CloseFigure();
        g.FillPath(&brush,&path);
    }
    static void slope(Gdiplus::Graphics& g,DWORD from,DWORD to,float x,float y,float w,float h) {
        const Gdiplus::LinearGradientBrush brush(Gdiplus::RectF(x-1,y-1,w+2,h+2),Gdiplus::Color(from),Gdiplus::Color(to),55.f);
        g.FillRectangle(&brush,x,y,w,h);
    }
    Picture icon(DWORD argb,const wchar_t* letter) {
        return paint(64,64,[&](Gdiplus::Graphics& g) {
            fill(g,argb,3,3,58,58,14);
            const Gdiplus::FontFamily family(L"Segoe UI");
            const Gdiplus::Font font(&family,36,Gdiplus::FontStyleBold,Gdiplus::UnitPixel);
            const Gdiplus::SolidBrush brush{Gdiplus::Color(0xffffffff)};
            Gdiplus::StringFormat format;
            format.SetAlignment(Gdiplus::StringAlignmentCenter);format.SetLineAlignment(Gdiplus::StringAlignmentCenter);
            g.DrawString(letter,-1,&font,Gdiplus::RectF(0,0,64,66),&format,&brush);
        });
    }
    static void frame(Gdiplus::Graphics& g,float w,float h,const wchar_t* title,DWORD bar,DWORD body,DWORD ink) {
        fill(g,body,0,0,w,h);fill(g,bar,0,0,w,34);
        write(g,title,14,8,13,ink);
        const Gdiplus::Pen pen(Gdiplus::Color(ink),1.2f);
        g.DrawLine(&pen,w-26,12.f,w-16,22.f);g.DrawLine(&pen,w-16,12.f,w-26,22.f);
        g.DrawRectangle(&pen,w-70,12.f,10.f,10.f);g.DrawLine(&pen,w-114,17.f,w-104,17.f);
    }
    Picture guide(unsigned w=1280,unsigned h=800) {          // a page of ordinary 16 and 14 pixel text
        return paint(w,h,[&](Gdiplus::Graphics& g) {
            const float W=float(w),H=float(h);
            frame(g,W,H,L"Desert expedition - Field Guide",0xffdfe5ea,0xfffcfcfa,0xff38424a);
            fill(g,0xffeef1f3,0,34,W,42);fill(g,0xffffffff,90,41,W-220,28,14);
            write(g,L"fieldguide.example/routes/desert-expedition",110,46,13,0xff5a666e);
            write(g,L"Desert expedition",64,104,34,0xff20282d,true);
            write(g,L"Three routes for a small group, with water and shade marked",64,150,16,0xff6a757c);
            slope(g,0xfff0b45c,0xff7a4b7e,W-460,104,396,250);
            const Gdiplus::SolidBrush dune{Gdiplus::Color(0xffc98548)},dark{Gdiplus::Color(0xff8d5a3c)};
            const Gdiplus::PointF one[]{{W-460,354},{W-460,300},{W-330,236},{W-200,306},{W-64,262},{W-64,354}};
            const Gdiplus::PointF two[]{{W-460,354},{W-400,326},{W-260,292},{W-64,340},{W-64,354}};
            g.FillPolygon(&dune,one,6);g.FillPolygon(&dark,two,5);
            const std::wstring words=L"Start at the north gate before sunrise. The first hour leads over firm ground, and the "
                L"old watchtower stays in view the whole way. Fill every bottle at the well behind it: the next water is four "
                L"hours away.\n\nAfter the well the path splits. The left branch is shorter but climbs over loose sand. The right "
                L"one follows the canyon and stays in the shade until noon.";
            write(g,words,64,196,16,0xff30393e,false,W-590);
            write(g,L"What to bring",64,396,22,0xff20282d,true);
            const wchar_t* lines[]{L"Two bottles of water for each person, three in the hot season",L"A light cloak. Nights are colder than they look on the map",
                L"Rope, twenty metres, for the descent into the canyon",L"Something to signal with. The dunes swallow every voice"};
            for(int i=0;i<4;++i) {fill(g,0xff3aa892,68,436+i*32.f,8,8,4);write(g,lines[i],90,429+i*32.f,16,0xff30393e);}
            fill(g,0xffeaf5f2,64,574,W-128,96,10);
            write(g,L"Good to know",84,588,16,0xff1f6d5e,true);
            write(g,L"The ferry at the southern end leaves at dusk and does not wait. Groups that arrive late can sleep in the old "
                L"customs house, the key hangs behind the blue door.",84,614,14,0xff2e5a50,false,W-170);
            write(g,L"Last changed on Tuesday by the northern lodge",64,H-54,13,0xff8a949a);
        });
    }
    Picture chat(unsigned w=1100,unsigned h=760) {
        return paint(w,h,[&](Gdiplus::Graphics& g) {
            const float W=float(w),H=float(h);
            frame(g,W,H,L"Travel friends",0xff202329,0xff2b2f36,0xffc9ced6);
            fill(g,0xff24272d,0,34,250,H-34);
            const wchar_t* rooms[]{L"general",L"evening plans",L"pictures",L"market",L"music"};
            for(int i=0;i<5;++i) {
                if(i==1)fill(g,0xff3a3f49,10,58+i*40.f,230,34,7);
                write(g,std::wstring(L"#  ")+rooms[i],24,64+i*40.f,15,i==1?0xffffffff:0xff9aa1ad);
            }
            const struct {const wchar_t* who;const wchar_t* what;DWORD c;} says[]{
                {L"Mirel",L"Anyone up for the canyon tonight?",0xffe0896b},{L"Tobin",L"Yes! Give me ten minutes, still cooking.",0xff6bb7e0},
                {L"Asha",L"I can bring two more. We need someone who knows the jumping part.",0xff9fd37c},
                {L"Mirel",L"That would be Tobin. He fell into it often enough.",0xffe0896b},{L"Tobin",L"I was testing the water.",0xff6bb7e0},
                {L"Asha",L"Meeting at the well at eight then?",0xff9fd37c}};
            for(int i=0;i<6;++i) {
                const float y=62+i*96.f;
                fill(g,says[i].c,280,y,44,44,22);
                write(g,says[i].who,342,y-2,16,says[i].c,true);write(g,says[i].what,342,y+22,16,0xffdfe3e8);
            }
            fill(g,0xff383d47,280,H-66,W-310,44,9);write(g,L"Message to evening plans",300,H-55,15,0xff8a919d);
        });
    }
    Picture music(unsigned w=1200,unsigned h=750) {
        return paint(w,h,[&](Gdiplus::Graphics& g) {
            const float W=float(w),H=float(h);
            frame(g,W,H,L"Player",0xff14161c,0xff191c24,0xffc9ced6);
            slope(g,0xff5b3f8c,0xffd8637c,50,80,300,300);
            write(g,L"Quiet Harbour",390,190,46,0xffffffff,true);write(g,L"Evening recordings",392,250,18,0xffa7adbb);
            fill(g,0xff66e1c6,392,300,130,44,22);write(g,L"Play",434,309,17,0xff10201c,true);
            const wchar_t* songs[]{L"Lanterns",L"The long pier",L"Low tide",L"Rain on canvas",L"Home by water"};
            for(int i=0;i<5;++i) {
                const float y=416+i*42.f;
                if(i==2)fill(g,0xff262b36,40,y-8,W-80,40,8);
                write(g,std::to_wstring(i+1)+L"     "+songs[i],60,y,17,i==2?0xff66e1c6:0xffd7dbe3);
                write(g,L"3:"+std::to_wstring(17+i*7),W-110,y,16,0xff8b92a1);
            }
            fill(g,0xff20242e,0,H-90,W,90);fill(g,0xff3b4252,300,H-46,W-600,5,2);fill(g,0xff66e1c6,300,H-46,(W-600)*.42f,5,2);
        });
    }
    Picture table(unsigned w=1440,unsigned h=810) {
        return paint(w,h,[&](Gdiplus::Graphics& g) {
            const float W=float(w),H=float(h);
            frame(g,W,H,L"Materials - Table",0xff1f6f4f,0xffffffff,0xffffffff);
            fill(g,0xfff1f4f2,0,34,W,70);
            const wchar_t* names[]{L"Copper ore",L"Soft wood",L"Linen scrap",L"Iron ore",L"Cotton",L"Dust",L"Amber",L"Leather",L"Silver ore",L"Resin",L"Clay",L"Glass",L"Wool",L"Coal"};
            const Gdiplus::Pen pen(Gdiplus::Color(0xffd9e0dc),1);
            for(int c=0;c<9;++c)g.DrawLine(&pen,c*160.f,104.f,c*160.f,H);
            for(int r=0;r<22;++r) {
                const float y=104+r*32.f;
                g.DrawLine(&pen,0.f,y,W,y);
                if(!r) {fill(g,0xffe2efe8,0,y,W,32);write(g,L"Material",12,y+7,14,0xff234536,true);continue;}
                write(g,names[r%14],12,y+7,14,0xff2b332f);
                for(int c=1;c<9;++c)write(g,std::to_wstring((r*37+c*c*113)%970+12),c*160.f+92,y+7,14,0xff4a5550);
            }
            for(int i=0;i<8;++i)fill(g,0xffcfd9d3,20+i*46.f,54,30,30,5);
        });
    }
    Picture notes(unsigned w=700,unsigned h=900) {           // taller than wide
        return paint(w,h,[&](Gdiplus::Graphics& g) {
            frame(g,float(w),float(h),L"Notes",0xffe9d27a,0xfffdf3c8,0xff4d4320);
            write(g,L"This week",40,70,32,0xff4d4320,true);
            const wchar_t* lines[]{L"Finish the cloak",L"Ask Asha about the map",L"Sell the spare rope",L"Water the plants",L"Letter to the lodge",L"New strings for the lute"};
            for(int i=0;i<6;++i) {
                fill(g,i<2?0xffb79b3c:0xffe6d58c,42,136+i*52.f,24,24,6);
                write(g,lines[i],84,132+i*52.f,22,i<2?0xff9a8a4e:0xff4d4320);
            }
        });
    }
    Picture photo(unsigned w,unsigned h,DWORD sky,DWORD low,DWORD hill,const wchar_t* title) {
        return paint(w,h,[&](Gdiplus::Graphics& g) {
            const float W=float(w),H=float(h);
            frame(g,W,H,title,0xff16181d,0xff101216,0xffc9ced6);
            slope(g,sky,low,0,34,W,H-34);
            const Gdiplus::SolidBrush b{Gdiplus::Color(hill)},sun{Gdiplus::Color(0xd0fff2cf)};
            g.FillEllipse(&sun,W*.68f,H*.2f,H*.13f,H*.13f);
            const Gdiplus::PointF p[]{{0,H},{0,H*.7f},{W*.2f,H*.5f},{W*.34f,H*.66f},{W*.55f,H*.42f},{W*.78f,H*.7f},{W,H*.56f},{W,H}};
            g.FillPolygon(&b,p,8);
        });
    }
};
struct Program{std::wstring title;Picture picture,icon,label;};
struct Studio{
    Gpu& gpu;
    Art art;
    vr::Scene world;
    LitStereo pointer;
    PanePainter painter;
    std::vector<Program> programs;
    unsigned size;
    float ppd;
    Studio(Gpu& g,unsigned pixels):gpu(g),art(g),size(pixels) {
        world.init(gpu.device.Get());
        pointer.initPointer(gpu.device.Get());
        expect(painter.init(gpu.device.Get()),"The painter could not be prepared");
        ppd=size/2.8f*rad;
        const auto add=[&](const wchar_t* title,const Picture& p,DWORD c,const wchar_t* letter) {
            programs.push_back({title,p,art.icon(c,letter),line(title,Lettering::title,Lettering::room-3)});
        };
        add(L"Desert expedition - Field Guide",art.guide(),0xff2f86c9,L"F");
        add(L"Travel friends",art.chat(),0xff6a62d2,L"T");
        add(L"Quiet Harbour - Player",art.music(),0xffc9506b,L"P");
        add(L"Materials - Table",art.table(),0xff1f7a54,L"M");
        add(L"Notes",art.notes(),0xffc9a227,L"N");
        add(L"Harbour at dusk - Pictures",art.photo(1280,800,0xff2e3f74,0xffe79a68,0xff22283f,L"Harbour at dusk"),0xffd07a2f,L"H");
        add(L"Winter pass - Pictures",art.photo(1600,760,0xff7fa9cf,0xffe8eef4,0xff5f7488,L"Winter pass"),0xff3d8f9e,L"W");
        add(L"A letter with a rather long subject that goes on and on - Mail",art.guide(1100,900),0xff8a56b0,L"L");
        add(L"Evening plans",art.chat(900,800),0xff4d8a3f,L"E");
        add(L"Glacier - Pictures",art.photo(1200,800,0xff9ad0d8,0xffd5e6e2,0xff3e6a72,L"Glacier"),0xff356fa8,L"G");
        add(L"Prices - Table",art.table(1280,720),0xff1f7a54,L"P");
        add(L"Rainy day mix - Player",art.music(1000,700),0xffc9506b,L"R");
    }
    Picture line(const std::wstring& words,float em,float room=80) {
        const float pixels=Lettering::pixels(em,ppd);
        return art.text(words,pixels,room/em*pixels);
    }
    using Draw=std::function<void(const Eye&,float side,ID3D11RenderTargetView*)>;
    enum class Ground{World,Sky,Black,Snow,Night};
    // Both eyes, each cut to the part around the middle.
    void save(const std::filesystem::path& file,const Pair& pair,Ground ground,float cutWidth,float cutHeight,const Draw& draw,float cutDown=0) {
        const unsigned cw=unsigned(size*cutWidth),ch=unsigned(size*cutHeight),x0=(size-cw)/2;
        const unsigned y0=std::min(size-ch,unsigned((size-ch)*.5f+size*cutDown));
        const bool below=cutWidth>.7f;                       // wide ones stand one above the other
        Image out{below?cw:2*cw+8,below?2*ch+8:ch,{}};
        out.rgba.assign(size_t(out.w)*out.h*4,20);
        for(int i=0;i<2;++i) {
            const auto& e=i?pair.right:pair.left;
            Eyeful eye(gpu,size,size);
            if(ground==Ground::World || ground==Ground::Snow || ground==Ground::Night) {
                auto seat=e;
                seat.position[1]+=1.7f;seat.position[2]+=2.5f;
                world.draw(gpu.ctx.Get(),eye.view.Get(),size,size,seat);
                if(ground!=Ground::World) {              // the same place under snow, or by night
                    const auto all=Pane::window(0,0,3,170,1,1);
                    Quad q{&all,0,0,85,85};
                    const float snow[]{.95f,.97f,1,.86f},night[]{.03f,.05f,.10f,.965f};
                    std::copy_n(ground==Ground::Snow?snow:night,4,q.colour);
                    begin(e,eye.view.Get());painter.draw(q);painter.end();
                }
            } else if(ground==Ground::Sky)eye.clear(.80f,.90f,1);
            else eye.clear(0,0,0);
            draw(e,i?.032f:-.032f,eye.view.Get());
            const auto image=eye.read();
            for(unsigned y=0;y<ch;++y)std::memcpy(&out.rgba[4*(size_t(y+(below?i*(ch+8):0))*out.w+(below?0:i*(cw+8)))],image.at(x0,y0+y),size_t(cw)*4);
        }
        png(file,out);
    }
    static void png(const std::filesystem::path& file,Image& image) {
        ComPtr<IWICImagingFactory> wic;
        ComPtr<IWICStream> stream;ComPtr<IWICBitmapEncoder> encoder;ComPtr<IWICBitmapFrameEncode> frame;
        const auto need=[](HRESULT r) {expect(SUCCEEDED(r),"The PNG could not be written");};
        std::vector<uint8_t> bgr(size_t(image.w)*image.h*3);
        for(size_t i=0;i<size_t(image.w)*image.h;++i)for(int c=0;c<3;++c)bgr[3*i+c]=image.rgba[4*i+2-c];
        need(CoCreateInstance(CLSID_WICImagingFactory,nullptr,CLSCTX_INPROC_SERVER,IID_PPV_ARGS(&wic)));
        need(wic->CreateStream(&stream));need(stream->InitializeFromFilename(file.c_str(),GENERIC_WRITE));
        need(wic->CreateEncoder(GUID_ContainerFormatPng,nullptr,&encoder));need(encoder->Initialize(stream.Get(),WICBitmapEncoderNoCache));
        need(encoder->CreateNewFrame(&frame,nullptr));need(frame->Initialize(nullptr));need(frame->SetSize(image.w,image.h));
        auto format=GUID_WICPixelFormat24bppBGR;
        need(frame->SetPixelFormat(&format));
        need(frame->WritePixels(image.h,image.w*3,UINT(bgr.size()),bgr.data()));need(frame->Commit());need(encoder->Commit());
    }
    void begin(const Eye& e,ID3D11RenderTargetView* rt) {painter.begin(gpu.ctx.Get(),rt,size,size,e,1);}
    void point(const Eye& e,float side,ID3D11RenderTargetView* rt,const Pair& pair,const Sight& s,float range,float red) {
        const auto hud=HudPlacement::fit(16.f/9,100,HudPlacement::defaultDrop);
        expect(pointer.surfacePointer(gpu.ctx.Get(),rt,size,size,e,side,1,s,range,.6f,red,
                                      LitStereo::surfaceEmitter(hud,pair.view(size),s,range)),"The pointer was not drawn");
    }
};
Sight towards(const Pane& pane,float u,float v,float& range) {
    const auto p=pane.point(u,v);
    Sight s;
    direction(p,s.yaw,s.pitch);
    range=std::hypot(p.x,p.y,p.z);
    return s;
}
void pictures(const std::filesystem::path& folder,unsigned size) {
    expect(SUCCEEDED(CoInitializeEx(nullptr,COINIT_MULTITHREADED)),"COM");
    std::filesystem::create_directories(folder);
    Gpu gpu;
    Studio studio(gpu,size);
    using Ground=Studio::Ground;
    const auto name=[&](const char* what) {return folder/(std::string(what)+"-"+std::to_string(size)+".png");};
    const auto keys=studio.line(L"Click a window or press Enter. Esc closes.",Lettering::hint);
    const auto none=studio.line(L"No open windows",Lettering::title);
    const auto here=studio.line(L"Already open here",Lettering::state),iconic=studio.line(L"Minimized",Lettering::state);
    const auto click=studio.line(L"Click to use this window",Lettering::chip),typing=studio.line(L"Typing goes here",Lettering::chip);
    const auto noPicture=studio.line(L"This window does not allow a picture.",Lettering::chip);
    const Pair front(0,-3);
    const auto view=front.view(size);
    // The row of open windows. moving: 7 refreshes after the last step.
    const auto carousel=[&](const char* file,unsigned windows,int steps,bool moving,bool pinned,Ground ground,int hover=-1) {
        std::vector<Entry> list(windows);
        for(unsigned i=0;i<windows;++i) {
            const auto& p=studio.programs[i%studio.programs.size()].picture;
            list[i].aspect=float(p.width)/p.height;
        }
        Switcher s;
        s.open(list,false,view,1000,pinned);
        for(int k=0;k<=steps;++k) {
            if(k)s.step(1);
            settle(s,view,moving && k==steps?7:90);
        }
        Item items[maxTiles+1];
        Dressed dressed[maxTiles+1];
        const unsigned count=s.items(items,.4f,1.5f);
        const Pane* aim=nullptr;
        for(unsigned i=0;i<count;++i) {
            auto& d=dressed[i];
            d.item=&items[i];
            if(items[i].whole==Part::Panel) {d.title=none;continue;}
            const unsigned index=items[i].id-1;
            const auto& p=studio.programs[index%studio.programs.size()];
            d.picture=p.picture;d.icon=p.icon;d.title=p.label;
            if(index==1)d.note=here;
            if(index==3) {d.note=iconic;d.iconic=true;}
            if(int(index)==hover) {d.hover=Part::Tile;aim=&items[i].place;}
        }
        studio.save(name(file),front,ground,.94f,.40f,[&](const Eye& e,float side,ID3D11RenderTargetView* rt) {
            studio.begin(e,rt);
            drawSwitcher(studio.painter,s,dressed,count,keys);
            studio.painter.end();
            if(aim) {
                float range;
                const auto at=towards(*aim,.62f,.6f,range);
                studio.point(e,side,rt,front,at,range,0);
            }
        });
    };
    carousel("carousel-0",0,0,false,true,Ground::World);
    carousel("carousel-1",1,0,false,false,Ground::World);
    carousel("carousel-3",3,1,false,false,Ground::World);
    carousel("carousel-12-start",12,0,false,false,Ground::World);
    carousel("carousel-12-moving",12,4,true,false,Ground::World);
    carousel("carousel-12-scrolled",12,6,false,false,Ground::World);
    carousel("carousel-bright",12,1,false,false,Ground::Snow);
    carousel("carousel-night",12,2,false,false,Ground::Night);
    carousel("carousel-pinned",12,0,false,true,Ground::World,1);
    // Windows.
    const auto window=[&](unsigned program,float yaw,float pitch,float width,float distance) {
        const auto& p=studio.programs[program].picture;
        Item item;
        item.id=program+1;
        item.place=Pane::window(yaw*rad,pitch*rad,distance,width,float(p.width)/p.height,.4f).settled();
        return item;
    };
    const auto dress=[&](const Item& item) {
        const auto& p=studio.programs[item.id-1];
        Dressed d;
        d.item=&item;d.picture=p.picture;d.icon=p.icon;d.title=p.label;
        return d;
    };
    const auto show=[&](const char* file,const Pair& pair,Ground ground,float cw,float ch,const std::vector<Dressed>& all,
                        const Pane* aim,float u,float v,float red,float down=0) {
        studio.save(name(file),pair,ground,cw,ch,[&](const Eye& e,float side,ID3D11RenderTargetView* rt) {
            studio.begin(e,rt);
            for(const auto& d:all)drawPane(studio.painter,d);
            studio.painter.end();
            if(aim) {
                float range;
                const auto s=towards(*aim,u,v,range);
                studio.point(e,side,rt,pair,s,range,red);
            }
        },down);
    };
    const auto one=window(0,0,4,64,1.9f);
    const float w=one.place.width(),h=one.place.height();
    auto d=dress(one);
    d.hover=Part::Content;
    show("window-gold",front,Ground::World,.50f,.36f,{d},&one.place,.40f,.52f,0,-.035f);
    d.hover=Part::Bar;
    show("window-bar",front,Ground::Sky,.50f,.36f,{d},&one.place,.55f,1+1.7f/h,0,-.035f);
    d.hover=Part::Close;
    show("window-close",front,Ground::World,.50f,.36f,{d},&one.place,.5f+Controls::closeAt(w)/w,1+1.7f/h,0,-.035f);
    d.hover=Part::Corner;
    show("window-corner",front,Ground::Black,.50f,.36f,{d},&one.place,1.004f,1.006f,0,-.035f);
    d=dress(one);d.hover=Part::Content;d.note=click;
    auto idle=dress(one);
    show("window-idle",front,Ground::World,.50f,.36f,{idle},nullptr,0,0,0,-.035f);
    d.note=typing;d.used=true;
    show("window-used",front,Ground::World,.50f,.36f,{d},&one.place,.3f,.7f,0,-.035f);
    // At reading size, and three side by side, one of them without a picture.
    const auto large=window(0,0,2,86,1.9f);
    show("window-reading",front,Ground::World,.72f,.52f,{dress(large)},nullptr,0,0,0);
    const auto a=window(1,-47,4,40,1.94f),b=window(2,0,4,46,1.90f),c=window(4,40,4,26,1.92f);
    auto da=dress(a),db=dress(b),dc=dress(c);
    da.iconic=true;da.note=studio.line(L"Minimized",Lettering::chip);
    db.hover=Part::Content;
    dc.picture={};dc.note=noPicture;
    show("windows-three",front,Ground::World,.98f,.45f,{da,dc,db},&b.place,.6f,.4f,0);
    // Beside the player, where the pointer is red.
    const Pair aside(90,0);
    const auto far1=window(1,90,4,50,1.9f);
    auto df=dress(far1);
    df.hover=Part::Content;
    show("window-90-red",aside,Ground::World,.56f,.42f,{df},&far1.place,.62f,.45f,1);
    show("pointer-red-sky",aside,Ground::World,.40f,.40f,{},&far1.place,.5f,.1f,1);
    // Gold, half way and red, and below them the plain rings that stand in.
    studio.save(name("pointers"),aside,Ground::Black,.12f,.12f,[&](const Eye& e,float side,ID3D11RenderTargetView* rt) {
        for(int i=0;i<3;++i) {
            float range;
            auto s=towards(far1.place,.5f+.05f*(i-1),.52f,range);
            studio.point(e,side,rt,aside,s,range,.5f*i);
            s.pitch-=2*rad;
            studio.begin(e,rt);
            studio.painter.ring(s,range,.5f*i,1);
            studio.painter.end();
        }
    });
    std::puts("Pictures written.");
}
} // namespace

int main(int argc,char** argv) try {
    if(argc>=3 && !std::strcmp(argv[1],"--picture")) {
        pictures(argv[2],argc>3?unsigned(std::stoul(argv[3])):2125u);
        return 0;
    }
    testPlaces();
    testRoomEye();
    std::puts("PASS: marks on panes where Pane::point has them, in both eyes, at any heading and world scale.");
    testCover();
    std::puts("PASS: cards and one even dark area, whole over a keyboard opening, with soft ends.");
    testMovement();
    std::puts("PASS: tap, start, order, walk then shift, way round, even movement and following.");
    testTiles();
    std::puts("PASS: the pointer finds the cards where they are drawn.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
