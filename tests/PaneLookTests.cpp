// The look of windows and panel: painter, movement of the panel and pictures
// for a person. Software devices and invented windows only.
#include "panes/PaneLook.h"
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
void testCover() {
    Gpu gpu;
    PanePainter painter;
    expect(painter.init(gpu.device.Get()),"The painter could not be prepared");
    constexpr unsigned n=900;
    const Pair pair(0,0);
    Eyeful eye(gpu,n,n);
    Switcher s;
    s.open(std::vector<Entry>(3),false,pair.view(n),1000,true);
    for(int i=0;i<30;++i)s.tick(pair.view(n),1000+i*11,.011f);
    Item items[maxTiles+1];
    Dressed dressed[maxTiles+1];
    const unsigned count=s.items(items,.4f,1.5f);
    expect(count==4 && items[count-1].whole==Part::Panel,"Three tiles and the panel were expected");
    for(unsigned i=0;i<count;++i)dressed[i].item=&items[i];
    // Over an opening of the keyboard view, where alpha is 0.
    eye.clear(0,0,0,0);
    painter.begin(gpu.ctx.Get(),eye.view.Get(),n,n,pair.left,1);
    drawSwitcher(painter,s,dressed,count,{});
    painter.end();
    const auto image=eye.read();
    unsigned inside=0;
    for(unsigned y=0;y<n;++y)for(unsigned x=0;x<n;++x) {
        Sight sight{{pair.left.position[0],0,0}};
        direction({(x+.5f)/n*2.8f-1.4f,1.4f-(y+.5f)/n*2.8f,1},sight.yaw,sight.pitch);
        float u,v,range;
        const auto& panel=items[count-1].place;
        const bool hit=panel.meets(sight,u,v,range);
        const float dx=std::abs(u-.5f)*panel.width()-.5f*panel.width(),dy=std::abs(v-.5f)*panel.height()-.5f*panel.height();
        const auto* p=image.at(x,y);
        if(!hit || dx>3.5f || dy>3.5f)expect(!(p[0]|p[1]|p[2]|p[3]),"The panel touched pixels outside itself");
        else if(std::max(dx,dy)<-2) {expect(p[3]>=252,"The panel has a hole");++inside;}
    }
    expect(inside>20000,"The panel is missing");
    for(unsigned i=0;i<3;++i) {
        ComPtr<ID3D11ShaderResourceView> bound;
        gpu.ctx->PSGetShaderResources(i,1,&bound);
        expect(!bound,"An image was left bound");
    }
}
void testMovement() {
    const Pair ahead(0,0);
    const auto view=ahead.view(2125);
    std::vector<Entry> list(8);
    Switcher s;
    // A tap.
    s.open(list,false,view,1000,false);
    for(uint64_t t=1000;t<1149;t+=11) {s.tick(view,t,.011f);expect(!s.visible(),"A short tap showed the panel");}
    expect(s.selected()==0 && s.active(),"The first window was not chosen");
    s.close(1149);s.tick(view,1160,.011f);
    expect(!s.visible() && !s.active() && s.selected()==-1,"The panel came after a tap");
    // Pinned: at once.
    s.open(list,false,view,2000,true);s.tick(view,2000,.011f);
    expect(s.visible(),"The pinned panel waited");
    for(int i=0;i<20;++i)s.tick(view,2010+i*11,.011f);
    // One step, with refreshes of different length: always towards the goal,
    // never past it, and at any moment where even refreshes would have it.
    const auto x=[&](const Switcher& w) {Switcher::Card c;expect(w.card(1,c),"Tile lost");return c.x;};
    auto even=s,uneven=s;
    even.step(1);uneven.step(1);
    float last=x(uneven),speed=0,change=0;
    const float refresh=1.f/80;
    for(int i=0;i<60;++i) {
        even.tick(view,3000,refresh);even.tick(view,3000,refresh);even.tick(view,3000,refresh);
        uneven.tick(view,3000,2*refresh);
        const float half=x(uneven);
        uneven.tick(view,3000,refresh);
        const float now=x(uneven);
        expect(half<=last+1e-4f && now<=half+1e-4f && now>=-1e-4f,"The row moved back or too far");
        expect(std::abs(now-x(even))<.01f,"Uneven refreshes moved the row unevenly");
        change=std::max(change,std::abs((last-now)-speed));speed=last-now;
        last=now;
        if(i==11)expect(now<.2f,"The step took longer than 0.45 s");
    }
    expect(last<.001f,"The row did not arrive");
    // Round the ring and back, and a short row without a ring.
    for(int i=0;i<100;++i) {s.step(1);s.tick(view,3000,.011f);}
    expect(s.selected()==100%8,"Many quick steps lost the count");
    s.step(-5);expect(s.selected()==7,"Backwards past the first");
    for(int i=0;i<90;++i)s.tick(view,4000,.011f);
    Switcher::Card c;
    expect(s.card(7,c) && std::abs(c.x)<.01f && s.card(0,c) && std::abs(c.x-Switcher::step1)<.01f,"The row does not go round");
    s.open(std::vector<Entry>(3),true,view,5000,true);
    expect(s.count()==4 && s.selected()==0,"The game is not the first tile");
    s.step(-1);
    for(int i=0;i<90;++i)s.tick(view,5000,.011f);
    expect(s.selected()==3 && s.card(3,c) && std::abs(c.x)<.01f && s.card(2,c) && c.x<0 && !s.card(0,c),"A short row went round");
    s.select(1);expect(s.selected()==1,"Tile not chosen");
    s.close(6000);
    Item items[maxTiles+1];
    s.tick(view,6000,.011f);
    const unsigned leaving=s.items(items,.4f,1.5f);
    expect(leaving && items[0].inert && items[leaving-1].inert,"A leaving panel still takes clicks");
    for(int i=0;i<14;++i)s.tick(view,6000,.011f);
    expect(!s.visible() && !s.items(items,.4f,1.5f),"The panel did not leave");
    s.open({},false,view,7000,true);s.step(1);
    for(int i=0;i<9;++i)s.tick(view,7000,.011f);
    expect(s.selected()==-1 && s.items(items,.4f,1.5f)==1,"An empty panel broke");
    // It stays while he looks around, then glides after him.
    s.open(list,false,view,8000,true);s.tick(view,8000,.011f);
    for(int i=0;i<100;++i)s.tick(Pair(20,0).view(2125),8000,.011f);
    expect(std::abs(s.panel(0,1.5f).yaw)<.001f,"A small turn moved the panel");
    s.tick(Pair(60,0).view(2125),8000,.011f);
    expect(s.panel(0,1.5f).yaw<5*rad,"The panel jumped");
    for(int i=0;i<150;++i)s.tick(Pair(60,-70).view(2125),8000,.011f);
    const auto at=s.panel(0,1.5f);
    expect(std::abs(at.yaw-60*rad)<2.1f*rad && std::abs(at.pitch()+20*rad)<2.1f*rad,"The panel did not follow, or went to the knees");
}
// What the pointer finds is what the player sees.
void testTiles() {
    // A pane of its own cannot lean sideways as a tile of a tilted panel does.
    // That shows at the corners of the outer tiles when he looks far up.
    float level=0,tilted=0;
    for(float pitch:{-20.f,0.f,25.f})for(float curve:{0.f,.4f,1.f})for(unsigned pixels:{1275u,2125u}) {
        auto& worst=pitch?tilted:level;
        const Pair pair(30,pitch);
        const auto view=pair.view(pixels);
        Switcher s;
        s.open(std::vector<Entry>(12),false,view,1000,true);
        s.step(2);
        for(int i=0;i<90;++i)s.tick(view,1000,.011f);
        Item items[maxTiles+1];
        const unsigned count=s.items(items,curve,1.5f);
        expect(count==6,"Five tiles fit into the panel");
        const auto& panel=items[count-1].place;
        pane::Scene scene;
        scene.count=uint8_t(count);
        std::copy_n(items,count,scene.items);
        for(unsigned i=0;i+1<count;++i) {
            Switcher::Card c;
            expect(s.card(items[i].id-1,c),"A tile that is not drawn");
            const float edge=.5f*Switcher::width-.5f,k=s.scale();
            const float l=std::max(c.x-c.halfWidth,-edge),r=std::min(c.x+c.halfWidth,edge);
            for(float y:{c.y-c.halfHeight,c.y,c.y+c.halfHeight})for(float x:{l,.5f*(l+r),r}) {
                Sight at;
                direction(panel.point(.5f+x*k/panel.width(),.5f-y*k/panel.height()),at.yaw,at.pitch);
                float u,v,range;
                expect(items[i].place.meets(at,u,v,range),"Tile behind the player");
                const float dx=std::abs(u-(x-l)/(r-l))*items[i].place.width(),dy=std::abs(v-(.5f-.5f*(y-c.y)/c.halfHeight))*items[i].place.height();
                worst=std::max({worst,dx,dy});
                if(x>l && x<r && y==c.y)expect(hit(scene,at).id==items[i].id && hit(scene,at).part==Part::Tile,"The pointer misses a tile");
            }
        }
    }
    std::printf("Tiles for the pointer: corners at most %.2f du beside the drawn ones, %.2f du on a tilted panel.\n",level,tilted);
    expect(level<.75f && tilted<2.5f,"Pointer and picture disagree about a tile");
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
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.SampleDesc.Count=1;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE|D3D11_BIND_RENDER_TARGET;d.MiscFlags=D3D11_RESOURCE_MISC_GENERATE_MIPS;
        ComPtr<ID3D11Texture2D> t;
        ComPtr<ID3D11ShaderResourceView> view;
        expect(SUCCEEDED(gpu.device->CreateTexture2D(&d,nullptr,&t)) &&
               SUCCEEDED(gpu.device->CreateShaderResourceView(t.Get(),nullptr,&view)),"Texture");
        gpu.ctx->UpdateSubresource(t.Get(),0,nullptr,data.Scan0,UINT(data.Stride),0);
        gpu.ctx->GenerateMips(view.Get());
        map.UnlockBits(&data);
        kept.push_back(view);
        Picture p;
        p.view=view.Get();p.width=w;p.height=h;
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
    Picture text(const std::wstring& words,float size,bool bold=false) {
        float width=0;
        paint(4,4,[&](Gdiplus::Graphics& g) {
            const Gdiplus::FontFamily family(L"Segoe UI");
            const Gdiplus::Font font(&family,size,bold?Gdiplus::FontStyleBold:Gdiplus::FontStyleRegular,Gdiplus::UnitPixel);
            Gdiplus::RectF box;
            g.MeasureString(words.c_str(),-1,&font,Gdiplus::PointF(0,0),Gdiplus::StringFormat::GenericTypographic(),&box);
            width=box.Width;
        });
        return paint(unsigned(width)+4,unsigned(std::ceil(size*Lettering::line)),
                     [&](Gdiplus::Graphics& g) {write(g,words,2,0,size,0xffffffff,bold);});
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
            programs.push_back({title,p,art.icon(c,letter),line(title,Lettering::title)});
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
    Picture line(const std::wstring& words,float em) {return art.text(words,Lettering::pixels(em,ppd));}
    using Draw=std::function<void(const Eye&,float side,ID3D11RenderTargetView*)>;
    enum class Ground{World,Sky,Black};
    // Both eyes, each cut to the part around the middle.
    void save(const std::filesystem::path& file,const Pair& pair,Ground ground,float cutWidth,float cutHeight,const Draw& draw,float cutDown=0) {
        const unsigned cw=unsigned(size*cutWidth),ch=unsigned(size*cutHeight),x0=(size-cw)/2;
        const unsigned y0=std::min(size-ch,unsigned((size-ch)*.5f+size*cutDown));
        Image out{2*cw+8,ch,std::vector<uint8_t>(size_t(2*cw+8)*ch*4,20)};
        for(int i=0;i<2;++i) {
            const auto& e=i?pair.right:pair.left;
            Eyeful eye(gpu,size,size);
            if(ground==Ground::World) {
                auto seat=e;
                seat.position[1]+=1.7f;seat.position[2]+=2.5f;
                world.draw(gpu.ctx.Get(),eye.view.Get(),size,size,seat);
            } else if(ground==Ground::Sky)eye.clear(.80f,.90f,1);
            else eye.clear(0,0,0);
            draw(e,i?.032f:-.032f,eye.view.Get());
            const auto image=eye.read();
            for(unsigned y=0;y<ch;++y)std::memcpy(&out.rgba[4*(size_t(y)*out.w+i*(cw+8))],image.at(x0,y0+y),size_t(cw)*4);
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
    const auto byAlt=studio.line(L"Release Alt to open. Esc cancels. Ctrl+Alt+Tab opens the Windows one.",Lettering::hint);
    const auto pinned=studio.line(L"Click a window. Click beside it to close.",Lettering::hint);
    const auto none=studio.line(L"No open windows",Lettering::title);
    const auto here=studio.line(L"Already open here",Lettering::state),iconic=studio.line(L"Minimized",Lettering::state);
    const auto click=studio.line(L"Click to use this window",Lettering::chip),typing=studio.line(L"Typing goes here",Lettering::chip);
    const auto noPicture=studio.line(L"This window does not allow a picture.",Lettering::chip);
    const Pair front(0,-3);
    const auto view=front.view(size);
    // The panel.
    const auto panel=[&](const char* file,unsigned windows,float steps,bool alt,Ground ground,int hover=-1) {
        Switcher s;
        s.open(std::vector<Entry>(windows),false,view,1000,true);
        for(int i=0;i<30;++i)s.tick(view,1000,.011f);
        const int whole=int(std::ceil(steps));
        for(int k=0;k<whole;++k) {
            s.step(1);
            for(int i=0;i<(k+1==whole && steps<whole?7:60);++i)s.tick(view,1000,.011f);
        }
        Item items[maxTiles+1];
        Dressed dressed[maxTiles+1];
        const unsigned count=s.items(items,.4f,1.5f);
        for(unsigned i=0;i<count;++i) {
            auto& d=dressed[i];
            d.item=&items[i];
            if(items[i].whole==Part::Panel) {d.title=none;continue;}
            const unsigned index=items[i].id-1;
            const auto& p=studio.programs[index%studio.programs.size()];
            d.picture=p.picture;d.icon=p.icon;d.title=p.label;
            if(index==1)d.note=here;
            if(index==3) {d.note=iconic;d.iconic=true;}
            if(int(index)==hover)d.hover=Part::Tile;
        }
        studio.save(name(file),front,ground,.52f*s.scale(),.31f*s.scale(),[&](const Eye& e,float side,ID3D11RenderTargetView* rt) {
            studio.begin(e,rt);
            drawSwitcher(studio.painter,s,dressed,count,alt?byAlt:pinned);
            studio.painter.end();
            if(!alt) {
                float range;
                const auto at=towards(items[hover>=0 && count>2?1:count-1].place,.62f,.6f,range);
                studio.point(e,side,rt,front,at,range,0);
            }
        });
    };
    panel("panel-0",0,0,false,Ground::World);
    panel("panel-1",1,0,true,Ground::World);
    panel("panel-2",2,1,true,Ground::World);
    panel("panel-5",5,1,true,Ground::World);
    panel("panel-12",12,3,true,Ground::World);
    panel("panel-12-moving",12,4.5f,true,Ground::Sky);
    panel("panel-pinned",5,0,false,Ground::Black,1);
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
    std::puts("PASS: marks on panes where Pane::point has them, in both eyes, at any heading and world scale.");
    testCover();
    std::puts("PASS: the panel is whole over a keyboard opening and touches nothing around it.");
    testMovement();
    std::puts("PASS: tap, even movement without overshoot, ring, short row, fades and following.");
    testTiles();
    std::puts("PASS: the pointer finds the tiles where they are drawn.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
