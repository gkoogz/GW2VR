// Production capture path on a software device. A held-back completion stands
// in for a busy GPU. Nothing here waits for the GPU inside a simulated frame.
#include "DrawSurvey.h"
#include "DrawFixture.h"
#include "TestDevice.h"
#include <cstdio>

namespace {
using Microsoft::WRL::ComPtr;
using drawfixture::Fixture;
using drawfixture::compile;
using drawfixture::expect;
using drawfixture::fixtureCount;
using drawfixture::height;
using drawfixture::width;
struct Game {
    ComPtr<ID3D11Device> gpu;
    std::unique_ptr<Fixture> scene;
    ComPtr<ID3D11Texture2D> canvas,tile;
    ComPtr<ID3D11RenderTargetView> target;
    ComPtr<ID3D11ShaderResourceView> view;
    ComPtr<ID3D11SamplerState> sampler;
    ComPtr<ID3D11PixelShader> pixel;
    vr::DrawBatch& batch=drawsurvey::batch;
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
}
int main(int argc,char** argv) try {
    vr::test::software(2,argc>1?argv:new char*[2]{argv[0],const_cast<char*>("--warp")},true);
    earlyPickup();
    std::puts("PASS: a finished scene is taken by the next draw, once, without touching the game's state.");
    withoutSignal();
    std::puts("PASS: without driver support the ordinary checks still deliver every scene.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
