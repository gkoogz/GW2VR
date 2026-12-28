// Real D3D11 bridge, session and eye rendering, including optional WARP.
// Simulated OpenXR runtime and source frames. No headset or game required.
#include "Session.h"
#include "ReferenceFrame.h"
#include "FakeXR.h"
#include "TestDevice.h"
#include "good_render.h"
#include <cstdio>
#include <functional>
#include <stdexcept>
#include <vector>

namespace {
using namespace vr;
constexpr float quarterTurn = 1.570796327f;

void expect(bool condition, const char* message) {
    if (!condition) throw std::runtime_error(message);
}

// The game hands over a picture every frame. A single one can expire before
// slow software rendering takes it, and nothing would ever follow it.
std::function<void()> again;
template<class Predicate>
void waitFor(Session& session, Predicate ready, const char* message) {
    const auto deadline = GetTickCount64() + 5000;
    auto next = GetTickCount64() + 100;
    while (!ready()) {
        if (again && GetTickCount64() >= next) {
            again();
            next = GetTickCount64() + 100;
        }
        const auto status = session.status();
        if (status.error) throw std::runtime_error(status.message);
        if(GetTickCount64() >= deadline) {
            const auto f=fake::lastFrame();
            std::printf("Waited in vain. Projected %d, heading %d, remembered %u, coverage %.3f, frames %u (empty %u, projected %u), "
                        "pictures refused %u, last layer %d token %llu lit %.3f. %s\n",int(status.projected),int(status.headingActive),
                        unsigned(status.remembered),status.coverage,unsigned(fake::frames()),unsigned(fake::emptyFrames()),
                        unsigned(fake::projectionFrames()),unsigned(session.bridge.skipped),int(f.layer),
                        static_cast<unsigned long long>(f.token),f.lit,status.message.c_str());
        }
        expect(fake::valid() && session.active() && GetTickCount64() < deadline, message);
        Sleep(2);
    }
}

fake::Frame observe(Session& session, fake::Head head, fake::Layer expected) {
    const auto token = fake::setHead(head);
    fake::Frame frame;
    waitFor(session, [&] {
        frame = fake::lastFrame();
        return frame.token == token && frame.layer == expected;
    }, "wrong layer or missing frame for requested pose");
    return frame;
}

void stop(Session& session) {
    again = nullptr;
    session.requestStop();
    session.join();
    expect(!session.active() && !session.status().error && fake::valid() && fake::clean(),
           "session or OpenXR resources leaked");
    expect(fake::frames() == fake::projectionFrames() + fake::emptyFrames() +
           fake::monoFrames() + fake::stereoFrames(), "inconsistent layer counts");
    const auto totals=session.status();
    expect(totals.presented==uint64_t(fake::frames()-fake::emptyFrames()) &&
           totals.projectionPairs+totals.stagePairs==uint64_t(fake::projectionFrames()) &&
           totals.projectionPixels+totals.stagePixels==fake::projectionPixels(), "XR totals disagree with submitted images");
}

struct Source {
    static constexpr UINT w = 640, h = 360;
    ComPtr<ID3D11Texture2D> color, depth;
    ComPtr<ID3D11RenderTargetView> world;
    ComPtr<ID3D11ShaderResourceView> linear;
    good_render::Camera camera{};
    good_render::Moment moment{};

    Source(ID3D11Device* device, ID3D11DeviceContext* ctx) {
        D3D11_TEXTURE2D_DESC d{};
        d.Width = w;
        d.Height = h;
        d.MipLevels = d.ArraySize = d.SampleDesc.Count = 1;
        d.Format = DXGI_FORMAT_R8G8B8A8_UNORM;
        d.BindFlags = D3D11_BIND_RENDER_TARGET;
        // Stripes at 4 m have visible stereo disparity. Bright green makes the
        // ratio of scene pixels to dark periphery measurable in both eyes.
        std::vector<unsigned> pixels(w*h);
        for (UINT i = 0; i < w*h; ++i)
            pixels[i] = ((i % w) / 24) % 2 ? 0xff20ddffu : 0xffffdd20u;
        D3D11_SUBRESOURCE_DATA rgb{pixels.data(), w*4, 0};
        check(device->CreateTexture2D(&d, &rgb, &color), "Create test world");
        check(device->CreateRenderTargetView(color.Get(), nullptr, &world), "Create test world view");
        d.Format = DXGI_FORMAT_R32_FLOAT;
        d.BindFlags = D3D11_BIND_SHADER_RESOURCE;
        std::vector<float> distances(w*h, 4.f / 1000.f);
        D3D11_SUBRESOURCE_DATA z{distances.data(), w*4, 0};
        check(device->CreateTexture2D(&d, &z, &depth), "Create test depth");
        check(device->CreateShaderResourceView(depth.Get(), nullptr, &linear), "Create test depth view");
        camera.front[2] = camera.up[1] = 1.f;
        camera.fov = 1.2f;
        camera.aspect = float(w)/h;
        moment.moment = good_render::MOMENT_WORLD_FINISHED;
        moment.width = w;
        moment.height = h;
        moment.camera = &camera;
        moment.z_far = 1000.f;
        moment.context = ctx;
        moment.linear_depth = linear.Get();
        ctx->OMSetRenderTargets(1, world.GetAddressOf(), nullptr);
    }

    void publish(Session& session, bool withDepth) {
        again = nullptr;
        const auto send = [this, &session, withDepth] {
            if (withDepth) session.bridge.onWorld(moment);
            return session.bridge.publish(color.Get(), -1, -1);
        };
        waitFor(session, send, "game frame not accepted");
        again = send;
    }
};

void game(LUID id, Source& source) {
    fake::reset(id);
    Settings settings;
    settings.immersive = true;
    Session session;
    session.start(id, settings);
    waitFor(session, [&] { return session.capturing(); }, "session not capturing");
    source.publish(session, true);
    const auto front = observe(session, {}, fake::Layer::Projection);
    waitFor(session, [&] {
        const auto s = session.status();
        return s.projected && s.coverage > .35f && s.coverage <= 1.f;
    }, "insufficient forward coverage");
    expect(front.lit > .35f && front.left != front.right, "missing or identical rendered eyes");

    // Only one source view exists. Turning away must darken uncovered pixels
    // without falling back to a head-locked copy of the preceding image.
    fake::Head side{quarterTurn};
    const auto turned = observe(session, side, fake::Layer::Projection);
    waitFor(session, [&] {
        const auto s = session.status();
        return s.projected && s.coverage >= 0 && s.coverage < .25f;
    }, "uncovered side view reported full coverage");
    expect(turned.lit < .25f, "missing rays reused old or stretched pixels");
    session.recenter();
    waitFor(session, [&] { return session.status().coverage > .35f; }, "recenter failed");
    const auto centered = observe(session, side, fake::Layer::Projection);
    expect(centered.lit > .35f, "recenter did not restore the world");
    source.publish(session, false);
    // Missing depth used to switch to a mono quad. The client picture
    // now lives on a head-tracked sheet. It must still drop the world.
    const auto covered=observe(session, side, fake::Layer::Projection);
    waitFor(session, [&] {
        const auto s = session.status();
        return !s.projected && s.stereo && s.stage && !s.worldReady && s.stagePairs>0;
    }, "missing depth reused an old stereo frame");
    const auto sheet=observe(session,side,fake::Layer::Projection);
    expect(sheet.lit>.1f && sheet.left!=sheet.right && !fake::monoFrames() && covered.token!=sheet.token,
           "Missing depth did not give each eye its own screen view");
    source.publish(session, true);
    waitFor(session,[&]{const auto s=session.status();return s.projected && !s.stage && s.worldReady;},
            "The client sheet did not release to the new world");
    observe(session, side, fake::Layer::Projection);
    stop(session);
    std::printf("Visible game samples (front, 90 deg, recentered): %.2f, %.2f, %.2f\n",
                front.lit, turned.lit, centered.lit);
}

void stabilized(LUID id,Source& source) {
    fake::reset(id);
    Settings s;
    s.immersive=s.lockHeading=s.surround=true;
    s.hud=false;
    Session session;
    session.start(id,s);
    waitFor(session,[&]{return session.capturing();},"heading session unavailable");
    source.publish(session,true);
    observe(session,{},fake::Layer::Projection);
    waitFor(session,[&]{
        const auto st=session.status();
        return st.headingActive && st.remembered==1 && st.coverage>.4f;
    },"no forward heading");
    source.camera.front[0]=1; source.camera.front[2]=0;
    source.publish(session,true);
    waitFor(session,[&]{
        const auto st=session.status();
        return st.headingActive && st.remembered==2 && st.coverage<.25f;
    },"camera turn moved the neutral observer direction");
    const auto cached=observe(session,{},fake::Layer::Projection);
    expect(cached.lit>.4f && cached.left!=cached.right,"stereo history missing");
    s.surround=false;
    session.configure(s);
    waitFor(session,[&]{return session.status().remembered==0;},"history not cleared");
    const auto live=observe(session,{},fake::Layer::Projection);
    expect(live.lit<.25f,"unexpected coverage when history disabled");
    session.recenter();
    waitFor(session,[&]{return session.status().coverage>.4f;},"recenter failed to follow camera");
    s.surround=true;
    session.configure(s);
    source.publish(session,true);
    waitFor(session,[&]{return session.status().remembered==1;},"history not restored");
    again=nullptr; // the game stalls
    waitFor(session,[&]{
        const auto st=session.status();
        return !st.projected && !st.headingActive && !st.remembered && fake::emptyFrames()>0;
    },"stalled world retained stale scenery");
    source.camera.front[0]=0; source.camera.front[2]=1;
    source.publish(session,true);
    waitFor(session,[&]{
        auto st=session.status();
        return st.projected && st.headingActive && st.remembered==1 && st.coverage>.4f;
    },"fresh game frame did not restore heading");
    source.publish(session,false);
    waitFor(session,[&]{
        const auto st=session.status();
        return st.stage && !st.headingActive && !st.remembered && !st.projected;
    },"stale heading after map");
    observe(session,{},fake::Layer::Projection);
    expect(!fake::monoFrames(),"The map returned to a mono quad");
    stop(session);
    std::printf("Locked 90-degree change, lit fraction with and without prior view %.3f / %.3f\n",
                cached.lit,live.lit);
}

void demo(LUID id) {
    fake::reset(id);
    Settings settings;
    settings.demo = true;
    settings.immersive = true;
    Session session;
    session.start(id, settings);
    const auto front = observe(session, {}, fake::Layer::Projection);
    const auto side = observe(session, {quarterTurn}, fake::Layer::Projection);
    const auto back = observe(session, {2*quarterTurn}, fake::Layer::Projection);
    expect(front.left != front.right && side.left != side.right && back.left != back.right,
           "demo eyes are identical");
    expect(front.left != side.left && side.left != back.left && front.left != back.left,
           "demo did not change with yaw");
    fake::Head lean{2*quarterTurn, 0, .16f, -.04f, .05f};
    const auto moved = observe(session, lean, fake::Layer::Projection);
    expect(moved.left != back.left && moved.right != back.right, "demo ignored translation");
    lean.pitch = .16f;
    const auto tilted = observe(session, lean, fake::Layer::Projection);
    expect(tilted.left != moved.left, "demo ignored pitch");
    lean.valid = false;
    observe(session, lean, fake::Layer::Empty);
    const auto count = fake::emptyFrames();
    waitFor(session, [&] { return fake::emptyFrames() >= count + 2; }, "stalled while tracking was lost");
    observe(session, {}, fake::Layer::Projection);
    stop(session);
    expect(fake::monoFrames() == 0 && fake::stereoFrames() == 0 && session.bridge.copied == 0,
           "demo submitted a quad or relied on game capture");
    std::printf("Demo submitted %d projection and %d empty frames\n", fake::projectionFrames(), fake::emptyFrames());
}

void compareModes(LUID id, ID3D11Device* device, ID3D11DeviceContext* ctx) {
    fake::reset(id);
    ReferenceFrame ref;
    ref.init(device,ctx);
    Settings s;
    s.staticSource=true;
    s.demo = s.immersive = true;
    Session session;
    session.start(id,s);
    observe(session,{},fake::Layer::Projection);
    const fake::Head side{quarterTurn};
    const auto full = observe(session,side,fake::Layer::Projection);
    waitFor(session,[&]{return ref.submit(ctx,session.bridge);},"reference publish");
    s.demo=false;
    session.configure(s);
    waitFor(session,[&]{
        const auto state=session.status();
        return state.projected && state.coverage<.25f;
    },"did not switch to fixed view");
    const auto limited=observe(session,side,fake::Layer::Projection);
    expect(limited.lit < .25f && full.lit > .75f, "unexpected reference coverage");
    s.immersive=false;
    session.configure(s);
    observe(session,side,fake::Layer::Mono);
    s.stereo=true;
    session.configure(s);
    observe(session,side,fake::Layer::Stereo);
    s.immersive=s.demo=true;
    s.renderScale=.5f;
    session.configure(s);
    observe(session,side,fake::Layer::Projection);
    waitFor(session,[&]{
        const auto state = session.status();
        return state.projected && state.width==224 && state.height==200 && state.coverage==1;
    },"projection swapchain did not resize");
    const auto resized=[&](unsigned w,unsigned h,bool failed=false) {
        waitFor(session,[&] {
            const auto state=session.status();
            const auto& eyes=state.submitted.eye;
            return state.projected && state.eyeLimits.recommended[0]==EyeExtent{448,400} &&
                state.width==w && state.height==h && eyes[0]==EyeExtent{w,h} && eyes[1]==eyes[0] &&
                state.resizeFailed==failed;
        },"projection size or resize recovery incorrect");
        const auto pair=observe(session,side,fake::Layer::Projection);
        expect(pair.left && pair.right && pair.left!=pair.right,"lost stereo on resize");
    };
    s.renderScale=2.f;
    session.configure(s);
    resized(896,800);
    s.eyePixels=439;
    session.configure(s);
    resized(439,439);
    fake::rejectSecondEye(535);
    s.eyePixels=535;
    session.configure(s);
    resized(439,439,true);
    resized(439,439,true);
    expect(fake::matchingCreations()==2,"failed resize retried every frame");
    s.eyePixels=0;
    s.renderScale=.75f;
    session.configure(s);
    resized(336,300);
    stop(session);
    // A saved custom size must survive a new XR session. If allocation
    // fails at startup, both eyes should still reach a working size.
    fake::reset(id);
    s.eyePixels=535;
    fake::rejectSecondEye(s.eyePixels);
    session.start(id,s);
    resized(291,260,true);
    stop(session);
    fake::reset(id);
    session.start(id,s);
    resized(535,535);
    stop(session);
    std::puts("PASS: 200%, exact custom square, failed right-eye allocation, recovery and restart.");
    std::printf("Courtyard at 90 deg: %.2f full vs %.2f reconstructed. Live mode switches passed.\n",
                full.lit, limited.lit);
}
} // namespace

int main(int argc,char** argv) try {
    // Software rendering shares one processor with this thread, which stands
    // in for the game. Below the session's priority it can starve for seconds.
    SetThreadPriority(GetCurrentThread(),THREAD_PRIORITY_HIGHEST);
    const bool warp=vr::test::software(argc,argv);
    vr::ComPtr<ID3D11Device> device;
    vr::ComPtr<ID3D11DeviceContext> ctx;
    if (!vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&ctx)) {
        std::puts("Requested D3D11 adapter unavailable for projection test.");
        return 77;
    }
    const auto id = vr::adapterId(device.Get());
    Source source(device.Get(), ctx.Get());
    game(id, source);
    stabilized(id,source);
    demo(id);
    compareModes(id,device.Get(),ctx.Get());
    std::puts("PASS: projection views, coverage, recenter, stereo screens, explicit quads, demo tracking and shutdown.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
