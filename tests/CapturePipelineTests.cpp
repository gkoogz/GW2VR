// Production capture path on a software device. A held-back completion stands
// in for a busy GPU. Nothing here waits for the GPU inside a simulated frame.
#include "DrawSurvey.h"
#include "DrawFixture.h"
#include "TestDevice.h"
#include "LiveSwitch.h"
#include <algorithm>
#include <cstdio>
#include <type_traits>

namespace {
using Microsoft::WRL::ComPtr;
using drawfixture::Fixture;
using drawfixture::compile;
using drawfixture::expect;
using drawfixture::fixtureCount;
using drawfixture::height;
using drawfixture::width;
static_assert(!std::is_convertible_v<vr::CaptureRing*,vr::DrawBatch*>,
              "A draw callback must choose a lane through the ring");
struct Game {
    ComPtr<ID3D11Device> gpu;
    std::unique_ptr<Fixture> scene;
    ComPtr<ID3D11Texture2D> canvas,tile;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11PixelShader> pixel;
    vr::CaptureRing& batch=drawsurvey::graphics().batch;
    Game() {
        expect(vr::test::create(true,nullptr,D3D11_CREATE_DEVICE_SINGLETHREADED,&gpu,nullptr),"Software device");
        scene=std::make_unique<Fixture>(gpu.Get());
        auto& f=*scene;
        f.registerInputs(batch);
        auto code=compile("Texture2D<float4> tex:register(t0); SamplerState samp:register(s0);"
            "float4 main(float4 p:SV_Position):SV_Target{return tex.Sample(samp,p.xy/64);}","ps_5_0");
        expect(SUCCEEDED(gpu->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&pixel)),"Material");
        batch.pixel(pixel.Get(),code->GetBufferPointer(),code->GetBufferSize());
        D3D11_TEXTURE2D_DESC d{};
        d.Width=d.Height=d.ArraySize=d.MipLevels=d.SampleDesc.Count=1;
        d.BindFlags=D3D11_BIND_SHADER_RESOURCE;d.Format=DXGI_FORMAT_R8G8B8A8_UNORM;
        const UINT texel=0xff80a0c0;
        const D3D11_SUBRESOURCE_DATA initial{&texel,4,0};
        expect(SUCCEEDED(gpu->CreateTexture2D(&d,&initial,&tile)) &&
               SUCCEEDED(gpu->CreateShaderResourceView(tile.Get(),nullptr,&view)),"Texture");
        d.Width=width;d.Height=height;d.BindFlags=D3D11_BIND_RENDER_TARGET;
        expect(SUCCEEDED(gpu->CreateTexture2D(&d,nullptr,&canvas)) &&
               SUCCEEDED(gpu->CreateRenderTargetView(canvas.Get(),nullptr,&target)),"World color");
        D3D11_SAMPLER_DESC sd{};
        sd.AddressU=sd.AddressV=sd.AddressW=D3D11_TEXTURE_ADDRESS_CLAMP;
        sd.MaxAnisotropy=1;sd.ComparisonFunc=D3D11_COMPARISON_NEVER;
        expect(SUCCEEDED(gpu->CreateSamplerState(&sd,&sampler)),"Sampler");
        for(unsigned i=0;i<2;++i) f.ctx->DrawIndexed(fixtureCount,3+i*fixtureCount,1);
        f.ctx->PSSetShader(pixel.Get(),nullptr,0);
        f.ctx->PSSetSamplers(0,1,sampler.GetAddressOf());
        f.ctx->PSSetShaderResources(0,1,view.GetAddressOf());
        f.ctx->OMSetRenderTargets(1,target.GetAddressOf(),nullptr);
        drawsurvey::arming.store(f.ctx.Get());
        drawsurvey::renderThread=GetCurrentThreadId();
        drawsurvey::phase=drawsurvey::Phase::Off;
    }
    ~Game() {
        drawsurvey::arming.store(nullptr);
        batch.cancelCapture();
        batch.join();
        vr::takeBatch();
        batch.resetCapture();
        batch.finish();
        vr::lab::sceneSlots=false;
        vr::test::sceneDelayMs=0;
    }
    void draws() {
        for(unsigned i=0;i<3;++i) batch.sample(scene->ctx.Get(),scene->vs.Get(),fixtureCount,3+(i%2)*fixtureCount,1);
    }
    void calibrate() {
        vr::takeBatch();
        vr::consumedBatch=vr::importedBatch=0;
        expect(batch.arm(gpu.Get(),true),"Calibration");
        draws();
        batch.opaque(scene->moment);
        batch.post(scene->ctx.Get());
        scene->waitHost();
        batch.post(scene->ctx.Get());
        batch.join();
        auto first=vr::takeBatch();
        expect(first && first->sequence==1 && first->mesh.parts.size()==3,"No calibration");
        expect(first->gpuDoneAt==0,"A calibration has no live completion signal");
        vr::consumedBatch=1;
    }
    void record(float x) {
        scene->camera.position[0]=x;
        draws();
        batch.opaque(scene->moment);
        auto world=scene->moment;
        world.moment=good_render::MOMENT_WORLD_FINISHED;
        batch.world(world);
        batch.advance(world,true);
    }
    // One of the game's own draws passing through the production hook.
    void draw() {drawsurvey::inspect(scene->ctx.Get(),6,0,0);}
    void interfaceDraw() {drawsurvey::inspect(scene->ctx.Get(),6,0,0,0,0,true);}
    void state() {
        auto* c=scene->ctx.Get();
        ComPtr<ID3D11VertexShader> vs;ComPtr<ID3D11PixelShader> ps;
        ComPtr<ID3D11RenderTargetView> rt;ComPtr<ID3D11Buffer> ib,cb;
        ComPtr<ID3D11ShaderResourceView> srv;ComPtr<ID3D11InputLayout> il;
        DXGI_FORMAT format{};UINT offset{};
        c->VSGetShader(&vs,nullptr,nullptr);c->PSGetShader(&ps,nullptr,nullptr);
        c->OMGetRenderTargets(1,&rt,nullptr);c->IAGetIndexBuffer(&ib,&format,&offset);
        c->VSGetConstantBuffers(0,1,&cb);c->PSGetShaderResources(0,1,&srv);c->IAGetInputLayout(&il);
        expect(vs==scene->vs && ps==pixel && rt==target && ib==scene->indices && offset==2 &&
               cb==scene->constants && srv==view && il==scene->layout,"Picking up a scene changed the game's state");
    }
};
void earlyPickup() {
    vr::CompletionSignal::refuse=false;
    Game g;
    g.calibrate();
    vr::scenePipeline.take();
    vr::test::sceneDelayMs=0;
    const auto waiting=[&]{return !std::strcmp(g.batch.stage(),"waiting for GPU fence");};
    for(unsigned i=2;i<=9;++i) {
        expect(g.batch.refresh(g.gpu.Get()),"Refresh");
        expect(!g.batch.ready(),"An empty capture is ready");
        // From the fourth scene on the GPU needs 40 ms longer than both
        // checks that exist without the completion signal.
        vr::test::sceneDelayMs=40;
        g.record(float(i));
        expect(!vr::takeBatch(),"Scene published before its GPU work ended");
        if(i>3) {
            drawsurvey::afterBridge();
            for(unsigned k=0;k<20;++k) g.draw();
            expect(!g.batch.ready() && waiting(),"The simulated GPU delay was ignored");
        }
        const auto start=GetTickCount64();
        while(!g.batch.ready()) {
            expect(GetTickCount64()-start<4000,"The completion signal never arrived");
            Sleep(1);
        }
        // Effects and the interface follow the opaque world. None of their
        // draws takes the scene.
        drawsurvey::afterOpaque=true;
        for(unsigned k=0;k<20;++k) {g.draw();g.interfaceDraw();}
        expect(g.batch.ready() && waiting(),"A scene was read between the game's interface draws");
        drawsurvey::afterOpaque=false;
        // No bridge, no PostRender and no world callback: only a draw.
        if(i%2) g.draw(); else g.interfaceDraw();
        expect(!waiting() && !g.batch.ready(),"The first draw after the signal left the scene waiting");
        g.state();
        g.batch.join();
        auto got=vr::takeBatch();
        expect(got && got->sequence==i && got->camera.position[0]==float(i) && got->matched.color,"Wrong scene");
        expect(got->gpuDoneAt>=got->sealedAt && got->gpuDoneAt<=got->readAt && got->readAt<=got->publishedAt,
               "Pipeline times out of order");
        for(unsigned k=0;k<5;++k) g.draw();
        expect(!vr::takeBatch(),"One signal delivered two scenes");
        vr::consumedBatch=i;
    }
    const auto flow=vr::scenePipeline.take();
    expect(flow.armed==8 && flow.sealed==8 && flow.published==8 && flow.exact==8 && !flow.replaced,"Pipeline counters");
    // Cancelled while the signal is on its way. Later draws find nothing.
    expect(g.batch.refresh(g.gpu.Get()),"Refresh before a cancel");
    g.record(20);
    g.batch.cancelCapture();
    Sleep(60);
    for(unsigned k=0;k<20;++k) g.draw();
    expect(!g.batch.ready() && !vr::takeBatch(),"A cancelled scene was picked up");
    vr::test::sceneDelayMs=0;
}
void lateScene() {
    // Finished after the opaque world. The bridge or PostRender takes it.
    Game g;
    g.calibrate();
    for(unsigned i=2;i<=5;++i) {
        expect(g.batch.refresh(g.gpu.Get()),"Refresh");
        g.record(float(i));
        const auto start=GetTickCount64();
        while(!g.batch.ready()) {
            expect(GetTickCount64()-start<4000,"The completion signal never arrived");
            Sleep(1);
        }
        drawsurvey::afterOpaque=true;
        g.interfaceDraw();
        expect(g.batch.ready(),"An interface draw took the scene");
        if(i%2) drawsurvey::afterBridge(); else drawsurvey::poll();
        drawsurvey::afterOpaque=false;
        g.batch.join();
        const auto got=vr::takeBatch();
        expect(got && got->sequence==i,"A scene that finished late in the frame was lost");
        vr::consumedBatch=i;
    }
}
void withoutSignal() {
    // A driver without fences keeps the old checks and still delivers.
    vr::CompletionSignal::refuse=true;
    Game g;
    g.calibrate();
    for(unsigned i=2;i<=5;++i) {
        expect(g.batch.refresh(g.gpu.Get()),"Refresh without a signal");
        g.record(float(i));
        g.scene->waitHost();
        expect(!g.batch.ready(),"A missing signal answered");
        drawsurvey::afterBridge();
        g.draw();
        g.batch.post(g.scene->ctx.Get());
        g.batch.join();
        auto got=vr::takeBatch();
        expect(got && got->sequence==i && got->gpuDoneAt==0,"No scene without the completion signal");
        vr::consumedBatch=i;
    }
    vr::CompletionSignal::refuse=false;
}
// The whole loop of a game with an attentive headset. One call is one game
// frame: the control's PostRender decision, the poll, then the world.
struct Loop {
    Game& g;
    std::vector<std::shared_ptr<vr::CapturedBatch>> scenes;
    std::vector<float> cameras=std::vector<float>(4096,-1.f);
    std::vector<double> costs;
    unsigned next=2,frames{},overlapped{},peak{};
    bool take=true,moving=true;
    explicit Loop(Game& game):g(game) {}
    void headset() {
        if(!take) return;
        if(auto got=vr::takeBatch()) {
            vr::importedBatch=vr::consumedBatch=got->sequence;
            scenes.push_back(std::move(got));
        }
    }
    void frame(unsigned pause=6) {
        ++frames;
        headset();
        const auto start=vr::monotonicMs();
        auto& b=g.batch;
        const bool plain=vr::canRecapture(next-1),overlap=!plain && b.canOverlap();
        bool armed=false;
        if((plain || overlap) && b.refresh(g.gpu.Get())) {armed=true;overlapped+=overlap;}
        drawsurvey::poll();
        if(armed) {
            const float x=moving?.02f*float(next%50):.5f;
            cameras[next++]=x;
            g.record(x);
        } else for(unsigned k=0;k<6;++k) g.draw();
        costs.push_back(vr::monotonicMs()-start);
        peak=std::max(peak,b.inFlight());
        Sleep(pause);
    }
    void run(unsigned count) {for(unsigned i=0;i<count;++i) frame();}
    void drain() {
        const auto start=GetTickCount64();
        while(scenes.empty() || scenes.back()->sequence+1!=next) {
            expect(GetTickCount64()-start<8000,"The last scene never arrived");
            headset();
            drawsurvey::poll();
            Sleep(1);
        }
    }
    void ordered() const {
        unsigned id=2;
        for(const auto& s:scenes) {
            expect(s->sequence==id && s->camera.position[0]==cameras[id],"A scene is missing, early or has another scene's camera");
            expect(s->matched.color && s->matched.info.sequence==id && s->mesh.parts.size()==3,"Pictures and geometry of two scenes mixed");
            ++id;
        }
    }
};
// Force the next capture to switch lanes and write a different signed
// colour change to each. A correct count does not prove image ownership.
void overlappingMarks() {
    Game g;
    g.calibrate();
    Loop loop(g);
    while(loop.next<5) loop.frame();
    loop.drain();
    vr::lab::sceneSlots=true;
    struct Restore {
        bool effects=vr::captureOverlays.exchange(true);
        ~Restore(){vr::captureOverlays=effects;}
    } restore;
    auto* dev=g.gpu.Get();
    auto* ctx=g.scene->ctx.Get();
    auto code=compile("Texture2D<float> depth:register(t12); SamplerState s:register(s12);"
        "float4 main(float4 p:SV_Position):SV_Target {"
        "float z=depth.Sample(s,p.xy/64);clip(.5-z);return float4(1,0,1,z);}","ps_5_0");
    ComPtr<ID3D11PixelShader> decal;
    expect(SUCCEEDED(dev->CreatePixelShader(code->GetBufferPointer(),code->GetBufferSize(),nullptr,&decal)),"Ring shader");
    auto& batch=g.batch;
    batch.pixel(decal.Get(),code->GetBufferPointer(),code->GetBufferSize());
    D3D11_DEPTH_STENCIL_DESC off{};
    ComPtr<ID3D11DepthStencilState> noDepth;
    expect(SUCCEEDED(dev->CreateDepthStencilState(&off,&noDepth)),"Mark depth state");
    D3D11_BLEND_DESC b{};
    b.RenderTarget[0]={TRUE,D3D11_BLEND_SRC_ALPHA,D3D11_BLEND_ONE,D3D11_BLEND_OP_ADD,
                            D3D11_BLEND_ONE,D3D11_BLEND_ZERO,D3D11_BLEND_OP_ADD,D3D11_COLOR_WRITE_ENABLE_ALL};
    ComPtr<ID3D11BlendState> blend;
    expect(SUCCEEDED(dev->CreateBlendState(&b,&blend)),"Mark blend");
    D3D11_TEXTURE2D_DESC d{};
    d.Width=width;d.Height=height;d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
    d.Format=DXGI_FORMAT_D32_FLOAT;d.BindFlags=D3D11_BIND_DEPTH_STENCIL;
    ComPtr<ID3D11Texture2D> tex;
    ComPtr<ID3D11DepthStencilView> z;
    expect(SUCCEEDED(dev->CreateTexture2D(&d,nullptr,&tex)) &&
           SUCCEEDED(dev->CreateDepthStencilView(tex.Get(),nullptr,&z)),"Scene depth");
    auto scene=[&](unsigned lane,bool paint) {
        const float x=loop.cameras[loop.next++]=float(lane);
        g.scene->camera.position[0]=x;
        g.draws();
        batch.allowEffects(true);
        batch.overlays().observe(g.target.Get(),z.Get());
        auto moment=g.scene->moment;
        const float before[]={x,1-x,0,1},after[]={1-x,x,1,1};
        ctx->ClearRenderTargetView(g.target.Get(),before);
        batch.opaque(moment);
        expect(batch.orderedSurfaces(),"Missed solid colour");
        if(paint) {
            auto volume=[&](const float* colour) {
                ctx->OMSetDepthStencilState(noDepth.Get(),0);
                ctx->OMSetBlendState(blend.Get(),nullptr,~0u);
                ctx->PSSetShader(decal.Get(),nullptr,0);
                ctx->PSSetShaderResources(12,1,g.scene->depth.GetAddressOf());
                batch.observeMarks(ctx,width,height,36,false);
                ctx->ClearRenderTargetView(g.target.Get(),colour);
                ID3D11ShaderResourceView* empty=nullptr;
                ctx->PSSetShaderResources(12,1,&empty);
                ctx->PSSetShader(g.pixel.Get(),nullptr,0);
                ctx->OMSetDepthStencilState(nullptr,0);
                ctx->OMSetBlendState(nullptr,nullptr,~0u);
            };
            // Consecutive volumes share a pair of pictures. A particle
            // ends that run. Only the second lane gets one more field,
            // closed by the end of the pass instead of a particle.
            volume(after);
            volume(after);
            const float particle[]={1,1,0,1};
            batch.observeMarks(ctx,width,height,18,false);
            ctx->ClearRenderTargetView(g.target.Get(),particle);
            if(lane) volume(before);
        }
        moment.moment=good_render::MOMENT_SURFACE_END;
        batch.surfaceColor(moment);
        moment.moment=good_render::MOMENT_WORLD_FINISHED;
        batch.world(moment);
        batch.advance(moment,true);
    };
    const auto first=loop.scenes.size();
    vr::test::sceneDelayMs=4000;
    expect(batch.refresh(dev),"First mark refresh");
    scene(0,true);
    drawsurvey::poll();drawsurvey::poll();
    expect(batch.canOverlap() && batch.refresh(dev),"Second mark refresh");
    scene(1,true);
    vr::test::sceneDelayMs=0;
    loop.drain();
    loop.ordered();
    auto texel=[&](ID3D11ShaderResourceView* view) {
        ComPtr<ID3D11Resource> res;
        view->GetResource(&res);
        D3D11_TEXTURE2D_DESC dst{};
        dst.Width=dst.Height=dst.MipLevels=dst.ArraySize=dst.SampleDesc.Count=1;
        dst.Format=DXGI_FORMAT_R8G8B8A8_UNORM;dst.Usage=D3D11_USAGE_STAGING;dst.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        ComPtr<ID3D11Texture2D> read;
        expect(SUCCEEDED(dev->CreateTexture2D(&dst,nullptr,&read)),"Readback");
        const D3D11_BOX one{0,0,0,1,1,1};
        ctx->CopySubresourceRegion(read.Get(),0,0,0,0,res.Get(),0,&one);
        D3D11_MAPPED_SUBRESOURCE data{};
        expect(SUCCEEDED(ctx->Map(read.Get(),0,D3D11_MAP_READ,0,&data)),"Mark pixel");
        const auto result=*static_cast<const UINT*>(data.pData);
        ctx->Unmap(read.Get(),0);
        return result;
    };
    for(unsigned lane=0;lane<2;++lane) {
        const auto& packet=*loop.scenes.at(first+lane);
        const auto& m=packet.marks;
        std::printf("Ground scene %u slot %u draws %u runs %u\n",packet.sequence,packet.lane,m.draws,m.count);
        expect(packet.lane==lane && packet.fx.colorPair,"Wrong source lane");
        expect(m.draws==2+lane && m.count==1+lane && m.copies==2*m.count,
               "Ground effect missing on an overlapping scene");
        vr::Sample mark;
        expect(m.runs[0].info.sequence==packet.sequence && m.runs[0].read(dev,ctx,mark),
               "Mark pictures did not belong to this scene");
        expect(texel(mark.opaqueColor.Get())==(lane?0xff0000ffu:0xff00ff00u) &&
               texel(mark.surfaceColor.Get())==(lane?0xffffff00u:0xffff00ffu),
               "Mark difference crossed scenes or included later particles");
        if(lane) {
            vr::Sample field;
            expect(m.runs[1].info.sequence==packet.sequence && m.runs[1].read(dev,ctx,field) &&
                   texel(field.opaqueColor.Get())==0xff00ffffu && texel(field.surfaceColor.Get())==0xff0000ffu,
                   "Final ground field was not isolated after the particle");
        }
    }
    expect(batch.refresh(dev),"Empty effect refresh");
    scene(1,false);
    loop.drain();
    expect(loop.scenes.back()->lane==1 && !loop.scenes.back()->marks.count &&
           !loop.scenes.back()->marks.draws,"Expired field returned on the reused lane");
}
void overlapPickup() {
    Game g;
    g.calibrate();
    Loop loop(g);
    while(loop.next<5) loop.frame();
    loop.drain();
    vr::lab::sceneSlots=true;
    vr::test::sceneDelayMs=4000;
    loop.frame();
    // The next scene gets armed while the previous one is still on
    // the GPU. Reproduce PostRender before the next game's world draws.
    drawsurvey::poll();drawsurvey::poll();
    expect(g.batch.canOverlap() && g.batch.refresh(g.gpu.Get()),"No second lane while waiting on the GPU");
    drawsurvey::phase=drawsurvey::Phase::Pending;
    drawsurvey::poll();
    expect(drawsurvey::phase==drawsurvey::Phase::WaitingForDepth,"No next depth pass");
    drawsurvey::afterBridge();
    expect(!g.batch.afterBridge(g.scene->ctx.Get()),"Waiting for depth skipped the old scene's bridge pickup");
    g.draw();
    expect(!g.batch.nextDraw(g.scene->ctx.Get()),"Waiting for depth skipped the old scene's draw pickup");
    expect(drawsurvey::phase==drawsurvey::Phase::WaitingForDepth,"Pickup consumed the next depth marker");
    loop.cameras[loop.next++]=.32f;
    g.record(.32f);
    vr::test::sceneDelayMs=0;
    loop.drain();loop.ordered();
}
void compare(const vr::CapturedBatch& a,const vr::CapturedBatch& b) {
    expect(a.draws.size()==b.draws.size() && a.mesh.parts.size()==b.mesh.parts.size() &&
           a.mesh.vertices.size()==b.mesh.vertices.size(),"A static scene changed its contents with overlap");
    for(size_t i=0;i<a.draws.size();++i) {
        const auto& x=a.draws[i];const auto& y=b.draws[i];
        expect(x.cb==y.cb && x.vb==y.vb && x.indices==y.indices && x.stride==y.stride && x.vs->code==y.vs->code &&
               bool(x.material)==bool(y.material),"A static scene changed a draw with overlap");
    }
    expect(a.mesh.vertices.empty() || !std::memcmp(a.mesh.vertices.data(),b.mesh.vertices.data(),
           a.mesh.vertices.size()*sizeof a.mesh.vertices[0]),"A static scene moved with overlap");
    expect(!std::memcmp(&a.camera,&b.camera,sizeof a.camera),"A static scene changed its camera with overlap");
}
void overlap() {
    std::shared_ptr<vr::CapturedBatch> still[2];
    double rate[2]{};
    for(unsigned mode=0;mode<2;++mode) {
        Game g;
        g.calibrate();
        vr::lab::sceneSlots=mode!=0;
        vr::test::sceneDelayMs=60;
        vr::scenePipeline.take();
        Loop loop(g);
        while(loop.next<6) loop.frame();
        const auto first=loop.next,started=loop.frames;
        loop.run(120);
        rate[mode]=double(loop.next-first)/(loop.frames-started);
        loop.moving=false;
        loop.run(40);
        loop.drain();
        loop.ordered();
        still[mode]=loop.scenes.back();
        for(size_t i=loop.scenes.size()-3;i<loop.scenes.size();++i) compare(*still[0],*loop.scenes[i]);
        const auto flow=vr::scenePipeline.take();
        expect(flow.armed==flow.published && !flow.replaced,"A finished scene was thrown away");
        expect(loop.peak==mode+1 && g.batch.slots()==mode+1 && bool(loop.overlapped)==bool(mode),"Wrong number of scenes in flight");
        // The simulated GPU needs 60 ms. A wait anywhere would show up here.
        std::nth_element(loop.costs.begin(),loop.costs.begin()+loop.costs.size()/2,loop.costs.end());
        expect(loop.costs[loop.costs.size()/2]<40,"The game thread waited for the GPU");
        std::printf("%u slot(s). %zu scenes, %.2f per game frame, median producer cost %.2f ms.\n",
                    g.batch.slots(),loop.scenes.size(),rate[mode],loop.costs[loop.costs.size()/2]);
        if(mode) {
            unsigned lanes[2]{};
            for(auto& s:loop.scenes) ++lanes[s->lane];
            expect(lanes[1]>5 && lanes[0]>5,"The second lane was not used");
            // Turning it off returns to one lane and keeps the sequence.
            vr::lab::sceneSlots=false;
            const auto before=loop.scenes.size();
            loop.run(30);loop.drain();loop.ordered();
            expect(g.batch.slots()==1 && loop.scenes.size()>before+2 && loop.scenes.back()->lane==0,"Overlap did not end");
        }
    }
    expect(rate[1]>1.25*rate[0],"Overlapping captures are not faster than single ones");
}
// How often a scene can start when the card finishes one within a few game
// frames, as in the real game with room on the card: one lane, two lanes
// two game frames apart, two lanes that may start in the very next frame.
void everyFrame() {
    double rate[4]{};
    for(unsigned mode=0;mode<4;++mode) {
        Game g;
        g.calibrate();
        vr::lab::sceneSlots=mode!=0;
        vr::LiveSwitch::set("capture-spacing",mode!=2);
        g.batch.allowAdjacent(mode==3);
        // A game frame here is about 16 ms: the card needs a little more
        // than one, so one lane is free again for every second frame.
        vr::test::sceneDelayMs=20;
        vr::scenePipeline.take();
        Loop loop(g);
        while(loop.next<6) loop.frame(15);
        const auto first=loop.next,started=loop.frames;
        loop.run(150);
        rate[mode]=double(loop.next-first)/(loop.frames-started);
        loop.drain();
        loop.ordered();
        const auto flow=vr::scenePipeline.take();
        expect(flow.armed==flow.published && !flow.replaced,"A finished scene was thrown away");
        expect(loop.peak<=2,"More than two scenes in flight");
        std::printf("%s: %.3f scenes per game frame.\n",
                    mode==0?"One lane":mode==1?"Two lanes, two frames apart":
                    mode==2?"Two lanes, forced next frame":"Two lanes, next frame allowed",rate[mode]);
        // Back to one lane, so the next test starts from the ordinary state.
        vr::lab::sceneSlots=false;
        loop.run(30);loop.drain();loop.ordered();
        expect(g.batch.slots()==1,"Overlap did not end");
    }
    vr::LiveSwitch::set("capture-spacing",true);
    vr::lab::sceneSlots=false;
    expect(rate[2]>1.2*rate[1],"Starting in the next game frame did not deliver more scenes");
    expect(rate[3]>1.2*rate[1],"The display could not release the spacing limit");
}
void workerTail() {
    // The headset can import a scene before its worker has ended. The next
    // capture still has to start, or the control ends True VR. One slot, two
    // slots, and two slots turned off with and without display acknowledgement.
    for(unsigned mode=0;mode<4;++mode) {
        Game g;
        g.calibrate();
        vr::lab::sceneSlots=mode!=0;
        vr::test::sceneDelayMs=mode?60:0;
        Loop loop(g);
        while(loop.next<(mode?12u:4u)) loop.frame();
        vr::test::sceneDelayMs=0;
        loop.drain();
        expect(g.batch.slots()==(mode?2u:1u),"Wrong number of slots before the test");
        g.batch.join();
        vr::test::holdWorkerMs=300;
        expect(g.batch.refresh(g.gpu.Get()),"Refresh");
        for(unsigned i=0;i<4;++i) {
            const auto id=loop.next++;
            g.record(.1f*float(i));
            const auto start=GetTickCount64();
            std::shared_ptr<vr::CapturedBatch> got;
            while(!got || !vr::test::workerHeld) {
                expect(GetTickCount64()-start<8000,"No scene from a held worker");
                drawsurvey::poll();
                if(!got) got=vr::takeBatch();
                Sleep(0);
            }
            expect(got->sequence==id,"Wrong scene from a held worker");
            vr::importedBatch=id;
            if(mode==2 && i==1) {vr::consumedBatch=id;vr::lab::sceneSlots=false;}
            // A separate world worker can keep importing a scene ahead of
            // both eyes. No frame in this mode will be acknowledged twice.
            if(mode==3 && i==1) vr::lab::sceneSlots=false;
            const bool held=vr::test::workerHeld;
            expect(g.batch.refresh(g.gpu.Get()),"A worker that had not quite ended refused the next capture");
            expect(held && !vr::test::workerHeld,"The next capture did not wait for the end of the worker");
            if(mode!=3) vr::consumedBatch=id;
        }
        expect(g.batch.slots()==(mode==1?2u:1u),"Wrong number of slots after the test");
        vr::test::holdWorkerMs=0;
    }
}
void markerRelease() {
    Game g;
    g.calibrate();
    auto& b=g.batch;
    vr::lab::sceneSlots=true;
    b.allowAdjacent(true);
    expect(!b.markerOverlap(),"A depth marker opened a lane during calibration");
    Loop loop(g);
    while(loop.next<5)loop.frame();
    loop.drain();
    loop.take=false;
    loop.run(16);
    if(loop.next!=7 || b.slots()!=2 || !b.backlog()) {
        std::fprintf(stderr,"Expected two pending scenes. Next %u, slots %u, backlog %d, admission %d\n",
                     loop.next,b.slots(),int(b.backlog()),int(b.admission()));
        throw std::runtime_error("Did not fill both lanes");
    }
    expect(!b.markerOverlap() && !b.tryMarkerOverlap(g.gpu.Get(),6),
           "The marker may not evict an unacknowledged scene");
    const auto until=GetTickCount64()+4000;
    loop.take=true;
    while(loop.scenes.back()->sequence<5 && GetTickCount64()<until) {
        drawsurvey::poll();loop.headset();Sleep(1);
    }
    expect(loop.scenes.back()->sequence==5,"First publication did not arrive");
    b.allowAdjacent(false);
    expect(!b.markerOverlap() && !b.tryMarkerOverlap(g.gpu.Get(),6),"A marker bypassed spacing policy");
    b.allowAdjacent(true);
    while(!b.markerOverlap() && GetTickCount64()<until) {drawsurvey::poll();Sleep(1);}
    auto* ctx=g.scene->ctx.Get();
    drawsurvey::afterOpaque=false;
    drawsurvey::schedule([](void*){return true;},&g);
    expect(drawsurvey::markerStillOpen(ctx,[]{return true;}),"Fresh retry was lost");
    expect(!drawsurvey::markerStillOpen(ctx,[]{drawsurvey::afterOpaque=true;return true;}),
           "Nested opaque callback left a stale retry open");
    drawsurvey::retry=nullptr;
    std::atomic<unsigned> changes{};
    expect(!drawsurvey::tryMarkerOverlap(&g,6,changes),"Armed after the camera boundary");
    drawsurvey::afterOpaque=false;
    changes=1;
    expect(!drawsurvey::tryMarkerOverlap(&g,6,changes),"Armed during a map transition");
    changes=0;
    expect(!drawsurvey::tryMarkerOverlap(&b,6,changes) && !drawsurvey::tryMarkerOverlap(&g,5,changes),
           "Wrong owner or stale sequence reused a lane");
    vr::importedBatch=6;
    expect(!drawsurvey::tryMarkerOverlap(&g,6,changes),"An acknowledgement redirected a marker to the front lane");
    vr::importedBatch=5;
    bool armed=false;
    while(!armed && GetTickCount64()<until) {
        armed=drawsurvey::tryMarkerOverlap(&g,6,changes);
        if(!armed)Sleep(1);
    }
    expect(armed && drawsurvey::phase==drawsurvey::Phase::Pending,"No depth-marker restart on the free lane");
    drawsurvey::retryOwner=nullptr;
    drawsurvey::phase=drawsurvey::Phase::Off;
    expect(!b.canOverlap() && b.admission()!=vr::CaptureRing::Admission::Spacing,
           "Marker age either dropped its recording frame or bypassed the seal");
    loop.cameras[loop.next++]=.13f;
    g.record(.13f);
    loop.drain();loop.ordered();
    b.allowAdjacent(false);
}
void stalledHeadset() {
    // Nobody takes a scene. The game carries on, two scenes wait in order,
    // and nothing is overwritten or recorded on top.
    Game g;
    g.calibrate();
    vr::lab::sceneSlots=true;
    Loop loop(g);
    while(loop.next<8) loop.frame();
    loop.take=false;
    loop.run(40);
    const auto last=loop.next;
    loop.run(20);
    expect(loop.next==last && g.batch.canOverlap()==false,"Captures piled up behind a stalled headset");
    loop.take=true;
    loop.run(20);
    loop.drain();
    loop.ordered();
}
unsigned references(ID3D11Device* device) {
    device->AddRef();
    return device->Release();
}
void shutdown() {
    // Cancel, restart and tear down at every stage of two open captures.
    ComPtr<ID3D11Device> kept[2];
    for(unsigned mode=0;mode<2;++mode) {
        Game g;
        kept[mode]=g.gpu;
        for(unsigned round=0;round<6;++round) {
            vr::lab::sceneSlots=false;
            g.calibrate();
            vr::lab::sceneSlots=mode!=0;
            vr::test::sceneDelayMs=round%2?40:5000;
            Loop loop(g);
            while(loop.next<4) loop.frame();
            vr::test::sceneDelayMs=0;
            while(loop.next<6) loop.frame();
            vr::test::sceneDelayMs=round%2?20:5000;
            loop.run(4+round);
            if(mode && round%2==0) expect(g.batch.inFlight()==2,"Two captures should be open");
            const auto start=vr::monotonicMs();
            g.batch.cancelCapture();
            expect(vr::monotonicMs()-start<2500,"Cancelling waited for the GPU");
            g.batch.join();
            expect(g.batch.resetCapture() && g.batch.slots()==1 && !vr::takeBatch() && !g.batch.inFlight(),
                   "A cancelled capture survived the reset");
        }
        vr::test::sceneDelayMs=0;
    }
    const auto one=references(kept[0].Get()),two=references(kept[1].Get());
    std::printf("Device references left after shutdown, one slot %u, two slots %u.\n",one,two);
    expect(one==two,"The second lane left Direct3D objects behind");
}
void fullCard() {
    Game g;
    g.calibrate();
    vr::lab::sceneSlots=true;
    vr::test::sceneDelayMs=30;
    vr::test::fullCard=true;
    Loop loop(g);
    loop.run(60);loop.drain();loop.ordered();
    vr::test::fullCard=false;
    expect(loop.scenes.size()>5 && !loop.overlapped && g.batch.slots()==1,"A second lane opened without free video memory");
}
void mailbox() {
    vr::clearBatches();
    const auto packet=[](unsigned id) {auto p=std::make_shared<vr::CapturedBatch>();p->sequence=id;return p;};
    vr::publishBatch(packet(1),true);
    vr::publishBatch(packet(2),true);
    expect(vr::takeBatch()->sequence==1,"The older scene was replaced");
    vr::publishBatch(packet(3),true);
    expect(vr::takeBatch()->sequence==2 && vr::takeBatch()->sequence==3 && !vr::takeBatch(),"Scenes left out of order");
    // Single captures keep the old rule. Only the newest one counts.
    vr::publishBatch(packet(4));
    vr::publishBatch(packet(5));
    expect(vr::takeBatch()->sequence==5 && !vr::takeBatch(),"A single capture queued");
    vr::publishBatch(packet(6),true);
    vr::publishBatch(packet(7),true);
    vr::clearBatches();
    expect(!vr::takeBatch(),"A cleared scene came back");
    vr::scenePipeline.take();
}
void relayedPose() {
    // Three scenes. The first is on display, the second waits, the third
    // receives the poses. The same object is slot 1, 2 and 3 in them.
    using Feed=vr::AnimationFeed;
    std::shared_ptr<Feed> feed[3];
    for(unsigned i=0;i<3;++i) {
        feed[i]=std::make_shared<Feed>();
        feed[i]->scene=10+i;
        if(i) feed[i]->prior=feed[i-1];
        feed[i]->selected[i+1]=1;
        feed[i]->origin=1000+100*i;
    }
    feed[0]->ready=true;
    feed[1]->link(2,1);feed[2]->link(3,2);
    feed[1]->lastOrdinal=4;
    const auto send=[&](unsigned ordinal,uint8_t value,bool overlapped=true) {
        feed[2]->overlapped=overlapped;
        auto f=std::make_shared<vr::AnimationFrame>();
        std::array<uint8_t,64> row;row.fill(value);
        f->time=1200+ordinal;f->ordinal=ordinal;
        f->place(3,row.data(),64);
        f->place(7,row.data(),64); // unknown to the scene on display
        feed[2]->publish(f);
        return std::atomic_load(&feed[0]->latest);
    };
    expect(!send(2,1,false),"A single capture sent a pose two scenes back");
    auto got=send(3,42);
    expect(got && got->scene==11 && got->count==1 && got->rows[2].bytes==64 && got->fromPrevious[1]==2 &&
           got->data[got->rows[2].first]==42,"The scene on display missed a pose of the newest one");
    const auto next=send(4,43);
    expect(next!=got && next->newerThan(*got) && next->ordinal>5 && next->data[next->rows[2].first]==43,"Poses arrived out of order");
    expect(std::atomic_load(&feed[1]->latest)->scene==12,"The waiting scene missed its direct pose");
    feed[1]->unlink(2);
    expect(send(5,44)==next,"An object without a proven link was animated");
}
}
int main(int argc,char** argv) try {
    vr::test::software(2,argc>1?argv:new char*[2]{argv[0],const_cast<char*>("--warp")},vr::test::Devices::paired);
    expect(!drawsurvey::Graphics::active(),"D3D session created before the host");
    ComPtr<ID3D11VertexShader> held;
    {
        auto first=std::make_unique<drawsurvey::Graphics>();
        Game game;
        held=game.scene->vs;
        first->accepted[first->used++]=held;
        expect(drawsurvey::signature(held.Get()),"Hooks did not borrow this session");
    }
    expect(!drawsurvey::Graphics::active(),"Hook still points at retired D3D resources");
    auto graphicsOwner=std::make_unique<drawsurvey::Graphics>();
    expect(!drawsurvey::signature(held.Get()),"Shader survived host reload");
    held.Reset();
    earlyPickup();
    std::puts("PASS: a finished scene is taken by the next draw, once, without touching the game's state.");
    lateScene();
    std::puts("PASS: a scene that finishes after the opaque world waits for the bridge or PostRender.");
    overlappingMarks();
    std::puts("PASS: ground marks stay with both overlapping scenes and expire on reuse.");
    overlapPickup();
    std::puts("PASS: an armed second lane lets the sealed first lane finish between passes.");
    workerTail();
    std::puts("PASS: the next capture starts while the worker of an imported scene is still ending.");
    withoutSignal();
    std::puts("PASS: without driver support the ordinary checks still deliver every scene.");
    mailbox();
    std::puts("PASS: with overlap a finished scene waits for the one before it.");
    relayedPose();
    std::puts("PASS: the scene on display keeps receiving poses two captures later.");
    overlap();
    std::puts("PASS: overlapping scenes arrive complete, in order, identical for a static view, and more often.");
    everyFrame();
    std::puts("PASS: two lanes allowed to start in the next game frame stay complete and in order.");
    fullCard();
    std::puts("PASS: a full graphics card keeps the single capture.");
    stalledHeadset();
    std::puts("PASS: a stalled headset neither loses scenes nor holds the game.");
    markerRelease();
    std::puts("PASS: the depth marker can start only on a freed lane, preserving scene order.");
    shutdown();
    std::puts("PASS: cancel, restart and shutdown with two open captures leave nothing behind.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
