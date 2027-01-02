// Independent forward projection and real GPU checks for the live center.
// The old world is deliberately blue, so a hole is different from a fade.
#include "TrueDepth.h"
#include "DepthTurn.h"
#include "TestDevice.h"
#include <DirectXMath.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <limits>
#include <vector>

using namespace vr;
namespace {
void require(bool ok,const char* msg) {if(!ok)throw std::runtime_error(msg);}
good_render::Camera camera(float yaw=0,float pitch=0,float x=0,float y=0,float z=0) {
    good_render::Camera c{};
    const float sy=std::sin(yaw),cy=std::cos(yaw),sp=std::sin(pitch),cp=std::cos(pitch);
    c.front[0]=sy*cp;c.front[1]=sp;c.front[2]=cy*cp;
    c.up[0]=-sy*sp;c.up[1]=cp;c.up[2]=-cy*sp;
    c.position[0]=x;c.position[1]=y;c.position[2]=z;
    c.aspect=16.f/9;c.fov=.98f;
    return c;
}
void verticalDrag() {
    PitchMailbox counts;
    MousePitch pitch;
    for(auto mode:playModes) {
        const auto unlocked=elevationRoute(mode,false),locked=elevationRoute(mode,true);
        const auto world=!theaterMode(mode);
        const auto native=mode==Mode::TrueDepthFixed;
        require(interceptVertical(locked)==world,"Lock affected Depth theater");
        require(interceptVertical(unlocked)==(world && !native),"Wrong Y owner");
        const auto pose=camera(.85f,.36f);
        const auto post=[&](uint64_t now,bool ok=true,unsigned map=350) {
            return pitch.update(counts,mode,map,unlocked,ok,now,100,0).at(pose.front);
        };
        counts.put(-400,100);
        const float base=post(100);
        require(std::abs(base-(native?.36f*57.295779513f:0))<.0001f,"Initial grant used old pitch");
        counts.put(-40,102);counts.put(-60,103);
        float up=post(104);
        if(!world || native) {
            require(up==base,"Native camera used private counts");
        } else {
            require(std::abs(up-15)<.0001f,"Up drag lost counts");
            require(post(105)==up && post(110,false)==up,"Release or menu reset settled pose");
            counts.put(150,111);
            require(post(112)==up,"Replayed menu input");
            counts.put(100,113);
            require(std::abs(post(114))<.0001f,"Opposite stroke failed to return");
            counts.put(4097,115);counts.put(-2,116);
            require(std::abs(post(206))<.0001f,"Stale input survived");
            counts.put(-2000,208);
            require(post(209)==55,"Up limit");
            counts.put(1,210);
            require(post(211)<55,"Stored excess motion on reversal");
            counts.put(2000,212);
            require(post(213)==-60,"Down limit");
            counts.put(-100,215);
            require(post(216,true,51)==0,"Carried tilt to another map");
            counts.put(10,217);
            require(post(218,true,51)<0,"Fresh map refused a drag");
        }
        counts.put(10,221);
        require(pitch.update(counts,mode,51,locked,true,222,100,0).at(pose.front)==0,
                "A locked camera moved");
        pitch.reset(counts);
    }
    counts.enable(true);
    counts.put(-30,0xfffffffeu);counts.put(15,0x100000001ull);
    require(counts.take(0x100000002ull)==-15,"Clock wrap changed a stroke");
    std::puts("Mouse pitch. Six camera choices, both lock states, release, stale input, reverse and map gates passed.");
}
void projection() {
    using namespace DirectX;
    float peak=0,maxZ=0;
    unsigned checked=0;
    for(int tick=0;tick<90;++tick) {
        const float t=tick*.19f;
        const auto current=camera(.45f*std::sin(t),.3f*std::cos(t),1.4f*std::sin(t),2.6f,5.9f);
        const auto replay=camera(.42f*std::cos(t),.15f*std::sin(t),2.7f*std::cos(t),2.f,7.f+std::sin(t));
        EyeWarp::Center live{};live.lens=Lens::perspective(current.fov,current.aspect);live.zFar=1200;live.weight=1;
        CameraDelta forward;
        require(relativeCamera(replay,current,live.toGame) && relativeCamera(current,replay,forward),"Camera registration");
        for(int side:{-1,1})for(float scale:{.5f,1.f,1.18f,2.f}) {
            Eye eye;
            const auto q=XMQuaternionRotationRollPitchYaw(.15f*std::cos(2*t),.31f*std::sin(t),-.1f*std::cos(t));
            XMFLOAT4 f;XMStoreFloat4(&f,q);
            eye.orientation[0]=f.x;eye.orientation[1]=f.y;eye.orientation[2]=f.z;eye.orientation[3]=f.w;
            eye.left=-1.07f+.18f*side;eye.right=1.07f+.18f*side;eye.down=-1.18f;eye.up=.92f;
            eye.position[0]=.032f*side*scale+.05f*std::cos(t);
            eye.position[1]=.12f;eye.position[2]=-.25f;
            float matrix[16];
            require(eyePointMatrix({live.lens,1,0,.08f},eye,matrix,&forward),"Forward matrix");
            EyeWarp::Projection p;
            require(EyeWarp::project(eye,live,p),"Cannot express final eye in game view");
            for(float d:{2.3f,7.f,52.f,310.f})for(float u:{-.7f,0.f,.6f})for(float v:{-.6f,.05f,.35f}) {
                const XMFLOAT4X4 rows(matrix);
                const auto target=XMVector4Transform(XMVectorSet(d*u,d*v,1,d),XMLoadFloat4x4(&rows));
                const float depth=XMVectorGetW(target);
                if(depth<=.5f)continue;
                const float a=.5f+.5f*XMVectorGetX(target)/depth,b=.5f-.5f*XMVectorGetY(target)/depth;
                if(a<0 || a>1 || b<0 || b>1)continue;
                const float ax=eye.left+a*(eye.right-eye.left),ay=eye.up+b*(eye.down-eye.up);
                auto ray=[&](int k){return ax*p.right[k]+ay*p.up[k]+p.forward[k];};
                const float r=(d-p.forward[3])/ray(2);
                if(ray(2)<.05f)continue;
                const float px=2560*p.lens[0]*((p.right[3]+ray(0)*r)/d-u*live.lens.tanX);
                const float py=1440*p.lens[1]*((p.up[3]+ray(1)*r)/d-v*live.lens.tanY);
                peak=std::max(peak,std::hypot(px,py));
                maxZ=std::max(maxZ,std::abs(.08f/r-XMVectorGetZ(target)/depth));
                ++checked;
            }
        }
    }
    std::printf("Forward/inverse. %u visible contacts. Worst %.5f source px, reversed depth %.8f.\n",checked,peak,maxZ);
    require(checked>12000 && peak<.02f && maxZ<1.e-5f,"Live image and label do not share rays");
}

struct Rgba {float r,g,b,a;};
struct Texture {
    ComPtr<ID3D11Texture2D> image;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11RenderTargetView> target;
    unsigned width{},height{};
    void create(ID3D11Device* device,unsigned w,unsigned h,DXGI_FORMAT format) {
        width=w;height=h;
        D3D11_TEXTURE2D_DESC d{};d.Width=w;d.Height=h;d.Format=format;
        d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_RENDER_TARGET|D3D11_BIND_SHADER_RESOURCE;
        require(SUCCEEDED(device->CreateTexture2D(&d,nullptr,&image)) &&
                SUCCEEDED(device->CreateShaderResourceView(image.Get(),nullptr,&view)) &&
                SUCCEEDED(device->CreateRenderTargetView(image.Get(),nullptr,&target)),"Texture creation");
    }
    template<class T>
    void set(ID3D11DeviceContext* c,const std::vector<T>& values) const {
        require(values.size()==width*height,"Wrong texture upload length");
        c->UpdateSubresource(image.Get(),0,nullptr,values.data(),UINT(width*sizeof(T)),0);
    }
    void clear(ID3D11DeviceContext* c,float z) {
        float clear[]{z,z,z,1};
        c->ClearRenderTargetView(target.Get(),clear);
    }
    template<class T>
    std::vector<T> read(ID3D11Device* dev,ID3D11DeviceContext* c) const {
        D3D11_TEXTURE2D_DESC d{};image->GetDesc(&d);
        d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;d.BindFlags=0;
        ComPtr<ID3D11Texture2D> staging;
        require(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&staging)),"Test staging texture");
        c->CopyResource(staging.Get(),image.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        require(SUCCEEDED(c->Map(staging.Get(),0,D3D11_MAP_READ,0,&m)),"Test staging readback");
        std::vector<T> out(width*height);
        for(unsigned y=0;y<height;++y)
            std::memcpy(out.data()+y*width,static_cast<const char*>(m.pData)+y*m.RowPitch,width*sizeof(T));
        c->Unmap(staging.Get(),0);
        return out;
    }
};
struct Check {
    static constexpr unsigned W=240,H=200,U=320,V=180;
    static constexpr unsigned center=W*(H/2)+W/2;
    ID3D11Device* d;ID3D11DeviceContext* c;
    Texture old,oldZ,nearest,solid,source,sourceZ,screen,seen;
    Sample post;
    EyeWarp renderer;
    Eye base;
    uint64_t now=229;
    std::vector<Rgba> image;
    std::vector<float> occlusion;
    Check(ID3D11Device* dev,ID3D11DeviceContext* ctx):d(dev),c(ctx) {
        require(renderer.init(d),"Warp creation");
        base.left=-1.2f;base.right=1.2f;
        const auto tile=EyeWarp::tiles({W,H});
        nearest.create(d,tile.width,tile.height,DXGI_FORMAT_R32_FLOAT);
        old.create(d,W,H,DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        oldZ.create(d,W,H,DXGI_FORMAT_R32_FLOAT);
        solid.create(d,W,H,DXGI_FORMAT_R32_FLOAT);
        source.create(d,U,V,DXGI_FORMAT_R8G8B8A8_UNORM);
        sourceZ.create(d,U,V,DXGI_FORMAT_R32_FLOAT);
        screen.create(d,W,H,DXGI_FORMAT_R32G32B32A32_FLOAT);
        seen.create(d,W,H,DXGI_FORMAT_R32_FLOAT);
        post.info.camera=camera();post.info.lens={.8f,.45f};post.info.zFar=100;
        post.info.generation=4;post.info.sequence=14;post.info.capturedMs=200;
        post.info.trueDepth=post.info.cameraOnly=true;
        post.info.width=640;post.info.height=360; // deliberately different from U,V
        post.world=source.view;post.depth=sourceZ.view;
        solid.clear(c,.005f);
    }
    void colors(uint32_t blue=0xffff0000u,uint32_t red=0xff0000ffu,float z=.04f) {
        old.set(c,std::vector<uint32_t>(W*H,blue));
        source.set(c,std::vector<uint32_t>(U*V,red));
        oldZ.clear(c,.02f);sourceZ.clear(c,z);
        require(renderer.summarize(c,oldZ.view.Get(),{W,H},nearest.target.Get()),"Tile depths");
    }
    void draw(Eye eye,bool direct=false,bool glass=false,bool wantSource=true) {
        const auto live=TrueDepth::acquire(post,4,now).from(camera());
        auto* behind=glass?solid.view.Get():nullptr;
        seen.clear(c,-9);
        if(direct) {
            const float blue[]{0,0,1,1};c->ClearRenderTargetView(screen.target.Get(),blue);
            require(renderer.over(c,screen.target.Get(),W,H,eye,oldZ.view.Get(),behind,live,seen.target.Get()),"Direct center");
        } else {
            EyeWarp::Picture p{old.view.Get(),oldZ.view.Get(),nearest.view.Get(),{W,H},base,behind};
            require(renderer.draw(c,screen.target.Get(),W,H,eye,p,seen.target.Get(),live?&live:nullptr),"Fused center");
        }
        require(renderer.usedCenter()==wantSource,"Source path selection");
        ComPtr<ID3D11ShaderResourceView> bound;
        for(unsigned i:{4u,5u}) {
            c->PSGetShaderResources(i,1,&bound);
            require(!bound,"Held live texture after pair");
        }
        image=screen.read<Rgba>(d,c);occlusion=seen.read<float>(d,c);
    }
    void turn() {
        // The real camera has moved beyond the old image's glass plane.
        // A bounded lookup inside the native cone would displace the
        // pattern or incorrectly let a label show through the glass.
        colors();
        std::vector<uint32_t> pattern(U*V);
        for(unsigned y=0;y<V;++y)for(unsigned x=0;x<U;++x)
            pattern[y*U+x]=0xff000000u | (x*71+y*39)%256 | (((x/9+y/8)%2)*255<<8);
        source.set(c,pattern);
        unsigned checked=0;
        float peak=0;
        for(const float direction:{-1.f,1.f}) {
            Eye oldPair[2]{base,base},fresh[2]{base,base};
            const float slide=5.8f*direction;
            for(int i=0;i<2;++i) {
                oldPair[i].position[0]=(i?.032f:-.032f);
                fresh[i].position[0]=oldPair[i].position[0]+slide;
            }
            EyeWarp::Surround shift{};
            require(DepthTurn::surround(oldPair,fresh,shift) && shift.limited(),"Unbounded turn");
            for(int i=0;i<2;++i) {
                post.info.camera=camera();
                draw(oldPair[i]);
                const auto truth=image;
                post.info.camera=camera(0,0,slide);
                const auto live=TrueDepth::acquire(post,4,now).from(camera());
                const EyeWarp::Picture p{old.view.Get(),oldZ.view.Get(),nearest.view.Get(),
                                         {W,H},oldPair[i],solid.view.Get(),true,shift};
                require(!EyeWarp::withinTravel(fresh[i],oldPair[i],true),"Weak translation control");
                require(renderer.draw(c,screen.target.Get(),W,H,fresh[i],p,seen.target.Get(),&live) &&
                        renderer.usedCenter(),"Turn ejected center");
                image=screen.read<Rgba>(d,c);occlusion=seen.read<float>(d,c);
                require(std::abs(occlusion[center]-.02f)<1.e-5f,"Bounded glass covered the real center");
                for(int y=-39;y<39;++y)for(int x=-71;x<71;++x) {
                    const unsigned j=center+y*W+x;
                    peak=std::max({peak,std::abs(image[j].r-truth[j].r),std::abs(image[j].g-truth[j].g)});
                    require(image[j].b<.001f,"Old blue surround in the game lens");
                    ++checked;
                }
            }
        }
        post.info.camera=camera();
        std::printf("Fast turn. %u native pixels checked, peak difference %.8f.\n",checked,peak);
        require(peak<.006f,"Moved native center with the bounded surround");
    }
    void basic(bool direct) {
        colors();draw(base,direct);
        require(image[center].r>.99f && image[center].b<.01f,"Center not from latest game post");
        require(image[center-101].b>.99f && image[center+99].b>.99f,"Stereo sides were covered");
        require(image[center+W*65].b>.99f && image[center-W*65].b>.99f,"Top or bottom cropped");
        require(std::abs(occlusion[center]-.02f)<1e-5f && std::abs(occlusion[center+90]-.02f)<1e-5f,
                "Depth scale at center or sides");
        unsigned soft=0;
        for(int x=0;x<=100;++x) {
            const auto p=image[center+x];
            if(p.r>.02f && p.r<.98f)++soft;
            require(std::abs(p.r+p.b-1)<.002f && p.g<.001f,"Black line or added energy at seam");
            if(x)require(image[center+x-1].r+.001f>=p.r,"Jagged transition");
        }
        require(!soft,"A replay crossfade leaked into the game lens");
        draw(base,direct,true);
        require(std::abs(occlusion[center]-.005f)<1e-5f,"Water covered a label");
        sourceZ.clear(c,.02f);draw(base,direct);
        require(std::abs(occlusion[center]-.04f)<1.e-5f,"Foreground label depth stayed with the old eye");
        for(const auto& p:image)require(!(p.r>.02f && p.b>.02f),"Two unrelated surfaces were blended");
        sourceZ.clear(c,1);draw(base,direct);
        require(occlusion[center]==0 && image[center].r>.99f,"Fresh sky retained a foreground silhouette");
        for(float z:{0.f,-1.f,1.7f,std::numeric_limits<float>::quiet_NaN()}) {
            sourceZ.clear(c,z);draw(base,direct);
            require(image[center].r>.99f && occlusion[center]==0,"Invalid depth revealed the previous world");
        }
        std::printf("%s. %u intermediate edge pixels. Occlusion, glass, invalid and sky checks passed.\n",direct?"Direct":"Worker",soft);
    }
    void displaced(bool direct) {
        // A translated camera must preserve exactly one continuous
        // field of game color all the way to the original lens edge.
        colors();
        for(float x:{-.9f,.9f}){
            post.info.camera=camera(0,0,x);
            draw(base,direct);
            require(image[center].r>.99f && occlusion[center]>.0199f,"Displaced center unavailable");
            float maxStep=0;
            for(int side:{-1,1}) {
                int soft=0;
                float before=1;
                for(int i=1;i<110;++i) {
                    const auto p=image[center+i*side];
                    require(std::abs(p.r+p.b-1.f)<.002f,"Gap at shifted camera boundary");
                    maxStep=std::max(maxStep,std::abs(before-p.r));
                    before=p.r;
                    if(p.r>.02f && p.r<.98f)++soft;
                }
                std::printf("%s. Offset %+.1f m, side %+d, %d edge samples, peak color step %.3f.\n",
                            direct?"Direct":"Worker",x,side,soft,maxStep);
                require(before<.01f && !soft && image[center+(side<0?-80:79)].r>.99f && image[center+(side<0?-81:80)].b>.99f,
                        "Displaced camera lost its full opaque area");
            }
        }
        post.info.camera=camera();
    }
    void movement(bool direct) {
        colors();
        float centers[2]{};
        // One unchanged surround. A bright vertical actor moves on each
        // new game post. Actual separation 64 mm and axial depth 2 m.
        sourceZ.clear(c,.02f);
        for(int frame=0;frame<6;++frame) {
            std::vector<uint32_t> actor(U*V,0xff000000u);
            for(unsigned y=0;y<V;++y)for(int x=134;x<146;++x)actor[y*U+x+8*frame]=0xff00ff00u;
            source.set(c,actor);++post.info.sequence;
            for(int i=0;i<2;++i) {
                auto pose=base;pose.position[0]=i?.032f:-.032f;
                draw(pose,direct);
                double sum=0,mass=0;
                for(int dx=-50;dx<=50;++dx) {
                    const float brightness=image[center+dx].g;
                    sum+=brightness*(dx+.5);mass+=brightness;
                }
                require(mass>4 && mass<7,"Player duplicated or missing");
                centers[i]=float(sum/mass);
                const float expected=-10.f+4*frame-50*pose.position[0];
                require(std::abs(centers[i]-expected)<.3f,"Player image lagged or landed at wrong stereo point");
            }
            require(std::abs(centers[0]-centers[1]-3.2f)<.45f,"Wrong stereo disparity");
        }
        std::printf("%s. Six player updates over one surround, %.2f px disparity.\n",direct?"Direct":"Worker",centers[0]-centers[1]);
    }
    // G38 allowed previously drawn geometry to show through a silhouette.
    // Dye the complete live source red and the older view blue. A time
    // mismatch cannot be hidden by a small visual difference in real art.
    bool ownership(bool direct) {
        unsigned leaks=0,outside=0,losers=0,inspect=0;
        const auto inspectPair=[&](const char* label) {
            unsigned inner=0,old=0,partial=0,core=0,leak=0;
            for(float hand:{-.032f,.032f}) {
                auto eye=base;
                eye.position[0]=hand;
                draw(eye,direct);
                const auto fresh=image;
                const auto liveZ=occlusion;
                // Camera travel can make the outermost replay texels dark.
                // Compare to this exact eye with the center absent.
                if(!direct) {
                    post.info.trueDepth=false;
                    draw(eye,false,false,false);
                    post.info.trueDepth=true;
                }
                const auto& surround=image;
                for(int y=0;y<int(H);y++)for(int x=0;x<int(W);x++){
                    const float u=(x+.5f)/W,v=(y+.5f)/H;
                    const float a=std::abs((eye.right-eye.left)*u+eye.left)/post.info.lens.tanX;
                    const float b=std::abs((eye.down-eye.up)*v+eye.up)/post.info.lens.tanY;
                    const auto p=fresh[y*W+x];
                    if(std::max(a,b)<1.f) {
                        ++inner;
                        if(std::max(a,b)<.76f) {++core;if(!(p.r>.999f && p.b<.001f))++leak;}
                        if(!(p.r>.999f && p.b<.001f && p.g<.001f))++old;
                        if(p.r>.001f && p.r<.999f)++partial;
                        if(!(std::isfinite(liveZ[y*W+x]) && liveZ[y*W+x]>=0))++losers;
                    } else {
                        const auto ref=direct?Rgba{0,0,1,1}:surround[y*W+x];
                        if(!(std::abs(p.b-ref.b)<.001f && p.r<.001f && p.g<.001f))++outside;
                    }
                }
            }
            std::printf("%s ownership %s, older color %u of %u inside (%u partial), central %u / %u.\n",
                        direct?"Direct":"Worker",label,old,inner,partial,leak,core);
            leaks+=old;inspect+=inner;
        };
        colors();
        inspectPair("flat");
        std::vector<float> z(U*V,.12f);
        for(unsigned y=0;y<V;y++)for(unsigned x=0;x<U;x++) {
            auto& t=z[y*U+x];
            if((x/21)%2)t=.014f;
            if((y/15)%2)t*=.6f;
        }
        sourceZ.set(c,z);inspectPair("foliage");
        for(auto& t:z)if(t<.02f)t=0;
        sourceZ.set(c,z);inspectPair("holes");
        post.info.camera=camera(0,0,.9f,-.25f,.11f);
        sourceZ.clear(c,.04f);inspectPair("translated");
        post.info.camera=camera();
        now=575;inspectPair("delayed");now=229;
        std::printf("Depth core %s, %u leaks / %u samples, %u outside and %u invalid occlusions.\n",
                    direct?"Direct":"Worker",leaks,inspect,outside,losers);
        return inspect>0 && !leaks && !outside && !losers;
    }
    bool silhouette(bool direct) {
        // Uniform Z cannot catch a second copy of the same current actor.
        // Move a nearer strip against a wall, sky and missing background Z.
        // Check both edges, not just the centroid of a symmetrical double.
        colors();
        unsigned errors=0,missing=0,extra=0,copies=0,stains=0,samples=0;
        for(float background:{.08f,1.f,0.f})for(float meters:{1.f,1.35f,2.f,2.7f,3.4f,4.f,5.6f})
            for(int frame:{-2,0,2}) {
                const int middle=int(U)/2+frame*12;
                std::vector<uint32_t> actor(U*V,0xff0000ffu);
                std::vector<float> z(U*V,background);
                for(unsigned y=0;y<V;++y)for(int x=middle-12;x<middle+12;++x) {
                    actor[y*U+x]=0xff00ff00u;
                    z[y*U+x]=.01f*meters;
                }
                ++post.info.sequence;
                source.set(c,actor);sourceZ.set(c,z);
                for(float x:{-.08f,-.032f,.032f,.08f}) {
                    auto pose=base;pose.position[0]=x;
                    draw(pose,direct);
                    float low=1e6f,high=-1e6f;
                    bool previous=false;
                    int runs=0;
                    for(int n=-44;n<44;++n) {
                        const auto& p=image[center+n];
                        const bool green=p.g>.5f;
                        if(green && !previous)++runs;
                        if(green) {low=std::min(low,float(n));high=std::max(high,float(n+1));}
                        if(p.b>.01f || p.g+p.r<.98f)++stains;
                        previous=green;
                    }
                    const float middleEye=6.f*frame-100*x/meters;
                    const bool bad=std::abs(low-middleEye+6)>.54f || std::abs(high-middleEye-6)>.54f;
                    if(bad || runs!=1) {
                        if(errors<3)std::printf("  Fail Z=%.2f, near %.1f, eye %.3f, wanted %.2f, got %.1f..%.1f, %d runs.\n",
                                               background,meters,x,middleEye,low,high,runs);
                        ++errors;
                        missing+=high-low<11.5f;extra+=high-low>12.5f;copies+=runs>1;
                    }
                    ++samples;
                }
            }
        std::printf("Depth silhouette %s. %u/%u misplaced, %u thin, %u wide, %u copies, %u discolored pixels.\n",
            direct?"Direct":"Worker",errors,samples,missing,extra,copies,stains);
        return !errors && !stains;
    }
    void quality() {
        colors(0xff808080u,0xff808080u);
        draw(base);
        for(const auto& p:image)require(std::abs(p.r-.21586f)<.002,"Mismatched sRGB or brightness seam");
        // A 1 m foreground ends abruptly halfway across the projection.
        // From the right eye, a strip of background hidden in the source
        // has no inverse. Only the farther CURRENT wall may fill it.
        colors();
        std::vector<float> Z(U*V,.08f);
        for(unsigned y=0;y<V;++y)std::fill_n(Z.begin()+y*U,U/2,.01f);
        sourceZ.set(c,Z);
        auto pose=base;pose.position[0]=.08f;
        draw(pose);
        require(image[center-10].r>.99f && image[center+2].r>.99f,"Valid foreground or background lost");
        for(int x=-7;x<-2;++x)require(image[center+x].r>.99f && std::abs(occlusion[center+x]-.01f)<1e-5f,
                "Disocclusion revealed the older view or widened the near pole");
        // The other side of the occluder must retain the nearer solution.
        pose.position[0]=-.08f;draw(pose);
        for(int x=2;x<7;++x)require(std::abs(occlusion[center+x]-.08f)<1.e-5f,"Background won in front of a pole");
        // A turn through the back of GW2's frustum sees only the stereo layer.
        post.info.camera=camera(3.14159265f);draw(base);
        for(const auto& p:image)require(p.b>.99f,"Live source spilled onto rear scenery");
        post.info.camera=camera();post.info.trueDepth=false;
        draw(base,false,false,false);
        require(image[center].b>.99f,"Ordinary True VR inherited the center");
    }
    void gate() {
        const auto ok=[&](uint64_t gen,uint64_t at){return TrueDepth::acquire(post,gen,at).image.weight;};
        require(ok(4,205)==1 && ok(4,560)==1 && ok(4,699)==1 && ok(4,700)==0,"Expiry");
        require(!ok(4,199) && !ok(7,205),"Future post or stale visit");
        post.info.panel=GamePanel::Loading;require(!ok(4,205),"Load scene mixed with world");
        post.info.panel=GamePanel::Ordinary;
        post.info.cameraOnly=false;require(!ok(4,205),"A theater packet entered the center");
        post.info.cameraOnly=true;
        auto frame=TrueDepth::acquire(post,4,205);
        require(!frame.from({}),"Invalid source basis inherited a camera");
        frame.camera.front[0]=.5f;
        require(!frame.from(camera()),"Invalid game camera");
    }
};
}
int main(int argc,char** argv) try {
    const auto warp=test::software(argc,argv);
    verticalDrag();
    projection();
    ComPtr<ID3D11Device> gpu;ComPtr<ID3D11DeviceContext> ctx;
    if(!test::create(warp,nullptr,0,&gpu,&ctx) || (!warp && !test::hardware(gpu.Get())))return 77;
    Check check(gpu.Get(),ctx.Get());
    const auto threaded=check.ownership(false),directOK=check.ownership(true);
    require(threaded && directOK,"Replayed picture entered the Depth cone");
    check.gate();
    check.turn();
    for(bool direct:{false,true}){check.basic(direct);check.displaced(direct);check.movement(direct);}
    const auto single=check.silhouette(false),directSingle=check.silhouette(true);
    require(single && directSingle,"A moving actor must have one silhouette in each eye");
    check.quality();
    std::puts("True Depth passed.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"True Depth failed. %s\n",e.what());return 1;
}
