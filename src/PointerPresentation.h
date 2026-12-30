#pragma once
#include "PointerRig.h"

namespace vr {
// What the compositor received and what the producer is preparing are
// different observations. Never infer a past sight line from a new pose.
// Store the finite point in its source camera's coordinates, in metres.
// This avoids adding a centimetre-sized displacement to a large map origin.
struct PresentedPick {
    PointerCamera source{};
    float local[3]{};
    uint64_t time{},generation{},epoch{},travel{},sequence{};
    int x{},y{},width{},height{};
    bool orbit{};

    template<class Frame>
    static PresentedPick ring(const Frame& frame,uint64_t now) noexcept {
        const auto& g=frame.grid;
        const auto& lens=frame.lens;
        const float u=frame.cursorX,v=frame.cursorY,z=frame.cursorContact.z;
        if(!frame.mapped || !g || g.route==PointerRoute::Panel || !g.epoch ||
           !frame.generation || !lens.valid() || !now || !(u>=0 && u<1 && v>=0 && v<1) ||
           !(z>0 && std::isfinite(z)))return {};
        // Use the exact pixel-centred UV and registered axial depth in
        // GoldRay. A sky direction has no finite ground intersection.
        return {PointerCamera::capture(frame.camera),
            {(2*u-1)*lens.tanX*z,(1-2*v)*lens.tanY*z,z},
            now,frame.generation,g.epoch,g.travel,frame.sequence,
            int(g.x*g.width),int(g.y*g.height),g.width,g.height,g.orbit};
    }
    // The same point from the producer's side, before both eyes had it.
    static PresentedPick aimed(const PointerInput& input,PointerContact hit,uint64_t now) noexcept {
        const auto lens=input.original.projection.game;
        if(!input.generation || !lens.valid() || !(hit.z>0 && std::isfinite(hit.z)))return {};
        PresentedPick p{input.source,{(2*hit.x-1)*lens.tanX*hit.z,(1-2*hit.y)*lens.tanY*hit.z,hit.z},now,input.generation};
        p.epoch=input.epoch;p.travel=input.travel;p.orbit=input.orbit;
        return p;
    }
    bool same(const PresentedPick& b) const noexcept {
        return time && time==b.time && sequence==b.sequence && generation==b.generation &&
            epoch==b.epoch && travel==b.travel && orbit==b.orbit &&
            x==b.x && y==b.y && width==b.width && height==b.height &&
            source==b.source && std::equal(local,local+3,b.local);
    }
    // The desktop camera may already have moved. Project the old *point*
    // into the new image, never the old pixel. Bounds here are strict.
    // A different hand, menu, lost pose or a point outside the new image
    // must not latch the pointer to the nearest edge.
    bool pixel(const PointerInput& input,uint64_t now,uint64_t motion,int px,int py,
               int w,int h,PointerMap::Pixel& result) const noexcept {
        if(!time || now<time || now-time>100 || generation!=input.generation ||
           epoch!=input.epoch || orbit!=input.orbit || travel!=motion || travel!=input.travel ||
           x!=px || y!=py || width!=w || height!=h ||
           int(input.original.field.sourceX*w)!=px || int(input.original.field.sourceY*h)!=py)
            return false;
        return project(input,w,h,result);
    }
    // A body under the pointer: aim at the ground it stands on instead. The
    // reading may be a frame older and from another spot of the same body.
    bool lower(const GroundDrop& d) noexcept {
        if(!d || !time || d.generation!=generation)return false;
        PointerCamera read{};
        std::copy_n(d.position,3,read.position);std::copy_n(d.front,3,read.front);std::copy_n(d.up,3,read.up);
        CameraDelta delta{};
        if(!relativeCamera(read.camera(),source.camera(),delta))return false;
        float y[3],off[3],above=0,side=0;
        GroundDrop::vertical(source.front,source.up,y);
        for(int k=0;k<3;++k) {
            off[k]=local[k]-(delta.translation[k]+d.local[0]*delta.rotation[k]+d.local[1]*delta.rotation[k+3]+d.local[2]*delta.rotation[k+6]);
            above+=off[k]*y[k];
        }
        for(int k=0;k<3;++k) {const float g=off[k]-above*y[k];side+=g*g;}
        const float down=d.metres+above;
        if(!(side<.7f*.7f && down>.12f && down<=GroundDrop::deepest+1))return false;
        for(int k=0;k<3;++k)local[k]-=down*y[k];
        return true;
    }
    // The point alone, wherever the hand has gone since.
    bool project(const PointerInput& input,int w,int h,PointerMap::Pixel& result,
                 float* inCamera=nullptr) const noexcept {
        if(!time || generation!=input.generation || epoch!=input.epoch || orbit!=input.orbit ||
           w<=0 || h<=0)return false;
        const auto lens=input.original.projection.game;
        CameraDelta delta{};
        if(!lens.valid() || !relativeCamera(source.camera(),input.source.camera(),delta))return false;
        const auto at=[&](int k){
            return delta.translation[k]+local[0]*delta.rotation[k]+
                   local[1]*delta.rotation[k+3]+local[2]*delta.rotation[k+6];
        };
        const float z=at(2);
        if(!(z>.1f && std::isfinite(z)))return false;
        const float right=at(0),up=at(1);
        const float u=.5f+.5f*right/(z*lens.tanX),v=.5f-.5f*up/(z*lens.tanY);
        if(!(u>=0 && u<1 && v>=0 && v<1))return false;
        if(inCamera) {inCamera[0]=right;inCamera[1]=up;inCamera[2]=z;}
        result={int(u*w),int(v*h)};
        return true;
    }
};

// XR thread only. Publish one contact after releasing both swapchain
// images and successfully ending the frame. Never combine partial pairs
// or let a previously accepted contact survive a missing layer.
class PointerPresentation {
    PresentedPick pick_{};
    unsigned eyes_{};
public:
    void begin() noexcept {*this={};}
    template<class Frame> void observe(unsigned eye,const Frame* frame,uint64_t now) noexcept {
        const auto next=frame?PresentedPick::ring(*frame,now):PresentedPick{};
        if(!eye && !eyes_) {pick_=next;eyes_=1;}
        else if(eye==1 && eyes_==1 && pick_.same(next))eyes_=2;
        else eyes_=3;
    }
    PresentedPick take(bool projected) noexcept {
        const auto result=projected && eyes_==2 ? pick_:PresentedPick{};
        begin();
        return result;
    }
};
inline std::atomic<PresentedPick> presentedPick{};

// A lost VIEW can return before publishing a replacement rig. Revoke the
// old ray first so a still-current game field cannot use it after loss.
inline void invalidatePointerTracking() noexcept {
    pointerRig.store({});
    presentedPick.store({});
    headSample.invalidate();
}

enum class AimSource { None, Presented, Ray, Native, Retained };
// Single world resolver for free hover, a click and instant key casts.
// The caller has already given the HUD priority. Keep the producer's rig
// available for new movement even before it has made it through both eyes.
inline AimSource resolveWorld(const PointerInput& input,const PointerRig& rig,
                              const PresentedPick& shown,uint64_t now,uint64_t motion,
                              int x,int y,int width,int height,PointerMap::Pixel& out,
                              PresentedPick* retained=nullptr) noexcept {
    if(retained)*retained={};
    if(x<0 || x>=width || y<0 || y>=height)return AimSource::None;
    if(input.generation) {
        if(!rig.current(now,input.orbit,input.generation,input.epoch))return AimSource::None;
        if(shown.pixel(input,now,motion,x,y,width,height,out)) {
            if(retained)*retained=shown;
            return AimSource::Presented;
        }
    }
    const auto map=input.updated(rig,now);
    if(input.generation && !map.projection)return AimSource::None;
    PointerContact hit{};
    out=map.pixel(x,y,width,height,retained?&hit:nullptr);
    if(retained && input.generation && hit.z) {
        *retained=PresentedPick::aimed(input,hit,now);
        retained->travel=motion;
    }
    return input.generation?AimSource::Ray:AimSource::Native;
}
} // namespace vr
