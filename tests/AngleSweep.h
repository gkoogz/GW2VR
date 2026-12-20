#pragma once
#include "Observer.h"
#include "good_render.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

namespace vr {
// Tracks the directions observed from ordinary camera motion. Never sends
// input or writes to the game camera. All state stays on the game thread.
struct AngleSweep {
    using Camera=good_render::Camera;
    std::array<Camera,5> saved{};
    Camera candidate{};
    uint64_t since{},last{};
    unsigned count{};
    float degrees{},displacement{},nearest{},maxDistance{25.f};
    bool ready{};
    static float separation(const Camera& a,const Camera& b,float& distance) {
        CameraDelta delta;
        if(!relativeCamera(a,b,delta)) return -1.f;
        const auto& p=delta.translation;
        distance=std::hypot(p[0],p[1],p[2]);
        return 57.2957795f*std::acos(std::clamp(delta.rotation[8],-1.f,1.f));
    }
    void clearCandidate() {since=last=0;ready=false;}
    bool remember(const Camera& cam) {
        clearCandidate();
        if(count==saved.size()) return false;
        float distance{};
        if(separation(cam,count?saved[0]:cam,distance)<0 || distance>maxDistance) return false;
        saved[count++]=cam;
        return true;
    }
    bool observe(const Camera& cam,uint64_t now) {
        ready=false;
        if(!count || count>=saved.size()) return false;
        degrees=separation(cam,saved[0],displacement);
        nearest=degrees;
        for(unsigned i=1;i<count;++i) {
            float distance{};
            nearest=std::min(nearest,separation(cam,saved[i],distance));
        }
        if(nearest<35.f || displacement>maxDistance) {clearCandidate();return false;}
        float motion{};
        if(!since || now<last || now-last>180 || separation(cam,candidate,motion)>.9f || motion>.15f) {
            since=now;
            candidate=cam;
        }
        last=now;
        return ready=now-since>=220;
    }
};
}
