#include "Session.h"
#include "ReferenceFrame.h"
#include "FakeXR.h"
#include "TestDevice.h"
#include <atomic>
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>
#include <thread>

namespace {
using namespace vr;
constexpr float pi=3.14159265358979323846f;

void expect(bool ok, const char* message) {
    if (!ok) throw std::runtime_error(message);
}
bool close(float a, float b) { return std::abs(a-b)<2.e-5f; }
void put(HeadSampleFeed& f, uint64_t token, uint64_t stamp, float yaw, float pitch, float center=0) {
    const float sy=std::sin(.5f*yaw), cy=std::cos(.5f*yaw);
    const float sp=std::sin(.5f*pitch), cp=std::cos(.5f*pitch);
    f.publish(token,stamp,center,cy*sp,sy*cp,-sy*sp,cy*cp);
}

void velocityTests() {
    HeadSampleFeed f;f.enable(true);
    auto putAt=[&](int n,float yaw,float pitch,int64_t ns=0) {
        const float cy=std::cos(.5f*yaw),sy=std::sin(.5f*yaw);
        const float cp=std::cos(.5f*pitch),sp=std::sin(.5f*pitch);
        f.publish(f.ticket(),200+10*n,0,cy*sp,sy*cp,-sy*sp,cy*cp,ns?ns:1000000000LL+n*10000000LL);
        return f.read();
    };
    expect(!putAt(0,pi-.13f,.2f).rateValid,"Initial pose had a velocity");
    for(int i=1;i<20;++i) {
        const auto s=putAt(i,pi-.13f+i*.03f,.2f-.01f*i);
        expect(s.rateValid && std::abs(s.yawRate-3)<.001f && std::abs(s.pitchRate+1)<.001f,
               "Velocity failed across the wrap");
    }
    f.invalidate();
    expect(!putAt(20,.1f,0).rateValid,"Velocity crossed a tracking gap");
    expect(!putAt(21,.13f,0,1200000000LL).rateValid,"Repeated predicted timestamp");
    expect(!putAt(22,1.13f,0).rateValid,"Implausible turn predicted");
    expect(!putAt(23,1.15f,0,1600000000LL).rateValid,"Late predicted timestamp");
}
void feedTests() {
    velocityTests();
    HeadSampleFeed f;
    expect(!f.enabled() && !f.ticket() && !f.read().valid,"Feed was enabled by default");
    f.enable(true);
    const auto initial=f.read().epoch;
    const auto stale=f.ticket();
    f.invalidate();
    put(f,stale,9,0,0);
    expect(!f.read().valid && f.read().epoch==initial,"First invalid sample was not stable");
    put(f,f.ticket(),10,-pi+.2f,.31f,pi-.1f);
    const auto a=f.read();
    expect(a.valid && a.epoch==initial && a.stamp==10 && close(a.yaw,.3f) && close(a.pitch,.31f),
           "Heading wrap or head pitch was wrong");
    f.enable(true);
    put(f,f.ticket(),10,.7f,-.39f);
    const auto b=f.read();
    expect(b.sequence>a.sequence && b.epoch==a.epoch && b.stamp==a.stamp && close(b.pitch,-.39f),
           "A second prediction in the same clock tick was lost");
    const auto token=f.ticket();
    f.invalidate();
    const auto lost=f.read();
    expect(!lost.valid && !lost.stamp && lost.epoch!=a.epoch,"Stale pose survived invalidation");
    put(f,token,11,.1f,.3f);
    expect(!f.read().valid,"An in-flight locate survived cancellation");
    put(f,f.ticket(),12,.3f,0);
    expect(f.read().epoch==lost.epoch,"Reacquisition unexpectedly changed epoch");
    const auto old=f.ticket();
    f.enable(false);
    f.enable(true);
    put(f,old,13,0,0);
    expect(!f.read().valid,"Re-enabling revived an old locate");
    f.publish(f.ticket(),14,0,0,0,0,0);
    expect(!f.read().valid,"Zero quaternion accepted");
    f.publish(f.ticket(),15,0,std::numeric_limits<float>::quiet_NaN(),0,0,1);
    expect(!f.read().valid,"Nonfinite quaternion accepted");
    put(f,f.ticket(),16,0,.5f*pi);
    expect(!f.read().valid,"Undefined heading at pole accepted");
    f.publish(f.ticket(),17,0,0,0,-.6f,-.8f);
    const auto roll=f.read();
    expect(roll.valid && close(roll.yaw,0) && close(roll.pitch,0) && close(roll.orientation[2],-.6f),
           "Head roll changed the forward direction");
    std::atomic<bool> done{false};
    std::thread producer([&] {
        for (uint64_t i=18;i<4018;++i) put(f,f.ticket(),i,(i&1) ? -.7f : .8f,.1f);
        done=true;
    });
    bool coherent=true;
    do {
        const auto q=f.read();
        if (q.stamp>=18) coherent &= q.valid && close(q.yaw,(q.stamp&1) ? -.7f : .8f) && close(q.pitch,.1f);
    } while (!done);
    producer.join();
    expect(coherent && f.read().stamp==4017,"Reader saw parts of two samples");
}

template<class Predicate> void waitFor(Session& session, Predicate ready, const char* reason) {
    const auto end=GetTickCount64()+4500;
    while (!ready()) {
        const auto status=session.status();
        if (status.error) throw std::runtime_error(status.message);
        expect(fake::valid() && session.active() && GetTickCount64()<end,reason);
        Sleep(2);
    }
}

void simulated(ID3D11Device* device, ID3D11DeviceContext* context) {
    const auto id=adapterId(device);
    fake::reset(id);
    fake::display(fake::Display::Visible);
    ReferenceFrame world;
    world.init(device,context);
    Settings s;
    s.immersive=s.staticSource=true;
    s.hud=s.cursor=false;
    s.renderScale=.55f;
    fake::setHead({.62f,.15f});
    Session session;
    session.start(id,s);
    waitFor(session,[]{ return fake::emptyFrames()>0; },"Expected a frame without scene input");
    waitFor(session,[&]{ return world.submit(context,session.bridge); },"No synthetic world");
    waitFor(session,[]{ return fake::projectionFrames()>0; },"Missing initial stereo pair");
    expect(!headSample.read().valid,"Disabled feed published a pose");
    headSample.enable(true);
    const auto initial=headSample.read().epoch;
    auto expectPose=[&](float yaw,float pitch) {
        HeadPoseSample sample;
        waitFor(session,[&] {
            sample=headSample.read();
            return sample.valid && close(sample.yaw,yaw) && close(sample.pitch,pitch);
        },"Predicted VIEW pose did not follow the simulator");
        expect(sample.stamp && sample.stamp<=GetTickCount64(),"Invalid acquisition clock");
        return sample;
    };
    const auto start=expectPose(0,.15f);
    expect(start.epoch==initial,"Initial pose changed epoch");
    fake::setHead({1.04f,-.24f,.43f,.1f,-.27f});
    const auto turned=expectPose(.42f,-.24f);
    expect(turned.epoch==initial && turned.sequence>start.sequence && turned.displayTimeNs>start.displayTimeNs,
           "Ordinary turn reset tracking or lost the prediction clock");
    // Reproduce the real Steam Frame sequence and return to the
    // dashboard. Neither change to XR controller focus should reset yaw.
    fake::display(fake::Display::Focused);
    fake::setHead({1.14f,-.24f});
    expect(expectPose(.52f,-.24f).epoch==initial,"focus gain snapped the camera");
    fake::display(fake::Display::Visible);
    fake::setHead({1.04f,-.24f});
    expect(expectPose(.42f,-.24f).epoch==initial,"visible lost geometry tracking");
    const auto beforePause=fake::emptyFrames();
    fake::display(fake::Display::Hidden);
    waitFor(session,[&] {return fake::emptyFrames()>beforePause && !headSample.read().valid;},
            "hidden headset continued steering");
    fake::display(fake::Display::Visible);
    expect(expectPose(.42f,-.24f).epoch!=initial,"return to visible retained old motion");
    session.recenter();
    const auto centered=expectPose(0,-.24f);
    expect(centered.epoch!=initial,"Recenter retained the old pose epoch");
    fake::Head lost;
    lost.valid=false;
    const auto lostToken=fake::setHead(lost);
    waitFor(session,[&] {
        const auto frame=fake::lastFrame();
        return frame.token==lostToken && frame.layer==fake::Layer::Empty && !headSample.read().valid;
    },"Lost tracking retained valid head orientation");
    const auto inactive=headSample.read().epoch;
    expect(inactive!=centered.epoch,"Lost tracking did not change epoch");
    fake::setHead({.8f,.31f});
    expect(expectPose(-.24f,.31f).epoch==inactive,"Reacquisition changed epoch");
    s.immersive=false;
    session.configure(s);
    waitFor(session,[]{ return fake::monoFrames()>0 && !headSample.read().valid; },
            "A quad fallback continued publishing steering poses");
    s.immersive=true;
    session.configure(s);
    expectPose(-.24f,.31f);
    session.requestStop();
    expect(!headSample.read().valid,"Stop failed to invalidate immediately");
    session.join();
    expect(!headSample.read().valid && !session.status().error && fake::clean() && fake::valid(),
           "Worker did not shut down cleanly");
    headSample.enable(false);
}
} // namespace

int main(int argc,char** argv) try {
    const bool warp=vr::test::software(argc,argv);
    feedTests();
    vr::ComPtr<ID3D11Device> device;
    vr::ComPtr<ID3D11DeviceContext> context;
    if (!vr::test::create(warp,nullptr,D3D11_CREATE_DEVICE_BGRA_SUPPORT,&device,&context) ||
        device->GetFeatureLevel()<D3D_FEATURE_LEVEL_11_0) {
        std::puts("Feed tests passed. Requested D3D11 adapter unavailable for FakeXR integration.");
        return 77;
    }
    simulated(device.Get(),context.Get());
    std::puts("PASS: opt-in VIEW pose, wrap, roll, pitch, tracking loss, recenter, fallback, stop and concurrent reads.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
