// Off-screen checks of the production Depth room. Only this test reads an eye back.
#include "TheaterRoom.h"
#include "Project.h"
#include "TestDevice.h"
#include <algorithm>
#include <cmath>
#include <vector>

namespace {
using namespace vr;
void expect(bool valid,const char* message) {if(!valid)throw std::runtime_error(message);}
constexpr unsigned width=384,height=256,nx=320,ny=180;
struct Rgba {
    unsigned char r,g,b,a;
    bool operator==(const Rgba& o)const{return r==o.r && g==o.g && b==o.b && a==o.a;}
    bool operator!=(const Rgba& o)const{return !(*this==o);}
    int difference(Rgba other)const{
        return std::max({std::abs(r-other.r),std::abs(g-other.g),std::abs(b-other.b)});
    }
};
static_assert(sizeof(Rgba)==4);
using Image=std::vector<Rgba>;
struct Rig {
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    ComPtr<ID3D11Texture2D> image,read;
    ComPtr<ID3D11RenderTargetView> target;
    Sample frame;
    TheaterRoom room;
    Project project;
    int64_t time=0;
    static constexpr auto tick=TheaterRoom::interval;
    bool init(bool warp) {
        if(!test::create(warp,nullptr,0,&device,&ctx)) {
            expect(!warp,"Software device unavailable");return false;
        }
        if(!warp && !test::hardware(device.Get()))return false;
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=width;desc.Height=height;
        desc.ArraySize=desc.MipLevels=desc.SampleDesc.Count=1;
        desc.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
        desc.BindFlags=D3D11_BIND_RENDER_TARGET;
        check(device->CreateTexture2D(&desc,nullptr,&image),"Theater test image");
        check(device->CreateRenderTargetView(image.Get(),nullptr,&target),"Theater test target");
        desc.BindFlags=0;desc.Usage=D3D11_USAGE_STAGING;desc.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        check(device->CreateTexture2D(&desc,nullptr,&read),"Test read");
        project.init(device.Get());
        auto& f=frame.info;
        f.width=nx;f.height=ny;f.lens={1.2f,.675f};f.zFar=400;
        f.camera.front[2]=1;f.camera.up[1]=1;
        f.generation=200;
        return true;
    }
    ComPtr<ID3D11ShaderResourceView> texture(DXGI_FORMAT format,const void* pixels,unsigned w=nx,unsigned h=ny) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.Format=format;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA data{pixels,w*4,0};
        ComPtr<ID3D11Texture2D> t;
        check(device->CreateTexture2D(&d,&data,&t),"Probe source");
        ComPtr<ID3D11ShaderResourceView> view;
        check(device->CreateShaderResourceView(t.Get(),nullptr,&view),"Probe view");
        return view;
    }
    // Place the only representative colours in the intended screen bands.
    // Everything between them, the hero and the entire final HUD are decoys.
    void scene(bool inverse=false,bool flash=false,bool decoy=false,bool invalidDepth=false) {
        constexpr Rgba green{32,168,45,255},blue{56,104,225,255},magenta{255,0,255,255};
        Image colors(nx*ny,magenta);
        std::vector<float> z(nx*ny,1);
        for(unsigned y=0;y<ny;++y)for(unsigned x=0;x<nx;++x) {
            float u=(x+.5f)/nx,v=(y+.5f)/ny;
            const bool sky=v<.5f;
            const auto j=y*nx+x;
            const float slope=(1-2*v)*frame.info.lens.tanY;
            if(!sky)z[j]=std::min(1.f,-1.6f/(slope*frame.info.zFar));
            bool sampled=sky ? u>.09f && u<.91f && v>.04f && v<.22f :
                std::abs(u-.5f)>.066f && std::abs(u-.5f)<.30f && v>.76f && v<.93f;
            if(!decoy || sampled)colors[j]=(sky!=inverse)?blue:green;
            if(flash)colors[j]={255,255,255,255};
            if(invalidDepth)z[j]=0;
        }
        frame.world=texture(DXGI_FORMAT_R8G8B8A8_UNORM,colors.data());
        frame.color=texture(DXGI_FORMAT_R8G8B8A8_UNORM,Image(nx*ny,magenta).data());
        frame.depth=texture(DXGI_FORMAT_R32_FLOAT,z.data());
    }
    void step(int64_t dt=tick,bool fresh=true) {
        time+=dt;
        if(fresh)++frame.info.sequence;
        expect(room.prepare(device.Get(),ctx.Get(),frame,time),"Room update");
    }
    void settle() {for(int i=0;i<124;++i)step();}
    Image copy() {
        ctx->CopyResource(read.Get(),image.Get());
        D3D11_MAPPED_SUBRESOURCE data{};
        check(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&data),"Readback");
        Image pixels(width*height);
        for(unsigned y=0;y<height;++y)
            std::memcpy(pixels.data()+y*width,static_cast<const char*>(data.pData)+y*data.RowPitch,width*4);
        ctx->Unmap(read.Get(),0);
        return pixels;
    }
    static HudPlacement panel(float curve=0,float bulge=0) {
        return HudPlacement::shape(float(nx)/ny,.34f,0,curve,0,2,false,0,bulge);
    }
    Image background(Eye e={},HudPlacement sheet=panel()) {
        expect(room.draw(ctx.Get(),target.Get(),width,height,e,sheet),"Room draw");
        return copy();
    }
    Rgba pole(bool high) {
        Eye eye{};
        eye.orientation[0]=high?.70710678f:-.70710678f;eye.orientation[3]=.70710678f;
        const auto pixels=background(eye);
        return pixels[(height/2)*width+width/2];
    }
    void lighting() {
        scene(false,false,true);
        expect(!room.ready(),"Uninitialised palette");
        settle();
        const auto sky=pole(true),floor=pole(false);
        std::printf("Steady floor %u %u %u, ceiling %u %u %u.\n",floor.r,floor.g,floor.b,sky.r,sky.g,sky.b);
        expect(floor.g>floor.r+28 && floor.g>floor.b+24 && sky.b>sky.g+25 && sky.b>sky.r+30,
               "The room borrowed HUD or foreground colours");
        const auto old=background();
        scene(false,true);step();
        scene();step();step();step();
        expect(sky.difference(pole(true))<=1 && floor.difference(pole(false))<=1,"Single flash affected the palette");
        scene(false,false,true,true);
        for(int i=0;i<25;++i)step();
        expect(sky.difference(pole(true))<=1 && floor.difference(pole(false))<=1,"Depth invalidated the screen samples");
        for(auto panel:{GamePanel::Loading,GamePanel::WorldMap,GamePanel::CharacterSelect}) {
            frame.info.panel=panel;
            expect(!room.prepare(device.Get(),ctx.Get(),frame,time+=tick),"Menu used as scenery");
        }
        frame.info.panel=GamePanel::Ordinary;
        scene(true);
        ++frame.info.generation;
        step(50*tick);
        for(int i=0;i<60;++i)step(tick,false);
        expect(sky.difference(pole(true))<=1 && floor.difference(pole(false))<=1,"Reused source was resampled or gap flashed");
        // A new source arriving halfway through the interval is not a
        // reason to step the colours. Inspect eye pixels across several fades.
        int largest=0,changed=0;
        auto previous=pole(true);
        for(int i=0;i<36;++i) {
            step(tick/6);
            const auto now=pole(true);
            int d=now.difference(previous);
            largest=std::max(largest,d);
            if(d)++changed;
            previous=now;
        }
        std::printf("Maximum 1/30 s step %d codes. Changed %d times in 36 samples.\n",largest,changed);
        expect(largest<=2 && changed>=6,"Colour changed as a staircase or stayed frozen");
        settle();
        expect(pole(true).g>pole(true).b+25 && pole(false).b>pole(false).g+25,
               "New scene did not take over");
        expect(old!=background(),"Room is still a static clear");
        // No sky ray, no projected feet, no depth. Visible colour is still valid.
        auto saved=frame.info.camera;
        auto& cam=frame.info.camera;
        cam.front[2]=0;cam.front[1]=-1;cam.up[1]=0;cam.up[2]=1;
        scene(false,false,true,true);frame.depth.Reset();settle();
        expect(sky.difference(pole(true))<=1 && floor.difference(pole(false))<=1,
               "Screen colour lost when the camera pitched or the depth was unavailable");
        auto savedWorld=frame.world;
        frame.world.Reset();
        expect(!room.prepare(device.Get(),ctx.Get(),frame,time+=tick),"Sampled the final HUD");
        frame.world=savedWorld;
        frame.info.camera=saved;
        scene();settle();
    }
    void interruption() {
        // Pause a visible blend early, then travel. Neither a replacement
        // packet nor an old packet is permission to finish that blend in
        // one display frame after a long pause.
        for(int k=0;k<3;++k) {
            scene();settle();
            scene(true);
            for(int j=0;j<6;++j)step();
            step(tick/8,false);
            const auto before=background();
            frame.info.cameraOnly=true;
            expect(!room.prepare(device.Get(),ctx.Get(),frame,time+1),"Camera alone was sampled");
            frame.info.cameraOnly=false;
            if(k==0)++frame.info.generation;
            if(k==2)time=0;
            step(k==2?tick:50*tick,k!=1);
            expect(before==background(),"Interrupted fade jumped on return");
            scene();settle();
        }
    }
    void mesh() {
        unsigned checked=0,rims=0,clipped=0;
        for(int k=0;k<4;++k) {
            auto sheet=panel(k==0?0.f:k==3?100.f:45.f,k==2?80.f:0.f);
            if(k==3)sheet=HudPlacement::shape(1.33f,.43f,.21f,100,.41f,2,false,.22f,83);
            for(int i=0;i<2;++i) {
                Eye e{};
                e.position[0]=(i?.032f:-.032f)+(k==0?0:.09f);
                e.position[1]=k==0?0:-.06f;
                if(k==2) {e.orientation[1]=.131f;e.orientation[3]=std::sqrt(1-.131f*.131f);}
                const float middle[]{k==0?0:.09f,e.position[1],0};
                auto render=[&](bool light,bool open=false) {
                    project.draw(ctx.Get(),target.Get(),width,height,e,frame,false,false,false,
                                 {sheet.halfWidth,sheet.halfHeight},1,middle,&sheet,false,light?&room:nullptr,open);
                    return copy();
                };
                const auto control=render(false),lit=render(true),opened=render(true,true);
                expect(opened==render(false,true),"Light switch changed the visible room");
                expect(lit==render(true),"Second eye draw changed the light");
                const auto outside=control.front();
                unsigned inner=0,changed=0;
                for(size_t j=0;j<lit.size();++j) {
                    expect(lit[j].a==255,"Room punched through the compositor");
                    if(control[j]!=outside) {
                        expect(lit[j]==control[j] && opened[j]==control[j],"Changed an interior screen pixel");
                        ++inner;
                    } else {
                        expect(opened[j]==Rgba{},"Rim, clear colour or game alpha outside the room aperture");
                        if(lit[j]!=outside)++changed;
                    }
                }
                expect(inner>4000 && changed>12000,"Empty game sheet or missing environment");
                checked+=inner;
                // The rim is tight against the actual projected edges.
                auto rim=[&](int x,int y,int dx,int dy) {
                    const auto within=[](int a,int b){return unsigned(a)<width && unsigned(b)<height;};
                    expect(control[y*width+x]!=outside,"Shadow check starts off the sheet");
                    while(within(x,y) && control[y*width+x]!=outside){x+=dx;y+=dy;}
                    // A turned head can put one side outside the viewport.
                    // Never wrap the search around to the next scanline.
                    if(!within(x+18*dx,y+18*dy)){++clipped;return;}
                    ++rims;
                    int j=y*int(width)+x, stride=dy*int(width)+dx;
                    const auto edge=lit[j],clear=lit[j+18*stride];
                    if(int(edge.r)+edge.g+edge.b>=(int(clear.r)+clear.g+clear.b)*.65)
                        std::printf("Missing rim in shape %d eye %d direction (%d,%d) at (%d,%d)\n",k,i,dx,dy,x,y);
                    expect(int(edge.r)+edge.g+edge.b<(int(clear.r)+clear.g+clear.b)*.65,
                           "Missing black rim at projected border");
                };
                rim(width/2,height/2,0,-1);rim(width/2,height/2,0,1);
                rim(width/2,height/2,-1,0);rim(width/2,height/2,1,0);
            }
        }
        expect(rims>=28 && rims+clipped==32,"Too few rim samples");
        std::printf("Compared %u exact sheet pixels, %u rim checks and %u cropped in 8 eye/shape combinations.\n",
                    checked,rims,clipped);
        Eye behind{};
        behind.orientation[1]=1;behind.orientation[3]=0;
        auto rear=background(behind);
        for(auto a:rear)expect(a.r+a.g+a.b>30 && a.a==255,"Missing rear cylinder");
        // Turn in place. At the same elevation the opposite side of the
        // cylinder must have the same light, with no yaw seam at the back.
        auto face=background();
        for(unsigned j=0;j<height;++j) {
            expect(face[j*width+4].difference(rear[j*width+4])<=1,"Cylinder rotates with the headset");
            expect(rear[j*width].difference(rear[j*width+width-1])<=2,"Asymmetric floor falloff");
        }
    }
};
}
int main(int argc,char** argv)try {
    Rig t;
    if(!t.init(test::software(argc,argv)))return 77;
    t.lighting();t.interruption();t.mesh();
    std::puts("PASS: room screen bands, HUD rejection, missing depth, flash rejection, stereo, rim and opaque panel preservation");
    return 0;
} catch(const std::exception& e) {std::fprintf(stderr,"FAILED: %s\n",e.what());return 1;}
