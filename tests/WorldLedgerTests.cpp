#include "WorldObserver.h"
#include "DeviceDirectory.h"
#include "WorldParity.h"
#include "SurfaceReplay.h"
#include "TestDevice.h"
#include "ReadbackMarker.h"
#include <cstdio>
#include <stdexcept>
#include <string>
using namespace vr::ledger;
static void require(bool v,const char* condition) { if(!v) throw std::runtime_error(condition); }
static void counts() {
    auto table=std::make_unique<Index>();
    auto stats=std::make_unique<Totals>();
    const auto a=table->locate({123,444,7}),b=table->locate({123,444,8});
    require(a && b!=a && b==table->locate({123,444,8}),"key collisions");
    std::ostringstream out;
    for(unsigned i=1;i<=18;++i) {
        Frame f;
        f.serial=i; f.tick=i*16; f.valid=f.running=f.color=f.ended=true;
        f.add(a,i%3==0?Mesh:Between,i%3==0);
        if(i==2 || i==7 || i==8 || i==9 || i==11 || i==13)
            f.add(b,i==9?Surface:i==11?Pulse:Between,i==9);
        if(i==14) f.valid=false;
        if(i==15) f.add(b,Surface,true);
        if(i==17) f.overflow=1;
        stats->accept(f);
        if(i==2) stats->write(out,*table,1000,1); // burst straddling flush
    }
    auto& v=stats->report[b];
    require(v.runs==3 && v.brief==3 && v.blind==2 && v.unstaged==1 && v.rescued==1,
            "flash length or incomplete boundary");
    require(v.routes[Surface]==2 && v.routes[Pulse]==1,"draw route");
    require(stats->window.maxGap==2 && stats->window.incomplete==1 && stats->window.overflow==1,"frame coverage");
    Submission sub{{&table->members[b].counters}};
    sub.issue(0);sub.issue(0);sub.issue(1);sub.issue(4);sub.issue(1);
    auto& counts=table->members[b].counters.counts;
    require(counts[Both]==1 && counts[Right]==1 && counts[Left]==1,"repeat pose counted more than once");
    stats->write(out,*table,1000,2);
    require(out.str().find("\t1\t1\t1\t0\t0\t0\t0\t0\t0\nE\t1000\t2\t2")!=std::string::npos,"missing display window");
    require(!v.frames && !v.runs,"flush did not drain");
    stats->write(out,*table,1000,3);
    require(out.str().find("E\t1000\t3\t0")!=std::string::npos,"duplicate counters on clean flush");
    for(unsigned i=1;i<=Index::limit*2;++i) table->locate({i,0,1});
    require(table->used==Index::limit && !table->locate({999999,0,1}) &&
            b==table->locate({123,444,8}),"family admission at limit");
}
static void parity(ID3D11Device* device,ID3D11DeviceContext* ctx,SpatialRows& stream,
                   Counters& nearOwner,Counters& farOwner) {
    using Microsoft::WRL::ComPtr;
    constexpr UINT w=256,h=144;
    auto texture=[&](DXGI_FORMAT format,UINT value) {
        std::vector<UINT> pixels(w*h,value);
        D3D11_TEXTURE2D_DESC d{};
        d.Width=w;d.Height=h;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=format;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        D3D11_SUBRESOURCE_DATA init{pixels.data(),4*w,0};
        ComPtr<ID3D11Texture2D> tex;
        ComPtr<ID3D11ShaderResourceView> srv;
        require(SUCCEEDED(device->CreateTexture2D(&d,&init,&tex)) &&
                SUCCEEDED(device->CreateShaderResourceView(tex.Get(),nullptr,&srv)),"probe texture");
        return srv;
    };
    auto z=[&](float v) {
        UINT bits;std::memcpy(&bits,&v,4);
        return texture(DXGI_FORMAT_R32_FLOAT,bits);
    };
    auto source=z(.2f),hit=z(.004f),absent=z(0),blocked=z(.008f),surface=z(.98f);
    auto a=texture(DXGI_FORMAT_R8G8B8A8_UNORM,0xff303030);
    auto b=texture(DXGI_FORMAT_R8G8B8A8_UNORM,0xffffffff);
    auto gamma=texture(DXGI_FORMAT_R8G8B8A8_UNORM_SRGB,0xff303030);
    WorldParity audit;
    vr::FrameInfo f;
    f.lens={1,1};f.zFar=100;f.width=w;f.height=h;
    f.sequence=1;f.capturedMs=GetTickCount64();
    vr::Eye eye;
    // Desktop pixels sitting exactly on boundaries must not oscillate
    // between adjacent values as the GPU approximates 1 / referenceWidth.
    auto stripe=texture(DXGI_FORMAT_R8G8B8A8_UNORM,0);
    ComPtr<ID3D11Resource> texels;
    stripe->GetResource(&texels);
    std::vector<UINT> pixels(w*h);
    for(UINT j=0;j<w*h;++j) pixels[j]=0xff000000u|j;
    ctx->UpdateSubresource(texels.Get(),0,nullptr,pixels.data(),4*w,0);
    bool same=false;
    const bool sampled=audit.reference(ctx,f,source.Get(),stripe.Get(),true,
        [&](auto* rt,auto*,const auto&,UINT rw,UINT rh,auto*){
            D3D11_TEXTURE2D_DESC d{};
            d.Width=rw;d.Height=rh;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
            d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
            d.Usage=D3D11_USAGE_STAGING;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            ComPtr<ID3D11Texture2D> read;
            if(FAILED(device->CreateTexture2D(&d,nullptr,&read))) return;
            ComPtr<ID3D11Resource> scene;rt->GetResource(&scene);
            ctx->CopyResource(read.Get(),scene.Get());
            D3D11_MAPPED_SUBRESOURCE m{};
            if(FAILED(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&m))) return;
            same=true;
            for(UINT y=0;y<rh;++y) {
                const auto* row=reinterpret_cast<const UINT*>(static_cast<const BYTE*>(m.pData)+size_t(m.RowPitch)*y);
                for(UINT x=0;x<rw;++x)
                    if(row[x]!=pixels[((2*y+1)*h/(2*rh))*w+(2*x+1)*w/(2*rw)]) same=false;
            }
            ctx->Unmap(read.Get(),0);
        });
    require(sampled && same,"Reference did not read the exact desktop texel centres");
    audit.select(ctx,stream,f,25);
    auto measured=[&](View view,ID3D11ShaderResourceView* plane) {
        audit.submit(ctx,stream,25,view,f,eye,w,h,source.Get(),a.Get(),plane,
            view==View::Surface?b.Get():gamma.Get(),surface.Get());
    };
    measured(View::Surface,surface.Get());
    measured(View::Desktop,hit.Get());
    measured(View::NativeLeft,absent.Get());
    measured(View::NativeRight,blocked.Get());
    measured(View::FinalLeft,hit.Get());
    measured(View::FinalLeft,absent.Get()); // repeated display must not count
    eye.position[0]=2.f;
    measured(View::FinalRight,hit.Get());
    // Two depth-overlapping transparent triangles. The nearer one has
    // a position program and no linked material. Use tag 1024 to exercise
    // the final offset of the fourth constants page.
    vr::SurfaceReplay replay;
    std::vector<vr::Snapshot> draws(1024);
    constexpr char vs[]="float4 main(float3 p:POSITION):SV_Position{return float4(p,1);}";
    ComPtr<ID3DBlob> code;
    require(SUCCEEDED(D3DCompile(vs,sizeof(vs)-1,nullptr,nullptr,nullptr,"main","vs_5_0",0,0,&code,nullptr)),"probe vertex");
    auto program=std::make_shared<vr::Program>();
    auto bytes=static_cast<uint8_t*>(code->GetBufferPointer());
    program->code.assign(bytes,bytes+code->GetBufferSize());
    auto triangle=[&](unsigned i,float distance,Counters* counters){
        auto& s=draws[i];
        s.vs=program;s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0}};
        s.stride=12;s.indices={0,1,2};s.surfaceOnly=true;s.witness={counters};
        const float t[]={-1,-1,distance,-1,3,distance,3,-1,distance};
        s.vb.resize(sizeof(t));std::memcpy(s.vb.data(),t,sizeof(t));s.cb.resize(16);
    };
    triangle(0,.99f,&farOwner);
    triangle(1023,.98f,&nearOwner);
    std::vector<uint8_t> native(1024);native[0]=1;
    auto* labels=audit.trace(device,ctx,f,25,draws);
    require(labels!=nullptr,"surface tags not armed");
    vr::SurfacePages pages;
    require(pages.build(device,draws,true,true) && pages.constantCount==1 &&
            pages.rows.back().indices==3 && pages.rows.back().vertices>0,"shared source page");
    auto* result=replay.render(device,ctx,w,h,draws,nullptr,nullptr,native,labels,&pages);
    require(result && replay.nativeDepth() && replay.submitted==2,"labelled coverage split");
    audit.depthTags(result,1,-.08f);
    for(unsigned i=0;i<3;++i) {
        const auto now=25+2100*i;
        if(i) {++f.sequence; audit.select(ctx,stream,f,now);}
        audit.composite(ctx,stream,now,f,source.Get(),a.Get(),i==1?a.Get():b.Get(),true,
            [&](auto* out,auto*,const auto&,UINT rw,UINT rh,auto* scratch){
                ComPtr<ID3D11Resource> originalResource,targetResource,copyResource;
                a->GetResource(&originalResource);
                out->GetResource(&targetResource);
                if(scratch) scratch->GetResource(&copyResource);
                ComPtr<ID3D11Texture2D> copy;
                require(copyResource && copyResource!=originalResource && copyResource!=targetResource &&
                        SUCCEEDED(copyResource.As(&copy)),"Diagnostic copy aliases the input or the output");
                D3D11_TEXTURE2D_DESC desc{};copy->GetDesc(&desc);
                require(desc.Width==rw && desc.Height==rh && desc.Format==DXGI_FORMAT_R8G8B8A8_UNORM,
                        "Diagnostic background cannot receive the reference image");
                if(i==2) {
                    const float white[]={1,1,1,1};
                    ctx->ClearRenderTargetView(out,white);
                }
            });
    }
    vr::test::ReadbackMarker done(device);
    const auto collect=[&] {
        done.wait(ctx);
        audit.collect(ctx,stream);
    };
    collect();
    constexpr auto grid=128u*72u;
    const auto& val=nearOwner.counts;
    require(!farOwner.counts[Tagged] && val[Tagged]==grid && val[Changed]==grid &&
            val[Missing]==grid && val[Severe]==grid && !val[TooBright] &&
            val[CentralError]==grid/4,"native draw hid the missing foreground family or repeated its samples");
    // Two earlier views of the same wall 90 degrees to the right. The
    // second source is 2 m closer. The game is now looking straight ahead.
    // Verify a missing wall, a nearer obstruction, a match, incompatible
    // evidence, and invalidation on a new map without changing the eye.
    auto tile=[&](uint16_t last,bool normal=false) {
        std::array<uint16_t,4> value{0,0,uint16_t(normal?0xbc00:0),last};
        std::vector<std::array<uint16_t,4>> data(grid,value);
        D3D11_TEXTURE2D_DESC desc{};
        desc.Width=128;desc.Height=72;
        desc.Format=DXGI_FORMAT_R16G16B16A16_FLOAT;
        desc.BindFlags=D3D11_BIND_SHADER_RESOURCE;
        desc.MipLevels=desc.ArraySize=desc.SampleDesc.Count=1;
        D3D11_SUBRESOURCE_DATA init{data.data(),128*8,0};
        ComPtr<ID3D11Texture2D> object;
        ComPtr<ID3D11ShaderResourceView> view;
        require(SUCCEEDED(device->CreateTexture2D(&desc,&init,&object)) &&
                SUCCEEDED(device->CreateShaderResourceView(object.Get(),nullptr,&view)),"history tile");
        return view;
    };
    auto wall=tile(0x4d00),nearer=tile(0x4c80),other=tile(0x4a00),norm=tile(0x3800,true);
    vr::LightArchive history;
    f.capturedMs=100; f.sequence=10; f.generation=1;
    f.camera={};f.camera.up[1]=f.camera.front[0]=1;
    history.record(device,ctx,f,128,72,wall.Get(),norm.Get());
    ++f.sequence;f.capturedMs+=150;f.camera.position[0]=2;
    history.record(device,ctx,f,128,72,nearer.Get(),norm.Get());
    auto original=f;
    f.camera={}; f.camera.up[1]=f.camera.front[2]=1;
    eye={};eye.orientation[1]=-.70710678f;eye.orientation[3]=.70710678f;
    for(unsigned i=0;i<5;++i) {
        const auto now=6000+600*i;
        if(i==3) {
            history.invalidate(); original.camera.position[0]=0;original.sequence=12;
            history.record(device,ctx,original,128,72,wall.Get(),norm.Get());
            original.capturedMs+=180;original.camera.position[0]=2; ++original.sequence;
            history.record(device,ctx,original,128,72,other.Get(),norm.Get());
        }
        if(i==4) ++f.generation;
        f.sequence=20+i; f.capturedMs=800+i*400;
        audit.select(ctx,stream,f,now);
        auto depth=i==1?blocked:i==2?hit:absent;
        audit.submit(ctx,stream,now,View::FinalLeft,f,eye,w,h,source.Get(),a.Get(),depth.Get(),
                     gamma.Get(),nullptr,nullptr,&history);
    }
    collect();
    // A second fixture keeps the wall inside the desktop camera. A near
    // shape hides part of the wall from GW2. Both eyes can see around it.
    // Control for a legitimate occluder, a wrong surface, an uncertain
    // boundary, no parallax and a map change.
    history.invalidate();
    f.sequence=26;f.capturedMs=4000;
    // Tilt the whole fixture by 30 degrees. The actual relative pitch is
    // zero, which must stay distinct from the source camera elevation.
    f.camera.front[1]=.5f;f.camera.front[2]=.8660254f;
    f.camera.up[1]=.8660254f;f.camera.up[2]=-.5f;
    history.record(device,ctx,f,128,72,wall.Get(),norm.Get());
    // Use independent timestamps. An exactly two metre translation in
    // the tilted basis can round below the spatial keyframe threshold.
    f.camera.position[1]=1;f.camera.position[2]=1.7320508f;f.sequence++;f.capturedMs+=700;
    history.record(device,ctx,f,128,72,nearer.Get(),norm.Get());
    f.camera.position[1]=f.camera.position[2]=0;
    auto farther=z(.002f),mask=z(.2f),edge=z(.2f),distant=z(.1f);
    std::vector<float> cut(w*h,.2f);
    for(unsigned y=0;y<h;++y) for(unsigned x=0;x<w;++x)
        if((x>90 && x<166 && y>45 && y<124) || (x>113 && x<143 && y>23 && y<=45))
            cut[y*w+x]=.02f;
    mask->GetResource(&texels);
    ctx->UpdateSubresource(texels.Get(),0,nullptr,cut.data(),w*sizeof(float),0);
    for(unsigned i=0;i<cut.size();++i) cut[i]=i%2?.2f:.02f;
    edge->GetResource(&texels);
    ctx->UpdateSubresource(texels.Get(),0,nullptr,cut.data(),w*sizeof(float),0);
    for(unsigned i=0;i<9;++i) {
        // The fixture emits both eyes without real-time frame boundaries.
        // Drain before the twelve-slot asynchronous queue fills.
        if(i==5) collect();
        const auto now=9000+i*600;
        if(i==8) ++f.generation;
        f.sequence=30+i;f.capturedMs=5000+i*150;
        vr::LightArchive::Transform views[4]{};
        ID3D11ShaderResourceView* resources[2]{};
        require(history.views(f,views,resources)==(i<8?2u:0u),"tilted wall history incomplete");
        audit.select(ctx,stream,f,now);
        auto flat=i==4?source:i==5?edge:i==7?distant:mask;
        auto depth=i==1?blocked:i==2?hit:i==3?farther:absent;
        for(int side:{-1,1}) {
            eye={};
            eye.position[0]=i==6?0:2.f+side*.031f;
            audit.submit(ctx,stream,now,side<0?View::FinalLeft:View::FinalRight,f,eye,w,h,
                         flat.Get(),a.Get(),depth.Get(),gamma.Get(),nullptr,nullptr,&history);
        }
    }
    collect();
}
static void checkSamples(const std::string& text) {
    std::istringstream rows(text);
    unsigned total=0;
    for(std::string line;std::getline(rows,line);) if(line.rfind("S\t",0)==0) {
        ++total;
        std::istringstream row(line.substr(2));
        unsigned id{},stage{},other{};
        row>>other>>id>>other>>other>>other>>other>>stage;
        unsigned b[16]{};
        for(auto& n:b) row>>n;
        constexpr auto grid=128*72;
        require(row && b[0]==grid,"GPU sample count");
        if(stage==0) require(b[3]==grid && b[8]==0,"native transparency mislabeled");
        if(stage==1) require(b[8]==grid,"original camera comparison");
        if(stage==2) require(b[7]==grid && b[6]==grid,"missed empty view");
        if(stage==3) require(b[5]==grid && b[6]==0,"closer occluder counted missing");
        if(stage==4 && id==1) require(b[8]==grid && b[12]==0 && b[11]<grid,"sRGB error");
        if(stage==4 && id>=20 && id<30) require(b[3]>=grid*.98,"source outside eye incorrectly scored");
        if(stage==7 && id==1) require(b[1]==grid && b[2]==grid && b[13]==grid,"frontal eye field");
        if(stage==7 && id==20) require(!b[1] && !b[2] && b[6]==grid && b[9]==grid/4,"empty off-axis field");
        if(stage==9 && id==20) require(b[4]>grid*.90 && b[4]==b[8] && b[8]==b[9] &&
            b[11]>grid*.20,"lost side wall not identified");
        if(stage==9 && id==21) require(b[5]>grid*.90 && !b[8],"closer occluder flagged as hole");
        if(stage==9 && id==22) require(b[7]>grid*.90 && !b[8],"real side wall flagged as hole");
        if(stage==9 && id==23) require(b[1]==grid && !b[4],"inconsistent historical depths treated as stable");
        if(stage==9 && id==24) require(!b[1],"earlier map used for side wall test");
        if(stage==5 && id==1) require(b[8]>grid*.9 && b[3]>0 && b[6]==0,"failed camera translation");
        if(stage==11 || stage==12) {
            require(b[5]==b[6]+b[7]+b[8] && b[9]<=b[8] && b[12]<=b[11] &&
                    b[14]<=b[13],"invalid hidden coverage counts");
            if(id>=30) require(b[15]==121,"lost upward camera elevation");
            if(id==30 || id==37)
                std::printf("Hidden %u eye %u confirmed %u missing %u empty %u close %u\n",
                            id,stage-11,b[5],b[8],b[9],b[13]);
            if(id==30) require(b[5]>grid/10 && b[5]<grid/4 && b[5]==b[9] && b[12]>0 &&
                               b[14]==b[5],"missing surface behind foreground silhouette");
            if(id==31) require(b[6]>grid/10 && !b[8],"real eye blocker counted as missing surface");
            if(id==32) require(b[7]>grid/10 && !b[8],"existing eye surface counted as missing");
            if(id==33) require(b[8]>grid/10 && !b[9] && b[14]==b[8],"farther surface counted as sky");
            if(id>=34 && id<=36) require(!b[3],"clear, unstable or coincident foreground counted");
            if(id==37) require(b[9]>grid*.8 && !b[13],"distant occluder counted as nearby");
            if(id==38) require(!b[1],"witness leaked across map change");
        }
        if(stage==6 && id==1) require(b[4]==grid && b[7]==grid,"missing bright transparency not detected");
        if(stage==6 && id==2) require(!b[1] && !b[2] && !b[6],"reference clear did not reproduce incident color");
        if(stage==6 && id==3) require(b[3]==grid && !b[6],"correct transparency classified as missing");
    }
    require(total==35+9*2*4,"missing or duplicate parity samples");
}
// An idle flush can occur after any frame if this fixture is descheduled.
// Never assume the writer split the 240 frames into exactly 60 and 180.
static bool allGameFrames(const std::string& text) {
    std::istringstream lines(text);
    uint64_t session{},part{},frames{},armed{},calls{},rows{};
    bool open=false;
    for(std::string line;std::getline(lines,line);) {
        std::istringstream fields(line);
        char kind{};
        if(!(fields>>kind)) continue;
        if(kind=='W') {
            uint64_t version{},id{},n{},first{},last{},count{},stereo{},captures{},gap{},desktop{},incomplete{},
                     noMarker{},noEnd{},dropped{},overflow{},observed{},rejected{},draws{},pulsed{};
            if(open || !(fields>>version>>id>>n>>first>>last>>count>>stereo>>captures>>gap>>desktop>>
                        incomplete>>noMarker>>noEnd>>dropped>>overflow>>observed>>rejected>>draws>>pulsed) ||
               version!=1 || (session && session!=id) || n!=part+1 || count!=stereo ||
               desktop || incomplete || noMarker || noEnd || dropped || overflow || rejected ||
               draws!=count*1000 || observed!=draws) return false;
            session=id;part=n;frames+=count;armed+=captures;calls+=draws;open=true;rows=0;
        } else if(kind=='E') {
            uint64_t id{},n{},length{};
            if(!open || !(fields>>id>>n>>length) || id!=session || n!=part || length!=rows) return false;
            open=false;
        } else if(open) ++rows;
    }
    return !open && frames==240 && armed==80 && calls==240000;
}
// A slow GPU can deliver S rows after the desktop catalog in the same
// write. The emitter and its closing observation can also straddle a
// flush. Count the one C key across complete, correctly sized windows.
static bool desktopBurst(const std::string& text) {
    std::istringstream lines(text);
    uint64_t session=0,part=0,rows=0;
    unsigned sums[6]{};
    bool open=false;
    std::string key;
    for(std::string line;std::getline(lines,line);) {
        std::istringstream fields(line);
        char kind{};
        if(!(fields>>kind))continue;
        if(kind=='W') {
            uint64_t version{},id{},n{};
            if(open || !(fields>>version>>id>>n) || version!=1 || (part && id!=session) || n!=part+1)return false;
            open=true;session=id;part=n;rows=0;
        } else if(kind=='E') {
            uint64_t id{},n{},length{};
            if(!open || !(fields>>id>>n>>length) || id!=session || n!=part || length!=rows)return false;
            open=false;
        } else {
            if(!open)return false;
            ++rows;
            if(kind!='C')continue;
            std::string vertex,pixel,flags,extra;
            if(!(fields>>vertex>>pixel>>flags))return false;
            const auto here=vertex+'\t'+pixel+'\t'+flags;
            if(!key.empty() && key!=here)return false;
            key=here;
            for(auto& sum:sums) {
                unsigned value{};
                if(!(fields>>value) || value>1 || (sum+=value)>1)return false;
            }
            if(fields>>extra)return false;
        }
    }
    if(open)return false;
    for(auto sum:sums)if(sum!=1)return false;
    return true;
}
static void burstFormats() {
    const std::string first="W\t1\t9\t1\n",next="W\t1\t9\t2\n",key="C\t0\tabc\t17\t";
    const std::string complete=key+"1\t1\t1\t1\t1\t1\n";
    require(desktopBurst(first+complete+"E\t9\t1\t1\n"),"desktop row alone");
    require(desktopBurst(first+complete+"S\t1\nE\t9\t1\t2\n"),"late spatial data after desktop row");
    require(desktopBurst(first+key+"1\t1\t1\t0\t0\t0\nE\t9\t1\t1\n"+
                         next+key+"0\t0\t0\t1\t1\t1\nE\t9\t2\t1\n"),"desktop burst across flush");
    require(!desktopBurst(first+complete+complete+"E\t9\t1\t2\n") &&
            !desktopBurst(first+complete+"E\t9\t1\t2\n") &&
            !desktopBurst(first+complete) &&
            !desktopBurst(first+key+"0\t1\t1\t1\t1\t1\nS\t1\t1\t1\t1\t1\t1\nE\t9\t1\t2\n"),
            "duplicate, miscounted, incomplete or wrong desktop data accepted");
}
// Real D3D child identities and private data, without compiling thousands
// of shaders. Deliberately reuse the same key for *unequal* programs.
static void longSession(ID3D11Device* device,ID3DBlob* shader) {
    using Object=Microsoft::WRL::ComPtr<ID3D11Buffer>;
    using Code=std::vector<uint8_t>;
    using Directory=vr::DeviceDirectory<ID3D11Buffer,Code,8>;
    Directory loaded;
    Programs log;
    constexpr unsigned unique=8903,total=3*unique;
    std::vector<Object> objects(total);
    D3D11_BUFFER_DESC desc{};
    desc.ByteWidth=16;desc.BindFlags=D3D11_BIND_CONSTANT_BUFFER;
    auto source=[](unsigned i) {
        Code bytes(24);
        const auto id=i%unique;
        std::memcpy(bytes.data()+16,&id,sizeof id);
        return bytes;
    };
    for(unsigned i=0;i<total;++i) {
        require(SUCCEEDED(device->CreateBuffer(&desc,nullptr,&objects[i])),"distinct D3D handles");
        auto* object=objects[i].Get();
        auto bytes=source(i);
        const uint64_t key=(i%unique)/2;
        const bool shared=loaded.reuse(object,key,[&](const auto& v) {
            return Directory::same(v,bytes.data(),bytes.size());
        });
        require(shared==(i>=unique),"content equality, not the key, determines reuse");
        if(!shared)loaded.add(object,key,std::move(bytes));
        log.learn(object,shader->GetBufferPointer(),shader->GetBufferSize(),true);
    }
    require(loaded.size()==unique && loaded.aliases()==total-unique && !loaded.misses(),
            "D3D handles spent unique content capacity");
    const auto hash=log.find(objects.front().Get());
    require(hash!=0,"lost first journal identity");
    for(unsigned i=total;i-->0;) {
        auto* object=objects[i].Get();
        auto* found=loaded.find(object);
        require(found && *found==source(i),"revisiting prior area lost a program");
        require(log.find(object)==hash,"journal stopped learning later D3D objects");
    }
    std::ostringstream records;
    require(log.write(records)==1 && log.write(records)==0,"journal re-described identical code");
    loaded.clear();
    loaded.add(objects.front().Get(),0,source(7));
    for(unsigned i=1;i<32;++i)loaded.add(objects[i].Get(),i,source(i));
    require(!loaded.find(objects.back().Get()),"old directory index reused by a new renderer");
    require(*loaded.find(objects.front().Get())==source(7),"old GPU tag overrode new identity");
    std::puts("PASS: 26709 D3D objects, 8903 programs, collisions, cold revisits and fresh renderer.");
}
static void worker(const fs::path& dir) {
    using Microsoft::WRL::ComPtr;
    ComPtr<ID3D11Device> dev;
    ComPtr<ID3D11DeviceContext> ctx;
    require(SUCCEEDED(D3D11CreateDevice(nullptr,D3D_DRIVER_TYPE_WARP,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,
        nullptr,0,D3D11_SDK_VERSION,&dev,nullptr,&ctx)),"software device");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=d.Height=32; d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_B8G8R8A8_UNORM; d.BindFlags=D3D11_BIND_RENDER_TARGET;
    ComPtr<ID3D11Texture2D> target;
    ComPtr<ID3D11RenderTargetView> rt;
    require(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&target)) &&
        SUCCEEDED(dev->CreateRenderTargetView(target.Get(),nullptr,&rt)),"world RT");
    ctx->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
    D3D11_VIEWPORT vp{0,0,32,32,0,1};
    ctx->RSSetViewports(1,&vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    auto journal=std::make_unique<Observer>(dir,true);
    d.Format=DXGI_FORMAT_D32_FLOAT; d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> z;
    ComPtr<ID3D11DepthStencilView> dsv;
    require(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&z)) &&
        SUCCEEDED(dev->CreateDepthStencilView(z.Get(),nullptr,&dsv)),"world depth");
    ctx->OMSetRenderTargets(1,rt.GetAddressOf(),dsv.Get());
    const char code[]=R"(
        Texture2D<float4> screen:register(t14);
        Texture2D<float> readZ:register(t12);
        SamplerState state0:register(s3);
        cbuffer map0:register(b0){float2 pixel;}
        float4 main(float4 position:SV_Position):SV_Target {
            float2 uv=position.xy*pixel;
            clip(readZ.Load(int3(position.xy,0))-.2);
            return screen.Sample(state0,uv);
        })";
    ComPtr<ID3DBlob> compiled;
    ComPtr<ID3D11PixelShader> ps;
    require(SUCCEEDED(D3DCompile(code,sizeof code-1,nullptr,nullptr,nullptr,"main","ps_5_0",0,0,&compiled,nullptr)) &&
        SUCCEEDED(dev->CreatePixelShader(compiled->GetBufferPointer(),compiled->GetBufferSize(),nullptr,&ps)),"fixture PS");
    ComPtr<ID3DBlob> stripped;
    require(SUCCEEDED(D3DStripShader(compiled->GetBufferPointer(),compiled->GetBufferSize(),
        D3DCOMPILER_STRIP_REFLECTION_DATA,&stripped)),"strip reflection");
    for(auto blob:{compiled.Get(),stripped.Get()}) {
        ProgramTraits desc;
        desc.read(blob->GetBufferPointer(),blob->GetBufferSize(),true);
        require(desc.resources==20480 && desc.loads==4096 && desc.samples==16384 &&
                desc.samplers==8 && desc.constants==1,"screen resource inventory");
        require((desc.flags&ProgramTraits::Discard) && (desc.flags&ProgramTraits::Position)
            && desc.scales==1 && desc.positionMask==3,"screen input semantics");
    }
    longSession(dev.Get(),compiled.Get());
    journal->program(ps.Get(),compiled->GetBufferPointer(),compiled->GetBufferSize());
    journal->program(ps.Get(),compiled->GetBufferPointer(),compiled->GetBufferSize());
    ctx->PSSetShader(ps.Get(),nullptr,0);
    good_render::Moment m{};
    m.context=ctx.Get();m.width=m.height=32;m.moment=good_render::MOMENT_WORLD_FINISHED;
    journal->moment(m,true,true);
    require(!journal->watching(ctx.Get()),"HUD leaked");
    Counters *nearOwner=nullptr,*farOwner=nullptr;
    const auto start=std::chrono::steady_clock::now();
    for(unsigned i=0;i<240;++i) {
        // All 240 frames can arrive in a single scheduler quantum. Only
        // the fixture waits for the writer. Game draws never block on I/O.
        const auto deadline=GetTickCount64()+4000;
        while(journal->backlog()>32 && GetTickCount64()<deadline && !journal->stopped()) Sleep(1);
        require(journal->backlog()<=32,"test writer did not drain");
        journal->post(true);
        require(journal->watching(ctx.Get()),"missed refresh");
        journal->marker();
        for(unsigned j=0;j<1000;++j) {
            bool extra=j==100 && i%60==1;
            auto id=journal->classify(ctx.Get(),!extra,false,i%3==0);
            require(id && current.counters,"missing family");
            if(extra) nearOwner=current.counters;
            else farOwner=current.counters;
            if(i%3==0) {
                mark(Mesh); current.add(Resolved);current.add(Material);current.add(Prepared);
                Submission sub{current};sub.issue(0);sub.issue(1);
            }
            journal->record(id,i%3==0);
            require(!current.counters,"residual identity");
        }
        m.moment=good_render::MOMENT_SURFACE_END;
        journal->moment(m,true,true);
        m.moment=good_render::MOMENT_WORLD_FINISHED;
        journal->moment(m,true,true);
    }
    double ms=std::chrono::duration<double,std::milli>(std::chrono::steady_clock::now()-start).count();
    require(nearOwner && farOwner && nearOwner!=farOwner,"fixture needs two draw families");
    const auto file=dir/"world-v1-0.tsv";
    auto awaitJournal=[&](auto ready) {
        const auto deadline=GetTickCount64()+4000;
        do {
            std::ifstream in(file);
            std::string contents((std::istreambuf_iterator<char>(in)),{});
            if(ready(contents)) return true;
            Sleep(10);
        } while(GetTickCount64()<deadline && !journal->stopped());
        return false;
    };
    require(awaitJournal(allGameFrames),"final game interval lost while idle");
    // Simulate results that become available only after leaving the map.
    parity(dev.Get(),ctx.Get(),journal->spatial,*nearOwner,*farOwner);
    require(awaitJournal([](const std::string& s){
        return s.find("\t9216\t9216\t9216\t9216\t0\t2304\n")!=std::string::npos;
    }),"lost idle GPU attribution");
    // Restore the desktop pipeline after the isolated depth fixture.
    ctx->OMSetRenderTargets(1,rt.GetAddressOf(),dsv.Get());
    ctx->RSSetViewports(1,&vp);
    ctx->IASetPrimitiveTopology(D3D11_PRIMITIVE_TOPOLOGY_TRIANGLELIST);
    ctx->PSSetShader(ps.Get(),nullptr,0);
    // No stereo capture or worker. One closed, one-frame direct emitter.
    journal->moment(m,true,false);
    for(unsigned i=0;i<4;++i) {
        journal->post(false,true);
        require(journal->desktopThread() && journal->watching(ctx.Get()),"desktop not armed");
        std::atomic<bool> wrong{};
        std::thread foreign([&]{wrong=journal->desktopThread();});foreign.join();
        require(!wrong,"cross-thread desktop ownership");
        journal->marker();
        if(i==1) {
            auto id=journal->classify(ctx.Get(),false,false,false);
            require(id && current.counters,"desktop key");
            journal->record(id,false);
        }
        m.moment=good_render::MOMENT_SURFACE_END;
        journal->moment(m,true,false);
        m.moment=good_render::MOMENT_WORLD_FINISHED;
        journal->moment(m,true,false);
        require(!journal->desktopThread(),"desktop into HUD");
    }
    journal->post(false,false);
    require(!journal->watching(ctx.Get()),"desktop after disable");
    journal->stop();
    require(!journal->stopped(),"worker journal write");
    std::ifstream in(dir/"world-v1-0.tsv");
    std::string log((std::istreambuf_iterator<char>(in)),{});
    require(log.find("W\t1\t")!=std::string::npos && log.find("\nE\t")!=std::string::npos,"journal frame");
    require(log.find("\nA\t")!=std::string::npos && log.find("\nA\t")==log.rfind("\nA\t") &&
            log.find("\t20480\t0\t16384\t4096\t3\t1\n")!=std::string::npos,"lost or repeated interface");
    require(desktopBurst(log),"desktop-only burst");
    checkSamples(log);
    std::printf("240000 WARP binding observations %.3f ms per thousand including counters\n",ms/240.);
}
int main(int argc,char** argv) try {
    counts();
    burstFormats();
    if(argc==3 && !std::strcmp(argv[1],"--check-burst")) {
        std::ifstream in(argv[2]);
        require(in && desktopBurst(std::string(std::istreambuf_iterator<char>(in),{})),"saved desktop burst");
        return 0;
    }
    if(argc==2 && !std::strcmp(argv[1],"--hardware")) {
        Microsoft::WRL::ComPtr<ID3D11Device> gpu;
        Microsoft::WRL::ComPtr<ID3D11DeviceContext> ctx;
        if(!vr::test::create(false,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&gpu,&ctx) ||
           !vr::test::hardware(gpu.Get())) return 77;
        SpatialRows stream;
        Counters nearOwner{},farOwner{};
        parity(gpu.Get(),ctx.Get(),stream,nearOwner,farOwner);
        std::ostringstream out;
        stream.write(out);
        checkSamples(out.str());
        return 0;
    }
    auto dir=argc>1 ? fs::path(argv[1]) :
        fs::temp_directory_path()/("gw2vr-world-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    require(fs::create_directory(dir),"test directory already exists");
    worker(dir);
    if(argc==1) {
        fs::remove(dir/"world-v1-0.tsv");
        fs::remove(dir);
    }
    std::puts("World draw measurements passed.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"%s\n",e.what());
    return 1;
}
