#pragma once
#include "Observer.h"
#include "good_render.h"
#include <algorithm>
#include <cmath>
#include <iomanip>
#include <locale>
#include <sstream>

namespace vr {
// Render-thread probe. Observe world-finished callbacks within one Nexus
// post-render interval. Report only relative values and aggregate counts.
class ViewWatch {
    uint64_t started_{};
    bool active_{}, anchored_{};
    unsigned posts_{}, total_{}, count_{}, multiple_{}, separated_{}, peak_{}, skipped_{};
    float maxTurn_{}, shiftAtTurn_{}, maxGap_{}, lateral_{}, vertical_{}, forward_{}, angle_{};
    good_render::Camera anchor_{}, first_{};
    std::string report_;
    static float distance(const CameraDelta& d) {
        return std::hypot(d.translation[0],d.translation[1],d.translation[2]);
    }
    static float turn(const CameraDelta& d) {
        return std::acos(std::clamp(d.rotation[8],-1.f,1.f))*57.2957795f;
    }
public:
    bool active() const { return active_; }
    const std::string& report() const { return report_; }
    void start(uint64_t now) {
        *this=ViewWatch{};
        started_=now;
        active_=true;
    }
    void observe(const good_render::Moment& m) {
        if(!active_ || m.moment!=good_render::MOMENT_WORLD_FINISHED) return;
        CameraDelta reference;
        if(m.map || !m.camera || !relativeCamera(*m.camera,anchored_?anchor_:*m.camera,reference)) {
            ++skipped_;
            return;
        }
        if(!anchored_) { anchor_=*m.camera; anchored_=true; }
        if(!count_) {
            first_=*m.camera;
            const float yaw=turn(reference);
            if(yaw>maxTurn_) { maxTurn_=yaw; shiftAtTurn_=distance(reference); }
        } else {
            CameraDelta d;
            if(!relativeCamera(*m.camera,first_,d)) { ++skipped_; return; }
            if(count_==1) ++multiple_;
            const float gap=distance(d)*1000.f;
            if(gap>1.f) ++separated_;
            if(gap>maxGap_) {
                maxGap_=gap;
                lateral_=d.translation[0]*1000.f;
                vertical_=d.translation[1]*1000.f;
                forward_=d.translation[2]*1000.f;
                angle_=turn(d);
            }
        }
        peak_=std::max(peak_,++count_);
        ++total_;
    }
    void post(uint64_t now) {
        if(!active_) return;
        ++posts_;
        count_=0;
        first_={};
        if(now-started_<15000) return;
        active_=false;
        anchor_={};
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out<<"Camera watch | "<<total_<<" valid world views in "<<posts_<<" posts, "<<skipped_<<" excluded\n"
           <<"Most views per post "<<peak_<<" | posts with multiple views "<<multiple_
           <<" | extra views displaced over 1 mm "<<separated_;
        out<<std::fixed<<std::setprecision(2);
        if(maxGap_>0)
            out<<"\nLargest same-post gap "<<maxGap_<<" mm | right/up/forward "<<lateral_<<"/"<<vertical_<<"/"<<forward_
               <<" mm | direction change "<<angle_<<" deg";
        if(total_)
            out<<"\nLargest turn from initial direction "<<maxTurn_<<" deg | origin shift then "<<shiftAtTurn_<<" m";
        if(!total_) out<<"\nNo valid world cameras. Check Good Render and close the map.";
        else if(!multiple_) out<<"\nNo second view observed through Good Render.";
        else out<<"\nMultiple callbacks alone do not establish stereo.";
        report_=out.str();
    }
};
} // namespace vr
