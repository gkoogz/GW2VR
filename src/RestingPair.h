#pragma once
#include "KeyFinder.h"

namespace vr {
// The keyboard's place from the two controllers lying on it, one at each end.
// They are what every headset tracks well, with or without a view of bare
// hands. Pure maths. Room axes as in KeyFinder.
class RestingPair {
public:
    static constexpr double hold=1.5,patience=120; // seconds
    static constexpr float still=.008f;            // metres they may tremble
    static constexpr float above=.02f;             // the middle of a handle lies this much over the keys
    struct Found {KeyFinder::Place at;float width{};};
    void ask(double now) noexcept {asked_=now;asking_=true;resting_=false;}
    void stop() noexcept {asking_=resting_=false;}
    bool asking() const noexcept {return asking_;}
    float part() const noexcept {return part_;}    // of the time they have to lie still
    // True once, when they lay still long enough. straight: as in KeyFinder.
    bool step(double now,bool seen,const float (&a)[3],const float (&b)[3],const float (&head)[3],float straight,Found& out) noexcept {
        part_=0;
        if(!asking_)return false;
        if(now-asked_>patience) {stop();return false;}
        if(!seen || !plausible(a,b,head)) {resting_=false;return false;}
        if(!resting_ || strays(a,first_[0]) || strays(b,first_[1])) {
            resting_=true;since_=now;n_=0;
            for(int i=0;i<3;++i) {first_[0][i]=a[i];first_[1][i]=b[i];sum_[0][i]=sum_[1][i]=0;}
        }
        for(int i=0;i<3;++i) {sum_[0][i]+=a[i];sum_[1][i]+=b[i];}
        ++n_;
        part_=float(std::min(1.,(now-since_)/hold));
        if(part_<1)return false;
        double p[2][3];
        for(int k=0;k<2;++k)for(int i=0;i<3;++i)p[k][i]=sum_[k][i]/n_;
        const double dx=p[1][0]-p[0][0],dz=p[1][2]-p[0][2];
        // Nobody has to lay the left one on the left.
        double turn=std::atan2(-dz,dx);
        if(std::cos(turn-straight)<0)turn+=3.141592653589793;
        out.at.turn=straight+float(std::remainder(turn-straight,6.283185307179586));
        out.at.x=float(.5*(p[0][0]+p[1][0]));out.at.y=float(.5*(p[0][1]+p[1][1]))-above;out.at.z=float(.5*(p[0][2]+p[1][2]));
        out.width=float(std::hypot(dx,dz))+.06f;
        stop();
        return true;
    }
private:
    static bool strays(const float (&a)[3],const float (&b)[3]) noexcept {return std::hypot(a[0]-b[0],a[1]-b[1],a[2]-b[2])>still;}
    // On one table in front of him, a keyboard's length apart.
    static bool plausible(const float (&a)[3],const float (&b)[3],const float (&head)[3]) noexcept {
        for(int i=0;i<3;++i)if(!std::isfinite(a[i]) || !std::isfinite(b[i]))return false;
        const float apart=std::hypot(b[0]-a[0],b[2]-a[2]),below=head[1]-.5f*(a[1]+b[1]);
        return apart>.2f && apart<.8f && std::abs(a[1]-b[1])<.06f && below>.15f && below<1.1f &&
               std::hypot(.5f*(a[0]+b[0])-head[0],.5f*(a[2]+b[2])-head[2])<1.1f;
    }
    float first_[2][3]{},part_{};
    double sum_[2][3]{},since_{},asked_{};
    unsigned n_{};
    bool asking_{},resting_{};
};
} // namespace vr
