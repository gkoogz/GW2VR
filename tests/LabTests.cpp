// Exercise the actual Session worker and both physical D3D11 devices. Only
// the OpenXR runtime, incoming world image and material packet are synthetic.
#include "Session.h"
#include "TestDevice.h"
#include "ReferenceFrame.h"
#include "FakeXR.h"
#include "LabEyes.h"
#include "MapPause.h"
#include "CameraDrive.h"
#include "ShadowBridge.h"
#include "VrStage.h"
#ifdef GW2VR_TEST_HEAD
#include "HeadView.h"
#endif
#include <cmath>
#include <cstdio>
#include <cstring>
#include <stdexcept>

namespace {
using namespace vr;

void expect(bool ok,const char* reason) {
    if(!ok) throw std::runtime_error(reason);
}

template<class Predicate> void waitFor(Session& session,Predicate ready,const char* reason) {
    const auto end=GetTickCount64()+20000; // a busy PC must not fail this
    while(!ready()) {
        const auto status=session.status();
        if(status.error) throw std::runtime_error(status.message);
        expect(!lab::failed,"Material preparation failed");
        expect(fake::valid() && session.active() && GetTickCount64()<end,reason);
        Sleep(2);
    }
}

fake::Frame observe(Session& session,fake::Head pose={}) {
    // FakeXR caches readbacks by layer and pose token. A new token forces a
    // new GPU measurement even when returning to the same head position.
    const int token=fake::setHead(pose);
    fake::Frame result;
    waitFor(session,[&] {
        result=fake::lastFrame();
        return result.token==token && result.layer==fake::Layer::Projection;
    },"Missing projection for requested pose");
    return result;
}

// Publish a new game camera without moving the synthetic headset, changing
// the source image or recapturing the material geometry.
fake::Frame deskFrame(Session& session,ID3D11Device* device,ID3D11DeviceContext* ctx,
                      const Sample& sample,float angle,DeskDrag drag,float expectedYaw) {
    ComPtr<ID3D11Resource> resource;
    sample.world->GetResource(&resource);
    ComPtr<ID3D11Texture2D> image;
    check(resource.As(&image),"Desk source image");
    D3D11_RENDER_TARGET_VIEW_DESC rt{};
    rt.ViewDimension=D3D11_RTV_DIMENSION_TEXTURE2D;
    rt.Format=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB;
    ComPtr<ID3D11RenderTargetView> target;
    check(device->CreateRenderTargetView(image.Get(),&rt,&target),"Desk source target");
    auto camera=sample.info.camera;
    camera.front[0]=std::sin(angle);
    camera.front[2]=std::cos(angle);
    good_render::Moment m{};
    m.moment=good_render::MOMENT_WORLD_FINISHED;
    m.context=ctx;
    m.camera=&camera;
    m.linear_depth=sample.depth.Get();
    m.width=sample.info.width;
    m.height=sample.info.height;
    m.z_far=sample.info.zFar;
    waitFor(session,[&] {
        ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        session.bridge.onWorld(m);
        ctx->OMSetRenderTargets(0,nullptr,nullptr);
        return session.bridge.publish(image.Get(),-1,-1,drag);
    },"Desk camera publication failed");
    // A frozen heading already equals the expected value before publication.
    // Let an in-flight pair finish, then read back a newly rendered pair.
    const auto start=session.status().presented;
    waitFor(session,[&]{return session.status().presented>=start+2;},"Desk stereo pair missing");
    const auto pair=observe(session);
    expect(lab::avatarActive && std::abs(lab::observerYaw.load()-expectedYaw)<.001f,
           "Desk observer ignored or misapplied a live camera update");
    return pair;
}

std::vector<uint8_t> bytes(const void* src,size_t n) {
    const auto* p=static_cast<const uint8_t*>(src);
    return {p,p+n};
}

std::vector<uint8_t> compile(const char* text,const char* profile) {
    ComPtr<ID3DBlob> code,errors;
    if(FAILED(D3DCompile(text,std::strlen(text),nullptr,nullptr,nullptr,"main",profile,
                         D3DCOMPILE_ENABLE_STRICTNESS,0,&code,&errors)))
        throw std::runtime_error(errors ? static_cast<const char*>(errors->GetBufferPointer()) :
                                 "Lab fixture shader compilation failed");
    return bytes(code->GetBufferPointer(),code->GetBufferSize());
}

std::shared_ptr<CapturedBatch> panel(Lens lens,unsigned sequence,float forwardZ) {
    auto packet=std::make_shared<CapturedBatch>();
    packet->sequence=sequence;
    packet->camera={};
    packet->camera.front[2]=forwardZ;
    packet->camera.up[1]=1;
    packet->camera.fov=2*std::atan(lens.tanY);
    packet->camera.aspect=lens.tanX/lens.tanY;
    auto& s=packet->draws.emplace_back();
    s.vs=std::make_shared<Program>();
    s.vs->code=compile(R"(
        cbuffer Camera:register(b0) { row_major float4x4 projection; }
        struct V { float4 clip:SV_Position; float2 uv:TEXCOORD0; };
        V main(float3 p:POSITION,float2 uv:TEXCOORD0) {
            V v; v.clip=mul(float4(p,1),projection); v.uv=uv; return v;
        })","vs_5_0");
    const auto src=ClipSource::perspective(lens,1,.1f,100.f);
    const float matrix[16]{1/lens.tanX,0,0,0, 0,1/lens.tanY,0,0,
                           0,0,src.zScale,1, 0,0,src.zBias,0};
    s.cb=bytes(matrix,sizeof(matrix));
    s.layout={{"POSITION",0,DXGI_FORMAT_R32G32B32_FLOAT,0},
              {"TEXCOORD",0,DXGI_FORMAT_R32G32_FLOAT,12}};
    const float vertices[][5]{{-1.4f,.8f,2,0,0},{1.4f,.8f,2,1,0},
                              {-1.4f,-.8f,2,0,1},{1.4f,-.8f,2,1,1}};
    s.stride=sizeof(vertices[0]);
    s.vb=bytes(vertices,sizeof(vertices));
    s.indices={0,1,2,2,1,3};
    packet->mesh.parts.push_back({0,src});

    // Alternating cyan and yellow bands at 2 m. Both have a bright green
    // channel, so the runtime measures panel area independently of disparity.
    auto& m=*(s.material=std::make_shared<Material>());
    m.program=std::make_shared<PixelProgram>();
    m.program->code=compile(R"(
        Texture2D<float4> bands:register(t0);
        SamplerState pointSampler:register(s0);
        float4 main(float4 p:SV_Position,float2 uv:TEXCOORD0):SV_Target {
            return bands.Sample(pointSampler,uv);
        })","ps_5_0");
    m.program->textures=m.program->samplers=1;
    auto& image=*(m.textures[0]=std::make_shared<TransientImage>());
    image.format=DXGI_FORMAT_R8G8B8A8_UNORM;
    image.w=16; image.h=1; image.pitch=4*image.w;
    for(UINT x=0;x<image.w;++x) {
        const uint8_t a=x%2 ? 255 : 0;
        image.pixels.insert(image.pixels.end(),{a,255,uint8_t(255-a),255});
    }
    auto& sampler=m.samplers[0];
    sampler.AddressU=sampler.AddressV=sampler.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
    sampler.Filter=D3D11_FILTER_MIN_MAG_MIP_POINT;
    sampler.ComparisonFunc=D3D11_COMPARISON_NEVER;
    sampler.MaxAnisotropy=1;
    sampler.MaxLOD=D3D11_FLOAT32_MAX;
    packet->time=GetTickCount64();
    return packet;
}

void mapIdentity() {
    using lab::MapIdentity;
    good_render::Moment moment{};
    const auto absent=MapIdentity::read(moment);
    expect(!absent.valid() && !absent.same(absent),"Missing MumbleLink matched a world");
    alignas(uint32_t) unsigned char record[5460]{};
    auto put=[&](size_t offset,uint32_t n){std::memcpy(record+offset,&n,sizeof(n));};
    moment.mumble_link=reinterpret_cast<const Mumble::Data*>(record);
    put(1104,48);
    put(1188,GetCurrentProcessId());
    const auto loading=MapIdentity::read(moment);
    expect(!loading.same(loading),"Map zero matched during loading");
    put(1136,50);
    put(1156,8);
    const auto before=MapIdentity::read(moment);
    expect(before.valid() && before.gameInput && !before.mapOpen && before.same(before),"Zero shard or instance rejected");
    for(unsigned ui=0;ui<128;++ui) {
        put(1156,ui);
        const auto candidate=MapIdentity::read(moment);
        expect(candidate.inCombat==bool(ui&64u),"Combat flag must break quiet scenery scheduling");
        expect(candidate.same(before) && candidate.gameInput==((ui&41u)==8u),
               "Map, focus, competitive or text flags changed world identity or wheel gating");
    }
    put(1156,8);
    using Feed=MapIdentity::Feed;
    vr::lab::WorldArrival arrival;
    vr::CaptureProjection view{2560,1440,{1.25f,.71f},1000};
    auto notify=[&](uint64_t now){return arrival.ready(before,now,now,true,350,view);};
    expect(!notify(100) && !notify(215) && !notify(331),"Projection arrived too early");
    view.lens.tanX+=.01f;
    expect(!notify(450) && !notify(568),"Different lens reused the original settle time");
    view.farZ=1100;
    expect(!notify(684) && !notify(793),"Far range change failed to reset settle time");
    view.width=1920;
    expect(!notify(908) && !notify(1023) && !notify(1141) && notify(1258),
            "Wrong arrival time after resolution change");
    view.lens.tanX+=.000008f;
    expect(notify(1300),"Projection jitter delayed recovery");
    view.lens.tanX+=.000008f;
    expect(!notify(1340),"Cumulative projection drift passed as jitter");
    arrival={};
    for(uint64_t t=2000;t<=4800;t+=100) {
        if(t==4400) view.lens.tanY+=.021f;
        expect(arrival.ready(before,t,t,true,2800,view)==(t==4800),
               "Late wheel zoom restarted the full delay");
    }
    // Replay the slow end of an arrival zoom. The penultimate value
    // lasted 406 ms both entering the lobby and returning to the city.
    arrival={};
    for(uint64_t t=0;t<=1300;t+=100) {
        if(t==100 || t==200 || t==600) view.lens.tanY+=.001f;
        expect(notify(t+500)==(t==1300),"Fitted a transient plateau in an animated lens");
    }
    expect(!notify(2100) && !notify(2200) && !notify(2300) && !notify(2400) && notify(2450),
           "A stable new arrival inherited an earlier zoom delay");
    arrival={};
    for(uint64_t t=5000;t<=6900;t+=100) {
        view.lens.tanY+=.001f;
        expect(notify(t)==(t==6900),"Uninterrupted animated lens prevented a bounded fresh fit");
    }
    expect(!arrival.ready(before,6980,6980,false) && !notify(7020),
           "An incomplete arrival inherited the bounded wait");
    vr::lab::WorldContinuity continuity;
    for(auto gap:{35ull,90ull,104ull,179ull}) {
        expect(continuity.update(false,true,2000,1984) && continuity.update(false,true,2000+gap,2000+gap),
               "Fresh geometry flashed during a short Nexus dip");
        expect(!continuity.update(true,true,2200,2200),"Heartbeat recovery did not reset debounce");
    }
    expect(continuity.update(false,true,5000,5000) && !continuity.update(false,true,5180,5180) &&
           !continuity.update(false,true,5181,5181) && !continuity.update(false,false,5182,5182) &&
           !continuity.update(false,true,6000,5850) && !continuity.update(false,true,6000,6001),
           "Stale or missing world kept geometry enabled");
    expect(before.feed(true,false,false,true,2000,1999)==Feed::Live &&
           before.feed(true,false,false,false,2000,1999)==Feed::Pause &&
           before.feed(true,false,false,true,2000,999)==Feed::Pause &&
           before.feed(true,false,false,true,2000,2001)==Feed::Pause,
           "A gameplay gap or stale frame must suspend an established walking view");
    expect(before.feed(true,true,false,true,2000,1999)==Feed::Wait &&
           before.feed(true,true,true,false,2000,1999)==Feed::Wait &&
           before.feed(true,true,true,true,2000,1850)==Feed::Wait &&
           before.feed(true,true,true,true,2000,1851)==Feed::Resume,
           "Resume requires both fresh world data and active gameplay");
    expect(absent.feed(true,false,false,false,2000,1999)==Feed::Retire &&
           before.feed(false,false,false,false,2000,1999)==Feed::Retire,
           "A gap without a known calibration or instance must retire the old capture");
    expect(before.feed(false,false,false,false,2000,1999,true)==Feed::Pause &&
           before.feed(false,true,false,true,2000,1999,true)==Feed::Wait &&
           before.feed(false,true,true,true,2000,1999,true)==Feed::Resume &&
           before.feed(false,false,false,false,2000,0,true)==Feed::Retire &&
           absent.feed(false,false,false,false,2000,1999,true)==Feed::Retire,
           "Only a captured calibration may drain across a gameplay gap and resume on a fresh world");
    good_render::Map overlay{};
    overlay.transition=good_render::MAP_OPEN;
    moment.map=&overlay;
    put(1156,9);
    const auto open=MapIdentity::read(moment);
    expect(open.mapOpen && open.same(before) && !before.mapOpen,"Full map changed the saved world");
    moment.map=nullptr;
    put(1156,0);
    expect(open.same(MapIdentity::read(moment)),"Closing the map invalidated the world");
    put(1144,13);
    const auto shard=MapIdentity::read(moment);
    expect(!before.same(shard),"Changing shard retained the old world");
    put(1148,37);
    const auto instance=MapIdentity::read(moment);
    expect(!shard.same(instance) && instance.same(MapIdentity::read(moment)),
           "Instance change or stable instance misidentified");
    put(1136,51);
    expect(!instance.same(MapIdentity::read(moment)),"Changing map retained the old world");
    put(1136,50);
    put(1188,GetCurrentProcessId()+1);
    const auto foreign=MapIdentity::read(moment);
    expect(!foreign.valid() && !foreign.same(foreign) && !instance.same(foreign),
           "Another game's MumbleLink matched this world");
    std::puts("PASS: world identity survives map UI and rejects changes of map, shard, instance or client.");
}

void walkingPosition() {
    good_render::Camera packet{};
    packet.front[2]=1;packet.up[1]=1;packet.fov=1.2f;packet.aspect=1.78f;
    FrameInfo frame{};
    frame.lens=Lens::perspective(packet.fov,packet.aspect);
    frame.camera=packet;
    // 60 live camera observations / second, 15 material packets / second.
    // Both eyes must follow the recorded walk even while a packet builds.
    for(int i=0;i<240;++i) {
        const int capture=(i/4)*4;
        packet.position[2]=float(capture)*.1f;
        frame.camera.position[2]=float(i)*.1f;
        frame.capturedMs=1100+i*1000/60;
        const auto offset=WalkingPosition::measure(packet,1000+capture*1000/60,frame,frame.capturedMs+5);
        Eye left,right;
        left.position[0]=-.032f;right.position[0]=.032f;
        offset.apply(left);offset.apply(right);
        expect(offset.valid && std::abs(packet.position[2]-left.position[2]-frame.camera.position[2])<1.e-5f &&
               right.position[2]==left.position[2] && right.position[0]-left.position[0]==.064f,
               "Newer position broke walking continuity or IPD");
    }
    packet.position[2]=0;
    packet.front[0]=1;packet.front[2]=0;
    frame.camera=packet;
    frame.camera.position[0]=.4f;frame.camera.position[1]=.1f;frame.camera.position[2]=-.2f;
    frame.capturedMs=1080;
    auto change=WalkingPosition::measure(packet,1000,frame,1090);
    expect(change.valid && change.z==-.4f && change.x==.2f && change.y==.1f,
           "Walking displacement ignored capture axes");
    expect(!WalkingPosition::measure(packet,1080,frame,1090).valid &&
           !WalkingPosition::measure(packet,1000,frame,1220).valid &&
           !WalkingPosition::measure(packet,700,frame,1090).valid &&
           !WalkingPosition::measure(packet,1000,frame,1070).valid,"Stale or reversed time accepted");
    frame.camera.position[0]=10;
    expect(!WalkingPosition::measure(packet,1000,frame,1090).valid,"Walking followed a camera jump");
    frame.camera=packet;frame.camera.front[0]=0;frame.camera.front[2]=1;
    expect(!WalkingPosition::measure(packet,1000,frame,1090).valid,"Walking treated an orbit as translation");
    frame.camera=packet;frame.camera.fov+=.3f;
    expect(!WalkingPosition::measure(packet,1000,frame,1090).valid,"Walking used an incompatible lens");
    std::puts("PASS: 240 position samples, 60 geometry packets, IPD, rotated axes and rejection rules.");
}

void shadowRenewal() {
    ShadowRenewal r;
    const WalkAvatar still{{3.f,2.f,9.f},true},moved{{3.f,2.f,20.f},true};
    r.captured(still,5000);
    expect(!r.due(still,94999) && r.due(still,95000),"Stationary shadow renewal deadline");
    expect(!r.due(moved,5999) && r.due(moved,6000),"Moving shadow renewal cadence");
    expect(!r.due({},95001) && !r.due(still,4999),"Invalid shadow renewal");
    r.pause();
    expect(r.paused() && r.due(still,5001),"Immediate resume failed to reserve full frame");
    r.invalidate();
    expect(!r.paused() && r.due(still,5001),"Stationary resume did not renew");
    r.captured(still,5100);
    expect(!r.due(still,5200),"Resumed shadow capture did not reset deadline");
}

void run(ID3D11Device* device,ID3D11DeviceContext* ctx) {
    const auto id=adapterId(device);
    fake::reset(id);
    ReferenceFrame world;
    world.init(device,ctx);
    Settings settings;
    settings.staticSource=settings.immersive=true;
    settings.hud=settings.cursor=false;
    Session session;
    session.start(id,settings);
    waitFor(session,[&]{return session.capturing();},"Session did not start");
    waitFor(session,[&]{return world.submit(ctx,session.bridge);},"World was not received");
    const auto before=observe(session);
    std::printf("Theater initial live pair, lit %.4f, horizontal change %.4f, mean difference %.4f.\n",before.lit,before.changed,before.meanDifference);
    // 16:9 inside the binocular overlap occupies a fixed aperture.
    // The previous free projection used the entire camera cone.
    expect(before.lit>.30f && before.lit<.33f && !lab::show && !lab::shown &&
           before.changed>.1f && before.meanDifference>.01f,"Missing initial stereo theater");
    for(float turn:{-2.8f,-1.2f,.4f,1.6f,3.13f}) {
        const auto angled=observe(session,{turn,.31f,.18f,.11f,-.21f});
        std::printf("Room screen %.2f rad, lit %.4f, stereo %.4f.\n",turn,angled.lit,angled.changed);
        if(std::abs(turn)>2.6f)
            expect(angled.lit==0 && angled.changed==0,"Theater followed a turn behind the desk");
        else if(std::abs(turn)<1.f)
            expect(angled.lit>.1f && std::abs(angled.lit-before.lit)>.003f && angled.changed>.05f,"Static theater lost stereo");
        else expect(angled.lit<before.lit,"Off-axis aperture followed the viewer");
    }
    const auto back=observe(session);
    expect(back.lit==before.lit && back.left==before.left && back.right==before.right,"Desk anchor drift");
    std::puts("PASS: room-anchored stereo theater across 5 yaw, pitch and translation changes.");

    const auto lens=world.sample().info.lens;
    lab::panorama=true;
    std::atomic_store(&queuedBatch,panel(lens,1,1.f));
    waitFor(session,[]{return lab::draws==1;},"Material did not become ready");
    expect(!lab::shown && !std::atomic_load(&queuedBatch),"Packet handoff or opt-in failed");
    lab::show=true;
    waitFor(session,[]{return lab::shown==1;},"Worker did not draw both material eyes");
    const auto native=observe(session);
    expect(native.lit>.18f && native.lit<.34f && native.left!=before.left && native.right!=before.right,
           "Expected one textured panel in place of the courtyard");
    expect(native.left!=native.right && native.changed>.03f && native.meanDifference>.01f,
           "Material eyes lacked disparity over their common field of view");
    fake::Head lean;
    lean.x=.13f;
    const auto moved=observe(session,lean);
    expect(moved.left!=native.left && moved.right!=native.right && lab::shown==1,
           "Head translation failed to move the material in both eyes");

    lab::show=false;
    waitFor(session,[]{return lab::shown==0;},"Lab indicator remained active");
    const auto restored=observe(session);
    expect(restored.left==before.left && restored.right==before.right && !lab::shown,
           "Disabling the lab failed to restore both original projections");

    // Re-enable the original capture. Turning around should reveal no
    // geometry until the second, oppositely oriented capture is appended.
    lab::show=true;
    waitFor(session,[]{return lab::shown==1;},"Could not resume the first capture");
    const fake::Head behind{3.141592654f};
    const auto empty=observe(session,behind);
    expect(empty.lit==0 && empty.changed==0 && empty.left==empty.right,
           "Uncaptured rear direction was not black");
    auto rearPacket=panel(lens,2,-1.f);
    rearPacket->mergeAngle=true;
    std::atomic_store(&queuedBatch,std::move(rearPacket));
    waitFor(session,[]{return lab::shown==2;},"Rear capture was not shown in both eyes");
    const auto rear=observe(session,behind);
    // Floating-point yaw can change a few nearest-neighbour stripe samples.
    // Compare coverage and common-view disparity instead of hash distance.
    expect(rear.left!=empty.left && rear.right!=empty.right && rear.left!=rear.right &&
           std::abs(rear.lit-native.lit)<.015f &&
           std::abs(rear.changed-native.changed)<.015f &&
           std::abs(rear.meanDifference-native.meanDifference)<.01f,
           "Rear capture failed to reproduce the stereo panel");
    const auto forward=observe(session);
    expect(forward.lit>.18f && forward.left==native.left && forward.right==native.right,
           "Appending the rear capture lost the original forward view");
    // Tracking loss must hide both the material layer and its status.
    fake::Head lost;
    lost.valid=false;
    const int token=fake::setHead(lost);
    waitFor(session,[&] {
        const auto last=fake::lastFrame();
        return last.token==token && last.layer==fake::Layer::Empty && !lab::shown;
    },"Tracking loss retained a material view");
    const auto resumed=observe(session);
    expect(resumed.left==forward.left && resumed.right==forward.right && lab::shown==2,
           "Tracking recovery did not restore the frozen scene");

    // Refresh twice so the spare renderer is reused. Swap the front stripes
    // only on the first refresh. No lighting surfaces can mask a lost mesh.
    lab::staleAfterMs=5000;
    lab::liveFront=true;
    lab::continuous=true;
    for(unsigned seq=3;seq<=4;++seq) {
        auto fresh=panel(lens,seq,1.f);
        if(seq==3) {
            auto& rgba=fresh->draws[0].material->textures[0]->pixels;
            for(size_t i=0;i<rgba.size();i+=4) std::swap(rgba[i],rgba[i+2]);
        }
        std::atomic_store(&queuedBatch,std::move(fresh));
        waitFor(session,[&]{return lab::shown==seq && consumedBatch==seq;},
                "Live primary refresh was not displayed");
        expect(importedBatch==seq && lab::draws==2,
               "Primary refresh stalled imports or accumulated stale geometry");
        const auto front=observe(session);
        expect((front.left==forward.left)==(seq==4) && (front.right==forward.right)==(seq==4) &&
               front.left!=front.right && front.lit==forward.lit,
               "Live primary refresh did not replace both textured eyes");
        const auto kept=observe(session,behind);
        expect(kept.left==rear.left && kept.right==rear.right,
               "Live primary refresh changed the retained rear stereo pair");
    }
    // Simulate a pan after capture was scheduled. Reject both channels,
    // acknowledge the bad packet, and keep the preceding stereo pair.
    lab::staleAfterMs=1;
    lab::continuous=false;
    lab::walkPacket=5;
    std::atomic_store(&queuedBatch,panel(lens,5,-1.f));
    waitFor(session,[]{return lab::frontHeld && importedBatch==5;},"Off-axis refresh was not retired");
    const auto heldFront=observe(session);
    const auto heldRear=observe(session,behind);
    expect(lab::shown==4 && lab::draws==2 && heldFront.left==forward.left &&
           heldFront.right==forward.right && heldRear.left==rear.left && heldRear.right==rear.right,
           "Rejected or stale front displaced a valid panorama");
    expect(lab::panorama && !lab::surveyViews,"Rejected walking transition retired the panorama");
    lab::frontHeld=false;
    lab::staleAfterMs=5000;
    lab::walkPacket=6;
    std::atomic_store(&queuedBatch,panel(lens,6,1.f));
    waitFor(session,[]{return lab::shown==6 && consumedBatch==6;},"First walking pair was not presented");
    expect(!lab::panorama && lab::continuous && lab::rememberTurns && lab::surveyViews==1 &&
           lab::draws==2,"Manual capture was lost on walking handoff");
    lab::walkPacket=0;
    lab::liveFront=false;
    const auto carried=observe(session,behind);
    expect(carried.left==rear.left && carried.right==rear.right,
           "The first walking view displaced the rear stereo pair");
    auto step=panel(lens,7,1.f);
    step->camera.position[2]=.60f;
    std::atomic_store(&queuedBatch,std::move(step));
    waitFor(session,[]{return lab::shown==7;},"Walking refresh was not shown");
    const auto further=observe(session,behind);
    expect(lab::surveyViews==1 && further.left!=carried.left && further.right!=carried.right &&
           further.left!=further.right && further.lit>.07f && further.lit<carried.lit,
           "Walking did not change the rear view with distance");
    lab::rememberTurns=false;
    lab::staleAfterMs=lab::maxAge(6);

    // A hidden or stale automatic packet is still acknowledged so the
    // producer can replace it. Discard closes the test independently of XR.
    lab::show=false;
    waitFor(session,[]{return !lab::shown;},"Hiding the capture failed");
    expect(lab::maxAge(1)==1250 && lab::maxAge(6)==650 && lab::maxAge(12)==650,
           "Automatic timeout is shorter than the selected update interval");
    lab::panorama=false;
    auto stale=panel(lens,8,1.f);
    stale->time-=2000;
    std::atomic_store(&queuedBatch,std::move(stale));
    waitFor(session,[]{return consumedBatch==8 && !lab::surveyViews;},"Hidden capture stalled refresh");
    lab::show=true;
    const auto expired=observe(session);
    expect(!lab::shown && expired.left==before.left && expired.right==before.right,
           "A stale automatic capture replaced live depth");
    lab::staleAfterMs=lab::maxAge(1);
    std::atomic_store(&queuedBatch,panel(lens,9,1.f));
    waitFor(session,[]{return lab::shown==9;},"Fresh automatic capture was not displayed");
    const auto updated=observe(session);
    expect(updated.left==native.left && updated.right==native.right && consumedBatch==9,
           "Updated material pair was inconsistent");
    // Walk past the first panel without turning the source camera. Every
    // fresh observation contains only a different panel two metres ahead.
    // At +4 m, the retained first panel is two metres directly behind us.
    lab::rememberTurns=true;
    lab::continuous=true;
    lab::staleAfterMs=4000;
    for(unsigned i=1;i<=8;++i) {
        auto next=panel(lens,9+i,1.f);
        next->camera.position[2]=i*.5f;
        std::atomic_store(&queuedBatch,std::move(next));
        waitFor(session,[&]{return lab::shown==9+i;},"No walking scene");
    }
    expect(lab::historyViews==1 && lab::historyDraws==1 && lab::draws==2,
           "Walking did not keep a usable prior panel");
    const auto passed=observe(session,behind);
    expect(passed.lit>.18f && passed.changed>.03f && passed.left!=passed.right,
           "Turning the headset behind during a walk lost stereo scenery");
    const auto facing=observe(session);
    expect(facing.left==native.left && facing.right==native.right,
           "Retained rear panel changed fresh front");
    auto jump=panel(lens,18,1.f);
    jump->camera.position[2]=46;
    std::atomic_store(&queuedBatch,std::move(jump));
    waitFor(session,[]{return lab::shown==18;},"Teleport not consumed");
    const auto jumped=observe(session,behind);
    expect(!lab::historyViews && !lab::historyDraws && !jumped.lit && !jumped.changed,
           "Camera jump retained old panels");
    // Reuse the live world camera between geometry packets. A camera
    // translation of 13 cm must match the earlier real headset lean.
    lab::followPosition=true;
    auto offset=panel(lens,19,1.f);
    offset->camera=world.sample().info.camera;
    offset->camera.position[0]-=.13f;
    offset->time=GetTickCount64()-30;
    std::atomic_store(&queuedBatch,std::move(offset));
    waitFor(session,[&]{return world.submit(ctx,session.bridge);},"Fresh position submission failed");
    waitFor(session,[]{return lab::shown==19;},"Position test panel did not load");
    const auto adjusted=observe(session);
    expect(adjusted.left==moved.left && adjusted.right==moved.right,
           "Live position and equivalent headset lean disagreed");
    lab::followPosition=false;
    const auto disabled=observe(session);
    expect(disabled.left==native.left && disabled.right==native.right,"Position toggle retained adjustment");

    // Shift the character's anchor by the same 13 cm as the XR lean.
    // In both eyes the scene must match the earlier direct translation.
    // The calibration panel stands at Fixed Mode's closest third-person
    // setting. Match its native center exactly before applying the lean.
    constexpr float seatBack=.85f,seatHeight=1.65f;
    lab::followAvatar=true;
    auto player=panel(lens,20,1.f);
    player->camera.position[1]=seatHeight;
    player->avatar={{.13f,0.f,seatBack},true};
    std::atomic_store(&queuedBatch,std::move(player));
    waitFor(session,[]{return lab::shown==20 && lab::avatarActive;},"Character anchor was not acquired");
    const auto followed=observe(session);
    expect(followed.left==moved.left && followed.right==moved.right,
           "Character anchor changed eye calibration");
    auto untracked=panel(lens,21,1.f);
    untracked->camera.position[1]=seatHeight;
    std::atomic_store(&queuedBatch,std::move(untracked));
    waitFor(session,[]{return lab::shown==21 && !lab::avatarActive;},"Missing avatar did not drop the anchor");
    const auto missing=observe(session);
    expect(missing.left==native.left && missing.right==native.right,"Unmatched avatar persisted into next scene");
    expect(!lab::shadowScenery && !lab::shadowLayers,"Shadow scenery enabled by default");
    auto walkingPanel=[&](unsigned id,float walk) {
        auto next=panel(lens,id,1.f);
        next->camera.position[1]=seatHeight;
        next->camera.position[2]=walk;
        next->avatar={{0.f,0.f,walk+seatBack},true};
        return next;
    };
    auto withShadow=[&](unsigned id,bool attach,float walk=0.f,float sourceOffset=0.f) {
        auto next=walkingPanel(id,walk);
        if(attach) {
            next->supplement.points={{-1,-1,-2},{0,1,-2},{1,-1,-2}};
            next->supplement.indices={0,1,2};
            next->supplementTime=next->time;
            next->supplementCamera=next->camera;
            next->supplementCamera.position[2]+=sourceOffset;
        }
        std::atomic_store(&queuedBatch,std::move(next));
        waitFor(session,[&]{return lab::shown==id && lab::avatarActive;},"Shadow test scene not ready");
    };
    withShadow(22,true);
    const auto off=observe(session,behind);
    expect(off.left==empty.left && off.right==empty.right && !lab::shadowLayers,
           "Unrequested shadow geometry reached the headset");
    lab::shadowScenery=true;
    withShadow(23,true);
    const auto caster=observe(session,behind);
    expect(lab::shadowLayers==1 && caster.left!=off.left && caster.right!=off.right &&
           caster.left!=caster.right,"Calibrated rear geometry did not reach both eyes");
    withShadow(24,false);
    const auto kept=observe(session,behind);
    expect(kept.left==caster.left && kept.right==caster.right && lab::shadowLayers==1,
           "Ordinary refresh lost valid shadow geometry");
    lab::followAvatar=false;
    waitFor(session,[]{return !lab::shadowLayers;},"Turning off Follow my character retained shadow scenery");
    const auto released=observe(session,behind);
    expect(released.left==off.left && released.right==off.right,"Shadow scenery persisted in ordinary view");
    lab::followAvatar=true;
    withShadow(25,true);
    expect(lab::shadowLayers==1,"Shadow scenery did not resume after a new capture");
    // Walk past a textured panel. A farther neutral triangle is the only
    // rear object when the rolling draw is suppressed. At 4 m the original
    // panel would fill the same grid cells as the previous walking test.
    for(unsigned i=1;i<=8;++i) withShadow(25+i,false,.5f*i);
    const auto clean=observe(session,behind);
    expect(lab::historyViews && lab::shadowLayers && clean.lit<passed.lit*.5f,
           "Rolling mesh trailed the active shadow layer");
    lab::shadowScenery=false;
    waitFor(session,[]{return !lab::shadowLayers;},"Shadow toggle kept old layer");
    const auto fallback=observe(session,behind);
    expect(fallback.lit>.18f && fallback.changed>.03f,"No rolling fallback with shadow disabled");
    lab::shadowScenery=true;
    withShadow(34,true,4.f,70.f);
    const auto distant=observe(session,behind);
    expect(!lab::shadowLayers && distant.left==fallback.left && distant.right==fallback.right,
           "Out-of-range shadow prevented rolling fallback");
    withShadow(35,true,4.f);
    expect(lab::shadowLayers==1,"Failed to resume fresh layer after fallback");
    // Losing only geometry freshness during a turn must stop publishing
    // steering inputs without acquiring a new world axis on the stale packet.
    settings.lockHeading=true;
    session.configure(settings);
    waitFor(session,[&]{return session.status().headingActive && lab::avatarActive &&
                      std::abs(lab::observerYaw.load())<.001f;},"Initial locked world yaw missing");
    auto turnedPacket=[&](unsigned id,bool stale) {
        auto p=panel(lens,id,0.f);
        p->camera.front[0]=1.f;
        p->camera.position[1]=seatHeight;
        p->camera.position[0]=-seatBack;
        p->avatar={{0,0,4},true};
        if(stale) p->time-=5000;
        std::atomic_store(&queuedBatch,std::move(p));
    };
    turnedPacket(36,true);
    waitFor(session,[]{return consumedBatch==36 && !lab::shown && !lab::avatarActive &&
                       !std::isfinite(lab::observerYaw.load());},"Stale pair retained published yaw");
    turnedPacket(37,false);
    waitFor(session,[]{return lab::shown==37 && lab::avatarActive;},"Turned pair failed to resume");
    expect(std::abs(lab::observerYaw.load())<.001f,"Stall recentered the locked world yaw");
    settings.immersive=false;
    session.configure(settings);
    waitFor(session,[]{return !lab::shown && !lab::avatarActive && fake::lastFrame().layer==fake::Layer::Mono;},
            "Screen mode retained walking output");
    settings.immersive=true;
    session.configure(settings);
    waitFor(session,[]{return fake::lastFrame().layer==fake::Layer::Projection;},
            "Screen did not return to projection");
    expect(!lab::shown && !lab::avatarActive,"Screen restored expired walking geometry");
    Sleep(20); // The capture clock is quantized to the Windows tick.
    turnedPacket(38,false);
    waitFor(session,[]{return lab::shown==38 && lab::avatarActive;},"Menu resume failed");
    expect(std::abs(lab::observerYaw.load())<.001f,"Menu resume changed locked world yaw");
    observe(session); // Restore the original headset pose before explicit recenter.
    session.recenter();
    waitFor(session,[]{return lab::avatarActive && std::abs(lab::observerYaw.load()+1.5707963f)<.001f;},
            "Explicit recenter did not adopt the new world yaw");
    settings.lockHeading=false;
    session.configure(settings);
    withShadow(39,false,4.f);
    expect(std::abs(lab::observerYaw.load())<.001f,"Unlocked view retained the turning anchor");
    settings.lockHeading=settings.desk=true;
    session.configure(settings);
    lab::shadowScenery=false;
    waitFor(session,[&]{return session.status().headingActive && !lab::shadowLayers;},
            "Desk camera test did not acquire the observer");
    auto desk=[&](float angle,DeskDrag drag,float expectedYaw) {
        return deskFrame(session,device,ctx,world.sample(),angle,drag,expectedYaw);
    };
    const auto straight=desk(0.f,DeskDrag::Follow,0.f);
    auto late=walkingPanel(40,4.f);
    const auto left=desk(.55f,DeskDrag::Follow,-.55f);
    const auto right=desk(-.65f,DeskDrag::Follow,.65f);
    expect(lab::shown==39 && straight.lit>.18f && straight.left!=left.left &&
           straight.right!=left.right && left.left!=right.left && left.right!=right.right,
           "Fixed-head desk turns failed to rotate both eyes between geometry packets");
    const auto freeLook=desk(1.1f,DeskDrag::FreeLook,.65f);
    expect(freeLook.left==right.left && freeLook.right==right.right,
           "Left look rotated the desk view");
    desk(.4f,DeskDrag::Follow,-.4f);
    std::atomic_store(&queuedBatch,std::move(late));
    waitFor(session,[]{return lab::shown==40;},"Delayed desk geometry was not presented");
    observe(session);
    expect(lab::avatarActive && std::abs(lab::observerYaw.load()+.4f)<.001f,
           "Older material camera rewound the live desk heading");
    std::puts("PASS: fixed-head stereo desk turns, left look and late geometry.");
    // The map may open while a complete batch is still being imported.
    // Retire the old sequence, but never present it or roll it into the next.
    lab::mapThrough=41;
    lab::mapPauseTime=GetTickCount64();
    waitFor(session,[]{return !lab::shown && !lab::avatarActive;},"Map did not hide the old view");
    std::atomic_store(&queuedBatch,walkingPanel(41,4.f));
    waitFor(session,[]{return consumedBatch==41;},"Old map capture did not retire");
    observe(session);
    expect(!lab::shown && !lab::avatarActive,"A late pre-map pair became visible");
    std::atomic_store(&queuedBatch,walkingPanel(42,8.f));
    waitFor(session,[]{return lab::shown==42 && lab::avatarActive;},"Fresh map geometry did not resume");
    expect(!lab::historyViews && !lab::historyDraws && !lab::shadowLayers,
           "A pre-map layer survived in new geometry");
    std::puts("PASS: map pause retires late stereo pairs and resumes with fresh geometry.");
#ifdef GW2VR_TEST_HANDOFF
    // Inject a *finished* source packet at xrEndFrame, after both eyes.
    // It must enter the asynchronous importer before xrWaitFrame, yet
    // cannot change which geometry was submitted for the previous pair.
    static std::shared_ptr<CapturedBatch> delivery;
    static std::atomic<unsigned> lastSubmitted{},nextSubmitted{};
    unsigned nextPair[2]{};
    for(unsigned sampleNo=0;sampleNo<12;++sampleNo) {
        const bool early=sampleNo%2!=0;
        // Same renderer and scene in both cases. The test session also
        // draws an explicitly requested lab pair when auto mode is off.
        session.selectGeometry(early);
        observe(session);
        observe(session);
        const unsigned sequence=43+sampleNo;
        delivery=walkingPanel(sequence,8.f+.05f*float(sequence-42));
        nextSubmitted=0;
        fake::onNextPair([] {
            lastSubmitted=consumedBatch.load();
            std::atomic_store(&queuedBatch,std::move(delivery));
            fake::onNextPair([] {nextSubmitted=consumedBatch.load();});
        });
        waitFor(session,[&]{return lab::shown==sequence && consumedBatch==sequence && nextSubmitted!=0;},
                "Late packet never reached both eyes");
        const auto stats=lab::surfaceReport.load();
        expect(lastSubmitted==sequence-1 && stats.id==sequence && stats.prefetched==early && importedBatch==sequence,
               "Late geometry was adopted before submission or imported at the wrong boundary");
        expect(nextSubmitted==sequence-1 || (early && nextSubmitted==sequence),"Unexpected next pair");
        nextPair[early]+=nextSubmitted==sequence;
        const auto seen=observe(session);
        expect(seen.left!=seen.right,"Early import did not preserve the stereo boundary");
    }
    static std::atomic<unsigned> during{};
    unsigned nextDuring=0;
    for(unsigned sequence=55;sequence<61;++sequence) {
        delivery=walkingPanel(sequence,8.f+.05f*float(sequence-42));
        nextSubmitted=0;
        fake::onNextWait([] {
            // Publish *inside* xrWaitFrame. No import could have started at
            // xrEndFrame, and we can check the previous pair is unchanged.
            const auto seq=delivery->sequence;
            publishBatch(std::move(delivery));
            const auto end=GetTickCount64()+180;
            while(importedBatch.load()!=seq && GetTickCount64()<end) Sleep(1);
            if(importedBatch==seq && consumedBatch==seq-1 && lab::shown==seq-1) ++during;
            fake::onNextPair([] {nextSubmitted=consumedBatch.load();});
        });
        waitFor(session,[&]{return lab::shown==sequence && consumedBatch==sequence && nextSubmitted!=0;},
                "Packet missed the display wait");
        const auto stats=lab::surfaceReport.load();
        expect(stats.id==sequence && stats.prefetched && during==sequence-54,
               "Publication during xrWaitFrame missed import or broke the prior pair");
        nextDuring+=nextSubmitted==sequence;
        const auto seen=observe(session);
        expect(seen.left!=seen.right,"Import during the wait broke stereo");
    }
    std::printf("PASS: imported during wait %u/6, submitted on following pair %u/6.\n",during.load(),nextDuring);
    // Publish just after xrWaitFrame has returned. Building this new
    // scene cannot affect the pair already due for submission.
    static std::atomic<unsigned> lateImported{},lateShown{};
    for(unsigned seq=61;seq<=66;++seq) {
        delivery=walkingPanel(seq,8.f+.05f*float(seq-42));
        lateImported=lateShown=0;
        fake::onNextBegin([] {
            publishBatch(std::move(delivery));
            fake::onNextPair([] {
                lateImported=importedBatch.load();
                lateShown=lab::shown.load();
            });
        });
        waitFor(session,[&]{return lab::shown==seq && consumedBatch==seq && lateShown!=0;},
                "A packet delivered at frame begin never reached both eyes");
        const auto stats=lab::surfaceReport.load();
        expect(lateShown==seq-1 && lateImported==seq-1 && importedBatch==seq &&
               stats.id==seq && stats.prefetched,
               "Resource upload ran ahead of the stereo pair already due");
        const auto seen=observe(session);
        expect(seen.left!=seen.right,"Late packet changed only one eye");
    }
    std::puts("PASS: 6 late uploads deferred until both eyes submitted, then adopted.");
    session.selectGeometry(false);
    std::printf("PASS: submitted on the immediately following pair, ordinary import %u/6, early import %u/6.\n",
                nextPair[0],nextPair[1]);
#endif
    // A GPU-bound run delivered scenes after the normal steering deadline.
    // Re-render head poses while the stream advances, without authorizing a
    // late cursor, stale heading, a pre-map capture or a startup shortcut.
    lab::SceneContinuity stream;
    auto arrivalLate=[&](uint64_t world,uint64_t shot,uint64_t accepted,uint64_t now,bool current=true) {
        return stream.bridge(current,world,now-shot>650,shot,accepted,now);
    };
    expect(!arrivalLate(2,100,840,850) && !arrivalLate(2,850,900,901) &&
           arrivalLate(2,880,1568,1569) && arrivalLate(2,880,1568,2567) &&
           !arrivalLate(2,880,1568,2568) && !arrivalLate(2,2000,2690,2691),
           "A stalled stream never expired or a cold late packet armed presentation");
    expect(!arrivalLate(3,3000,3010,3011) && arrivalLate(3,3015,4400,5014) &&
           !arrivalLate(3,3015,4400,5015),"Capture age was renewed at adoption");
    expect(!arrivalLate(3,5100,5110,5111) && !arrivalLate(4,5200,6000,6010) &&
           !arrivalLate(3,5200,6000,6011),"Late packets crossed world generations");
    expect(!arrivalLate(5,6200,6210,6211) && !arrivalLate(5,6215,7050,7051,false) &&
           !arrivalLate(5,6215,7050,7052),"Late packet survived a gap or a map");
    session.selectGeometry(true);
    lab::staleAfterMs=650;
    std::atomic_store(&queuedBatch,walkingPanel(70,8.f));
    waitFor(session,[]{return lab::shown==70 && lab::avatarActive;},"Late display test was not armed");
    observe(session);
    const int nFlat=fake::monoFrames();
    for(unsigned seq=71;seq<=73;++seq) {
        auto pressure=walkingPanel(seq,8.f);
        pressure->time-=850;
        std::atomic_store(&queuedBatch,std::move(pressure));
        waitFor(session,[&]{return consumedBatch==seq;},"A late packet jammed the stream");
        const auto a=observe(session),b=observe(session,{.16f,.05f});
        expect(lab::shown==seq && !lab::avatarActive && !std::isfinite(lab::observerYaw.load()) &&
               a.left!=a.right && b.left!=b.right && a.left!=b.left && b.right!=a.right &&
               fake::monoFrames()==nFlat,"Late display went flat, lost head tracking or steered from stale geometry");
    }
    std::atomic_store(&queuedBatch,walkingPanel(74,8.f));
    waitFor(session,[]{return lab::shown==74 && lab::avatarActive;},"Fresh geometry did not rearm normal input");
#ifdef GW2VR_TEST_HANDOFF
    // A runtime which blocks in EndFrame can overlap a small packet's
    // CPU build with that wait. Neither eye may adopt it until next pair.
    fake::paceOnEnd(true);
    unsigned launched=0,readyNext=0;
    for(unsigned seq=75;seq<87;++seq) {
        delivery=walkingPanel(seq,8.f);
        lateImported=lateShown=nextSubmitted=0;
        fake::onNextBegin([] {
            publishBatch(std::move(delivery));
            fake::onNextPair([] {
                lateImported=importedBatch.load();
                lateShown=lab::shown.load();
                fake::onNextPair([] {nextSubmitted=consumedBatch.load();});
            });
        });
        waitFor(session,[&]{return lab::shown==seq && consumedBatch==seq && nextSubmitted!=0;},
                "A packet was lost across a blocked submission");
        const bool ran=lateImported==seq;
        expect(lateShown==seq-1 && (lateImported==seq-1 || ran) &&
               (nextSubmitted==seq-1 || nextSubmitted==seq),
               "An early packet changed the current stereo pair");
        launched+=ran;
        readyNext+=ran && nextSubmitted==seq;
    }
    fake::paceOnEnd(false);
    std::printf("End-paced launches %u/12, immediately following pair %u.\n",launched,readyNext);
    expect(launched && readyNext,"No overlap with a blocked EndFrame");
#endif
    // A scene drawn half a metre from where the camera says it is.
    unsigned scene=100;
    const auto send=[&](bool disputed) {
        auto p=walkingPanel(++scene,8.f);
        // Off to one side of the character, so the picture moves too.
        if(disputed) p->camera.position[0]+=.5f;
        p->evidence.fit.conflict=disputed;
        const auto id=scene;
        std::atomic_store(&queuedBatch,std::move(p));
        waitFor(session,[&]{return importedBatch==id && (lab::shown==id || lab::surfaceReport.load().id!=id);},
                "A disputed scene blocked the producer");
        // The import is acknowledged before a slow build is adopted.
        const auto until=GetTickCount64()+400;
        while(lab::shown!=id && GetTickCount64()<until) Sleep(2);
        return lab::shown==id;
    };
    {
        // Shown as it is by default, and still counted for the log.
        expect(!lab::withholdDisputed && send(false),"Disputed scenes are withheld by default");
        const auto usual=observe(session);
        unsigned conflicts=0,withheld=0,serial=session.status().pacing.serial,adoptions=0;
        float builder=0,longestBuild=0,longestAdopt=0;
        for(unsigned i=0;i<4;++i) expect(send(true),"A disputed scene was withheld by default");
        const auto shifted=observe(session);
        expect(shifted.left!=usual.left && shifted.right!=usual.right,"The disputed scene was not the one on display");
        // One window lasts five seconds and needs a live view until its end.
        for(const auto until=GetTickCount64()+15000;!conflicts && GetTickCount64()<until;Sleep(60)) {
            expect(send(false),"Undisputed scene withheld");
            const auto window=session.status().pacing;
            if(window.serial==serial) continue;
            serial=window.serial;
            conflicts=window.evidence.fit.conflict;withheld=window.evidence.fit.withheld;
            adoptions=window.adoptions;builder=window.averageImport.build;
            longestBuild=window.maxImport.build;longestAdopt=window.maxImport.adopt;
        }
        std::printf("Disputed %u, withheld %u. Scenes taken into use %u, builder mean %.2f peak %.2f ms, longest hand-over %.2f ms.\n",
                    conflicts,withheld,adoptions,builder,longestBuild,longestAdopt);
        expect(conflicts && conflicts<=4 && !withheld,"Disputed scenes are missing from the log");
        // The builder's own time is part of the hand-over it belongs to.
        expect(adoptions && builder>0 && longestBuild>=builder && longestBuild<=longestAdopt,
               "The builder's own time is missing from the log");
        std::puts("PASS: disputed scenes are shown and counted by default.");
    }
    // With the switch on keep the previous pair, but never for more than
    // two scenes in a row.
    lab::withholdDisputed=true;
    expect(send(false),"Undisputed scene withheld");
    const auto agreed=observe(session);
    expect(send(false) && !send(true),"Disputed scene was displayed");
    const auto keptPair=observe(session);
    expect(keptPair.left==agreed.left && keptPair.right==agreed.right && lab::avatarActive,
           "Withholding a scene changed the previous pair");
    unsigned shownScenes=0,skipped=0;
    for(unsigned i=0;i<12;++i) {
        if(send(true)) {++shownScenes;skipped=0;}
        else expect(++skipped<2 && !shownScenes,"A lasting dispute froze the view");
    }
    const auto newer=observe(session);
    expect(shownScenes>=11 && newer.left!=agreed.left,"Disputed scenes never reached the display");
    expect(send(false) && !send(true) && send(false),"Later dispute was not withheld");
    std::printf("PASS: disputed scene withheld, then %u of 12 shown.\n",shownScenes);
    {
        // A withheld scene is progress for the steering, not a new picture.
        expect(send(false),"Undisputed scene withheld");
        const auto earlier=lab::surfaceReport.load();
        Sleep(20);
        expect(!send(true),"Disputed scene was displayed");
        waitFor(session,[&]{return lab::surfaceReport.load().progressedAt!=earlier.progressedAt;},
                "A withheld scene did not count as progress");
        const auto after=lab::surfaceReport.load();
        expect(earlier.progressedAt==earlier.adoptedAt && after.id==earlier.id && after.adoptedAt==earlier.adoptedAt &&
               after.progressedAt>earlier.progressedAt,"A withheld scene renewed the age of the picture");
        const auto now=after.progressedAt+249;
        expect(CameraDrive::progressAge(now,after.progressedAt,400)<=250 && CameraDrive::progressAge(now,after.adoptedAt,400)>250 &&
               CameraDrive::progressAge(now,after.progressedAt,651)>250,"One withheld scene stopped the steering");
        std::puts("PASS: a withheld scene keeps the steering alive.");
    }
    {
        // The scene adopted just before takes long to free. The withheld one
        // may not be freed on the headset thread instead.
        static std::atomic<DWORD> display{},freed{};
        static std::atomic<bool> freeing{},busy{};
        fake::onNextPair([] {display=GetCurrentThreadId();});
        waitFor(session,[]{return display!=0;},"No headset thread");
        const auto watched=[](std::shared_ptr<CapturedBatch> p,void (*gone)()) {
            auto* raw=p.get();
            return std::shared_ptr<CapturedBatch>(raw,[p=std::move(p),gone](CapturedBatch*) mutable {gone();p.reset();});
        };
        lab::shadowScenery=true;
        auto slow=walkingPanel(++scene,8.f);
        slow->supplement.points={{-1,-1,-2},{0,1,-2},{1,-1,-2}};
        slow->supplement.indices={0,1,2};
        slow->supplementTime=slow->time;slow->supplementCamera=slow->camera;
        std::atomic_store(&queuedBatch,watched(std::move(slow),[] {freeing=true;Sleep(600);freeing=false;}));
        waitFor(session,[&]{return lab::shown==scene && freeing;},"The adopted scene was not handed over");
        auto next=walkingPanel(++scene,8.f);
        next->evidence.fit.conflict=1;
        std::atomic_store(&queuedBatch,watched(std::move(next),[] {busy=freeing.load();freed=GetCurrentThreadId();}));
        waitFor(session,[]{return freed!=0;},"The withheld scene was never freed");
        expect(lab::shown==scene-1 && busy,"The scene was not withheld during the cleanup");
        expect(freed!=display,"A withheld scene was freed on the headset thread");
        lab::shadowScenery=false;
        waitFor(session,[]{return !lab::shadowLayers && !freeing;},"Shadow layer or cleanup left over");
        std::puts("PASS: a withheld scene is freed in the background.");
    }
    lab::withholdDisputed=false;
    auto expiredScene=walkingPanel(187,8.f);
    expiredScene->time-=3000;
    std::atomic_store(&queuedBatch,std::move(expiredScene));
    waitFor(session,[]{return consumedBatch==187 && !lab::shown && !lab::avatarActive;},
            "Geometry beyond the display deadline did not retire");
    {
        // The limit alone. It lasts until the first scene of ordinary age.
        lab::BackgroundAge b;
        expect(b.limit(false,650,900,1000)==650 && b.limit(true,650,900,1010)==1500 &&
               b.limit(false,650,900,1300)==1500 && b.limit(false,650,640,1310)==650 &&
               b.limit(false,650,900,1320)==650,"Wrong display limit around a return to the game");
        b.limit(true,650,900,2000);
        expect(b.limit(false,650,900,3999)==1500 && b.limit(false,650,900,4000)==650 &&
               b.limit(true,2000,900,5000)==2000,"The background limit never ended or shortened a longer one");
    }
    // The game goes to the background. No scene is current any more, so the
    // bridge above cannot help, and scenes keep arriving a second late.
    auto older=[&](unsigned seq) {
        auto scene=walkingPanel(seq,8.f);
        scene->time-=1100;
        std::atomic_store(&queuedBatch,std::move(scene));
        waitFor(session,[&]{return consumedBatch==seq;},"A background packet jammed the stream");
    };
    older(88);
    expect(!lab::shown && !lab::avatarActive,"An old scene went live in the foreground");
    const HWND stand=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"",WS_POPUP,0,0,64,64,nullptr,nullptr,nullptr,nullptr);
    expect(stand!=nullptr,"No stand-in for the game window");
    session.gameWindow(stand); // never in front, so the game counts as unfocused
    waitFor(session,[&]{return session.focus().lost && lab::backgroundGame;},"Lost focus was not noticed");
    for(unsigned seq=89;seq<=91;++seq) {
        older(seq);
        expect(lab::shown==seq && !lab::avatarActive && !std::isfinite(lab::observerYaw.load()),
               "A background scene was refused or steered from old geometry");
    }
    session.gameWindow(nullptr);
    waitFor(session,[&]{return !session.focus().lost && !lab::backgroundGame;},"The return was not noticed");
    older(92);
    expect(lab::shown==92 && !lab::avatarActive,"The view flipped between the return and the first fresh scene");
    std::atomic_store(&queuedBatch,walkingPanel(93,8.f));
    waitFor(session,[]{return lab::shown==93 && lab::avatarActive;},"Input did not return with a fresh scene");
    DestroyWindow(stand);
    std::puts("PASS: scenes 1.1 s old stay on display in the background, without input, and normal limits return.");
    session.selectGeometry(false);
    lab::staleAfterMs=4000;
    std::puts("PASS: head tracking through late captures, independent input cutoff, bounded expiry and recovery.");
    session.bridge.reset();
    waitFor(session,[]{return !lab::avatarActive && !std::isfinite(lab::observerYaw.load());},
            "World loss retained the previous heading");
    lab::discard=true;
    waitFor(session,[]{return !lab::shown && !lab::draws && !lab::ageMs && !lab::hasLighting && !lab::shadowLayers &&
                       !lab::avatarActive && !std::isfinite(lab::observerYaw.load());},
            "Closing material test retained private display state");
    lab::followAvatar=lab::shadowScenery=false;
    waitFor(session,[&]{return world.submit(ctx,session.bridge);},"Live view did not return after world change");
    const auto closed=observe(session);
    expect(closed.left==before.left && closed.right==before.right,
           "Closing material test failed to restore the live view");
    for(int pass=0;pass<2;++pass) {
        waitFor(session,[]{return lab::retired.load();},"Display did not acknowledge capture shutdown");
        lab::mapThrough=consumedBatch=importedBatch=0;
        lab::mapPauseTime=0;
        lab::followAvatar=lab::show=true;
        lab::discard=false;
        std::atomic_store(&queuedBatch,walkingPanel(1,0.f));
        waitFor(session,[]{return lab::shown==1 && lab::avatarActive;},"Same-session geometry restart failed");
        auto again=observe(session);
        expect(again.left!=again.right && !lab::historyViews,"Restart retained old layers or lost stereo");
        lab::retired=false;
        lab::discard=true;
    }
    waitFor(session,[]{return lab::retired && !lab::shown && !lab::draws;},"Restarted eyes failed to retire");
    std::puts("PASS: consecutive geometry restarts within a single OpenXR session.");
    session.requestStop();
    session.join();
    expect(!session.active() && !session.status().error && fake::valid() && fake::clean(),
           "Session failed to shut down cleanly");
    std::printf("PASS: panel coverage %.3f, eye difference %.3f, courtyard restored, rear coverage %.3f -> %.3f.\n",
                native.lit,native.changed,empty.lit,rear.lit);
    // The new order of taking the headset's picture (LateImage.h) under the
    // rules of OpenXR, with pictures that come late, and with one that never
    // comes: VR ends as it always did then, and the old order holds from there on.
    fake::reset(id);
    LiveSwitch::set("late-alternate",false);LiveSwitch::set("late-image",true);
    const auto begin=[&](Session& xr) {
        xr.start(id,settings);
        waitFor(xr,[&]{return xr.capturing();},"Session for the order of pictures did not start");
        waitFor(xr,[&]{return world.submit(ctx,xr.bridge);},"World for the order of pictures was not received");
        lab::mapThrough=consumedBatch=importedBatch=0;
        lab::mapPauseTime=0;
        lab::followAvatar=lab::show=true;
        lab::discard=false;
        xr.selectGeometry(true);
        std::atomic_store(&queuedBatch,walkingPanel(1,0.f));
        waitFor(xr,[]{return lab::shown==1;},"No world for the order of pictures");
    };
    const auto end=[&](Session& xr) {
        lab::discard=true;
        if(xr.active()) waitFor(xr,[]{return lab::retired && !lab::shown;},"The eyes did not retire");
        xr.requestStop();xr.join();
    };
    {
        Session xr;
        begin(xr);
        fake::holdImages(3);
        const auto pairs=fake::projectionFrames();
        waitFor(xr,[&]{return fake::projectionFrames()>pairs+20;},"Late pictures stopped the eyes");
        expect(LateImage::late() && !LateImage::failed(),"The new order did not run");
        const auto shown=observe(xr);
        LiveSwitch::set("late-image",false);
        waitFor(xr,[]{return !LateImage::late();},"The order did not change");
        const auto usual=observe(xr);
        expect(shown.left==usual.left && shown.right==usual.right && shown.left!=shown.right,"The order of taking the picture changed the eyes");
        LiveSwitch::set("late-image",true);
        waitFor(xr,[]{return LateImage::late();},"The order did not change back");
        // Another kind of headset software: 72 pictures a second given out by
        // xrWaitFrame, and a chain that hands out the same picture every time.
        fake::refreshEvery(14);fake::repeatImage(true);
        const auto other=fake::projectionFrames();
        waitFor(xr,[&]{return fake::projectionFrames()>other+20;},"The new order stopped on another headset software");
        const auto there=observe(xr);
        expect(there.left==shown.left && there.right==shown.right,"The new order changed the eyes on another headset software");
        fake::refreshEvery(0);fake::repeatImage(false);
        fake::refuseImageAfter(3);
        const auto until=GetTickCount64()+10000;
        while(!xr.status().error && GetTickCount64()<until) Sleep(2);
        expect(xr.status().error && LateImage::failed(),"A picture that never came was not noticed");
        fake::holdImages(0);
        end(xr);
        expect(!xr.active() && fake::valid(),"VR did not end cleanly after a picture that never came");
    }
    fake::reset(id);
    {
        Session xr;
        begin(xr);
        expect(!LateImage::late(),"The new order was used again after it had failed");
        end(xr);
        expect(!xr.status().error && fake::valid() && fake::clean(),"The session after a failure did not end cleanly");
    }
    // The display time the headset software tells, and every way of not telling it.
    for(const auto kind:{fake::Clock::Seven,fake::Clock::Error,fake::Clock::Zero,fake::Clock::Over,fake::Clock::NoFunction,fake::Clock::Absent}) {
        fake::reset(id);fake::displayClock(kind);
        cardLedger.clear();
        Session xr;
        xr.start(id,settings);
        waitFor(xr,[&]{return xr.capturing();},"Session with a display clock did not start");
        const auto shown=fake::frames();
        waitFor(xr,[&]{return fake::frames()>shown+20;},"The display clock stopped the headset");
        xr.requestStop();xr.join();
        const auto told=cardLedger.take();
        std::printf("Display clock %d: told %u times, %.2f refreshes ahead.\n",int(kind),told.told,told.period>0?told.ahead/told.period:0.f);
        expect(kind==fake::Clock::Seven?told.told>10 && std::abs(told.ahead/told.period-7)<.01f:!told.told,"The display time was told wrongly");
        expect(!xr.status().error && fake::valid() && fake::clean(),"A display clock ended the session");
    }
    fake::displayClock(fake::Clock::Absent);
    LateImage::forget();
    LiveSwitch::set("late-image",false);LiveSwitch::set("late-alternate",true);
    std::puts("PASS: pictures taken late, held back and refused; the same eyes, and the old order after a failure.");
}
#ifdef GW2VR_TEST_HEAD
#include "HeadThreadScene.inl"
#else
#include "OrderScene.inl"
#endif
} // namespace

int main(int argc,char** argv) try {
#ifdef GW2VR_TEST_HEAD
    if(argc==2 && !std::strcmp(argv[1],"--camera-turns")) {
        head::travelLimit();head::fromNativeDepth();head::nativeTurns();head::unevenTurns();
        return 0;
    }
#else
    const bool order=argc>1 && !std::strcmp(argv[argc-1],"--lit-order");
    if(order) --argc;
#endif
    // Both devices submit while a third thread prepares the scene. With a
    // single processor the highest-priority XR loop can starve the builder
    // until shutdown, even with a single four-vertex panel.
#ifdef GW2VR_TEST_HEAD
    const auto devices=vr::test::Devices::separateWorld;
#else
    const auto devices=vr::test::Devices::paired;
#endif
    const bool warp=vr::test::software(argc,argv,devices);
    mapIdentity();
    {
        using namespace vr;
        std::promise<void> signal,finish;
        auto gate=finish.get_future().share();
        auto begun=signal.get_future();
        std::atomic<unsigned> done=0;
        {
            lab::RetiredBatch retired;
            std::shared_ptr<CapturedBatch> first(new CapturedBatch,[&](CapturedBatch* b) {
                signal.set_value();
                gate.wait_for(std::chrono::seconds(2));
                ++done;
                delete b;
            });
            retired.handoff(std::move(first));
            begun.wait();
            const bool busy=!retired.ready();
            std::shared_ptr<CapturedBatch> second(new CapturedBatch,[&](CapturedBatch* b){++done;delete b;});
            retired.handoff(std::move(second));
            const bool bounded=done==1;
            finish.set_value();
            expect(busy && bounded,"Retirement missed an active release or queued more than one old packet");
        }
        expect(done==2,"Capture survived teardown");
        std::puts("PASS: bounded off-thread scene retirement.");
    }
    vr::ComPtr<ID3D11Device> device;
    vr::ComPtr<ID3D11DeviceContext> ctx;
    if(!vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&ctx) ||
       device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) {
        std::puts("Skipping lab test. The selected driver needs D3D11 feature level 11.");
        return 77;
    }
#ifdef GW2VR_TEST_HEAD
    head::run(device.Get(),ctx.Get());
    return 0;
#else
    if(order) {
        orderScene::run(device.Get(),ctx.Get());
        return 0;
    }
#endif
    walkingPosition();
    shadowRenewal();
    run(device.Get(),ctx.Get());
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
