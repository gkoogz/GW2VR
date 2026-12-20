#include "Heading.h"
#include "DeskTurn.h"
#include <cmath>
#include <cstdio>
#include <limits>
#include <stdexcept>

namespace {
using namespace DirectX;
using namespace vr;

void expect(bool result, const char* message) {
    if (!result) throw std::runtime_error(message);
}

void same(FXMVECTOR a, FXMVECTOR b, const char* name) {
    expect(XMVector3NearEqual(a, b, XMVectorReplicate(.00001f)), name);
}

good_render::Camera camera(float pitch = 0, float yaw = 0, float roll = 0) {
    const auto axes = XMMatrixRotationRollPitchYaw(pitch, yaw, roll);
    good_render::Camera c{};
    XMFLOAT3 front, up;
    XMStoreFloat3(&front, axes.r[2]);
    XMStoreFloat3(&up, axes.r[1]);
    c.front[0] = front.x; c.front[1] = front.y; c.front[2] = front.z;
    c.up[0] = up.x; c.up[1] = up.y; c.up[2] = up.z;
    return c;
}
XMVECTOR orient(const Eye& e, FXMVECTOR direction) {
    const auto* q = e.orientation;
    return XMVector3Rotate(direction, XMVectorSet(q[0], q[1], q[2], q[3]));
}
XMVECTOR vec(const float* p) { return XMVectorSet(p[0], p[1], p[2], 0); }

// Independently expand an XR direction or offset onto the camera's world
// axes. The minus sign converts forward from -Z (XR) to +Z (Mumble).
XMVECTOR world(const good_render::Camera& c, FXMVECTOR v) {
    const auto f = vec(c.front), u = vec(c.up);
    const auto r = XMVector3Cross(u, f);
    return XMVectorAdd(XMVectorScale(r, XMVectorGetX(v)),
        XMVectorSubtract(XMVectorScale(u, XMVectorGetY(v)), XMVectorScale(f, XMVectorGetZ(v))));
}

void turns() {
    Heading h;
    Eye first;
    expect(h.align(camera(), first), "first frame");
    const auto forward = XMVectorSet(0,0,-1,0);
    for (float sign : {1.f,-1.f}) {
        Eye right;
        right.position[0] = .032f;
        expect(h.align(camera(0, sign*XM_PIDIV2), right), "90-degree camera turn");
        same(orient(right, forward), XMVectorSet(-sign,0,0,0), "compensate yaw");
        same(vec(right.position), XMVectorSet(0,0,-sign*.032f,0), "rotate right eye offset");
    }
    Eye reversed;
    expect(h.align(camera(0,XM_PI), reversed), "180-degree camera turn");
    same(orient(reversed, forward), XMVectorSet(0,0,1,0), "reverse direction");
    same(vec(reversed.position), XMVectorZero(), "observer stays at camera");
    h.reset();
    Eye recentered;
    expect(h.align(camera(0,XM_PI), recentered), "explicit recenter");
    same(orient(recentered, forward), forward, "new neutral direction");
}

void arbitraryMotion() {
    Heading h;
    auto start = camera(-.29f, .61f, .2f);
    start.position[0] = 1540;
    Eye neutral;
    expect(h.align(start, neutral), "inclined anchor");
    const auto head = XMQuaternionRotationRollPitchYaw(.17f, -.72f, .37f);
    XMFLOAT4 q;
    XMStoreFloat4(&q, head);
    for (auto current : {camera(), camera(XM_PIDIV2), camera(0,0,XM_PIDIV2),
                         camera(-.57f, 2.8f, .83f), start}) {
        current.position[1] += 192;
        current.position[2] -= 351;
        Eye pair[2]{};
        for (int i = 0; i < 2; ++i) {
            const Eye input{{q.x,q.y,q.z,q.w}, {i ? .032f : -.032f, .08f, -.21f},
                            -.8f, 1.2f, -1.1f, .9f};
            auto& result = pair[i];
            result = input;
            expect(h.align(current, result), "moving camera");
            for (int k = 0; k < 3; ++k) {
                const auto axis = XMMatrixIdentity().r[k];
                same(world(current, orient(result, axis)), world(start, orient(input, axis)),
                     "world heading invariant, including pitch, roll and XR input");
            }
            same(world(current, vec(result.position)), world(start, vec(input.position)),
                 "observer follows current position, XR offset unchanged in world basis");
            expect(result.left == input.left && result.right == input.right &&
                   result.down == input.down && result.up == input.up, "preserve asymmetric FOV");
        }
        const auto ipd = XMVector3Length(XMVectorSubtract(vec(pair[0].position), vec(pair[1].position)));
        expect(std::abs(XMVectorGetX(ipd) - .064f) < 1e-6f, "preserve IPD");
    }
}

void levelHorizon() {
    for (float yaw : {0.f, 1.24f, -2.75f}) {
        const auto horizontal = camera(0, yaw);
        for (float pitch : {-.93f, 0.f, .58f}) {
            auto source = camera(pitch, yaw, .31f);
            source.position[1] = 30;
            for (float turn : {0.f, XM_PIDIV2, -XM_PIDIV2, XM_PI}) {
                Eye eye;
                eye.orientation[1] = std::sin(turn/2);
                eye.orientation[3] = std::cos(turn/2);
                const auto ray = XMVectorSet(0,0,-1,0);
                const auto expected = world(horizontal, orient(eye, ray));
                expect(Heading::level(source, eye), "level yaw");
                same(world(source, orient(eye, ray)), expected, "turn about true world up");
                const auto up = XMVectorSet(0,1,0,0);
                same(world(source, orient(eye, up)), up, "level horizon during turn");
            }
            XMFLOAT4 q;
            XMStoreFloat4(&q, XMQuaternionRotationRollPitchYaw(.22f, -.73f, -.4f));
            Eye pair[2]{};
            for (int i = 0; i < 2; ++i) {
                const Eye input{{q.x,q.y,q.z,q.w}, {i ? .032f : -.032f,.08f,-.21f},
                                -.8f,1.2f,-1.1f,.9f};
                auto& eye = pair[i];
                eye = input;
                expect(Heading::level(source, eye), "level tilted headset");
                for (int k = 0; k < 3; ++k) {
                    const auto axis = XMMatrixIdentity().r[k];
                    same(world(source, orient(eye, axis)), world(horizontal, orient(input, axis)),
                         "preserve headset pitch, roll and yaw");
                }
                same(world(source, vec(eye.position)), world(horizontal, vec(input.position)),
                     "preserve offset and lean");
                expect(eye.left == input.left && eye.right == input.right &&
                       eye.down == input.down && eye.up == input.up, "level asymmetric FOV");
            }
            const auto gap = XMVectorSubtract(vec(pair[0].position), vec(pair[1].position));
            expect(std::abs(XMVectorGetX(XMVector3Length(gap)) - .064f) < 1e-6f, "level IPD");
        }
    }
    for (float pitch : {XM_PIDIV2, -XM_PIDIV2}) {
        Eye eye;
        eye.position[2] = -.15f;
        expect(!Heading::level(camera(pitch, .22f), eye), "reject vertical camera");
        expect(eye.position[2] == -.15f && eye.orientation[3] == 1, "preserve eye at poles");
    }
}

void deskSteering() {
    const auto forward = XMVectorSet(0,0,-1,0);
    const auto up = XMVectorSet(0,1,0,0);
    const auto lean = XMVectorSet(.15f,.06f,-.22f,0);
    const auto head = XMQuaternionRotationRollPitchYaw(-.17f,.58f,.37f);
    XMFLOAT4 q;
    XMStoreFloat4(&q, head);
    // Turn the desk through a complete revolution in each direction.
    // A neutral headset looks down the new forward axis after every drag.
    for (int deg = -360; deg <= 360; deg += 5) {
        const float yaw = XMConvertToRadians(float(deg));
        const auto neutral = camera(0, -yaw);
        Eye still;
        expect(Heading::desk(neutral, yaw, still), "desk follows mouse drag");
        same(orient(still, forward), forward, "desk applied mouse drag twice");
        same(vec(still.position), XMVectorZero(), "desk moved neutral eye");
        for (auto source : {camera(.35f,-yaw,.33f), camera(-.5f,1.61f,-.12f),
                            camera(XM_PIDIV2,.35f), camera(0,-yaw+XM_PI)}) {
            source.position[0] = 260;
            source.position[1] = 32;
            source.position[2] = -570;
            Eye center;
            expect(Heading::desk(source,yaw,center), "desk with independent source rotation");
            same(world(source,orient(center,forward)),vec(neutral.front),"desk direction drift");
            same(world(source,orient(center,up)),up,"desk horizon tilted");
            Eye pair[2]{};
            for (int i = 0; i < 2; ++i) {
                const auto offset = XMVector3Rotate(XMVectorSet(i ? .032f : -.032f,0,0,0),head);
                XMFLOAT3 p;
                XMStoreFloat3(&p, XMVectorAdd(lean,offset));
                const Eye input{{q.x,q.y,q.z,q.w}, {p.x,p.y,p.z},
                                i ? -.85f : -1.15f, i ? 1.15f : .85f, -1.f, .95f};
                auto& eye = pair[i];
                eye = input;
                expect(Heading::desk(source,yaw,eye), "desk free look");
                for (int k=0; k<3; ++k) {
                    const auto axis = XMMatrixIdentity().r[k];
                    same(world(source,orient(eye,axis)),world(neutral,orient(input,axis)),
                         "desk lost independent head yaw, pitch or roll");
                }
                same(world(source,vec(eye.position)),world(neutral,vec(input.position)),
                     "desk changed lean or added a camera offset");
                expect(eye.left==input.left && eye.right==input.right &&
                       eye.up==input.up && eye.down==input.down,"desk changed lens");
            }
            const auto ipd = XMVector3Length(XMVectorSubtract(vec(pair[1].position),vec(pair[0].position)));
            expect(std::abs(XMVectorGetX(ipd)-.064f)<1e-6f, "desk lost stereo separation");
        }
    }
}

void failure() {
    const float nan = std::numeric_limits<float>::quiet_NaN();
    for (float badYaw : {nan, std::numeric_limits<float>::infinity()}) {
        Eye untouched;
        untouched.position[0] = .032f;
        expect(!Heading::desk(camera(),badYaw,untouched) &&
               untouched.position[0]==.032f && untouched.orientation[3]==1,"invalid desk yaw");
    }
    auto reject = [](good_render::Camera c, Eye eye) {
        Heading h;
        Eye first;
        expect(h.align(camera(), first), "anchor for failure");
        const float x = eye.position[0];
        expect(!Heading::level(c, eye), "reject invalid level input");
        expect(eye.position[0] == x, "level failure preserves input");
        expect(!Heading::desk(c, 1.f, eye), "reject invalid desk input");
        expect(eye.position[0] == x, "desk failure preserves input");
        expect(!h.align(c, eye), "reject invalid input");
        expect(eye.position[0] == x, "failure preserves input");
        Eye next;
        expect(h.align(camera(0, XM_PIDIV2), next), "re-anchor after invalid sample");
        const auto front = XMVectorSet(0,0,-1,0);
        same(orient(next, front), front, "discard stale anchor");
    };
    reject({}, {});
    auto bad = camera();
    bad.up[2] = 1;
    reject(bad, {});
    bad = camera(); bad.front[1] = nan;
    reject(bad, {});
    bad = camera(); bad.position[0] = nan;
    reject(bad, {});
    Eye eye;
    eye.orientation[3] = 0; reject(camera(), eye);
    eye = {}; eye.position[1] = nan; reject(camera(), eye);
    eye = {}; eye.down = eye.up; reject(camera(), eye);
}
} // namespace

void dragSequence() {
    vr::DeskTurn d;
    using D=vr::DeskDrag;
    auto turn=[&](D mode,float a,float wanted) {
        const float v=d.sample(mode,-std::sin(a),std::cos(a));
        expect(std::abs(std::remainder(v-wanted,6.283185307f))<.00002f,"Wrong desk control yaw");
    };
    turn(D::Follow,.1f,.1f);
    turn(D::FreeLook,-1.2f,.1f);
    turn(D::Follow,-2.f,-2.f);
    for(int sign:{1,-1}) for(int i=0;i<=360;i++) {
        float a=float(sign)*i*.0174532925f;
        turn(D::Follow,a,a);
    }
    turn(D::Follow,.05f,.05f);
    turn(D::FreeLook,.42f,.05f);
    turn(D::FreeLook,2.25f,.05f);
    d.suspend();
    d.suspend();
    turn(D::Relative,2.45f,.05f);
    turn(D::Relative,2.55f,.15f);
    turn(D::Follow,.05f,.05f);
    turn(D::FreeLook,.6f,.05f);
    turn(D::Relative,.6f,.05f);
    turn(D::Relative,1.2f,.65f);
    turn(D::FreeLook,2.8f,.65f);
    turn(D::Relative,-3.f,.65f-5.8f);
    turn(D::Follow,.6f,.6f);
    turn(D::Follow,-2.3f,-2.3f);
    const auto last=d.yaw;
    expect(d.sample(D::Follow,0.f,0.f)==last,"Undefined heading reset the desk");
    expect(d.sample(D::Follow,vr::DeskTurn::unset,1.f)==last,"Nonfinite heading reset the desk");
    expect(!std::isfinite(d.sample(D::Disabled,0.f,1.f)),"Disabled desk retained a heading");
    turn(D::Follow,-2.3f,-2.3f);
    d.reset();
    turn(D::FreeLook,.6f,.6f);
}
int main() try {
    dragSequence();
    turns();
    arbitraryMotion();
    levelHorizon();
    deskSteering();
    failure();
    std::puts("PASS: world-up yaw, desk steering, heading stabilization, IPD, moving observer, recenter and invalid samples.");
    return 0;
} catch (const std::exception& e) {
    std::fprintf(stderr, "FAIL: %s\n", e.what());
    return 1;
}
