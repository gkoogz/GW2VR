#pragma once
// Include after openxr_platform.h with XR_USE_PLATFORM_WIN32.
#include "DeskWindow.h"
#include "KeyFinder.h"
#include "KeyPresses.h"

namespace vr {
// Bare hands from the runtime. Any failure ends it for this session and
// nothing else notices.
class HandTips {
    PFN_xrCreateHandTrackerEXT create_{};
    PFN_xrDestroyHandTrackerEXT destroy_{};
    PFN_xrLocateHandJointsEXT locate_{};
    PFN_xrConvertWin32PerformanceCounterToTimeKHR convert_{};
    XrInstance instance_{};
    XrHandTrackerEXT hands_[2]{};
    bool failed_{true},sources_{};
    template<class F> bool get(const char* name,F& f) noexcept {
        PFN_xrVoidFunction p{};
        static_assert(sizeof f==sizeof p);
        if(xrGetInstanceProcAddr(instance_,name,&p)!=XR_SUCCESS || !p)return false;
        std::memcpy(&f,&p,sizeof p);
        return true;
    }
public:
    // Only with XR_EXT_hand_tracking enabled on this instance.
    void bind(XrInstance instance,XrSystemId system,bool clock,bool sources) noexcept {
        instance_=instance;sources_=sources;
        XrSystemHandTrackingPropertiesEXT hand{XR_TYPE_SYSTEM_HAND_TRACKING_PROPERTIES_EXT};
        XrSystemProperties props{XR_TYPE_SYSTEM_PROPERTIES};
        props.next=&hand;
        failed_=xrGetSystemProperties(instance,system,&props)!=XR_SUCCESS || !hand.supportsHandTracking ||
            !get("xrCreateHandTrackerEXT",create_) || !get("xrDestroyHandTrackerEXT",destroy_) ||
            !get("xrLocateHandJointsEXT",locate_);
        if(clock && !failed_)get("xrConvertWin32PerformanceCounterToTimeKHR",convert_);
    }
    bool open(XrSession session) noexcept {
        for(unsigned i=0;i<2 && !failed_;++i)if(!hands_[i]) {
            XrHandTrackerCreateInfoEXT info{XR_TYPE_HAND_TRACKER_CREATE_INFO_EXT};
            info.hand=i?XR_HAND_RIGHT_EXT:XR_HAND_LEFT_EXT;
            info.handJointSet=XR_HAND_JOINT_SET_DEFAULT_EXT;
            // Fingers seen by the cameras, never fingers guessed from a
            // controller that lies on the desk.
            XrHandTrackingDataSourceEXT seen=XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT;
            XrHandTrackingDataSourceInfoEXT from{XR_TYPE_HAND_TRACKING_DATA_SOURCE_INFO_EXT};
            from.requestedDataSourceCount=1;from.requestedDataSources=&seen;
            if(sources_)info.next=&from;
            auto made=create_(session,&info,hands_+i);
            if(made!=XR_SUCCESS && sources_) {info.next=nullptr;sources_=false;made=create_(session,&info,hands_+i);}
            if(made!=XR_SUCCESS) {hands_[i]=XR_NULL_HANDLE;failed_=true;}
        }
        if(failed_)close();
        return !failed_;
    }
    void close() noexcept {
        for(auto& h:hands_)if(h) {destroy_(h);h=XR_NULL_HANDLE;}
    }
    XrTime when(int64_t counter,XrTime otherwise) const noexcept {
        LARGE_INTEGER c;
        c.QuadPart=counter;
        XrTime t{};
        return convert_ && convert_(instance_,&c,&t)==XR_SUCCESS && t>0?t:otherwise;
    }
    unsigned read(XrSpace room,XrTime when,float (&out)[KeyFinder::tips][3],unsigned& left) noexcept {
        constexpr XrHandJointEXT ends[]{XR_HAND_JOINT_THUMB_TIP_EXT,XR_HAND_JOINT_INDEX_TIP_EXT,XR_HAND_JOINT_MIDDLE_TIP_EXT,
                                        XR_HAND_JOINT_RING_TIP_EXT,XR_HAND_JOINT_LITTLE_TIP_EXT};
        unsigned n=0;
        left=0;
        for(const auto hand:hands_)if(hand && !failed_) {
            XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT]{};
            XrHandJointLocationsEXT all{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
            all.jointCount=XR_HAND_JOINT_COUNT_EXT;all.jointLocations=joints;
            XrHandJointsLocateInfoEXT ask{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
            ask.baseSpace=room;ask.time=when;
            const auto got=locate_(hand,&ask,&all);
            if(got==XR_ERROR_TIME_INVALID)continue;
            if(got!=XR_SUCCESS) {failed_=true;return 0;}
            if(!all.isActive)continue;
            for(const auto end:ends)if(joints[end].locationFlags&XR_SPACE_LOCATION_POSITION_VALID_BIT) {
                const auto& p=joints[end].pose.position;
                out[n][0]=p.x;out[n][1]=p.y;out[n++][2]=p.z;
            }
            if(hand==hands_[0])left=n;
        }
        return n;
    }
};

// Joins presses and hands, and moves the keyboard window to what they say.
// The place is kept in the room, so a recentred seat changes nothing.
class KeyboardSearch {
    HandTips hands_;
    KeyFinder finder_;
    KeyFinder::Place shown_{};
    bool on_{},ready_{},placed_{};
    unsigned silent_{}; // presses in a row without a hand
    unsigned heard_{},handless_{}; // presses since the search began
    XrTime last_{};
    void forget() noexcept {finder_.reset();placed_=false;silent_=0;}
public:
    void bind(XrInstance instance,XrSystemId system,bool clock,bool sources=false) noexcept {hands_.bind(instance,system,clock,sources);}
    void close() noexcept {
        if(on_)keyPresses.listen(false);
        hands_.close();
        on_=ready_=false;
        forget();
    }
    void roomChanged() noexcept {forget();}
    KeyFinder::Report report() const noexcept {
        using State=KeyFinder::Report::State;
        auto r=finder_.report();
        r.heard=heard_;r.handless=handless_;
        r.state=!on_?State::Off:finder_.found()?State::Found:!ready_ || silent_>=3?State::NoHands:State::Looking;
        return r;
    }
    // Once per refresh, with the recentred head and its heading in the room.
    void step(bool wanted,XrSession session,XrSpace room,XrTime display,const XrVector3f& head,float yaw,
              DeskWindow::Place& place) noexcept {
        if(!wanted) {if(on_)close();return;}
        if(!on_) {on_=true;heard_=handless_=0;keyPresses.listen(true);}
        ready_=hands_.open(session);
        KeyPresses::Press press;
        for(unsigned i=0;i<2 && keyPresses.take(press);++i) {
            ++heard_;
            LARGE_INTEGER now{},rate{};
            QueryPerformanceCounter(&now);QueryPerformanceFrequency(&rate);
            float x,z,tip[KeyFinder::tips][3]{};
            if(!ready_ || now.QuadPart-press.at>rate.QuadPart/2 || !KeyFinder::key(press.scan,x,z))continue;
            // The finger rests on the key for a moment. The present is still
            // right if the runtime does not keep the past.
            const auto then=hands_.when(press.at,display);
            unsigned left=0,n=hands_.read(room,then,tip,left);
            if(!n && then!=display)n=hands_.read(room,display,tip,left);
            silent_=n?0:silent_+1;
            handless_+=!n;
            finder_.add(press.scan,tip,left,n-left);
        }
        finder_.step(double(display)*1.e-9,yaw);
        if(finder_.found()) {
            const float c=std::cos(yaw),s=std::sin(yaw);
            if(!placed_) { // glide from where the window is now
                shown_={head.x+c*place.right-s*place.forward,head.y-place.down,head.z-s*place.right-c*place.forward,yaw};
                placed_=true;
            }
            auto to=finder_.place();
            to.y-=.008f; // the middle of a fingertip is above the key
            const float dt=std::clamp(float(display-last_)*1.e-9f,0.f,.1f);
            const bool there=std::hypot(to.x-shown_.x,to.y-shown_.y,to.z-shown_.z)<.0005f && std::abs(to.turn-shown_.turn)<.001f;
            const float k=there?1:1-std::exp(-dt/.35f);
            // The heading may have been counted a full turn apart.
            shown_.turn=to.turn+std::remainder(shown_.turn-to.turn,6.2831853f)*(1-k);
            shown_.x=to.x+(shown_.x-to.x)*(1-k);
            shown_.y=to.y+(shown_.y-to.y)*(1-k);
            shown_.z=to.z+(shown_.z-to.z)*(1-k);
            const float x=shown_.x-head.x,z=shown_.z-head.z;
            place.right=c*x-s*z;place.forward=-(s*x+c*z);place.down=head.y-shown_.y;
            place.turn=std::remainder(shown_.turn-yaw,6.2831853f);
        }
        last_=display;
    }
};
} // namespace vr
