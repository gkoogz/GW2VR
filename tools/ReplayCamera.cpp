// Counterfactual orbit with recorded game and XR clocks. No input APIs.
// StudyCamera.py supplies a baseline and a local linear response coefficient.
// Replay the *difference* in command counts, so identical requests preserve
// every recorded sample including jitter and game-side disturbances.
#include "CameraDrive.h"
#include <cstdio>
#include <iostream>
#include <iomanip>
#include <string>
#include <sstream>
#include <cmath>
#include <vector>

namespace {
struct Axis {
    double tail{},offset{};
    void tick(double alpha) {
        const double observed=alpha*tail;
        offset+=observed;
        tail-=observed;
    }
};
}
int main() {
    vr::CameraDrive camera{};
    Axis x,y;
    std::string line;
    std::cout<<std::setprecision(12);
    int64_t lastPrediction{};
    uint64_t seq{};
    uint32_t previousTick{};
    std::vector<std::pair<double,double>> residual;
    while(std::getline(std::cin,line)) {
        uint64_t now,stamp;
        uint32_t tick;
        int reset;
        vr::HeadPoseSample h{};
        double yaw,pitch,origin,deskRate,age,seconds,alpha,gain;
        int originalX,originalY;
        std::istringstream in(line);
        if(!(in>>reset>>now>>tick>>stamp>>h.displayTimeNs>>h.yaw>>h.pitch>>h.yawRate>>h.pitchRate>>
             yaw>>pitch>>origin>>deskRate>>age>>seconds>>originalX>>originalY>>alpha>>gain) ||
           !(alpha>=0 && alpha<=1 && gain>=.0001 && gain<=.009) ||
           (!alpha && (reset || previousTick!=tick || originalX || originalY)) ||
           std::abs(originalX)>48 || std::abs(originalY)>48 || !std::isfinite(yaw+pitch+origin+deskRate+age+seconds)) return 2;
        vr::SceneClock::Sample packet{};
        std::size_t index{};
        if(!(in>>packet.at>>packet.yaw>>packet.pitch>>index)) return 2;
        if(packet.at) {
            // A different turn changes the reported source direction too.
            // Only already observed game samples are available here.
            if(index>=residual.size() || packet.at>now) return 6;
            packet.yaw+=float(residual[index].first);
            packet.pitch+=float(residual[index].second);
        }
        if(reset) {
            x={}; y={}; lastPrediction=0; seq=0;
        } else if(!seq) return 3;
        previousTick=tick;
        x.tick(alpha);
        y.tick(alpha);
        h.stamp=stamp; h.epoch=1; h.valid=true; h.rateValid=true;
        h.sequence=lastPrediction==h.displayTimeNs ? seq : ++seq;
        lastPrediction=h.displayTimeNs;
        const auto sy=std::sin(h.yaw*.5f), cy=std::cos(h.yaw*.5f);
        const auto sp=std::sin(h.pitch*.5f), cp=std::cos(h.pitch*.5f);
        h.orientation[0]=cy*sp; h.orientation[1]=sy*cp;
        h.orientation[2]=-sy*sp; h.orientation[3]=cy*cp;
        yaw=vr::CameraDrive::wrap(yaw+x.offset);
        pitch+=y.offset;
        if(reset || !camera.ready) {
            if(!camera.start(origin,yaw,pitch,-gain,-gain,now,h)) return 4;
            camera.filtered=true;
            camera.x.calibrated=camera.y.calibrated=true;
            camera.lastAt=now-std::min<uint64_t>(now,33);
        }
        camera.origin=origin;
        const auto move=camera.update(h,now,tick,yaw,pitch,origin,age,deskRate,seconds,packet);
        residual.emplace_back(x.offset,y.offset);
        x.tail-=gain*(move.dx-originalX);
        y.tail-=gain*(move.dy-originalY);
        std::cout<<x.offset<<' '<<y.offset<<' '<<move.dx<<' '<<move.dy<<' '<<(move.failure?1:0)<<'\n';
    }
    return std::cout && seq ? 0 : 5;
}
