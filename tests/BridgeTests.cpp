// Real two-device D3D11 transfer on this PC. The XR protocol peer is simulated.
#include "Session.h"
#include "TestDevice.h"
#include "HudHandoff.h"
#include "PointerDepth.h"
#include "ReadbackMarker.h"
#include "PointerPress.h"
#include "PointerRig.h"
#include "PresentBudget.h"
#include "FakeXR.h"
#include "good_render.h"
#include <chrono>
#include <cstdio>
#include <fstream>
#include <future>
#include <limits>
#include <stdexcept>
#include <thread>
#include <vector>

namespace vr {
struct BridgeReaderTest {
    static std::mutex& gate(Bridge& b) noexcept {return b.lock_;}
};
}
using namespace vr;

namespace {
void expect(bool value, const char* message) {
    if (!value) throw std::runtime_error(message);
}
template<class Predicate> void waitFor(Predicate done, const char* message) {
    auto limit = std::chrono::steady_clock::now() + std::chrono::seconds(3);
    while (!done()) {
        if (std::chrono::steady_clock::now() > limit) throw std::runtime_error(message);
        Sleep(2);
    }
}
struct Device {
    ComPtr<ID3D11Device> gpu;
    ComPtr<ID3D11DeviceContext> ctx;
    bool create(bool warp) {
        return vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&gpu,&ctx);
    }
    ComPtr<ID3D11Texture2D> texture(UINT w, UINT h, DXGI_FORMAT fmt, unsigned pixel) {
        ComPtr<ID3D11Texture2D> tex;
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w; d.Height = h; d.Format = fmt;
        d.ArraySize = d.MipLevels = d.SampleDesc.Count = 1;
        d.BindFlags = D3D11_BIND_RENDER_TARGET | D3D11_BIND_SHADER_RESOURCE;
        std::vector<unsigned> pixels(w * h, pixel);
        D3D11_SUBRESOURCE_DATA initial{pixels.data(), w * 4, 0};
        check(gpu->CreateTexture2D(&d, &initial, &tex), "Make test texture");
        return tex;
    }
    unsigned read(ID3D11ShaderResourceView* v,UINT x=0,UINT y=0) {
        ComPtr<ID3D11Resource> res;
        ComPtr<ID3D11Texture2D> src, staging;
        v->GetResource(&res);
        check(res.As(&src), "Get test result");
        D3D11_TEXTURE2D_DESC d{};
        src->GetDesc(&d);
        d.BindFlags = 0; d.Usage = D3D11_USAGE_STAGING; d.CPUAccessFlags = D3D11_CPU_ACCESS_READ;
        check(gpu->CreateTexture2D(&d, nullptr, &staging), "Stage test image");
        ctx->CopyResource(staging.Get(), src.Get());
        D3D11_MAPPED_SUBRESOURCE mapped{};
        check(ctx->Map(staging.Get(), 0, D3D11_MAP_READ, 0, &mapped), "Read test image");
        expect(x<d.Width && y<d.Height,"Test sample past end of texture");
        unsigned pixel = static_cast<const unsigned*>(mapped.pData)[y*(mapped.RowPitch/4)+x];
        ctx->Unmap(staging.Get(), 0);
        return pixel;
    }
};

// Native gameplay with its own pre-HUD source. Deliberately use a
// differently sized client, and a unique depth outside a centred crop.
void trueDepthTransfer(Device& game,Device& other) {
    Bridge bridge;
    Bridge::Reader reader;
    constexpr unsigned whole=0xFF345678,scene=0xFF123456,ink=0xAA223344;
    auto back=game.texture(640,400,DXGI_FORMAT_R8G8B8A8_UNORM,whole);
    auto world=game.texture(320,180,DXGI_FORMAT_B8G8R8A8_UNORM,scene);
    auto depth=game.texture(320,180,DXGI_FORMAT_R32_FLOAT,0x3F000000);
    auto hud=game.texture(640,400,DXGI_FORMAT_R8G8B8A8_UNORM,ink);
    ComPtr<ID3D11RenderTargetView> rt;
    ComPtr<ID3D11ShaderResourceView> z;
    check(game.gpu->CreateRenderTargetView(world.Get(),nullptr,&rt),"True Depth source");
    check(game.gpu->CreateShaderResourceView(depth.Get(),nullptr,&z),"True Depth grid");
    game.ctx->OMSetRenderTargets(1,rt.GetAddressOf(),nullptr);
    good_render::Camera camera{};
    camera.front[2]=camera.up[1]=1;camera.fov=1.1f;camera.aspect=16.f/9.f;
    good_render::Moment m{};
    m.moment=good_render::MOMENT_WORLD_FINISHED;m.camera=&camera;m.context=game.ctx.Get();
    m.linear_depth=z.Get();m.z_far=500;m.width=320;m.height=180;
    ViewMotion motion{};motion.nativePair=motion.trueDepth=true;
    float feet[3]{0,-2,14};
    motion.feet=feet;
    motion.grid.width=640;motion.grid.height=400;motion.grid.x=.6f;motion.grid.y=.3f;
    constexpr float x=300.5f/320,y=174.5f/180;
    const auto send=[&](bool mouse=false,GamePanel panel=GamePanel::Ordinary) {
        expect(bridge.publish(back.Get(),mouse?x:-1.f,mouse?y:-1.f,DeskDrag::Follow,
                              mouse,{x,y,4},motion,panel),"True Depth packet lost");
    };
    const auto read=[&]{return reader.update(bridge,other.gpu.Get(),other.ctx.Get(),false,true);};
    const auto take=[&]{waitFor(read,"No True Depth transfer");};
    const auto& f=reader.frame;
    const auto mark=[&](ID3D11Texture2D* dst,unsigned pixel) {
        const D3D11_BOX box{300,174,0,301,175,1};
        game.ctx->UpdateSubresource(dst,0,&box,&pixel,4,0);
    };
    const auto artwork=[&](unsigned sequence) {
        auto layout=std::make_shared<HudFrame>();
        layout->width=640;layout->height=400;layout->generation=bridge.generation();
        layout->time=GetTickCount64();layout->sequence=sequence;layout->camera=camera;
        layout->lens=Lens::perspective(camera.fov,camera.aspect);
        motion.hud={hud.Get(),layout};
    };
    const auto late=DrawCamera::begin();
    mark(depth.Get(),0x3E000000);
    bridge.onWorld(m,late);
    expect(bridge.pickSource().registration==late && bridge.pickSource().depth,"Lost live pointer source");
    mark(world.Get(),whole); // the game drew a HUD after WORLD_FINISHED
    send();
    // The initial full upload must not stall the first eye pair, even
    // before an ordinary native packet has been seen.
    {
        std::promise<void> locked,release;
        auto entered=locked.get_future(),leave=release.get_future();
        auto writer=std::async(std::launch::async,[&] {
            std::lock_guard guard(BridgeReaderTest::gate(bridge));
            locked.set_value();
            return leave.wait_for(std::chrono::seconds(1))==std::future_status::ready;
        });
        entered.wait();
        const bool consumed=read();
        release.set_value();
        expect(writer.get() && !consumed && bridge.busyWriter==1 && !f.world && !f.depth,
               "Initial True Depth transfer blocked the headset or exposed a partial picture");
    }
    take();
    expect(f.info.cameraOnly && f.info.trueDepth && !f.color && f.world && f.depth && !f.hudColor &&
           !f.info.pointerTile.cols && f.info.width==640 && f.info.height==400 && f.info.zFar==500 &&
           std::abs(f.info.lens.tanX/f.info.lens.tanY-camera.aspect)<.00001f &&
           other.read(f.world.Get(),300,174)==scene && other.read(f.depth.Get(),300,174)==0x3E000000 &&
           other.read(f.depth.Get())==0x3F000000,"Hidden hand dropped the world or copied the finished screen");
    feet[0]=.25f;
    expect(f.info.pivot.clock>0 && f.info.pivot.feet[0]==0 && f.info.pivot.feet[2]==14,
           "Missing or borrowed native camera pivot");
    auto measured=camera;measured.position[0]=.25f;
    late->publish(measured,true);
    expect(!read() && f.info.camera.position[0]==.25f && bridge.liveCamera().position[0]==0,
           "Late view updated another input or missed its own image");
    const auto old=DrawCamera::begin();
    mark(world.Get(),scene);artwork(1);bridge.onWorld(m,old);send(true);take();
    auto u=x,v=y;
    const auto& tile=f.info.pointerTile;
    expect(f.info.trueDepth && f.info.pivot.feet[0]==.25f && f.info.grid &&
           f.info.cursorContact.z==4 && tile.cols==320 && tile.rows==180 &&
           tile.local(u,v) && u==x && v==y && other.read(f.depth.Get(),300,174)==0x3E000000 &&
           f.hud==motion.hud.layout && f.hudColor && other.read(f.hudColor.Get())==ink,
           "Full-depth hand, HUD and scene did not arrive together");
    const auto savedHud=f.hudColor,savedWorld=f.world,savedDepth=f.depth;
    mark(world.Get(),scene+1);mark(depth.Get(),0x3E800000);
    bridge.onWorld(m);send();take();
    old->publish(measured,true);
    expect(!read() && f.info.camera.position[0]==0 && f.hudColor==savedHud && f.world==savedWorld &&
           f.depth==savedDepth && !f.info.pointerTile.cols && other.read(f.world.Get(),300,174)==scene+1 &&
           other.read(f.depth.Get(),300,174)==0x3E800000,"Held UI froze new images or used an older view");
    // Advance a waiting HUD without mixing either image or the draw ticket.
    artwork(2);bridge.onWorld(m);send();
    const auto fresh=DrawCamera::begin();
    fresh->publish(measured,true);
    mark(world.Get(),scene+2);mark(depth.Get(),0x3D800000);mark(hud.Get(),ink+2);
    artwork(3);bridge.onWorld(m,fresh);send(true);
    D3D11_QUERY_DESC query{D3D11_QUERY_EVENT};
    ComPtr<ID3D11Query> done;
    check(game.gpu->CreateQuery(&query,&done),"True Depth test fence");
    game.ctx->End(done.Get());game.ctx->Flush();
    waitFor([&]{return game.ctx->GetData(done.Get(),nullptr,0,0)==S_OK;},"True Depth test writes");
    take();
    expect(bridge.hudAdvanced==1 && f.hud==motion.hud.layout && f.world==savedWorld && f.depth==savedDepth &&
           f.info.camera.position[0]==.25f && other.read(f.world.Get(),300,174)==scene+2 &&
           other.read(f.depth.Get(),300,174)==0x3D800000 && other.read(f.hudColor.Get(),300,174)==ink+2 &&
           !read(),"Advanced HUD mixed two native pictures");
    // Change modes with a packet still in flight, in both directions.
    motion.hud={};
    bridge.onWorld(m);send();
    motion.trueDepth=false;bridge.onWorld(m);send(true);take();
    expect(!f.info.trueDepth && !f.info.pivot.clock && f.info.cameraOnly && !f.world && !f.color && !f.hud && f.depth &&
           f.info.pointerTile.cols==128 && other.read(f.depth.Get(),108,122)==0x3D800000,
           "Leaving True Depth did not restore the native pointer crop");
    bridge.onWorld(m);send(true);
    motion.trueDepth=true;bridge.onWorld(m);send();take();
    expect(f.info.trueDepth && f.world && f.depth && !f.color && !read(),"Old pointer survived True Depth entry");
    camera.aspect=1;bridge.onWorld(m);send();take();camera.aspect=16.f/9.f;
    expect(!f.info.trueDepth && !f.world && !f.depth,"Mismatched projection used a stale picture");
    ++m.width;bridge.onWorld(m);send(true);take();--m.width;
    expect(!f.info.trueDepth && !f.world && f.info.pointerTile.cols==128,"Mismatched raster lost native fallback");
    expect(bridge.coverWorld(m),"Could not prepare a held world");
    send();take();
    expect(!f.info.trueDepth && !f.world,"Previous scene borrowed the new report");
    bridge.onWorld(m);send();
    bridge.onWorld(m);send(false,GamePanel::WorldMap);take();
    expect(f.info.panel==GamePanel::WorldMap && !f.info.cameraOnly && !f.info.trueDepth &&
           !f.world && !f.depth && f.color && other.read(f.color.Get())==whole,"Menu retained native gameplay");
    motion.nativePair=false;bridge.onWorld(m);send();take();
    expect(!f.info.trueDepth && !f.info.cameraOnly && f.world && f.depth && f.color &&
           other.read(f.color.Get())==whole,"Depth theater lost its composite");
    game.ctx->OMSetRenderTargets(0,nullptr,nullptr);
    std::puts("PASS: True Depth matched the pre-HUD world, full grid, source view and isolated overlay.");
}

void cursorReadback(Device& game) {
    constexpr int width=2560,height=162;
    auto raw=game.texture(width,height,DXGI_FORMAT_R32_FLOAT,0);
    std::vector<float> pattern(width*height);
    for(int j=0;j<height;++j) for(int i=0;i<width;++i)
        pattern[j*width+i]=.1f+float(j*width+i)*.000001f;
    game.ctx->UpdateSubresource(raw.Get(),0,nullptr,pattern.data(),width*sizeof(float),0);
    good_render::Camera camera{};
    camera.front[2]=1;camera.up[1]=1;
    const float feet[3]{},arm[]{0,2,-5};
    PointerDepth depth;
    uint64_t now=200;
    auto probe=[&](int x,int y,bool desk) {
        depth.clear();
        const auto u=(x+.5f)/width,v=(y+.5f)/height;
        expect(depth.collect(now,u,v)<0 && !depth.patch(),"Stale cursor data after reset");
        const auto seq=depth.submitted;
        auto s=PointerSample::capture(camera,{1,.6f},feet,u,v,u,v,seq,desk?arm:nullptr);
        depth.submit(game.gpu.Get(),raw.Get(),now,s,100);
        game.ctx->Flush(); // test only
        waitFor([&]{return depth.collect(now+1,u,v)>=0;},"Missing asynchronous cursor depth");
        const auto* p=depth.patch();
        expect(depth.received==seq && p && depth.sample.serial==(desk?seq:0),"Crossed cursor reads");
        auto checkPixel=[&](int a,int b) {
            const float f=p->read((a+.5f)/width,(b+.5f)/height);
            expect(std::abs(f-1.f/(100*pattern[b*width+a]))<1.e-6f,"Bad cursor depth from GPU");
        };
        checkPixel(x,y);
        if(desk) {
            checkPixel(std::max(x-64,0),std::min(height-1,y+64));
            checkPixel(std::min(width-1,x+64),std::max(y-64,0));
        } else expect(p->box.cols==1 && p->box.rows==1,"Orbit read unnecessary neighbours");
        expect(depth.collect(now+91,u,v)<0,"Old cursor query remained usable");
        now+=110;
    };
    probe(643,81,true);
    probe(0,0,true);
    probe(width-1,height-1,true);
    probe(22,111,false);
    // A superseding world, without an intervening presentation, cannot
    // consume depth that belongs to the previous world callback.
    depth.clear();
    const auto seq=depth.submitted+1;
    auto pending=PointerSample::capture(camera,{1,.6f},feet,.5f,.5f,.5f,.5f,seq,arm);
    depth.begin(game.gpu.Get(),raw.Get(),now,pending,100);
    depth.newWorld();
    expect(depth.collect(now,.5f,.5f)<0 && depth.received==0,"Superseded world depth escaped");
    // Exercise the late-data path independently of adapter scheduling.
    for(bool within:{true,false}) {
        depth.clear();
        const auto before=depth.retargeted;
        pending.serial=depth.submitted+1;
        depth.begin(game.gpu.Get(),raw.Get(),now,pending,100);
        // Model the early Map returning STILL_DRAWING.
        ++depth.submitted;
        auto actual=pending;
        actual.u=within ? .51f:.94f;
        depth.submit(game.gpu.Get(),raw.Get(),now,actual,100);
        game.ctx->Flush();
        waitFor([&]{return depth.collect(now+1,actual.u,.5f)>0;},"Expected deferred depth");
        expect(depth.retargeted==before+unsigned(within) && depth.sample.u==actual.u &&
               depth.received==actual.serial,"Predicted point replaced the final hand");
        const int x=int(width*actual.u);
        expect(std::abs(depth.measured()-1.f/(100*pattern[(height/2)*width+x]))<.00001f,
               "Retargeted depth read the wrong texel");
        now+=22;
    }
    // Equal clock ticks do not imply equal images. The first read must
    // use its own matrix evidence, even if the camera reports newer feet.
    depth.clear();
    const float pivot[]{13,8,-20};
    auto sample=PointerSample::capture(camera,{1,.6f},pivot,.5f,.5f,.5f,.5f,depth.submitted+1,arm);
    const auto ticket=DrawCamera::begin();
    expect(bool(ticket),"Missing depth view ticket");
    depth.begin(game.gpu.Get(),raw.Get(),now,sample,100,ticket);
    game.ctx->Flush();
    expect(depth.collect(now,.5f,.5f)<0,"Consumed an unregistered depth copy too early");
    depth.submit(game.gpu.Get(),raw.Get(),now,sample,100,ticket);
    auto draw=camera;
    draw.position[0]=.35f;draw.position[2]=-.4f;
    ticket->publish(draw,true);
    ticket->publish(camera,false);
    waitFor([&]{return depth.collect(now,.5f,.5f)>0;},"Late draw evidence missed");
    expect(depth.corrected==1 && depth.matched==1 && depth.sample.serial==sample.serial &&
           std::abs(depth.sample.relative.position[0]+12.65f)<.00001f &&
           std::abs(depth.sample.relative.position[2]-19.6f)<.00001f &&
           sample.relative.position[0]==-13,"Rebased the wrong pose or changed the original pick");
    depth.clear();
    sample.serial=depth.submitted+1;
    depth.begin(game.gpu.Get(),raw.Get(),now,sample,100,DrawCamera::begin());
    game.ctx->Flush();
    waitFor([&]{return depth.collect(now+70,.5f,.5f)>0;},"Missing registration blocked input");
    expect(depth.fallback==1 && depth.sample.relative.position[0]==-13,
           "Unregistered image inherited the previous camera");

    // A vertical face at 10 m, with a floor 1.5 m below the centre ray.
    // Keep one read while moving away and back, then let its lease expire.
    depth.clear();
    now+=100;
    for(int j=0;j<height;++j) {
        const float down=(2*(j+.5f)/height-1)*.6f;
        const float z=down>.15f ? 1.5f/down:10.f;
        std::fill_n(pattern.data()+j*width,width,z/100);
    }
    game.ctx->UpdateSubresource(raw.Get(),0,nullptr,pattern.data(),width*sizeof(float),0);
    sample=PointerSample::capture(camera,{1,.6f},feet,.5f,.5f,.5f,.5f,depth.submitted+1,arm);
    depth.begin(game.gpu.Get(),raw.Get(),now,sample,100);
    game.ctx->Flush();
    waitFor([&]{return depth.collect(now+1,.5f,.5f)>0;},"Missing ground depth");
    const auto floor=depth.drop(9);
    expect(floor.generation==9 && std::abs(floor.metres-1.5f)<.1f,"Missing ground under face");
    expect(depth.collect(now+20,.7f,.5f)<0 && !depth.patch() && !depth.drop(9),
           "Ground from a different hand position remained usable");
    expect(depth.collect(now+90,.5f,.5f)>0 && depth.patch() && depth.drop(9).metres==floor.metres,
           "Returning to the face lost an unexpired read");
    expect(depth.collect(now+91,.5f,.5f)<0 && !depth.patch() && !depth.drop(9),
           "Expired depth still lowered a skill");
}

void pressPairs() {
    PointerPress probe;
    PointerPress::Report report;
    FrameInfo f{};
    f.camera=PointerView::direction(0,0).head;f.lens={1,1};
    f.grid={.46f,.54f,{2,0,0},{0,-2,0},1280,720};
    f.cursorContact={.5f,.5f,4};f.mapped=true;
    auto pair=[&](unsigned tick,unsigned clicks,float centre=0) {
        f.grid.presses=clicks;
        Eye left{},right{};
        left.position[0]=centre-.032f;right.position[0]=centre+.032f;
        expect(!probe.eye(0,left,f.camera,&f,tick,report),"Single eye counted a press");
        return probe.eye(1,right,f.camera,&f,tick,report);
    };
    expect(!pair(100,0),"First eye pair was a click");
    f.cursorContact.x=.525f;
    expect(pair(110,1,.2f) && report.still==1 && report.peak<.001f,"Physical lean moved a compensated tip");
    f.cursorContact.x=.75f;
    expect(pair(120,2) && report.overTwo==1 && std::abs(report.peak-26.565f)<.01f,"Lost a large press jump");
    f.grid.x=.92f;
    expect(pair(125,3) && report.moved==1 && report.largeMove==1,"Large hand move counted as stationary");
    ++f.grid.epoch;
    expect(!pair(140,4),"Compared across recenter");
    ++f.generation;
    expect(!pair(150,5) && !pair(400,6) && !pair(415,8),"Compared across a missing pair or world");
    expect(!probe.eye(0,{},f.camera,&f,430,report) && !probe.eye(1,{},f.camera,nullptr,430,report) &&
           !pair(440,9),"Compared a one-eyed marker");
    const auto panel=HudPlacement::fit(16.f/9,100,HudPlacement::defaultDrop);
    auto desk=[&](unsigned tick,unsigned clicks) {
        f.grid.presses=clicks;Eye left{},right{};
        expect(!probe.eye(0,left,f.camera,&f,tick,report,&panel),"HUD half pair");
        return probe.eye(1,right,f.camera,&f,tick,report,&panel);
    };
    ++f.grid.epoch;
    expect(!desk(460,9),"Different tracking origin");
    f.cursorContact={.02f,.03f,1};
    const auto old=report.overTwo;
    expect(desk(480,10) && report.panels==1 && report.overTwo==old,"World target counted on HUD");
    expect(!probe.eye(0,{},f.camera,nullptr,490,report) && !probe.eye(1,{},f.camera,nullptr,490,report),
           "Empty frame became a click");
    f.grid.x=.1f;
    expect(desk(530,10) && report.afterMove==1 && report.resumed==1,"Lost a jump after cursor returned");
    expect(!desk(551,10) && desk(570,11) && pair(592,11) &&
           report.changedSurface==1 && report.overTwo==old,"Mixed panel and world coordinates");
    expect(pair(610,12),"Missed world tap");
    f.cursorContact.x=.5f;
    expect(pair(645,12) && report.afterJump==1 && !pair(665,12),"Release motion not counted once");
    const auto untouched=report.withoutMotion;
    f.grid.x+=.08f;
    expect(pair(948,12) && !pair(960,12) && report.withoutMotion==untouched+1 &&
           report.delayed==1,"Missed a deferred warp after the angular check");
    expect(desk(970,13),"Later click missing");
    f.grid.x+=.3f;++f.grid.travel;
    expect(desk(1250,13) && report.firstMotionJump==1 && report.delayed==2,
           "Did not distinguish a large first movement");
    expect(desk(1260,14),"Third click missing");
    f.grid.x+=.01f;++f.grid.travel;
    expect(!desk(1475,14) && !desk(1485,14) && report.withoutMotion==untouched+1,
           "Ordinary movement counted as a warp");
    expect(desk(1500,15),"Last click missing");
    f.grid.x+=.4f;++f.grid.epoch;
    expect(!desk(1820,15) && report.delayed==2,"Recenter looked like a delayed warp");
    f.grid.steering=3;
    expect(desk(1830,15) && desk(1840,15) && report.turnEdges==1 &&
           report.turnPairs==2 && !report.turnShifts,"Right grip did not start an independent check");
    f.grid.x=.01f;
    expect(desk(1850,15) && report.turnShifts==1 && report.turnPeak>800,"Lost a grip warp");
    f.grid.steering=2;
    f.grid.x=.9f;
    expect(pair(1910,15) && report.turnReleaseShifts==1 && report.turnEdges==2,
           "Release on another surface lost a hand jump");
    ++f.grid.travel;f.grid.x=.2f;
    const auto held=report.turnShifts;
    f.grid.steering=5;
    expect(pair(1930,15) && report.turnShifts==held,"Real movement became a camera jump");
    ++f.grid.epoch;f.grid.x=.4f;
    expect(!pair(1950,15) && report.turnShifts==held,"Recenter counted as a right turn");
    f.grid.steering=4;
    pair(1960,15);
    const auto moved=report.freeShifts;
    f.grid.x=.99f;
    expect(pair(1970,15) && report.freeShifts==moved+1 && report.freePeak>=755,
           "Missed a free hand warp after release");
}

void latePress() {
    constexpr int w=1921,h=1081;
    constexpr float localHeight=4;
    constexpr Lens lens{1.25f,.7f};
    const float feet[]{221,15,-126};
    const float before[]{221,19,-134};
    const float after[]{221.7f,19,-134};
    auto camera=PointerView::direction(0,0).head;
    std::copy_n(before,3,camera.position);
    camera.position[2]-=1;
    HeadPoseSample pose{true,760,9};
    Eye l{},r{};
    l.position[0]=-.032f;r.position[0]=.032f;
    l.left=-1.35f;r.right=1.35f;
    for(bool orbit:{false,true}) {
        l.position[0]=-.032f;r.position[0]=.032f;
        const auto first=PointerRig::locate(pose,l,r,0,before,feet,orbit,18);
        expect(first.bounds.valid() && first.arm[1]==localHeight,"No coherent pointer pose");
        const auto projection=first.projection(camera,lens,.25f);
        const auto input=PointerInput::bind({{},projection},camera,first);
        FrameInfo old{};
        old.mapped=true;old.generation=18;old.camera=camera;old.lens=lens;
        old.cursorContact=projection.contact(.5f,.5f);
        old.cursorX=old.cursorContact.x;old.cursorY=old.cursorContact.y;
        old.grid=projection.grid(old.cursorContact,.5f,.5f,w,h);
        old.grid.epoch=9;old.grid.inverseMetres=.25f;old.grid.orbit=orbit;
        // The observer advances between the pick and the stereo pair.
        // Include a real lean, distinct from that movement and from IPD.
        l.position[0]+=.10f;r.position[0]+=.10f;
        float lateFeet[]{after[0],feet[1],feet[2]};
        const auto current=PointerRig::locate(pose,l,r,0,after,lateFeet,orbit,18);
        auto paired=old;
        ++paired.grid.presses;paired.grid.steering=7;
        expect(locatePointer(paired,current,800) && paired.grid.presses==1 && paired.grid.steering==7,
               "Did not locate the cursor for the submitted pair");
        const auto aimed=input.updated(current,800).pixel(w/2,h/2,w,h);
        expect(aimed.x==int(paired.cursorX*w) && aimed.y==int(paired.cursorY*h) &&
               paired.cursorContact.at(aimed.x,aimed.y,w,h) && aimed.x>w/2+90,
               "Press used the previous seat instead of the rendered point");
        PointerPress meter;
        PointerPress::Report rep;
        const auto present=[&](const FrameInfo& f,float movement,int tick) {
            Eye eye{};
            eye.position[0]=movement-.032f;eye.position[2]=-1;
            meter.eye(0,eye,camera,&f,tick,rep);
            eye.position[0]+=.064f;
            return meter.eye(1,eye,camera,&f,tick,rep);
        };
        expect(!present(old,0,760) && present(paired,.8f,800) &&
               rep.still==1 && rep.peak<.001f,"A late observer pulled the press sideways");
        for(int i=0;i<12;++i) {
            expect(locatePointer(paired,i&1?current:first,801+i),"Repeated packet invalidated");
            expect(paired.cursorContact.at(i&1?aimed.x:w/2,aimed.y,w,h),"Pair accumulated a correction");
        }
        for(unsigned bad=0;bad<5;++bad) {
            auto stale=current;
            if(!bad) ++stale.generation;
            if(bad==1) ++stale.epoch;
            if(bad==2) stale.orbit=!orbit;
            if(bad==3) stale.time=650;
            if(bad==4) stale.time=850;
            expect(!locatePointer(paired,stale,800) && !input.updated(stale,800).projection,
                   "Reused a target through a transition");
        }
        paired.cursorX=-1;
        expect(!locatePointer(paired,current,800),"A new pose brought back a hidden pointer");
    }
}

void capturedPointer(Device& game) {
    // Exercise the actual depth queue on both sides of a capture. Give
    // the two paths identical completion times with a test-only fence.
    constexpr int width=320,height=180;
    auto raw=game.texture(width,height,DXGI_FORMAT_R32_FLOAT,0);
    std::vector<float> image(width*height);
    const float feet[3]{},arm[]{0,1,-8};
    test::ReadbackMarker fence(game.gpu.Get());
    for(bool early:{false,true}) for(bool orbit:{false,true}) for(int direction:{-1,1}) {
        PointerPick visible,hidden;
        const int mouseX=direction>0 ? 1000:1560;
        constexpr int mouseY=641;
        for(int frame=0;frame<17;++frame) {
            const auto now=100+frame*22;
            const bool hold=frame>=3 && frame<15;
            auto view=PointerView::direction(direction*.057f*std::max(frame-2,0),0);
            view.bounds={1.1f,1.2f,1.f,1.4f};
            view.recentered=true;
            view.orbit=orbit;
            auto camera=view.head;
            for(int k=0;k<3;++k) camera.position[k]=-15*camera.front[k];
            const auto seat=orbit ? camera.position:arm;
            const Bridge::PendingRay world{camera,{1,.5625f},raw.Get(),100};
            for(int y=0;y<height;++y) for(int x=0;x<width;++x)
                image[y*width+x]=((x+y+frame*11)%61<18) ? .34f : .73f;
            game.ctx->UpdateSubresource(raw.Get(),0,nullptr,image.data(),width*sizeof(float),0);
            if(early && frame>0) {
                for(auto* pick:{&visible,&hidden})
                    pick->prepare(world,now,feet,seat,view,mouseX+(frame>=15?2:0),mouseY);
                // Force early availability in this test only. The add-on
                // never flushes or waits for speculative depth.
                fence.wait(game.ctx.Get());
            }
            const auto observe=[&](PointerPick& pick) {
                pick.update(game.gpu.Get(),world,now,feet,mouseX+(frame>=15?2:0),mouseY,
                            2560,1440,true,seat,orbit,&view);
                const auto map=pick.aim.mapping();
                const auto pixel=map.pixel(mouseX+(frame>=15?2:0),mouseY,2560,1440);
                expect(map.projection && pixel.x==pick.px && pixel.y==pick.py &&
                       pick.contact.at(pixel.x,pixel.y,2560,1440),"Window hover did not match D3D cursor");
                if(orbit) expect(std::abs(map.projection.seat.translation[0])<.00001f &&
                                 std::abs(map.projection.seat.translation[2])<.00001f,
                                 "Orbit pick used an old boom");
            };
            observe(visible);
            if(hold) {
                hidden.hidden(game.gpu.Get(),world,now,feet,seat,orbit,view);
                expect(!hidden.contact.z && !hidden.aim.contact().z,"Invisible pointer published a contact");
                expect(hidden.depth.submitted==visible.depth.submitted &&
                       hidden.depth.received==visible.depth.received,"Missing depth during short capture");
            } else {
                observe(hidden);
                if(frame>=2) expect(hidden.contact.z && hidden.px==visible.px && hidden.py==visible.py &&
                    std::abs(hidden.contact.z-visible.contact.z)<.001f &&
                    std::abs(hidden.contact.x-visible.contact.x)<.00001f &&
                    std::abs(hidden.contact.y-visible.contact.y)<.00001f,"Returning pointer chose a different surface");
            }
            fence.wait(game.ctx.Get());
        }
        const auto copies=hidden.depth.submitted;
        if(early) expect(hidden.depth.early==16 && visible.depth.early==16 &&
                           hidden.depth.prefetched==16 && hidden.depth.received==copies,
                           "Same-frame GPU patch missed or resubmitted");
        auto pose=PointerView::direction(0,0);
        const Bridge::PendingRay world{pose.head,{1,.5625f},raw.Get(),100};
        hidden.hidden(game.gpu.Get(),world,1200,feet,arm,orbit,pose);
        expect(hidden.depth.submitted==copies && !hidden.depth.patch() && !hidden.contact.z,
               "A long hold kept the depth queue active");
    }
    std::puts("PASS: pointer through changing GPU depth, short holds and expiry in Fixed and Orbit.");
}

void settingsTest() {
    auto path = std::filesystem::current_path() / ("test-" + std::to_string(GetCurrentProcessId()) + ".txt");
    Settings s;
    expect(!s.stereo, "stereo should be opt-in");
    s.width = 3.3f; s.distance = 2.5f; s.cursor = false; s.stereo = true;
    expect(s.write(path), "settings write");
    auto saved = Settings::read(path);
    expect(saved.width == s.width && saved.distance == s.distance && !saved.cursor && saved.stereo, "settings round trip");
    { std::ofstream(path) << "3\n2.8 2 -0.1 1 0 0.25 5\n1 2 0.65 1\n0 0 0 1 2 15.3 9.2 0\n"; }
    auto legacy=Settings::read(path);
    expect(legacy.behind==15.3f && legacy.above==9.2f && !legacy.effects,
           "Legacy profile lost distance or effects choice");
    { std::ofstream(path) << "1\n5 3 corrupt"; }
    expect(Settings::read(path).width == Settings{}.width, "corrupt settings should reset");
    s.focus = std::numeric_limits<float>::quiet_NaN(); s.height = -33; s.strength = 2.f;
    s.clamp();
    expect(s.focus == Settings{}.focus && s.height == -1.f && s.strength == 1.f, "clamp invalid values");
    std::filesystem::remove(path);
}
} // namespace

int main(int argc,char** argv) try {
    const bool warp=vr::test::software(argc,argv,vr::test::Devices::paired);
    {
        using vr::detail::transferPlanes;
        expect(transferPlanes(true,true,false,false).empty(),"Steering locked unchanged UI");
        auto ui=transferPlanes(true,true,false,true);
        auto cursor=transferPlanes(true,true,true,false);
        auto both=transferPlanes(true,true,true,true);
        auto depth=transferPlanes(false,true,false,false);
        expect(transferPlanes(false,true,false,true).last==4 && transferPlanes(false,false,false,true).last==1,
               "Split theater and flat overlay share different planes");
        auto flat=transferPlanes(false,false,false,false);
        expect(ui.first==1 && ui.last==2 && cursor.first==0 && cursor.last==1 &&
               both.first==0 && both.last==2 && depth.first==0 && depth.last==3 &&
               flat.first==0 && flat.last==1,"Wrong pointer, HUD, depth or flat transfer locks");
    }
    {
        struct Packet {bool ready=true,available=true;};
        Packet a{},b{};
        using P=vr::detail::Pickup;
        int reads=0;
        const auto probe=[&] {return vr::detail::pickup(&a,&b,[&](const auto p,const auto) {
            ++reads;return p->available;
        });};
        a.available=b.available=false;
        expect(probe()==P::Busy && reads==2 && a.ready && b.ready,"Lost both busy packets");
        b.available=true;
        expect(probe()==P::Fallback && reads==4 && a.ready && !b.ready,"Stalled behind newest HUD packet");
        expect(probe()==P::Busy && reads==5 && a.ready && !b.ready,"Read old labels twice");
        a.available=true;
        expect(probe()==P::Single && reads==6 && !a.ready && !b.ready,"Discarded the pending newer HUD");
        a.ready=b.ready=true;
        expect(probe()==P::Advanced && reads==7 && !a.ready && !b.ready,"Overshot the latest complete HUD");
    }

    {
        PointerBounds field;
        field.sample(12,3,.5f,.5f,2560,1440);
        expect(!field.at(13).light,"Unexpected cursor rectangle");
        field.sample(30,3,.0002f,.251f,2560,1440);
        expect(field.at(32).x==0 && field.at(32).y==.251f && field.at(32).light==1,"Missing contact");
        field.sample(700,3,.0002f,.35f,2560,1440);
        expect(field.at(760).light>.4f && field.at(760).light<.7f,"Wrong fading time");
        field.sample(1800,3,.0002f,.46f,2560,1440);
        expect(!field.at(1801).light,"Holding cursor at edge left frame on");
        field.sample(1900,3,.0002f,.9996f,2560,1440);
        expect(field.at(1901).y==1 && field.at(1901).x==0 && field.at(1901).light,"Missed corner");
        field.sample(1902,3,-1,-1,2560,1440);
        expect(!field.at(1903).light,"Drag retained boundary");
        field.sample(1904,3,.9998f,.21f,2560,1440);
        expect(field.at(1904).x==1 && field.at(1904).light,"Missed opposite edge");
        field.sample(1911,4,.5f,.5f,2560,1440);
        expect(!field.at(1912).light,"Map change retained a flash");
    }
    settingsTest();
    Device game, other;
    if (!game.create(warp) || !other.create(warp)) {
        std::puts("No D3D11 GPU available. Skipping hardware test.");
        return 77;
    }
    if(!warp) {
        ComPtr<IDXGIDevice1> q;
        expect(SUCCEEDED(game.gpu.As(&q)),"DXGI device missing");
        auto value=[&] {
            UINT n=99;
            expect(SUCCEEDED(q->GetMaximumFrameLatency(&n)),"Read queue depth");
            return n;
        };
        const UINT original=value();
        {
            PresentBudget budget;
            budget.acquire(game.gpu.Get(),DXGI_SWAP_CHAIN_FLAG_FRAME_LATENCY_WAITABLE_OBJECT);
            expect(!budget.limit() && value()==original,"Changed a waitable chain");
            expect(SUCCEEDED(q->SetMaximumFrameLatency(3)),"Seed game preference");
            budget.acquire(game.gpu.Get(),0);
            expect(budget.limit()==1 && value()==1,"Could not shorten game queue");
            budget.update(nullptr,nullptr,false);
            expect(!budget.limit() && value()==3,"Leaving VR did not restore the game queue");
            budget.acquire(game.gpu.Get(),0);
            expect(SUCCEEDED(q->SetMaximumFrameLatency(2)),"External preference");
            budget.clear();
            expect(value()==2,"Clobbered an external preference");
            budget.acquire(game.gpu.Get(),0);
        }
        expect(value()==2,"Destruction failed to restore queue");
        expect(SUCCEEDED(q->SetMaximumFrameLatency(original)),"Return queue to default");
    }
    cursorReadback(game);
    pressPairs();
    latePress();
    capturedPointer(game);
    LUID id = adapterId(game.gpu.Get());
    expect(sameAdapter(id, adapterId(other.gpu.Get())), "different test GPUs");
    trueDepthTransfer(game,other);
    auto color = game.texture(640, 360, DXGI_FORMAT_R8G8B8A8_UNORM, 0xFF445566);
    auto world = game.texture(320, 180, DXGI_FORMAT_B8G8R8A8_UNORM, 0xFF665544);
    auto depth = game.texture(320, 180, DXGI_FORMAT_R32_FLOAT, 0x3F000000);
    auto resized = game.texture(512, 256, DXGI_FORMAT_B8G8R8A8_UNORM, 0xFF666666);
    {
        Bridge feed;
        Bridge::Reader panels;
        using L=PanelLayers;
        using P=GamePanel;
        auto send=[&](L layers,P panel,ID3D11Texture2D* atlas) {
            ViewMotion motion{};
            motion.layers=layers;
            motion.panelAtlas=atlas;
            expect(feed.publish(color.Get(),.4f,.6f,DeskDrag::Disabled,false,{},motion,panel),"Screen submit");
            waitFor([&]{return panels.update(feed,other.gpu.Get(),other.ctx.Get());},"Screen receive");
            expect(panels.frame.info.panel==panel && !panels.frame.world && !panels.frame.depth &&
                   other.read(panels.frame.color.Get())==0xFF445566,"Screen packet mixed with world");
        };
        for(auto k:{L::Portrait,L::Loading,L::Map,L::Portrait}) {
            const auto count=unsigned(k);
            auto strip=game.texture(640,360*count,DXGI_FORMAT_B8G8R8A8_UNORM,0xFF670000+count);
            const unsigned mark=0xFF459900+count;
            const D3D11_BOX box{11,360*count-1,0,12,360*count,1};
            game.ctx->UpdateSubresource(strip.Get(),0,&box,&mark,4,0);
            const auto kind=panelFor(k,P::Ordinary);
            send(k,kind,strip.Get());
            expect(panels.frame.info.layers==k && panels.frame.panelAtlas &&
                   other.read(panels.frame.panelAtlas.Get())==0xFF670000+count &&
                   other.read(panels.frame.panelAtlas.Get(),11,360*count-1)==mark,"Wrong screen layer");
            send(k,kind,resized.Get());
            expect(!panels.frame.panelAtlas && panels.frame.info.layers==L::None,"Partial strip reused");
            send(k,P::Ordinary,strip.Get());
            expect(!panels.frame.panelAtlas && panels.frame.info.layers==L::None,"Atlas crossed into the world");
        }
        std::puts("PASS: same-frame portrait, loading and map layers with stale and malformed transfers.");
    }
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> depthView;
    check(game.gpu->CreateRenderTargetView(world.Get(), nullptr, &target), "World test RTV");
    check(game.gpu->CreateShaderResourceView(depth.Get(), nullptr, &depthView), "Test depth view");
    game.ctx->OMSetRenderTargets(1, target.GetAddressOf(), nullptr);
    good_render::Camera camera{};
    good_render::Moment m{};
    m.moment = good_render::MOMENT_WORLD_FINISHED;
    m.camera = &camera;
    m.context = game.ctx.Get();
    m.linear_depth = depthView.Get();
    m.z_far = 5000;
    m.width = 320; m.height = 180;
    camera.front[0]=-1; camera.front[2]=0;
    Bridge bridge;
    {
        Bridge test;
        auto screen=game.texture(640,360,DXGI_FORMAT_B8G8R8A8_UNORM,0xFF665544);
        auto menu=game.texture(640,360,DXGI_FORMAT_B8G8R8A8_UNORM,0xFF554444);
        ComPtr<ID3D11RenderTargetView> scene;
        check(game.gpu->CreateRenderTargetView(screen.Get(),nullptr,&scene),"Orbit test world");
        game.ctx->OMSetRenderTargets(1,scene.GetAddressOf(),nullptr);
        test.onWorld(m);
        expect(test.clearOrbitStart(color.Get()),"Clean world patch rejected");
        expect(!test.clearOrbitStart(menu.Get()) && !test.clearOrbitStart(world.Get()),"Orbit over UI or scaled view");
        POINT selected{};
        expect(!test.clearOrbitStart(menu.Get(),&selected),"A full panel allowed a displaced mid-screen orbit");
        auto scaled=game.texture(640,400,DXGI_FORMAT_B8G8R8A8_UNORM,0xFF665544);
        auto scaledMenu=game.texture(640,400,DXGI_FORMAT_B8G8R8A8_UNORM,0xFF554444);
        expect(test.clearOrbitStart(scaled.Get(),&selected) && !test.clearOrbitStart(scaledMenu.Get(),&selected),
               "A scaled desktop lost clear-world or menu discrimination");
        auto blocked=game.texture(640,360,DXGI_FORMAT_B8G8R8A8_UNORM,0xFF665544);
        D3D11_BOX label{278,170,0,362,190,1};
        game.ctx->CopySubresourceRegion(blocked.Get(),0,278,170,0,menu.Get(),0,&label);
        expect(!test.clearOrbitStart(blocked.Get()) && test.clearOrbitStart(blocked.Get(),&selected) &&
            selected.x==0 && selected.y==-36,"A central label blocked every clear world drag site");
        OrbitSites sites;
        expect(test.clearOrbitStart(blocked.Get(),&selected,&sites) && selected.x==0 && selected.y==-36,
               "A clear alternate was not selected");
        sites.missed();
        expect(test.clearOrbitStart(blocked.Get(),&selected,&sites) && selected.x==0 && selected.y==36,
               "An unclaimed drag retried the same site");
        expect(!test.clearOrbitStart(menu.Get(),&selected,&sites),"Prior clear patch authorized a menu drag");
        sites.reset();
        expect(test.clearOrbitStart(color.Get(),&selected,&sites) && selected.x==0 && selected.y==0,
               "Confirmed drag held an offset");
        for(unsigned i=0;i<10;++i) {
            sites.missed();
            expect(test.clearOrbitStart(blocked.Get(),&selected,&sites) && selected.y!=0,
                   "Exhausted clear sites allowed a blocked press");
        }
        // All nine old sites are blocked. A clean outer row must be
        // checked on THIS frame, including the travel to the drag threshold.
        D3D11_BOX crowd{230,134,0,410,226,1};
        game.ctx->CopySubresourceRegion(blocked.Get(),0,230,134,0,menu.Get(),0,&crowd);
        sites.reset();
        expect(test.clearOrbitStart(blocked.Get(),&selected,&sites) && std::abs(selected.y)>36 &&
               OrbitSites::contains(640,360,selected.x,selected.y),"Crowded centre stalled camera capture");
        expect(!OrbitSites::contains(640,360,234,66) && !OrbitSites::contains(640,360,0,43),
               "Out-of-grid drag origin");
        expect(!test.clearOrbitStart(menu.Get(),&selected,&sites),"Outer search reused a previous frame");
        test.discardWorld();
        expect(!test.clearOrbitStart(screen.Get()),"Expired world patch reused");
        game.ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
    }
    {
        Bridge cameraFeed;
        Bridge::Reader xr;
        // A unique texel far from the top-left catches a misaddressed
        // crop. The desktop and the actual depth grid have different sizes.
        const UINT witness=0x3e800000u;
        const D3D11_BOX box{193,22,0,194,23,1};
        game.ctx->UpdateSubresource(depth.Get(),0,&box,&witness,4,0);
        const float x=193.5f/320,y=22.5f/180;
        const auto take=[&] {
            waitFor([&]{return xr.update(cameraFeed,other.gpu.Get(),other.ctx.Get(),false,true);},
                    "No native packet");
        };
        cameraFeed.onWorld(m);
        PointerGrid grid{};
        grid.width=2560;grid.height=1440;grid.x=.5f/grid.width;grid.y=.62f;
        expect(cameraFeed.publish(color.Get(),x,y,DeskDrag::Follow,true,{x,y,4.f},{nullptr,0,true,grid}),
               "Native pointer publication");
        take();
        expect(xr.frame.info.cameraOnly && !xr.frame.color && !xr.frame.world && xr.frame.depth &&
               xr.frame.info.width==640 && xr.frame.info.height==360 && xr.frame.info.cursorContact.z==4 &&
               other.read(xr.frame.depth.Get(),64,22)==witness,"Native pointer depth or camera lost");
        const auto tile=xr.frame.info.pointerTile;
        float u=x,v=y;
        expect(tile.cols==128 && tile.rows==128 && tile.width==320 && tile.height==180 &&
               tile.left==129 && !tile.top && tile.local(u,v) && u==64.5f/128 && v==22.5f/128,
               "Pointer crop changed the source pixel");
        u=128.5f/320;v=y;
        expect(!tile.local(u,v),"Picked an unrelated depth outside the shared tile");
        expect(xr.frame.info.grid && xr.frame.info.edge.x==0 && xr.frame.info.edge.y==.62f &&
               xr.frame.info.edge.light>0,"Native pick pixel replaced the physical mouse boundary");
        // Leave an old GPU packet in the queue. A press and full-width
        // motion on a later frame should update the hand immediately
        // without claiming ownership of the old depth or camera.
        grid.epoch=17;grid.inverseMetres=.08f;
        cameraFeed.onWorld(m);
        expect(cameraFeed.publish(color.Get(),x,y,DeskDrag::Follow,true,{x,y,4.f},{nullptr,0,true,grid}),
               "No initial pick to leave in flight");
        grid.x=1-.5f/grid.width;grid.y=.4f;grid.presses=1;
        cameraFeed.onWorld(m);
        expect(!cameraFeed.publish(color.Get(),.3f,.4f,DeskDrag::Follow,true,{.3f,.4f,8.f},{nullptr,0,true,grid}),
               "Replaced a busy packet");
        take();
        expect(xr.frame.info.grid.presses==0 && xr.frame.info.grid.x<.01f,"Test did not hold the first pick");
        auto waiting=xr.frame.info;
        expect(cameraFeed.latest(waiting).valid && waiting.grid.x==grid.x && waiting.grid.presses==1 &&
               waiting.edge.x==1 && waiting.cursorX==x && waiting.cursorContact.z==4.f,
               "Busy camera delayed the hand, changed its click count or borrowed a newer pixel");
        auto crossed=xr.frame.info;
        ++crossed.grid.epoch;
        cameraFeed.latest(crossed);
        expect(crossed.cursorX<0,"Transferred a press through a recenter");
        cameraFeed.onWorld(m);
        expect(cameraFeed.publish(color.Get(),-1,-1,DeskDrag::Follow,false,{},{nullptr,0,true}),
               "Native metadata publication");
        cameraFeed.latest(waiting);
        expect(waiting.cursorX<0 && waiting.cursorY<0,"A pending hand survived a camera drag");
        take();
        expect(xr.frame.info.cameraOnly && !xr.frame.info.grid && !xr.frame.info.edge.light &&
               xr.frame.info.zFar==m.z_far && !xr.frame.depth &&
               !xr.frame.color && !xr.frame.world,"Stale cursor ownership while steering");
        // A hidden cursor still needs the isolated artwork for the headset.
        auto ink=game.texture(640,480,DXGI_FORMAT_R8G8B8A8_UNORM,0xAA115577);
        auto hud=std::make_shared<HudFrame>();
        hud->width=640;hud->height=360;hud->generation=cameraFeed.generation();
        hud->extraRows=120;hud->lowerWindow=true;
        hud->time=GetTickCount64();hud->camera=camera;hud->lens={1,.5625f};
        hud->labels.push_back({102,70,145,80,7.5f});
        ViewMotion ui{};
        ui.nativePair=true;
        ui.hud={ink.Get(),hud};
        cameraFeed.onWorld(m);
        expect(cameraFeed.publish(color.Get(),-1,-1,DeskDrag::Follow,false,{},ui),"HUD while steering");
        take();
        expect(xr.frame.hud==hud && xr.frame.hudColor && !xr.frame.depth && !xr.frame.info.pointerTile.cols &&
               other.read(xr.frame.hudColor.Get(),222,100)==0xAA115577 &&
               other.read(xr.frame.hudColor.Get(),639,479)==0xAA115577,"HUD or its window strip depended on a visible cursor");
        auto sequence=xr.frame.info.sequence;
        auto cached=xr.frame.hudColor;
        cameraFeed.onWorld(m);
        expect(cameraFeed.publish(color.Get(),-1,-1,DeskDrag::Follow,false,{},ui),"Steer with unchanged HUD");
        take();
        expect(xr.frame.hud==hud && xr.frame.hudColor==cached && !xr.frame.depth &&
               xr.frame.info.sequence==sequence+1 && other.read(cached.Get(),639,479)==0xAA115577,
               "Steering without a copy froze the camera or lost the cached UI");
        cameraFeed.onWorld(m);
        expect(cameraFeed.publish(color.Get(),x,y,DeskDrag::Follow,true,{x,y,4.f},ui),"HUD and cursor");
        take();
        expect(xr.frame.hud==hud && xr.frame.hudColor && xr.frame.depth &&
               other.read(xr.frame.depth.Get(),64,22)==witness && xr.frame.hud->labels.front().metres==7.5f,
               "Mixed pointer tile and HUD packet");
        // A slow game flush must not delay the next eye pair. The writer
        // holds its lock until explicitly released, with a timeout only to
        // turn a regression into a test failure instead of a hang.
        {
            auto saved=xr.frame.hudColor;
            std::promise<void> ready,release;
            auto entered=ready.get_future();
            auto leave=release.get_future();
            auto writer=std::async(std::launch::async,[&] {
                std::lock_guard guard(BridgeReaderTest::gate(cameraFeed));
                ready.set_value();
                return leave.wait_for(std::chrono::seconds(1))==std::future_status::ready;
            });
            entered.wait();
            const bool consumed=xr.update(cameraFeed,other.gpu.Get(),other.ctx.Get(),false,true);
            release.set_value();
            expect(writer.get() && !consumed && xr.frame.info.cameraOnly && xr.frame.hud==hud &&
                   cameraFeed.busyWriter==1 && xr.frame.hudColor==saved && xr.frame.depth,
                   "Active True VR blocked behind the game thread or discarded a current frame");
            std::puts("PASS: stereo reader continued before the game GPU transfer lock was released.");
        }
        // Simulate the game completing two different layouts before the XR
        // worker is scheduled. The HUD, pointer depth and press pixel must be
        // from the same packet, even when alternating shared input handles.
        {
            const auto second=game.texture(640,480,DXGI_FORMAT_R8G8B8A8_UNORM,0xAA3311CC);
            const auto firstView=xr.frame.hudColor;
            D3D11_QUERY_DESC qd{D3D11_QUERY_EVENT};
            ComPtr<ID3D11Query> done;
            check(game.gpu->CreateQuery(&qd,&done),"HUD transfer event");
            auto send=[&](unsigned sequence,bool latest,unsigned age=0u) {
                auto h=std::make_shared<HudFrame>(*hud);
                h->time=GetTickCount64()-age;h->sequence=sequence;
                h->labels[0].metres=latest?18.f:8.f;
                ViewMotion motion=ui;
                motion.hud={latest?second.Get():ink.Get(),h};
                cameraFeed.onWorld(m);
                return cameraFeed.publish(color.Get(),latest?x:-1.f,latest?y:-1.f,DeskDrag::Follow,
                                          latest,{x,y,4.f},motion);
            };
            for(unsigned i=0;i<8;++i) {
                const unsigned a=3*i+1;
                expect(send(a,false) && !send(a,true),"Duplicate layout replaced waiting HUD");
                expect(send(a+1,true) && !send(a+2,false),"HUD handoff was not bounded to two packets");
                game.ctx->End(done.Get());game.ctx->Flush();
                waitFor([&] {return game.ctx->GetData(done.Get(),nullptr,0,0)==S_OK;},"Finish queued HUD writes");
                take();
                expect(xr.frame.hud && xr.frame.hud->sequence==a+1 && xr.frame.hud->labels[0].metres==18.f &&
                       xr.frame.hudColor==firstView && other.read(firstView.Get(),222,100)==0xAA3311CC &&
                       xr.frame.depth && other.read(xr.frame.depth.Get(),64,22)==witness &&
                       !xr.update(cameraFeed,other.gpu.Get(),other.ctx.Get(),false,true),
                       "Replayed old layout, duplicated local surfaces or mixed pointer and ink");
                expect(send(a+2,false),"Could not reuse latest HUD slot");
                take();
                expect(xr.frame.hud && xr.frame.hud->sequence==a+2 && !xr.frame.depth &&
                       other.read(firstView.Get(),222,100)==0xAA115577,"Old ink after HUD handle swap");
            }
            expect(cameraFeed.hudQueued==8 && cameraFeed.hudAdvanced==8 && !cameraFeed.hudFallback,
                   "Failed to advance to newest complete HUD");
            // Both slots are full and their useful lifetimes overlap. Keep
            // receiving fresh frames without allocating a third backing store.
            expect(send(25,false,130) && send(26,true,110) && send(27,false,95) && send(28,true) &&
                   !send(29,false),"Expired backlog did not advance or wasted a third copy");
            game.ctx->End(done.Get());game.ctx->Flush();
            waitFor([&] {return game.ctx->GetData(done.Get(),nullptr,0,0)==S_OK;},"Finish rolling HUD writes");
            take();
            expect(xr.frame.hud && xr.frame.hud->sequence==28 && xr.frame.hudColor==firstView &&
                   other.read(firstView.Get(),222,100)==0xAA3311CC && xr.frame.depth &&
                   other.read(xr.frame.depth.Get(),64,22)==witness,
                   "Headset resumed on the stale end of the HUD backlog");
            expect(send(29,false) && send(30,true),"Could not queue both layouts before mode switch");
            expect(!xr.update(cameraFeed,other.gpu.Get(),other.ctx.Get(),false,false) &&
                   !xr.update(cameraFeed,other.gpu.Get(),other.ctx.Get(),false,true) && !xr.frame.hud,
                   "Discarded HUD packets survived a mode switch");
            std::puts("Eight slow-reader HUD advances, shared XR target, paired label, ink and pointer. Busy fallback passed.");
        }

        // Each GPU owns its own last complete layout. An older region must
    // not bleed into a moved name, or leave a newly opened window blank.
    for(unsigned i=0;i<3;++i){
        auto sheet=std::make_shared<HudFrame>(*hud);
        sheet->namePass=true;sheet->nameRows=360;sheet->lowerWindow=i==1;
        sheet->time=GetTickCount64();sheet->sequence=i+3;
        auto& label=sheet->labels.front();
        if(i==1)label={605,328,640,360,16};
        if(i==2)label={0,0,24,16,10};
        label.isolated=true;
        const auto colour=0xFF885580u+i;
        auto sourceInk=game.texture(640,840,DXGI_FORMAT_R8G8B8A8_UNORM,colour);
        ui.hud={sourceInk.Get(),sheet};
        for(unsigned n=0;n<2;++n){
            cameraFeed.onWorld(m);
            expect(cameraFeed.publish(color.Get(),-1,-1,DeskDrag::Follow,false,{},ui),"Name transfer");
            take();
            auto* view=xr.frame.hudColor.Get();
            expect(xr.frame.hud==sheet && view &&
                   other.read(view,0,359)==colour &&
                   other.read(view,label.left,480+label.top)==colour &&
                   other.read(view,label.right-1,479+label.bottom)==colour &&
                   (!sheet->lowerWindow || other.read(view,639,479)==colour),
                   "Moved name or new window read stale pixels");
        }
    }
    ui.hud={ink.Get(),hud};
    auto stale=std::make_shared<HudFrame>(*hud);
        ++stale->generation;
        ui.hud.layout=stale;
        cameraFeed.onWorld(m);
        expect(cameraFeed.publish(color.Get(),x,y,DeskDrag::Follow,true,{x,y,4.f},ui),"Dropped stale HUD");
        take();
        expect(xr.frame.depth && !xr.frame.hud && !xr.frame.hudColor,"HUD leaked between maps");
        expect(!xr.update(cameraFeed,other.gpu.Get(),other.ctx.Get()) && !xr.frame.info.cameraOnly,
               "Depth mode accepted a camera-only pair");
        cameraFeed.onWorld(m);
        expect(cameraFeed.publish(color.Get(),x,y),"Return to depth");
        take();
        expect(!xr.frame.info.cameraOnly && xr.frame.color && xr.frame.world && xr.frame.depth &&
               other.read(xr.frame.depth.Get())==0x3f000000u,"Depth mode lost the full packet");
        // Both modes use the same HUD artwork. The theater still needs all
        // three original surfaces, even on an unchanged UI or a dropped UI.
        ui.nativePair=false;ui.hud={ink.Get(),hud};
        const auto shade=other.read(xr.frame.world.Get());
        const auto whole=other.read(xr.frame.color.Get());
        for(unsigned i=0;i<3;++i){
            ui.hud.layout=i==2?nullptr:hud;
            hud->time=GetTickCount64();
            cameraFeed.onWorld(m);
            expect(cameraFeed.publish(color.Get(),x,y,DeskDrag::Disabled,false,{},ui),"Theater transfer");
            take();
            expect(!xr.frame.info.cameraOnly && other.read(xr.frame.color.Get())==whole &&
                other.read(xr.frame.world.Get())==shade && other.read(xr.frame.depth.Get())==0x3f000000u,
                "A theater UI upload replaced the world, game or depth plane");
            if(i<2)expect(xr.frame.hud==hud && xr.frame.hudColor &&
                other.read(xr.frame.hudColor.Get(),639,479)==0xAA115577,"Theater lost the split HUD");
            else expect(!xr.frame.hud && !xr.frame.hudColor,"A missing theater layout kept stale names");
        }
        const UINT old=0x3f000000u;
        game.ctx->UpdateSubresource(depth.Get(),0,&box,&old,4,0);
    }
    Bridge::Reader reader;
    auto receive = [&] {
        waitFor([&]{ return reader.update(bridge, other.gpu.Get(), other.ctx.Get()); }, "no shared GPU image");
    };
    bridge.onWorld(m);
    expect(bridge.publish(color.Get(), .25f, .5f,DeskDrag::Follow), "first submit");
    camera.front[0]=0; camera.front[2]=1;
    bridge.onWorld(m);
    expect(!bridge.publish(color.Get(), 0, 0,DeskDrag::Follow) && bridge.skipped == 1, "busy slots must skip");
    receive();
    expect(reader.frame.info.zFar == 5000 && reader.frame.info.cursorX == .25f, "metadata");
    expect(std::abs(reader.frame.info.deskYaw-1.5707963f)<.0001f,"Heading from another source frame");
    camera.front[0]=1; camera.front[2]=0;
    bridge.onWorld(m);
    float feet[]{1,0,1};
    expect(bridge.publish(color.Get(),0,0,DeskDrag::FreeLook,false,{},{feet,.04f}),"free-look submit");
    feet[0]=123;
    receive();
    expect(std::abs(reader.frame.info.deskYaw-.04f)<.0001f &&
           std::abs(bridge.deskHeading())<.0001f,"Lost skipped heading or fed preview back into steering");
    const auto tracked=bridge.latest(reader.frame.info);
    expect(tracked.hasFeet && tracked.feet[0]==1 && tracked.sourceTick,
           "Producer failed to copy the avatar sample into the pose timeline");
    expect(other.read(reader.frame.color.Get()) == 0xFF445566 && other.read(reader.frame.world.Get()) == 0xFF665544 &&
           other.read(reader.frame.depth.Get()) == 0x3F000000, "three planes should match exactly");
    ComPtr<ID3D11RenderTargetView> stillBound;
    game.ctx->OMGetRenderTargets(1, &stillBound, nullptr);
    expect(stillBound.Get() == target.Get(), "game render target changed");
    expect(bridge.publish(color.Get(), 0, 0), "second submit");
    receive();
    expect(!reader.frame.world && !reader.frame.depth && !reader.frame.info.zFar, "stale stereo");
    good_render::Map map{};
    // Headset sleeps after publishing a world frame. The entire map transition
    // occurs while the consumer is absent and the producer cannot publish.
    bridge.onWorld(m);
    expect(bridge.publish(color.Get(),0,0),"world before map");
    m.map = &map;
    bridge.onWorld(m);
    expect(!bridge.publish(color.Get(),0,0),"expected queued world");
    m.map = nullptr;
    bridge.onWorld(m);
    expect(!bridge.publish(color.Get(),0,0),"queued world was unexpectedly replaced");
    expect(!reader.update(bridge,other.gpu.Get(),other.ctx.Get()) && !reader.frame.color,
           "resumed into stale world after skipped map");
    bridge.onWorld(m);
    expect(bridge.publish(color.Get(),0,0),"fresh world after skipped map");
    receive();
    expect(reader.frame.depth && reader.frame.info.zFar==5000,"resume did not recover");
    m.map=&map;
    bridge.onWorld(m);
    expect(bridge.publish(resized.Get(), 0, 0), "map submit");
    receive();
    expect(!reader.frame.depth && reader.frame.info.width == 512 &&
           other.read(reader.frame.color.Get()) == 0xFF666666, "map fallback and resize");
    m.map = nullptr;
    auto hdr = game.texture(32, 32, DXGI_FORMAT_R10G10B10A2_UNORM, 0);
    bool rejected = false;
    try { bridge.publish(hdr.Get(), 0, 0); } catch (const std::runtime_error&) { rejected = true; }
    expect(rejected, "unexpected HDR acceptance");

    if(warp)return 0; // The remaining tests require a physical OpenXR adapter.
    Session session;
    Settings settings;
    settings.stereo = true;
    auto wrong = id;
    wrong.LowPart ^= 1;
    fake::reset(wrong);
    session.start(id, settings);
    session.join();
    expect(session.status().error && fake::valid() && fake::clean(), "GPU mismatch not handled");
    expect(session.status().end == SessionEnd::WrongGpu, "GPU mismatch would be retried");
    for (int round = 0; round < 2; ++round) {
        fake::reset(id);
        session.start(id, settings);
        waitFor([&]{return session.capturing() || !session.active();}, "worker failed to start");
        if (!session.capturing()) throw std::runtime_error(session.status().message);
        waitFor([&]{return fake::frames() > 0;}, "no empty frames");
        // A live reader can briefly hold the producer's try-lock. Simulate
        // another game frame after a skipped submission, including depth.
        waitFor([&]{return session.bridge.publish(color.Get(), -1, -1);}, "submit initial mono");
        waitFor([&]{return fake::monoFrames() > 0;}, "no mono submission");
        session.recenter();
        waitFor([&]{
            session.bridge.onWorld(m);
            return session.bridge.publish(color.Get(), .15f, .2f);
        }, "submit stereo");
        waitFor([&]{return fake::stereoFrames() >= 2;}, "no stereo submissions");
        expect(session.status().stereo, "stereo state missing");
        expect(fake::extensionQueries()==2,"Runtime capabilities queried again after startup");
        waitFor([&]{return session.bridge.publish(resized.Get(), -1, -1);}, "submit resize");
        waitFor([&]{auto s = session.status(); return !s.stereo && s.width == 512;}, "stale depth after resize");
        session.requestStop();
        session.join();
        expect(!session.status().error && !session.active() && fake::valid() && fake::clean(), "XR cleanup failure");
        expect(session.status().end == SessionEnd::Stopped && session.status().displayMs > 1, "wrong end or display period");
        std::printf("Simulated runtime round %d: %d frames, %d mono, %d stereo\n",
                    round + 1, fake::frames(), fake::monoFrames(), fake::stereoFrames());
    }
    std::puts("PASS: settings, GPU bridge, depth fallback, resize, adapter checks and simulated XR.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
