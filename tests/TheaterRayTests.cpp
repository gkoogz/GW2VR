// The world shader projects a blue mark. Independently find the centre
// of the actual gold ring emitted by the production vertex/pixel stages.
// Readback is confined to this offscreen test.
#include "Project.h"
#include "TestDevice.h"
#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>
namespace {
using namespace vr;
void require(bool value,const char* why) {if(!value)throw std::runtime_error(why);}
constexpr unsigned W=800,H=640,X=640,Y=360;
struct Dot {
    double x{},y{},weight{};
    void add(unsigned i,unsigned j,float w){x+=(i+.5)*w;y+=(j+.5)*w;weight+=w;}
    double u()const{return x/weight;}
    double v()const{return y/weight;}
};
struct Test {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> output,read;
    ComPtr<ID3D11RenderTargetView> target;
    Project project;
    Sample frame{};
    Theater t{};
    float scale=1;
    unsigned count{};
    double worst{};
    bool init(bool software) {
        if(!test::create(software,nullptr,0,&device,&ctx)) {
            require(!software,"Software device unavailable");
            return false;
        }
        if(!software && !test::hardware(device.Get()))return false;
        project.init(device.Get());
        require(project.rayReady(),"Depth ray failed to initialize");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=W;d.Height=H;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(device->CreateTexture2D(&d,nullptr,&output),"Test output");
        check(device->CreateRenderTargetView(output.Get(),nullptr,&target),"Test target");
        d.BindFlags=0;d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&d,nullptr,&read),"Test readback");
        frame.info.width=X;frame.info.height=Y;frame.info.lens=Lens::perspective(1.25f,float(X)/Y);
        frame.info.zFar=128;
        return true;
    }
    ComPtr<ID3D11ShaderResourceView> texture(DXGI_FORMAT format,const void* data,unsigned w=X,unsigned h=Y) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=format;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA first{data,4*w,0};
        ComPtr<ID3D11Texture2D> tex;
        check(device->CreateTexture2D(&d,&first,&tex),"Test image");
        ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateShaderResourceView(tex.Get(),nullptr,&view),"Test view");
        return view;
    }
    void prepare(unsigned x,unsigned y,float metres,bool blueOnPanel) {
        frame.info.cursorX=(x+.5f)/X;frame.info.cursorY=(y+.5f)/Y;
        std::vector<unsigned> color(X*Y);
        const auto blank=texture(DXGI_FORMAT_R8G8B8A8_UNORM,color.data());
        for(unsigned j=y-5;j<=y+5;++j)std::fill_n(color.data()+X*j+x-5,11,0xffff0000u);
        frame.hudColor=frame.color=texture(DXGI_FORMAT_R8G8B8A8_UNORM,color.data());
        frame.world=blueOnPanel?blank:frame.color;
        // A game depth map can be smaller than the desktop.
        std::vector<float> depth(X/2*(Y/2),metres/frame.info.zFar);
        frame.depth=texture(DXGI_FORMAT_R32_FLOAT,depth.data(),X/2,Y/2);
        frame.hud.reset();
    }
    TheaterRay pick(bool menu=false,bool show=true,bool split=false,bool old=false)const{
        return TheaterRay::pick(t,frame,frame.info.cursorX,frame.info.cursorY,menu,show,split,old);
    }
    Dot measure(const Dot* nearMark=nullptr) {
        ctx->CopyResource(read.Get(),output.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&map),"Read test picture");
        Dot result{};
        for(unsigned y=0;y<H;++y) {
            if(nearMark && std::abs(y+.5-nearMark->v())>7)continue;
            const auto* row=static_cast<const unsigned char*>(map.pData)+y*map.RowPitch;
            for(unsigned x=0;x<W;++x) {
                if(nearMark && std::abs(x+.5-nearMark->u())>7)continue;
                const auto* p=row+4*x;
                if(!nearMark && p[2]>25)result.add(x,y,p[2]/255.f);
                if(nearMark && p[0]>64 && p[1]>28)result.add(x,y,p[0]/255.f);
            }
        }
        ctx->Unmap(read.Get(),0);
        return result;
    }
    double checkPair(TheaterRay ray,bool panel,bool fallback=false) {
        double disparity=0;
        for(unsigned i=0;i<2;++i) {
            const auto& e=t.eyes[i];
            project.draw(ctx.Get(),target.Get(),W,H,e,frame,panel,false,false,t.aperture,t.sceneScale,t.center,&t.panel);
            const auto mark=measure();
            require(mark.weight>6,"Reference mark outside the visible picture");
            const float black[4]{};
            ctx->ClearRenderTargetView(target.Get(),black);
            require(project.drawRay(ctx.Get(),target.Get(),W,H,e,frame,t,ray,fallback),"Ray draw failed");
            const auto ring=measure(&mark);
            const auto error=std::hypot(mark.u()-ring.u(),mark.v()-ring.v());
            if(!(error<=1.15 && ring.weight>8))std::printf("Trial %u eye %u layer %d mark %.2f %.2f ring %.2f %.2f weight %.1f\n",
                count,i,int(ray.layer),mark.u(),mark.v(),ring.u(),ring.v(),ring.weight);
            require(ring.weight>8 && error<=1.15,"Ring detached from the actual image");
            ++count;worst=std::max(worst,error);
            disparity+=i?-ring.u():ring.u();
            ID3D11ShaderResourceView* bound[3]{};
            ctx->VSGetShaderResources(0,3,bound);
            require(!bound[0] && !bound[1] && !bound[2],"Pointer retained a game texture");
        }
        return disparity;
    }
    void run() {
        using Layer=TheaterRay::Layer;
        double normalNear=0,normalFar=0,normalHud=0;
        for(unsigned strength:{100u,118u})for(unsigned k=0;k<8;++k) {
            Settings::DepthLayout layout{};
            layout.stereoDepth=strength;
            scale=k==1?.7f:k==2?1.3f:1;
            layout.curve=k==1?45.f:k==2?100.f:k==3?70.f:0.f;
            layout.size=k==3?83.f:k==1?110.f:100.f;
            layout.down=k==1?-6.f:k==2?8.f:0;
            layout.forward=k==2?.48f:k==4?-.19f:0;
            if(k>=5) {
                layout.lift=k==5?.21f:-.27f;
                layout.curve=k==5?0.f:k==6?81.f:100.f;
                layout.bulge=k==6?55.f:100.f;
                layout.down=k==7?-12.f:7.f;
            }
            Eye l{},r{};
            l.position[0]=-.032f/scale;r.position[0]=.032f/scale;
            if(k) {
                l.left=-1.14f;r.right=1.08f;l.up=r.up=1.15f;
                l.position[0]+=.042f;r.position[0]+=.042f;
                l.position[1]=r.position[1]=.025f;
                l.position[2]=r.position[2]=.066f;
                const unsigned axis=k==4?1:(k-1)%3;
                l.orientation[axis]=std::sin(.058f);l.orientation[3]=std::cos(.058f);
                std::copy_n(l.orientation,4,r.orientation);
                if(k==4)r.orientation[1]=-l.orientation[1];
                if(k==3)for(float& q:r.orientation)q=-q;
            }
            require(t.fit(l,r,scale,float(X)/Y,layout),"Invalid test optics");
            const unsigned x=k%2?228:407,y=k%2?158:107;
            prepare(x,y,.93f,false);
            const auto nearMark=checkPair(pick(),false);
            prepare(x,y,12,false);
            const auto farMark=checkPair(pick(),false);
            checkPair(pick(false,false),false);
            prepare(x,y,12,true);
            const auto sheet=checkPair(pick(),true);
            checkPair(pick(true,false),true);
            checkPair(pick(false,false),true,true);
            if(!k) {
                std::printf("Ring disparity near %.2f, HUD %.2f, far %.2f px\n",nearMark,sheet,farMark);
                require(nearMark>sheet+9 && sheet>farMark+8,"Theater ray is flat");
                if(strength==100) {
                    normalNear=nearMark;normalFar=farMark;normalHud=sheet;
                } else {
                    require(std::abs(sheet-normalHud)<.1,"Stereo boost moved the physical HUD");
                    require(std::abs((nearMark-farMark)/(normalNear-normalFar)-1.18)<.045,
                            "Stereo boost missed the gold ring");
                }
            }
            auto hud=std::make_shared<HudFrame>();
            hud->width=X;hud->height=Y;frame.hud=hud;
            require(pick(false,true,true).layer==Layer::Artwork,"Artwork fallback omitted");
            checkPair(pick(false,true,true),true);
            hud->coverage.resize((X/4)*(Y/4));
            auto& cell=hud->coverage[(y/4)*(X/4)+x/4];
            cell=0x40;
            const auto over=pick(false,true,true);
            require(over.layer==Layer::Panel,"A window lost the ring");
            checkPair(over,true);
            require(pick(false,false,true).layer==Layer::World,"Hidden controls intercepted the ring");
            require(pick(false,true,true,true).layer==Layer::World,"Expired controls intercepted the ring");
            cell=0x80|31;
            const auto name=pick(false,true,true);
            require(name.layer==Layer::World,"Floating text pulled the cursor forward");
            require(name.apex.x==over.apex.x && name.apex.y==over.apex.y && name.apex.z==over.apex.z,
                    "Changing depth moved the hand");
            frame.world=frame.color;
            checkPair(name,false);
            cell=0;hud->modal=true;
            require(pick(false,true,true).layer==Layer::Panel,"Dialog backdrop leaked");
            hud->modal=false;
            for(int d:{-4,-3,3,4}) {
                hud->coverage[(y/4)*(X/4)+x/4+d]=0x40;
                hud->coverage[(y/4+d)*(X/4)+x/4]=0x40;
            }
            require(pick(false,true,true).layer==Layer::Panel,"Empty inventory slot leaked");
        }
        for(float bad:{0.f,-1.f,std::numeric_limits<float>::quiet_NaN()}) {
            prepare(327,142,bad,true);
            checkPair(pick(false,false),true);
        }
        prepare(325,129,128,false);checkPair(pick(),false);
        for(auto mode:{GamePanel::Loading,GamePanel::WorldMap}) {
            frame.info.panel=mode;require(pick(false,false).layer==Layer::Panel,"Screen read world depth");
        }
        for(float invalid:{-.01f,1.f,std::numeric_limits<float>::quiet_NaN()}) {
            frame.info.cursorX=invalid;require(!pick().ready(),"Invalid pointer visible");
        }
        std::printf("PASS: %u production eye images, maximum ring error %.3f px\n",count,worst);
    }
};
}
int main(int argc,char** argv)try {
    Test t;
    if(!t.init(vr::test::software(argc,argv)))return 77;
    t.run();return 0;
} catch(const std::exception& e){std::fprintf(stderr,"FAILED: %s\n",e.what());return 1;}
