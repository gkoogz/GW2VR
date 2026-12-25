// The opening must sit on the desk for both eyes, stay there while the head
// moves, leave everything else opaque and never brighten the picture.
#include "DeskWindow.h"
#include "TestDevice.h"
#include <cstdint>
#include <cstdio>
#include <stdexcept>
#include <vector>
using namespace vr;
static void expect(bool ok,const char* what) {if(!ok) throw std::runtime_error(what);}
static Eye look(float down,float yaw,float x,float y=0,float z=0) {
    Eye e;
    const float a=-.5f*down,b=.5f*yaw; // pitch then yaw
    const float sx=std::sin(a),cx=std::cos(a),sy=std::sin(b),cy=std::cos(b);
    e.orientation[0]=cy*sx;e.orientation[1]=sy*cx;e.orientation[2]=-sy*sx;e.orientation[3]=cy*cx;
    e.position[0]=x;e.position[1]=y;e.position[2]=z;
    e.left=-1.1f;e.right=1.f;e.up=1.f;e.down=-1.2f;
    return e;
}
// Project a point on the desk into the picture of one eye.
static bool project(const Eye& e,float x,float y,float z,float& u,float& v) {
    const auto* q=e.orientation;
    const float p[]{x-e.position[0],y-e.position[1],z-e.position[2]};
    const float X=q[0],Y=q[1],Z=q[2],W=q[3];
    const float r[]{(1-2*(Y*Y+Z*Z))*p[0]+2*(X*Y+W*Z)*p[1]+2*(X*Z-W*Y)*p[2],
                    2*(X*Y-W*Z)*p[0]+(1-2*(X*X+Z*Z))*p[1]+2*(Y*Z+W*X)*p[2],
                    2*(X*Z+W*Y)*p[0]+2*(Y*Z-W*X)*p[1]+(1-2*(X*X+Y*Y))*p[2]};
    if(r[2]>-.01f)return false;
    const float tx=r[0]/-r[2],ty=r[1]/-r[2];
    u=(tx-e.left)/(e.right-e.left);v=(e.up-ty)/(e.up-e.down);
    return u>0 && u<1 && v>0 && v<1;
}
int main(int argc,char** argv) try {
    const DeskWindow::Place place;
    unsigned inside=0,outside=0;
    for(float down:{.3f,.6f,.9f,1.2f})for(float yaw:{-.4f,0.f,.3f})for(float x:{-.032f,.032f})for(float lift:{-.05f,0.f,.08f}) {
        const auto eye=look(down,yaw,x,lift,.04f);
        DeskWindow::Constants c{};
        expect(DeskWindow::opening(eye,1,place,c),"Valid eye refused");
        float u=0,v=0;
        // The same real points are open in every view that contains them.
        for(float dx:{-.22f,0.f,.22f})for(float dz:{-.07f,0.f,.07f})
            if(project(eye,dx,-place.down,-place.forward+dz,u,v)) {++inside;expect(DeskWindow::open(c,u,v)>.99f,"Part of the keyboard is covered");}
        for(float dx:{-.34f,.34f})if(project(eye,dx,-place.down,-place.forward,u,v)) {++outside;expect(!DeskWindow::open(c,u,v),"Opening is too wide");}
        if(project(eye,0,-place.down,-place.forward-.2f,u,v)) {++outside;expect(!DeskWindow::open(c,u,v),"Opening is too deep");}
        if(project(eye,0,.1f,-1,u,v)) {++outside;expect(!DeskWindow::open(c,u,v),"Opening above the horizon");}
    }
    expect(inside>60 && outside>60,"Too few checks");
    // Level gaze: the keyboard lies at the rim of the lens and stays shut, so
    // that the streamed picture keeps its greens. Looking down opens it, and
    // it does not flicker on the way back up.
    {
        DeskWindow::Place desk;desk.forward=.4f;desk.down=.49f;desk.width=.49f;desk.depth=.22f;
        DeskWindow w;
        expect(!w.wanted(look(0,0,-.032f,0,0),1,desk),"Open at level gaze");
        expect(w.wanted(look(.45f,0,-.032f,0,0),1,desk),"Shut while looking at the keyboard");
        expect(w.shown(),"State not kept for the second eye");
        unsigned changes=0;bool last=true;
        for(float down=.45f;down>=0;down-=.005f) {const bool now=w.wanted(look(down,0,-.032f,0,0),1,desk);changes+=now!=last;last=now;}
        expect(changes==1 && !last,"Flickers while the head comes up");
        for(int i=0;i<20;++i)w.wanted(look(i&1?.13f:.15f,0,-.032f,0,0),1,desk);
        const bool settled=w.shown();
        expect(w.wanted(look(.14f,0,-.032f,0,0),1,desk)==settled,"A small nod opens and shuts it");
    }
    Microsoft::WRL::ComPtr<ID3D11Device> device;
    if(!test::create(test::software(argc,argv),nullptr,0,&device,nullptr))return 77;
    Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
    device->GetImmediateContext(&ctx);
    constexpr unsigned side=256;
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=side;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
    Microsoft::WRL::ComPtr<ID3D11Texture2D> image,read;
    Microsoft::WRL::ComPtr<ID3D11RenderTargetView> rt;
    expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&image)) &&
           SUCCEEDED(device->CreateRenderTargetView(image.Get(),nullptr,&rt)),"Eye image");
    d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
    expect(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&read)),"Eye readback");
    const float leftover[]{.4f,.6f,.8f,.3f}; // materials leave arbitrary alpha
    ctx->ClearRenderTargetView(rt.Get(),leftover);
    DeskWindow window;
    const auto eye=look(.7f,0,.032f);
    expect(window.init(device.Get()) && window.draw(ctx.Get(),rt.Get(),side,side,eye,1,place),"Opening not drawn");
    ctx->CopyResource(read.Get(),image.Get());
    D3D11_MAPPED_SUBRESOURCE m{};
    expect(SUCCEEDED(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m)),"Read eye");
    DeskWindow::Constants c{};
    DeskWindow::opening(eye,1,place,c);
    unsigned open=0,shut=0,wrong=0;
    for(unsigned y=0;y<side;++y)for(unsigned x=0;x<side;++x) {
        const auto* p=static_cast<const uint8_t*>(m.pData)+y*m.RowPitch+4*x;
        const float hole=DeskWindow::open(c,(x+.5f)/side,(y+.5f)/side);
        open+=hole==1;shut+=hole==0;
        wrong+=std::abs(p[3]-255*(1-hole))>3 || std::abs(p[0]-102*(1-hole))>3 || std::abs(p[2]-204*(1-hole))>3;
    }
    ctx->Unmap(read.Get(),0);
    std::printf("Keyboard window. %u open, %u closed, %u wrong of %u.\n",open,shut,wrong,side*side);
    expect(open>1000 && shut>30000 && wrong<20,"The picture and the opening disagree");
    std::puts("PASS: keyboard window fixed to the desk in both eyes, opaque elsewhere.");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAIL: %s\n",e.what());return 1;}
