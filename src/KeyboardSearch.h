#pragma once
// Include after openxr_platform.h with XR_USE_PLATFORM_WIN32.
#include "DeskWindow.h"
#include "KeyFinder.h"
#include "KeyPresses.h"
#include "RestingPair.h"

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
    XrHandTrackingDataSourceEXT from_{XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT};
    template<class F> bool get(const char* name,F& f) noexcept {
        PFN_xrVoidFunction p{};
        static_assert(sizeof f==sizeof p);
        if(xrGetInstanceProcAddr(instance_,name,&p)!=XR_SUCCESS || !p)return false;
        std::memcpy(&f,&p,sizeof p);
        return true;
    }
public:
    HandTips()=default;
    explicit HandTips(XrHandTrackingDataSourceEXT from):from_(from) {}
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
            auto seen=from_;
            XrHandTrackingDataSourceInfoEXT from{XR_TYPE_HAND_TRACKING_DATA_SOURCE_INFO_EXT};
            from.requestedDataSourceCount=1;from.requestedDataSources=&seen;
            if(sources_)info.next=&from;
            auto made=create_(session,&info,hands_+i);
            if(made!=XR_SUCCESS && sources_ && from_==XR_HAND_TRACKING_DATA_SOURCE_UNOBSTRUCTED_EXT) {info.next=nullptr;sources_=false;made=create_(session,&info,hands_+i);}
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
    // The middle of both hands.
    bool palms(XrSpace room,XrTime when,float (&out)[2][3]) noexcept {
        for(unsigned i=0;i<2;++i) {
            if(!hands_[i] || failed_)return false;
            XrHandJointLocationEXT joints[XR_HAND_JOINT_COUNT_EXT]{};
            XrHandJointLocationsEXT all{XR_TYPE_HAND_JOINT_LOCATIONS_EXT};
            all.jointCount=XR_HAND_JOINT_COUNT_EXT;all.jointLocations=joints;
            XrHandJointsLocateInfoEXT ask{XR_TYPE_HAND_JOINTS_LOCATE_INFO_EXT};
            ask.baseSpace=room;ask.time=when;
            const auto& palm=joints[XR_HAND_JOINT_PALM_EXT];
            if(locate_(hands_[i],&ask,&all)!=XR_SUCCESS || !all.isActive ||
               !(palm.locationFlags&XR_SPACE_LOCATION_POSITION_VALID_BIT))return false;
            out[i][0]=palm.pose.position.x;out[i][1]=palm.pose.position.y;out[i][2]=palm.pose.position.z;
        }
        return true;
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

// Where the two controllers are. Made only when the player asks for it, so a
// session without it never has an action.
class Grips {
    PFN_xrGetInstanceProcAddr find_{xrGetInstanceProcAddr};
    PFN_xrStringToPath path_{};
    PFN_xrCreateActionSet set_{};
    PFN_xrDestroyActionSet drop_{};
    PFN_xrCreateAction action_{};
    PFN_xrSuggestInteractionProfileBindings suggest_{};
    PFN_xrAttachSessionActionSets attach_{};
    PFN_xrCreateActionSpace space_{};
    PFN_xrSyncActions sync_{};
    XrInstance instance_{};
    XrActionSet actions_{};
    XrSpace spaces_[2]{};
    bool frame_{},tried_{},ready_{};
    template<class F> bool get(const char* name,F& f) noexcept {
        PFN_xrVoidFunction p{};
        static_assert(sizeof f==sizeof p);
        if(find_(instance_,name,&p)!=XR_SUCCESS || !p)return false;
        std::memcpy(&f,&p,sizeof p);
        return true;
    }
    XrPath path(const char* text) const noexcept {
        XrPath p{};
        return path_(instance_,text,&p)==XR_SUCCESS?p:XR_NULL_PATH;
    }
    bool make(XrSession session) noexcept {
        if(!get("xrStringToPath",path_) || !get("xrCreateActionSet",set_) || !get("xrDestroyActionSet",drop_) ||
           !get("xrCreateAction",action_) || !get("xrSuggestInteractionProfileBindings",suggest_) ||
           !get("xrAttachSessionActionSets",attach_) || !get("xrCreateActionSpace",space_) || !get("xrSyncActions",sync_))return false;
        XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};
        strcpy_s(si.actionSetName,"desk");strcpy_s(si.localizedActionSetName,"Keyboard place");
        if(set_(instance_,&si,&actions_)!=XR_SUCCESS) {actions_={};return false;}
        const XrPath sides[]{path("/user/hand/left"),path("/user/hand/right")};
        XrActionCreateInfo ai{XR_TYPE_ACTION_CREATE_INFO};
        ai.actionType=XR_ACTION_TYPE_POSE_INPUT;ai.countSubactionPaths=2;ai.subactionPaths=sides;
        strcpy_s(ai.actionName,"controller");strcpy_s(ai.localizedActionName,"Controller on the keyboard");
        XrAction grip{};
        if(action_(actions_,&ai,&grip)!=XR_SUCCESS)return false;
        const XrActionSuggestedBinding both[]{{grip,path("/user/hand/left/input/grip/pose")},{grip,path("/user/hand/right/input/grip/pose")}};
        bool any=false;
        for(const char* name:{"/interaction_profiles/khr/simple_controller","/interaction_profiles/valve/index_controller",
                              "/interaction_profiles/oculus/touch_controller","/interaction_profiles/valve/frame_controller_valve"}) {
            if(!frame_ && std::strstr(name,"frame"))continue;
            XrInteractionProfileSuggestedBinding b{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
            b.interactionProfile=path(name);b.countSuggestedBindings=2;b.suggestedBindings=both;
            any|=suggest_(instance_,&b)==XR_SUCCESS;
        }
        XrSessionActionSetsAttachInfo at{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        at.countActionSets=1;at.actionSets=&actions_;
        if(!any || attach_(session,&at)!=XR_SUCCESS)return false;
        for(int i=0;i<2;++i) {
            XrActionSpaceCreateInfo sp{XR_TYPE_ACTION_SPACE_CREATE_INFO};
            sp.action=grip;sp.subactionPath=sides[i];sp.poseInActionSpace.orientation.w=1;
            if(space_(session,&sp,spaces_+i)!=XR_SUCCESS) {spaces_[i]={};return false;}
        }
        return true;
    }
public:
    void bind(XrInstance instance,bool frame) noexcept {instance_=instance;frame_=frame;}
    bool read(XrSession session,XrSpace room,XrTime when,float (&out)[2][3]) noexcept {
        if(!std::exchange(tried_,true))ready_=make(session);
        if(!ready_)return false;
        const XrActiveActionSet active{actions_,XR_NULL_PATH};
        XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};
        si.countActiveActionSets=1;si.activeActionSets=&active;
        if(sync_(session,&si)!=XR_SUCCESS)return false;      // also while the runtime's own menu is open
        for(int i=0;i<2;++i) {
            XrSpaceLocation l{XR_TYPE_SPACE_LOCATION};
            if(xrLocateSpace(spaces_[i],room,when,&l)!=XR_SUCCESS || !(l.locationFlags&XR_SPACE_LOCATION_POSITION_TRACKED_BIT))return false;
            out[i][0]=l.pose.position.x;out[i][1]=l.pose.position.y;out[i][2]=l.pose.position.z;
        }
        return true;
    }
    void close() noexcept {
        for(auto& s:spaces_)if(s) {xrDestroySpace(s);s={};}
        if(actions_) {drop_(actions_);actions_={};}
        tried_=ready_=false;
    }
};

// Joins presses and hands, and moves the keyboard window to what they say.
// The place is kept in the room, so a recentred seat changes nothing.
class KeyboardSearch {
    HandTips hands_,held_{XR_HAND_TRACKING_DATA_SOURCE_CONTROLLER_EXT};
    Grips grips_;
    RestingPair pair_;
    KeyFinder finder_;
    KeyFinder::Place laid_{};               // in the room, where the controllers lay
    bool rested_{},seen_{};
    unsigned request_{},count_{};
    DeskWindow::Place before_{},written_{}; // in the settings when they were found, and what they should become
    KeyFinder::Place shown_{};
    bool on_{},ready_{},placed_{};
    unsigned silent_{}; // presses in a row without a hand
    unsigned heard_{},handless_{}; // presses since the search began
    XrTime last_{};
    void forget() noexcept {finder_.reset();placed_=rested_=false;silent_=0;}
    static bool same(const DeskWindow::Place& a,const DeskWindow::Place& b) noexcept {
        return a.right==b.right && a.forward==b.forward && a.down==b.down && a.turn==b.turn && a.width==b.width;
    }
    // From the seat, within what the settings can hold.
    static void seen(const KeyFinder::Place& at,const XrVector3f& head,float yaw,DeskWindow::Place& place) noexcept {
        const float c=std::cos(yaw),s=std::sin(yaw),x=at.x-head.x,z=at.z-head.z;
        place.right=c*x-s*z;place.forward=-(s*x+c*z);place.down=head.y-at.y;
        place.turn=std::remainder(at.turn-yaw,6.2831853f);
    }
    void rest() noexcept {                  // no more typing hands
        if(on_)keyPresses.listen(false);
        hands_.close();
        on_=ready_=false;
        finder_.reset();silent_=0;
        if(!rested_)placed_=false;
    }
public:
    void bind(XrInstance instance,XrSystemId system,bool clock,bool sources=false) noexcept {
        hands_.bind(instance,system,clock,sources);held_.bind(instance,system,clock,sources);
    }
    void controllers(XrInstance instance,bool frame) noexcept {grips_.bind(instance,frame);} // frame: its own profile is enabled
    void close() noexcept {
        rest();
        held_.close();grips_.close();
        pair_.stop();
        forget();
    }
    void roomChanged() noexcept {forget();}
    KeyFinder::Report report() const noexcept {
        using State=KeyFinder::Report::State;
        auto r=finder_.report();
        r.heard=heard_;r.handless=handless_;
        r.asking=pair_.asking();r.pair=seen_;r.laid=count_;r.rest=pair_.part();
        const float at[]{written_.right,written_.forward,written_.down,written_.turn,written_.width};
        std::copy(std::begin(at),std::end(at),r.at);
        r.state=!on_?State::Off:finder_.found()?State::Found:!ready_ || silent_>=3?State::NoHands:State::Looking;
        return r;
    }
    // Once per refresh, with the recentred head and its heading in the room.
    // request: another number than last time asks for the controllers.
    void step(bool wanted,bool typing,unsigned request,XrSession session,XrSpace room,XrTime display,const XrVector3f& head,float yaw,
              DeskWindow::Place& place) noexcept {
        const double now=double(display)*1.e-9;
        if(!wanted) {rest();pair_.stop();seen_=false;request_=request;return;}
        if(std::exchange(request_,request)!=request && request)pair_.ask(now);
        seen_=false;
        if(pair_.asking()) {
            float at[2][3]{};
            seen_=grips_.read(session,room,display,at) || (held_.open(session) && held_.palms(room,display,at));
            RestingPair::Found found;
            const float eyes[]{head.x,head.y,head.z};
            if(pair_.step(now,seen_,at[0],at[1],eyes,yaw,found)) {
                laid_=found.at;rested_=true;before_=place;
                written_=place;
                seen(laid_,head,yaw,written_);
                written_.right=std::clamp(written_.right,-.6f,.6f);written_.forward=std::clamp(written_.forward,.1f,1.f);
                written_.down=std::clamp(written_.down,.15f,1.f);written_.turn=std::clamp(written_.turn,-.7854f,.7854f);
                written_.width=std::clamp(found.width,.25f,1.2f);
                ++count_;
            }
        } else held_.close();
        // His own hand on the sliders counts more.
        if(rested_ && !same(place,before_) && !same(place,written_)) {rested_=false;if(!finder_.found())placed_=false;}
        if(rested_)place.width=written_.width;
        if(typing)listen(session,room,display,yaw);
        else rest();
        move(display,head,yaw,place);
        last_=display;
    }
private:
    void listen(XrSession session,XrSpace room,XrTime display,float yaw) noexcept {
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
        if(finder_.step(double(display)*1.e-9,yaw))rested_=false; // it has moved since, or was seen better
    }
    void move(XrTime display,const XrVector3f& head,float yaw,DeskWindow::Place& place) noexcept {
        if(rested_ || finder_.found()) {
            const float c=std::cos(yaw),s=std::sin(yaw);
            if(!placed_) { // glide from where the window is now
                shown_={head.x+c*place.right-s*place.forward,head.y-place.down,head.z-s*place.right-c*place.forward,yaw};
                placed_=true;
            }
            auto to=rested_?laid_:finder_.place();
            if(!rested_)to.y-=.008f; // the middle of a fingertip is above the key
            const float dt=std::clamp(float(display-last_)*1.e-9f,0.f,.1f);
            const bool there=std::hypot(to.x-shown_.x,to.y-shown_.y,to.z-shown_.z)<.0005f && std::abs(to.turn-shown_.turn)<.001f;
            const float k=there?1:1-std::exp(-dt/.35f);
            // The heading may have been counted a full turn apart.
            shown_.turn=to.turn+std::remainder(shown_.turn-to.turn,6.2831853f)*(1-k);
            shown_.x=to.x+(shown_.x-to.x)*(1-k);
            shown_.y=to.y+(shown_.y-to.y)*(1-k);
            shown_.z=to.z+(shown_.z-to.z)*(1-k);
            seen(shown_,head,yaw,place);
        }
    }
};
} // namespace vr
