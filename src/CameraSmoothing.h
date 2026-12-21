#pragma once
#include <algorithm>
#include <cmath>
#include <iterator>

namespace vr {
// Estimate how much of a pending camera turn survives a game update.
// The two families describe a fraction per second (clamped at one) and
// exponential damping. Constant frame times cannot distinguish these, so
// the normal per-frame fit stays in charge until the intervals vary.
// Inputs and outputs are angles. There is no input or runtime dependency.
struct CameraSmoothing {
    static constexpr double rad=.017453292519943295;
    struct Sample {
        double tail{},xx{},xy{},yy{};
        double ratio() const {return xy/xx;}
        double residual() const {return 1.-ratio()*xy/yy;}
        bool usable(double minInput,double minOutput) const {
            return xx>=minInput*rad*rad && yy>=minOutput*rad*rad && xy>0 &&
                ratio()>=.30 && ratio()<=2.40;
        }
    };
    // A short, bounded bank of filters. Each predicts motion from the
    // previous tail and the last delivered packet. Accumulate a separate
    // least-squares sensitivity for each hypothesis.
    static constexpr unsigned damped=18,linearCount=19;
    Sample trial[damped+linearCount]{};
    struct Candidate {
        unsigned index{};
        double tau{.009};
        bool linear() const {return index>=damped;}
        double period() const {return linear() ? .010+.005*(index-damped) : tau;}
        void next() {++index;tau*=1.16;}
    };
    static double remaining(double dt,double duration,bool linear) {
        return linear ? std::max(0.,1.-dt/duration) : std::exp(-dt/duration);
    }
    double sum{},squared{},weight{},period{},residual{};
    unsigned count{};
    bool linear{};

    // A hitch may arrive before the fit is complete. Check against
    // earlier measurements only. This does not adopt a new sensitivity,
    // clear an outstanding command, or authorize movement on its own.
    bool explains(double dt,double sent,double actual,double gain) const {
        if(count<2 || dt*weight<2*sum) return false;
        for(Candidate c;c.index<std::size(trial);c.next()) {
            const auto& s=trial[c.index];
            // Early in a turn the timing history can be very short.
            // Require near exact agreement on both the earlier samples
            // and the current one before accepting a low-energy fit.
            const bool brief=s.xx<rad*rad || s.yy<2*rad*rad;
            if(!s.usable(.12,.25) || s.residual()>(count<3?.00001:brief?.0003:.001)) continue;
            const double scale=std::abs(gain*s.ratio());
            if(scale<.02*rad || scale>.50*rad) continue;
            const double predicted=(s.tail+sent)*s.ratio()*(1-remaining(dt,c.period(),c.linear()));
            const auto tolerance=count<3 ? .015*rad+.004*std::abs(actual) :
                brief ? .05*rad+.035*std::abs(actual) : .10*rad+.05*std::abs(actual);
            if(std::abs(predicted-actual)<tolerance) return true;
        }
        return false;
    }

    // A larger sensitivity than our initial guess can queue more
    // travel than a single camera step can safely account for. Take
    // the tightest remaining room among plausible fits before issuing
    // a packet. No change to selected gain, timing or outstanding debt.
    double headroom(double sign,double gain,double room,double limit) const {
        if(count<3) return room;
        for(const auto& s:trial) {
            if(!s.usable(1,2) || s.residual()>.001) continue;
            const double scale=std::abs(gain*s.ratio());
            if(scale<.02*rad || scale>.50*rad) continue;
            room=std::min(room,limit/s.ratio()-sign*s.tail);
        }
        return std::max(0.,room);
    }

    // Rebase predictors after sensitivity calibration. Observed angles
    // stay in radians. Only the predicted input and its moments change.
    void scale(double factor) noexcept {
        for(auto& s:trial) {
            s.tail*=factor;
            s.xx*=factor*factor;
            s.xy*=factor;
        }
    }
    bool measure(double dt,double sent,double actual,double& gain,double& tail) {
        if(!(dt>=.002 && dt<=.085)) {*this={};return false;}
        constexpr double keep=.92;
        const bool moving=std::abs(sent)+std::abs(actual)>.06*rad;
        if(moving) {
            ++count;
            weight=keep*weight+1;
            sum=keep*sum+dt;
            squared=keep*squared+dt*dt;
        }
        const bool varied=count>=6 && squared*weight>1.015*sum*sum;
        period=0;
        double best=.00065;
        for(Candidate c;c.index<std::size(trial);c.next()) {
            auto& s=trial[c.index];
            const double total=s.tail+sent;
            s.tail=total*remaining(dt,c.period(),c.linear());
            if(!moving) continue;
            const double estimate=total-s.tail;
            s.xx=keep*s.xx+estimate*estimate;
            s.xy=keep*s.xy+estimate*actual;
            s.yy=keep*s.yy+actual*actual;
            if(!varied || !s.usable(3,4) || s.residual()>=best) continue;
            residual=best=s.residual();
            period=c.period();
            linear=c.linear();
            gain=s.ratio();
            tail=s.tail*gain;
        }
        return period>0;
    }
};
} // namespace vr
