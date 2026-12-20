#pragma once
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <vector>
#include <sstream>
#include <iomanip>

namespace vr {
// All times are wall milliseconds. Skip missed periods, never run missed
// poses back to back to make the reported frame count look better.
struct PosePacer {
    double deadline{};
    double next(double now,double period) {
        if(!deadline || now+period<deadline) deadline=now;
        if(now>=deadline+period) deadline+=std::floor((now-deadline)/period)*period;
        double target=deadline;
        deadline+=period;
        return target;
    }
    static double yaw(double start,double now,double seconds) {
        return 6.283185307179586*std::clamp((now-start)/(1000.*seconds),0.,1.);
    }
};
struct TurnSeries {
    std::vector<double> samples;
    void add(double value) {if(std::isfinite(value) && value>=0) samples.push_back(value);}
    double percentile(double fraction) const {
        if(samples.empty()) return 0;
        auto sorted=samples;
        size_t i=std::min(sorted.size()-1,size_t(fraction*sorted.size()));
        std::nth_element(sorted.begin(),sorted.begin()+i,sorted.end());
        return sorted[i];
    }
};
struct TurnTiming {
    unsigned pairs{},missed{},gaps{},lastScene{},fresh{};
    double first{},last{},lastYaw{},sumAngle{},maxStep{},totalNative{},totalUploads{},totalBindings{},totalOverlays{};
    TurnSeries intervals,submit,gpu,age;
    void observe(double now,double yaw,double cpu,double commands,unsigned scene,
                 double captureAge,unsigned draws,unsigned uploads,unsigned bindings,unsigned overlays) {
        if(!pairs) first=now;
        if(pairs) {
            const double interval=now-last;
            intervals.add(interval);
            const double step=std::abs(std::remainder(yaw-lastYaw,360.));
            maxStep=std::max(step,maxStep);
            sumAngle+=step;
            if(interval>1000./60.) {
                ++gaps;
                missed+=unsigned(std::round(interval*.09))-1;
            }
        }
        last=now; lastYaw=yaw;
        if(lastScene!=scene) ++fresh;
        lastScene=scene;
        ++pairs;
        totalNative+=cpu;
        totalUploads+=uploads;
        totalBindings+=bindings;
        totalOverlays+=overlays;
        totalDraws+=draws;
        submit.add(commands);
        age.add(captureAge);
    }
    double totalDraws{};
    std::string report(const char* label) const {
        if(!pairs) return {};
        std::ostringstream o;
        o<<std::fixed<<std::setprecision(3)<<"\nHead sweep "<<label<<" | pairs "<<pairs
         <<" | measured Hz "<<(last>first?1000.*(pairs-1)/(last-first):0.)
         <<" | travel deg "<<sumAngle<<" | largest step deg "<<maxStep
         <<" | gaps over 16.67 ms "<<gaps<<" | estimated missed periods "<<missed
         <<" | interval median ms "<<intervals.percentile(.5)<<" | interval p95 ms "<<intervals.percentile(.95)
         <<" | interval p99 ms "<<intervals.percentile(.99)<<" | interval max ms "<<intervals.percentile(1)
         <<" | native CPU mean ms "<<totalNative/pairs<<" | command median ms "<<submit.percentile(.5)
         <<" | command p95 ms "<<submit.percentile(.95)<<" | GPU samples "<<gpu.samples.size()
         <<" | GPU median ms "<<gpu.percentile(.5)<<" | GPU p95 ms "<<gpu.percentile(.95)
         <<" | distinct scenes "<<fresh<<" | age median ms "<<age.percentile(.5)
         <<" | draws per pair "<<totalDraws/pairs<<" | transforms per pair "<<totalUploads/pairs
         <<" | binding calls per pair "<<totalBindings/pairs<<" | extra draws per pair "<<totalOverlays/pairs;
        return o.str();
    }
};
}
