// The outline of the selected target in each eye, through the real passes:
// a scene is taken in, separated and drawn by lab::Eyes. The picture of the
// game and the truth for each eye are traced ray by ray from the same boxes.
// The game's rule is that of its own programs (TargetOutline.h): marks in the
// alpha of the picture before post-processing, and a colour mixed into every
// pixel that touches a marked one.
// The target is deep, so an eye beside the game camera sees one of its sides
// and its edge is another one than the game drew its line along.
namespace vr {
struct TargetOutlineTest {
    static constexpr UINT W=960,H=576,ew=600,eh=360;
    static constexpr Lens game{1.f,.6f};
    static constexpr float zFar=100,wall=12;
    struct Box {float x,half,low,high,front,back;};
    // Two draws make one figure. The figure beside it is the same model.
    static constexpr Box target{0,.4f,-.5f,.5f,3,6},other{1.45f,.4f,-.5f,.5f,3,6};
    struct Hit {float z;int box;};
    static Hit trace(float ox,float dx,float dy) {
        Hit best{wall,0};
        int id=0;
        for(const auto& b:{target,other}) {
            ++id;
            // Along z: a ray in the units of its own depth.
            float in=b.front,out=b.back;
            const auto slab=[&](float o,float d,float lo,float hi) {
                if(std::abs(d)<1e-7f) {if(o<lo || o>hi) in=1e9f;return;}
                float a=(lo-o)/d,c=(hi-o)/d;
                if(a>c) std::swap(a,c);
                in=std::max(in,a);out=std::min(out,c);
            };
            slab(ox,dx,b.x-b.half,b.x+b.half);slab(0,dy,b.low,b.high);
            if(in<=out && in<best.z) best={in,id};
        }
        return best;
    }
    struct Style {float rgb[3];float strength;unsigned mark;bool labelled=true;};
    static uint32_t pack(const float* c) {
        uint32_t v=0xff000000u;
        for(int i=0;i<3;++i) v|=uint32_t(std::clamp(c[i],0.f,1.f)*255+.5f)<<(8*i);
        return v;
    }
    struct Picture {std::vector<uint32_t> before,after;std::vector<float> depth;};
    static Picture picture(const Style& style) {
        Picture p{std::vector<uint32_t>(W*H),std::vector<uint32_t>(W*H),std::vector<float>(W*H)};
        std::vector<int> id(W*H);
        std::vector<std::array<float,3>> c(W*H);
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const float dx=game.tanX*((2*x+1.f)/W-1),dy=game.tanY*(1-(2*y+1.f)/H);
            const auto hit=trace(0,dx,dy);
            const size_t i=size_t(y)*W+x;
            id[i]=hit.box;p.depth[i]=hit.z/zFar;
            const float tone=.30f+.12f*float(((x/24)+(y/24))&1); // a wall with a pattern
            c[i]=hit.box?std::array<float,3>{.42f,.12f,.10f}:std::array<float,3>{tone,tone,tone+.06f};
            // 5 is the game's own number for figures, 0 for the world.
            const unsigned alpha=(hit.box?5u:0u)+(hit.box==1?style.mark:0u);
            p.before[i]=(pack(c[i].data())&0xffffffu)|alpha<<24;
        }
        for(UINT y=0;y<H;++y) for(UINT x=0;x<W;++x) {
            const size_t i=size_t(y)*W+x;
            auto v=c[i];
            if(style.mark && id[i]==1) for(auto& k:v) k*=1.55f; // the inside is lighter
            bool touches=false;
            if(style.mark && id[i]!=1) for(int b=-1;b<2;++b) for(int a=-1;a<2;++a) {
                const int qx=int(x)+a,qy=int(y)+b;
                touches|=qx>=0 && qy>=0 && qx<int(W) && qy<int(H) && id[size_t(qy)*W+qx]==1;
            }
            if(touches) for(int j=0;j<3;++j) v[j]+=(style.rgb[j]-v[j])*style.strength;
            p.after[i]=pack(v.data());
        }
        // The game smooths edges after its line. At every step of the line
        // that carries a good part of it one pixel further, to both sides.
        if(style.mark) {
            const auto sharp=p.after;
            const auto of=[&](int x,int y) {return id[size_t(y)*W+x]==1;};
            for(int y=2;y<int(H)-2;++y) for(int x=2;x<int(W)-2;++x) {
                if((x+y)%8>2) continue;
                for(const auto& d:{std::array<int,2>{1,0},{-1,0},{0,1},{0,-1}}) {
                    const int lx=x+d[0],ly=y+d[1],fx=lx+d[0],fy=ly+d[1];
                    const bool outside=!of(x,y) && !of(lx,ly) && of(fx,fy),inside=of(x,y) && !of(lx,ly);
                    if(!outside && !inside) continue;
                    const auto a=sharp[size_t(y)*W+x],b=sharp[size_t(ly)*W+lx];
                    uint32_t c=0xff000000u;
                    for(int k=0;k<24;k+=8) c|=uint32_t(.6f*(a>>k&255)+.4f*(b>>k&255)+.5f)<<k;
                    p.after[size_t(y)*W+x]=c;
                }
            }
        }
        return p;
    }
    struct Result {int left{};unsigned foreign{},edge{},lined{},onOther{},line{};float width{};std::vector<uint32_t> image;};
    ComPtr<ID3D11Device> device;
    ComPtr<ID3D11DeviceContext> ctx;
    lab::Eyes eyes;
    good_render::Camera camera{};
    std::vector<Snapshot> draws;
    SurfaceMesh mesh;
    ComPtr<ID3D11ShaderResourceView> curve;
    uint64_t sequence{};
    TargetOutlineTest(ID3D11Device* gpu,ID3D11DeviceContext* c,const Snapshot& base):device(gpu),ctx(c) {
        camera.front[2]=camera.up[1]=1;camera.fov=2*std::atan(game.tanY);camera.aspect=game.tanX/game.tanY;
        const auto clip=ClipSource::perspective(game,1,n,f);
        struct Vertex {float x,y,z,u,v;};
        const auto figure=[&](unsigned slot,const Box& b,float low,float high) {
            auto d=base;
            d.animationSlot=slot;
            std::vector<Vertex> v;
            d.indices.clear();
            const auto quad=[&](std::array<std::array<float,3>,4> at) {
                const auto first=UINT(v.size());
                for(const auto& q:at) v.push_back({q[0],q[1],q[2],1.1f,5.f/6});
                for(UINT i:{0u,1u,2u,2u,1u,3u}) d.indices.push_back(first+i);
            };
            const float l=b.x-b.half,r=b.x+b.half;
            for(float z:{b.front,b.back}) quad({{{l,high,z},{r,high,z},{l,low,z},{r,low,z}}});
            for(float x:{l,r}) quad({{{x,high,b.front},{x,high,b.back},{x,low,b.front},{x,low,b.back}}});
            for(float y:{low,high}) quad({{{l,y,b.front},{r,y,b.front},{l,y,b.back},{r,y,b.back}}});
            assign(d.vb,v.data(),v.size()*sizeof(Vertex));
            d.stride=sizeof(Vertex);
            project(d);
            d.layout.push_back({"BLENDINDICES",0,DXGI_FORMAT_R8G8B8A8_UINT,0});
            d.cb.resize(512);
            const float joint[]={1,0,0,0,0,1,0,0,0,0,1,2};
            std::memcpy(d.cb.data()+19*16,joint,sizeof joint);
            return d;
        };
        auto back=base;
        const Vertex corners[]{{-30,20,wall,1,.5f},{30,20,wall,2,.5f},{-30,-20,wall,1,.5f},{30,-20,wall,2,.5f}};
        back.indices={0,1,2,2,1,3};
        assign(back.vb,corners,sizeof corners);
        project(back);
        draws={figure(2,target,0,target.high),figure(4,target,target.low,0),
               figure(5,other,0,other.high),figure(6,other,other.low,0),back};
        for(unsigned i=0;i<draws.size();++i) mesh.parts.push_back({i,clip});
        const float none[28]{};
        curve=NameCoverTest::Image(gpu,{7,1},DXGI_FORMAT_R32G32B32A32_FLOAT,none,16).view;
        eyes.lit_.init(gpu);
        eyes.anchor_=camera;eyes.mode_=lab::solidSurfaces;eyes.replay_=eyes.overlays_=true;
        eyes.lighting_.displayCurve=curve;
    }
    static void project(Snapshot& d) {
        DirectX::XMFLOAT4X4 m;
        DirectX::XMStoreFloat4x4(&m,DirectX::XMMatrixPerspectiveFovLH(2*std::atan(game.tanY),game.tanX/game.tanY,n,f));
        assign(d.cb,&m,sizeof m);
    }
    void finish() {
        const D3D11_QUERY_DESC d{D3D11_QUERY_EVENT,0};
        ComPtr<ID3D11Query> done;
        expect(SUCCEEDED(device->CreateQuery(&d,&done)),"Outline fence");
        ctx->End(done.Get());ctx->Flush();
        while(ctx->GetData(done.Get(),nullptr,0,0)==S_FALSE) Sleep(1);
    }
    // The steps of Eyes::prepare for one scene.
    void take(const Picture& p) {
        auto feed=std::make_shared<AnimationFeed>();
        feed->scene=unsigned(++sequence);feed->reference=mesh.parts[0].source;
        feed->select(draws,mesh,{});
        auto scene=std::make_unique<NativeStereo>();
        scene->init(device.Get(),draws,mesh,{},true,nullptr,{},nullptr,nullptr,{},nullptr,feed);
        expect(scene->count()==draws.size() && scene->hasPoseDraws(),"The figures carry no labels");
        Sample next;
        auto& i=next.info;
        i.width=W;i.height=H;i.zFar=zFar;i.lens=game;i.camera=camera;i.sequence=sequence;i.generation=1;
        i.capturedMs=GetTickCount64();
        const auto view=[&](DXGI_FORMAT format,const void* data) {
            return NameCoverTest::Image(device.Get(),{W,H},format,data).view;
        };
        next.world=view(DXGI_FORMAT_R8G8B8A8_UNORM,p.after.data());
        next.surfaceColor=view(DXGI_FORMAT_R8G8B8A8_UNORM,p.before.data());
        next.opaqueColor=next.surfaceColor;
        next.depth=view(DXGI_FORMAT_R32_FLOAT,p.depth.data());
        finish();
        eyes.outline_.scene(device.Get(),ctx.Get(),*scene,next,eyes.lighting_.displayCurve.Get());
        expect(eyes.lit_.separate(ctx.Get(),next),"Outline scene was not separated");
        finish();
        eyes.live_=std::move(scene);
        eyes.lighting_=std::move(next);
    }
    Result look(float x,unsigned index,bool typed,float width) {
        Eye e;
        e.position[0]=x;
        e.left=-.6f;e.right=.6f;e.down=-.36f;e.up=.36f;
        D3D11_TEXTURE2D_DESC t{};
        t.Width=ew;t.Height=eh;t.ArraySize=t.MipLevels=t.SampleDesc.Count=1;
        t.Format=typed?DXGI_FORMAT_R8G8B8A8_UNORM_SRGB:DXGI_FORMAT_R8G8B8A8_TYPELESS;
        t.BindFlags=D3D11_BIND_RENDER_TARGET;
        ComPtr<ID3D11Texture2D> out,copy;
        ComPtr<ID3D11RenderTargetView> rt;
        D3D11_RENDER_TARGET_VIEW_DESC rd{};
        rd.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;rd.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
        expect(SUCCEEDED(device->CreateTexture2D(&t,nullptr,&out)) &&
               SUCCEEDED(device->CreateRenderTargetView(out.Get(),&rd,&rt)),"Outline eye");
        lab::hasLighting=true;
        eyes.draw(ctx.Get(),rt.Get(),ew,eh,e,index);
        lab::hasLighting=false;
        t.Usage=D3D11_USAGE_STAGING;t.BindFlags=0;t.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        expect(SUCCEEDED(device->CreateTexture2D(&t,nullptr,&copy)),"Outline readback");
        ctx->CopyResource(copy.Get(),out.Get());
        D3D11_MAPPED_SUBRESOURCE m{};
        expect(SUCCEEDED(ctx->Map(copy.Get(),0,D3D11_MAP_READ,0,&m)),"Read outline eye");
        Result r;
        r.image.resize(size_t(ew)*eh);
        for(UINT y=0;y<eh;++y) std::memcpy(&r.image[size_t(y)*ew],static_cast<const BYTE*>(m.pData)+size_t(y)*m.RowPitch,4*ew);
        ctx->Unmap(copy.Get(),0);
        // The truth of this eye.
        std::vector<int> id(size_t(ew)*eh);
        for(UINT y=0;y<eh;++y) for(UINT px=0;px<ew;++px)
            id[size_t(y)*ew+px]=trace(x,e.left+(e.right-e.left)*(px+.5f)/ew,e.up-(e.up-e.down)*(y+.5f)/eh).box;
        const auto line=[&](int px,int y) {
            // The world is grey and the figures are red. Only the line has more green than blue.
            const auto c=r.image[size_t(y)*ew+px];
            return int(c>>8&255)-int(c>>16&255)>45;
        };
        const float unit=(ew/(e.right-e.left))/(W/(2*game.tanX));
        const int reach=int(std::ceil((width+1.5f)*unit));
        for(int y=12;y<int(eh)-12;++y) for(int px=12;px<int(ew)-12;++px) {
            const int own=id[size_t(y)*ew+px];
            bool nearTarget=false,atEdge=false,found=false;
            for(int b=-reach;b<=reach;++b) for(int a=-reach;a<=reach;++a) {
                const bool hit=id[size_t(y+b)*ew+px+a]==1;
                nearTarget|=hit;
                if(std::abs(a)<2 && std::abs(b)<2) atEdge|=!hit;
                if(!hit) found|=line(px+a,y+b);
            }
            if(own==1 && atEdge) {++r.edge;r.lined+=found;}
            // What is left of the game's line: green on the grey world, away
            // from the figure's own line, or on the red figure.
            if(own==1 ? !atEdge : own==0 && !nearTarget) {
                const auto c=r.image[size_t(y)*ew+px];
                r.left=std::max(r.left,int(c>>8&255)-std::max(own?int(c>>16&255)+22:int(c&255),int(c>>16&255)));
            }
            if(!line(px,y)) continue;
            ++r.line;
            if(own==1 ? !atEdge : !nearTarget) {
                ++r.foreign;
                r.onOther+=px>int(ew)/2+90;
            }
        }
        r.width=r.edge?float(r.line)/r.edge/unit:0;
        return r;
    }
    // What the passes cost a graphics card at full size, with the figure
    // close enough to fill a good part of the eye.
    static void cost(ID3D11Device* device,ID3D11DeviceContext* ctx,const Snapshot& base) {
        constexpr UINT sw=2560,sh=1440,side=3036,rounds=24;
        struct Restore {~Restore(){LiveSwitch::set("flat-outline",true);}} restore;
        LiveSwitch::set("flat-outline",false);
        const Style thin{{.314f,.878f,.314f},.559f,64};
        const auto coarse=picture(thin);
        Picture p{std::vector<uint32_t>(sw*sh),std::vector<uint32_t>(sw*sh),std::vector<float>(sw*sh)};
        for(UINT y=0;y<sh;++y) for(UINT x=0;x<sw;++x) {
            const size_t i=size_t(y)*sw+x,from=size_t(y*H/sh)*W+x*W/sw;
            p.before[i]=coarse.before[from];p.after[i]=coarse.after[from];p.depth[i]=coarse.depth[from];
        }
        TargetOutlineTest t(device,ctx,base);
        t.take(coarse);
        auto& scene=*t.eyes.live_;
        const NameCoverTest::Image after(device,{sw,sh},DXGI_FORMAT_R8G8B8A8_UNORM,p.after.data()),
            before(device,{sw,sh},DXGI_FORMAT_R8G8B8A8_UNORM,p.before.data()),z(device,{sw,sh},DXGI_FORMAT_R32_FLOAT,p.depth.data()),
            out(device,{side,side},DXGI_FORMAT_R8G8B8A8_UNORM_SRGB);
        Eye e;
        e.left=e.down=-1.2f;e.right=e.up=1.2f;e.position[2]=-1.8f;
        scene.drawEye(ctx,out.target.Get(),side,side,e,false,false,nullptr);
        const auto query=[&](D3D11_QUERY kind) {
            const D3D11_QUERY_DESC d{kind,0};
            ComPtr<ID3D11Query> q;
            expect(SUCCEEDED(device->CreateQuery(&d,&q)),"Outline clock");
            return q;
        };
        const auto wait=[&](ID3D11Query* q,void* to,UINT size) {while(ctx->GetData(q,to,size,0)==S_FALSE) Sleep(0);};
        std::vector<double> parts[3];
        for(UINT k=0;k<rounds;++k) {
            Sample next;
            auto& i=next.info;
            i.width=sw;i.height=sh;i.zFar=zFar;i.lens=game;i.camera=t.camera;i.sequence=100+k;i.generation=1;
            next.world=after.view;next.surfaceColor=before.view;next.depth=z.view;
            const auto rate=query(D3D11_QUERY_TIMESTAMP_DISJOINT);
            ComPtr<ID3D11Query> at[4];
            for(auto& q:at) q=query(D3D11_QUERY_TIMESTAMP);
            ctx->Begin(rate.Get());ctx->End(at[0].Get());
            t.eyes.outline_.scene(device,ctx,scene,next,t.curve.Get());
            ctx->End(at[1].Get());
            const bool labelled=t.eyes.outline_.label(device,ctx,scene,i,side,side,e);
            ctx->End(at[2].Get());
            const bool drawn=t.eyes.outline_.draw(device,ctx,out.target.Get(),side,side,e,scene.depthView());
            ctx->End(at[3].Get());ctx->End(rate.Get());ctx->Flush();
            D3D11_QUERY_DATA_TIMESTAMP_DISJOINT hz{};
            wait(rate.Get(),&hz,sizeof hz);
            UINT64 v[4]{};
            for(int j=0;j<4;++j) wait(at[j].Get(),&v[j],sizeof v[j]);
            if(k<8 || hz.Disjoint || !labelled || !drawn) continue;
            for(int j=0;j<3;++j) parts[j].push_back(1000.*double(v[j+1]-v[j])/double(hz.Frequency));
        }
        expect(parts[0].size()>8,"The outline was not drawn at full size");
        const auto middle=[](std::vector<double> v) {std::sort(v.begin(),v.end());return v[v.size()/2];};
        std::printf("Outline cost, medians of %zu: a scene %.3f ms, labels of one eye %.3f ms, line of one eye %.3f ms.\n",
                    parts[0].size(),middle(parts[0]),middle(parts[1]),middle(parts[2]));
    }
    static void save(const std::string& path,const std::vector<uint32_t>& rgb,UINT w,UINT h) {
        std::ofstream file(path,std::ios::binary);
        file<<"P6\n"<<w<<" "<<h<<"\n255\n";
        for(auto c:rgb) file.write(reinterpret_cast<const char*>(&c),3);
        expect(bool(file),"Outline picture not written");
    }
    static void run(ID3D11Device* device,ID3D11DeviceContext* ctx,const Snapshot& base,const std::string& folder={}) {
#if defined(GW2VR_FIXED_SHADERS) && defined(GW2VR_TEST_OUTLINE)
        auto checkCode=[](const char* entry,const char* profile) {
            const auto compiled=TargetOutline::compile(entry,profile);
            const auto stored=baked::outline(entry,profile);
            expect(compiled && stored && compiled->GetBufferSize()==stored->GetBufferSize() &&
                   !std::memcmp(compiled->GetBufferPointer(),stored->GetBufferPointer(),stored->GetBufferSize()),
                   "Baked outline program differs from fresh compilation");
        };
        checkCode("corner","vs_5_0");
        checkCode("draw","ps_5_0");
        for(auto entry:{"peek","measure","choose","copy","spread","clear","find"})
            checkCode(entry,"cs_5_0");
        std::puts("PASS: all nine outline programs match fresh compilation byte for byte.");
#endif
        // Colour and strengths as recorded in the game, and one that covers all.
        const Style pointed{{.314f,.878f,.314f},.559f,64},other_{{.95f,.72f,.10f},1.f,128},plain{{},0,0};
        struct Restore {~Restore(){LiveSwitch::set("flat-outline",true);lab::hasLighting=false;}} restore;
        for(const auto* style:{&pointed,&other_}) {
            const float width=1;
            const auto game=picture(*style);
            float seenWidth=width; // of the game's own line, seen from its camera by the same count
            for(bool old:{true,false}) {
                LiveSwitch::set("flat-outline",old);
                TargetOutlineTest t(device,ctx,base);
                for(int i=0;i<4;++i) t.take(game);
                expect(t.eyes.outline_.active()==!old,old?"The old way looked for an outline":"The outlined figure was not found");
                if(!old) {
                    const auto& l=t.eyes.outline_;
                    const auto& row=l.line[style->mark==128][0];
                    std::printf("Measured line: adds %.2f %.2f %.2f and keeps %.2f; the game added %.2f %.2f %.2f and kept %.2f.\n",
                        row[0],row[1],row[2],row[3],style->rgb[0]*style->strength,style->rgb[1]*style->strength,
                        style->rgb[2]*style->strength,1-style->strength);
                    expect(!l.strict,"The figure's draws do not cover its marks");
                    for(int j=0;j<4;++j)
                        expect(std::abs(row[j]-(j==3?1-style->strength:style->rgb[j]*style->strength))<.05f,
                               "The colour or strength of the line was not measured");
                }
                for(float head:{-.7f,0.f,.7f}) for(unsigned eye:{0u,1u}) {
                    const auto r=t.look(head+(eye?.032f:-.032f),eye,style==&other_,width);
                    if(!folder.empty()) {
                        save(folder+"/game-"+std::to_string(style->mark)+".ppm",game.after,W,H);
                        save(folder+"/"+(old?"old-":"new-")+std::to_string(style->mark)+"-"+std::to_string(int(head*10))+
                             "-"+std::to_string(eye)+".ppm",r.image,ew,eh);
                    }
                    std::printf("Outline %s, %g game pixels, head at %+.1f m, eye %u: %u of %u edge pixels lined, "
                                "%u line pixels off the edge, line width %.1f game pixels, strongest trace %d.\n",
                                old?"as the game saw it":"for each eye",width,head,eye,r.lined,r.edge,r.foreign,r.width,r.left);
                    expect(r.edge>400,"The figure is not in view");
                    if(!old) {
                        expect(r.lined>=.97f*r.edge,"The line does not follow the target as this eye sees it");
                        expect(!r.foreign,"A second line, away from the target's edge");
                        expect(r.left<12,"A trace of the game's line is left");
                        expect(std::abs(r.width-seenWidth)<.6f,"The line has another width than the game's");
                    } else if(head==0) seenWidth=r.width;
                    else
                        expect(r.lined<.9f*r.edge && r.foreign>100,"The old way no longer shows the fault");
                }
            }
        }
        // Nothing marked, and a marked figure no labelled draw belongs to:
        // not one eye pixel changes.
        Style lost=pointed;lost.labelled=false;
        for(const auto* style:std::initializer_list<const Style*>{&plain,&lost}) {
            const auto game=picture(*style);
            std::vector<uint32_t> seen[2];
            for(bool old:{true,false}) {
                LiveSwitch::set("flat-outline",old);
                TargetOutlineTest t(device,ctx,base);
                if(!style->labelled) t.draws[0].animationSlot=t.draws[1].animationSlot=0;
                for(int i=0;i<6;++i) t.take(game);
                const auto& n=t.eyes.outline_.count();
                expect(!t.eyes.outline_.active() && n.looked==(old || style->labelled?0u:1u),"A scene without an outline was measured");
                expect(old || n.peeked>=(style->labelled?6u:1u),"Nobody looked for marks");
                seen[old]=t.look(.7f,0,false,1).image;
            }
            expect(seen[0]==seen[1],"The new way changed an eye it has no line for");
        }
        std::puts("PASS: the target's outline follows its edge in each eye, once, with the measured colour and width.");
    }
};
} // namespace vr
