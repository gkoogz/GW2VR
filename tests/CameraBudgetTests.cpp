// Offline timing replay. No input, game process or headset access.
// Assume an ideal absolute camera command at 60 Hz. It immediately sets
// the heading used by later source captures, without changing the avatar.
// Real GW2 controls, orbit motion and point visibility are NOT modeled.
#include "CameraAim.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <stdexcept>
#include <vector>

namespace {
constexpr double degree=3.14159265358979323846/180.;
constexpr double duration=9.8;
void check(bool ok,const char* msg) {if(!ok) throw std::runtime_error(msg);}

// Lion's Arch run 10, walk beginning at scene 134. Consecutive batches
// 135..260 from ProbeEyes: "eye commands" = time since staging began
// at first stereo submission, "interval" = time since prior submission.
// Keep the actual ordering, including the 179 ms spike and startup gap.
struct Timing {double ageMs,intervalMs;};
constexpr Timing logSamples[]{
    {79.27,790.06},{71.07,65.82},{61.71,55.63},{77.41,76.99},{61.04,58.64},{73.40,74.65},
    {59.70,56.23},{64.22,66.01},{59.64,56.45},{78.91,88.17},{59.30,56.41},{75.62,76.85},
    {71.20,78.52},{72.89,87.78},{79.15,89.27},{83.87,91.80},{73.08,64.35},{112.44,124.73},
    {83.20,84.21},{80.94,91.59},{102.19,99.09},{75.72,70.89},{84.72,85.31},{95.65,112.35},
    {76.32,89.26},{90.22,88.01},{83.76,76.69},{60.04,79.24},{75.31,87.90},{87.10,99.91},
    {78.56,66.36},{84.71,80.18},{82.78,98.15},{63.51,89.42},{89.29,100.68},{65.43,54.71},
    {82.63,99.86},{82.15,103.51},{83.72,84.58},{64.76,77.60},{79.98,91.39},{72.44,99.42},
    {69.58,75.93},{76.08,77.97},{72.80,67.03},{80.69,78.45},{74.45,68.31},{70.65,74.49},
    {69.20,80.56},{96.68,98.90},{84.21,88.94},{72.15,66.75},{71.62,76.46},{75.77,78.31},
    {65.71,55.59},{58.17,56.50},{70.97,76.13},{68.62,66.80},{70.70,67.57},{88.08,89.19},
    {81.04,78.70},{86.82,87.22},{76.67,70.87},{83.21,86.62},{84.18,87.70},{78.43,77.71},
    {70.01,68.44},{73.81,77.75},{65.96,66.97},{70.30,74.12},{83.79,100.04},{82.18,83.97},
    {151.30,134.57},{179.29,138.73},{71.10,76.04},{69.54,68.49},{65.59,68.38},{62.49,64.93},
    {80.71,87.37},{71.26,69.26},{86.15,88.36},{77.29,78.36},{86.03,87.29},{64.07,54.44},
    {68.61,78.91},{74.79,78.22},{76.61,68.03},{74.74,66.46},{64.97,66.29},{61.80,64.28},
    {61.03,68.74},{62.00,65.38},{63.75,66.17},{70.38,69.12},{70.18,66.73},{72.99,75.30},
    {63.59,66.67},{68.81,67.30},{66.08,80.31},{74.76,77.31},{64.86,55.62},{63.33,65.31},
    {69.14,76.38},{67.71,66.31},{80.56,80.80},{74.69,64.14},{80.95,78.02},{70.35,66.79},
    {80.06,88.17},{69.71,56.14},{82.52,81.23},{71.30,74.81},{73.30,76.40},{93.03,90.67},
    {69.53,54.38},{63.78,81.08},{74.03,74.20},{63.33,58.49},{60.80,65.10},{72.13,76.54},
    {74.87,67.07},{69.31,57.89},{71.82,75.17},{66.18,65.88},{60.80,79.26},{65.35,66.16},
};
static_assert(sizeof(logSamples)/sizeof(Timing)==126);
struct Packet {double captured,visible;};
std::vector<Packet> packets(int speedup) {
    // Sample 100 was displayed at 1.267 ms with age 774.103 ms.
    // Batch 134 reached first submission after 63.65 ms. It is stale,
    // so command generation remains disabled until batch 135 arrives.
    constexpr double previous=(1.267-774.103+63.65)/1000.;
    std::vector<Packet> result{{(1.267-774.103)/1000.,previous}};
    // The hypothetical 2x case halves both acquisition time and spacing
    // between updates. Replay the trace twice to keep head motion fixed.
    for(int cycle=0;cycle<speedup;++cycle) {
        double t=previous;
        for(auto s:logSamples) {
            t+=s.intervalMs/1000.;
            const double visible=(cycle*duration+t)/speedup;
            const double captured=visible-s.ageMs/(1000.*speedup);
            check(captured>result.back().captured && visible>result.back().visible &&
                  captured<=visible,"Noncausal packet history");
            result.push_back({captured,visible});
        }
    }
    return result;
}
using Curve=double(*)(double);
double sweep(double t) {
    // SimRun walking sweeps at -9 degrees pitch, including the hold.
    return 360.*(std::clamp(t/3.3,0.,1.)+std::clamp((t-5.)/4.8,0.,1.));
}
// Synthetic shoulder check. Ease in and out over 0.18 s at each end,
// pause 0.3 s, then turn back, reverse without a dwell and settle.
// Peak 170 degrees/s. This is a constructed trace, not human telemetry.
double glance(double t) {
    auto ramp=[&](double start,double speed,double cruise) {
        constexpr double ease=.18;
        const double u=std::clamp(t-start,0.,2*ease+cruise);
        if(u<ease) return .5*speed*u*u/ease;
        if(u<=ease+cruise) return speed*(u-.5*ease);
        const double left=2*ease+cruise-u;
        return speed*(ease+cruise-.5*left*left/ease);
    };
    return ramp(.5,160.,.34)+ramp(1.5,-170.,.58)+ramp(2.44,125.,.188);
}
enum Segment {Fast,Slow,Stop,Brake,Reverse,Rest,Count};
using Samples=std::vector<double>;
using Errors=std::array<Samples,Count>;
struct Run {Errors errors;Samples ageMs;unsigned stale{};};
double quantile(Samples samples,double q) {
    check(!samples.empty(),"Missing test segment");
    std::sort(samples.begin(),samples.end());
    return samples[size_t(std::ceil(q*double(samples.size())))-1];
}
double within(const Samples& samples,double margin) {
    const auto n=std::count_if(samples.begin(),samples.end(),[&](double x){return x<=margin;});
    return 100.*double(n)/double(samples.size());
}
void simulate(Run& run,Curve head,const std::vector<Packet>& trace,bool predict) {
    vr::CameraAim aim;
    double camera=0.;
    size_t latest=0;
    std::vector<double> commands;
    // 180 Hz common clock. Source rendering sees the most recent 60 Hz
    // command at its CAPTURE time. The 90 Hz eye uses the latest available
    // packet until another arrives. SourceAge comes only from an already
    // visible packet; neither controller can look ahead in the trace.
    for(int k=0;k<1764;++k) {
        const double t=k/180.;
        while(latest+1<trace.size() && trace[latest+1].visible<=t) ++latest;
        const auto& packet=trace[latest];
        const double age=t-packet.captured;
        if(k%3==0) {
            const double yaw=head(t)*degree*.5,pitch=-9.*degree*.5;
            const double c=std::cos(yaw),s=std::sin(yaw),cp=std::cos(pitch),sp=std::sin(pitch);
            const float q[]{float(c*sp),float(s*cp),float(-s*sp),float(c*cp)};
            // Zero horizon is the same controller without angular lead.
            // Feed stale timing through both branches so both reject it.
            const auto a=aim.target(q,t,camera,2*pitch,(predict || age>.25)?age:0.,true);
            check(a.valid==(age<=.25),"Failed source-age guard");
            if(a.valid) {
                camera=std::remainder(camera+a.yawError,360.*degree);
                check(std::abs(std::remainder(camera-a.yaw,360.*degree))<1.e-6,"Feedback mismatch");
            } else if(head==sweep) ++run.stale;
            commands.push_back(camera);
        }
        if(k%2) continue;
        const double source=packet.captured<0 ? 0. : commands.at(size_t(std::floor(60.*packet.captured)));
        const double error=std::abs(std::remainder(head(t)-source/degree,360.));
        check(std::isfinite(error) && error<=180.,"Bad heading");
        auto record=[&](Segment segment){run.errors[segment].push_back(error);};
        if(head==sweep) {
            run.ageMs.push_back(age*1000.);
            // Skip acceleration and re-acquisition for steady-state error.
            if(t>=.35 && t<3.3) record(Fast);
            if(t>=5.35) record(Slow);
            if(t>=3.3 && t<3.55) record(Stop);
        } else {
            if(t>=1.2 && t<1.45) record(Brake);
            if(t>=2.44 && t<2.69) record(Reverse);
            if(t>=3.4 && t<3.8) record(Rest);
        }
    }
}
Run replay(int speed,bool predict) {
    const auto trace=packets(speed);
    if(speed==1) {
        // Independent checks from walk.csv key 101 and key 112.
        check(std::abs(trace.at(4).captured-.201901)<.0001 &&
              std::abs(trace.at(40).captured-3.203914)<.0001,"Trace alignment");
    }
    Run r;
    simulate(r,sweep,trace,predict);
    simulate(r,glance,trace,predict);
    return r;
}

// Horizontal level-view yaw allowance only. The left and right eyes
// have opposite outer edges, so both must fit the wider half-angle.
// The vertical game FOV (70.02) already falls short even with zero lag.
// No claim of full frustum containment or pixel coverage follows.
constexpr double halfSource=102.46/2.;
constexpr double margin=halfSource-.7328151/degree; // FakeXR eye-pair mode
constexpr double asym=halfSource-.89/degree;        // FakeXR asymmetric outer eye
constexpr const char* names[]{"walk","settled turn","abrupt stop","eased stop","reversal","rest"};
void run() {
    std::printf("Ideal 60 Hz camera, 90 Hz display. Nominal yaw allowances %.3f / %.3f deg.\n",margin,asym);
    check(asym>0. && asym<.25 && margin>9. && margin<9.3,"Lens budget");
    check(std::abs(glance(1.2)-83.2)<1.e-5 && std::abs(glance(3.4))<1.e-5,"Glance endpoints");
    double prior=0;
    for(int speed:{1,2}) {
        const auto base=replay(speed,false);
        const auto lead=replay(speed,true);
        std::printf("Timing %dx. Median age %.2f ms, stale ticks %u. No lead / CameraAim.\n",
                    speed,quantile(base.ageMs,.5),base.stale);
        check(base.stale>0 && base.stale==lead.stale,"Stale start");
        for(int i=0;i<Count;++i) {
            const auto& a=base.errors[i];const auto& b=lead.errors[i];
            std::printf("%-13s n=%3zu  median %5.2f/%5.2f  p95 %5.2f/%5.2f  peak %5.2f/%5.2f deg"
                        "  within yaw %5.1f/%5.1f%%  asymmetric %5.1f/%5.1f%%\n",
                names[i],a.size(),quantile(a,.5),quantile(b,.5),quantile(a,.95),quantile(b,.95),
                quantile(a,1.),quantile(b,1.),within(a,margin),within(b,margin),within(a,asym),within(b,asym));
        }
        for(auto i:{Fast,Slow})
            check(quantile(lead.errors[i],.95)<quantile(base.errors[i],.95),"Steady-turn prediction");
        check(quantile(lead.errors[Rest],1.)<.001,"Failed to settle");
        const auto p95=quantile(lead.errors[Fast],.95);
        if(speed==2) check(p95<prior,"Lower age did not improve prediction");
        prior=p95;
    }
}
}
int main() {
    try {run();} catch(const std::exception& e){std::fprintf(stderr,"%s\n",e.what());return 1;}
    return 0;
}
