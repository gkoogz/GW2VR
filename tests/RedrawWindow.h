#pragma once
// Gate only an already scheduled redraw of last frame's geometry. Never
// pace the display, consume the request, or wait for a packet to complete.
#include "View.h"
#include <algorithm>
#include <cmath>
#include <cstdint>
namespace vr::audit {
// Try one short extension only with an actual build running. Count
// from the original deadline. A slow worker could lose its capture
// rate if it gave up too many draws.
struct BuildMargin {
    static double until(double now,double start,double due,double requested,float period,
                        float spacing,unsigned ms) noexcept {
        if(!(ms>0 && (ms<=5 || ms==7) && period>=10 && period<=17 && spacing>0 && spacing<=22 &&
             start>0 && due>start && due-start<=2*period && now>=due &&
             requested>0 && now>=requested && now-requested<=period*1.5))return 0;
        const double end=due+std::min(double(ms),period*(ms==7?.56:.4));
        return now<end ? end : 0;
    }
    // Test only a candidate already past upload at the normal deadline.
    // Use the last completed upload-to-ready duration, including launch
    // and scheduling costs. Never read the running job's partial result.
    static bool fits(double due,double end,double uploaded,double priorUpload,double priorBuilt) noexcept {
        return priorUpload>0 && priorBuilt>priorUpload && priorBuilt<=uploaded &&
            uploaded<=due && due<end && due-priorBuilt<=180. &&
            uploaded+(priorBuilt-priorUpload)<=end;
    }
};
struct RedrawWindow {
    Eye eye{};
    float feet[3]{};
    float desk{};
    uint64_t generation{};
    bool tracked{};
    bool quiet(const RedrawWindow& current) const noexcept {
        // Treat a discontinuity in ANY channel as a reason to draw now.
        if(!tracked || !current.tracked || !generation || generation!=current.generation ||
           !(std::abs(std::remainder(desk-current.desk,6.283185307179586f))<.006f))return false;
        double a=0,b=0,dot=0,offset=0,walk=0;
        for(unsigned k=0;k<4;++k) {
            const double l=eye.orientation[k],r=current.eye.orientation[k];
            a+=l*l;b+=r*r;dot+=l*r;
        }
        for(unsigned k=0;k<3;++k) {
            const double delta=eye.position[k]-current.eye.position[k];
            const double move=feet[k]-current.feet[k];
            offset+=delta*delta;walk+=move*move;
        }
        // A head turn of 0.7 degrees, lean of 3 mm or a moving character
        // immediately gets the ordinary deadline. Quaternion sign is immaterial.
        return a>.99 && a<1.01 && b>.99 && b<1.01 &&
               dot*dot>.9999627*a*b && offset<9.e-6 && walk<.0004;
    }
    bool mayHold(const RedrawWindow& current,double since,double late,float period,bool building) const noexcept {
        // A bounded chance for an in-flight build to finish. Never wait for
        // work nobody has started and always recheck at a newer pose.
        return building && period>=4 && period<=25 && late>=0 && late<period*.5 &&
               since>0 && since<period*2.7 && quiet(current);
    }
};
} // namespace vr::audit
