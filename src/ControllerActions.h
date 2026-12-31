#pragma once
// Include after OpenXR. All interaction profiles and all actions in this
// session share one attach. Keyboard calibration retains its original
// "desk/controller" binding. The ray never uses a grip pose for aim.
#include <cmath>
#include <cstdio>
#include <initializer_list>
#include <cstring>
#include <utility>

namespace vr {
struct HandAim {
    XrPosef pose{};
    bool tracked{},button{},down{};
};
struct HandAims { HandAim hands[2]{}; };

class ControllerActions {
    PFN_xrGetInstanceProcAddr find_{xrGetInstanceProcAddr};
    PFN_xrStringToPath path_{};
    PFN_xrCreateActionSet set_{};
    PFN_xrDestroyActionSet drop_{};
    PFN_xrCreateAction action_{};
    PFN_xrSuggestInteractionProfileBindings suggest_{};
    PFN_xrAttachSessionActionSets attach_{};
    PFN_xrCreateActionSpace space_{};
    PFN_xrDestroySpace destroy_{};
    PFN_xrLocateSpace locate_{};
    PFN_xrSyncActions sync_{};
    PFN_xrGetActionStatePose pose_{};
    PFN_xrGetActionStateBoolean boolean_{};
    XrInstance instance_{};
    XrActionSet actions_{};
    XrPath sides_[2]{};
    XrAction grip_{},aim_{},press_{};
    XrSpace grips_[2]{},aims_[2]{};
    bool frame_{},tried_{},ready_{},synced_{};
    XrTime last_{};

    template<class F> bool get(const char* name,F& f) noexcept {
        PFN_xrVoidFunction p{};
        static_assert(sizeof f==sizeof p);
        if(!find_ || find_(instance_,name,&p)!=XR_SUCCESS || !p)return false;
        std::memcpy(&f,&p,sizeof p);
        return true;
    }
    XrPath path(const char* text) const noexcept {
        XrPath p{};
        return path_(instance_,text,&p)==XR_SUCCESS?p:XR_NULL_PATH;
    }
    XrAction create(const char* id,const char* name,XrActionType type) const noexcept {
        XrActionCreateInfo a{XR_TYPE_ACTION_CREATE_INFO};
        strcpy_s(a.actionName,id);strcpy_s(a.localizedActionName,name);
        a.actionType=type;a.countSubactionPaths=2;a.subactionPaths=sides_;
        XrAction result{};
        return action_(actions_,&a,&result)==XR_SUCCESS?result:XR_NULL_HANDLE;
    }
    XrSpace makeSpace(XrSession session,XrAction a,unsigned side) const noexcept {
        if(!a)return {};
        XrActionSpaceCreateInfo sp{XR_TYPE_ACTION_SPACE_CREATE_INFO};
        sp.action=a;sp.subactionPath=sides_[side];sp.poseInActionSpace.orientation.w=1;
        XrSpace result{};
        return space_(session,&sp,&result)==XR_SUCCESS?result:XR_NULL_HANDLE;
    }
    bool suggest(const char* name,const char* trigger) const noexcept {
        XrInteractionProfileSuggestedBinding b{XR_TYPE_INTERACTION_PROFILE_SUGGESTED_BINDING};
        b.interactionProfile=path(name);
        if(!b.interactionProfile)return false;
        XrActionSuggestedBinding bindings[6]{};
        b.suggestedBindings=bindings;
        const auto add=[&](XrAction action,const char* component) {
            if(!action)return;
            for(const char* side:{"left","right"}) {
                char full[XR_MAX_PATH_LENGTH]{};
                sprintf_s(full,"/user/hand/%s/input/%s",side,component);
                const auto p=path(full);
                if(p)bindings[b.countSuggestedBindings++]={action,p};
            }
        };
        add(grip_,"grip/pose");
        const auto gripCount=b.countSuggestedBindings;
        add(aim_,"aim/pose");
        const auto poseCount=b.countSuggestedBindings;
        add(press_,trigger);
        const auto ok=[&]() {return b.countSuggestedBindings && suggest_(instance_,&b)==XR_SUCCESS;};
        if(ok())return true;
        // Some runtimes reject the entire profile on one unsupported
        // component. Preserve pointing and the independent grip fallback.
        if(b.countSuggestedBindings!=poseCount) {
            b.countSuggestedBindings=poseCount;
            if(ok())return true;
        }
        if(poseCount==gripCount)return false;
        b.countSuggestedBindings=gripCount;
        return ok();
    }
    bool make(XrSession session) noexcept {
        if(!get("xrStringToPath",path_) || !get("xrCreateActionSet",set_) || !get("xrDestroyActionSet",drop_) ||
           !get("xrCreateAction",action_) || !get("xrSuggestInteractionProfileBindings",suggest_) ||
           !get("xrAttachSessionActionSets",attach_) || !get("xrCreateActionSpace",space_) ||
           !get("xrLocateSpace",locate_) || !get("xrDestroySpace",destroy_) || !get("xrSyncActions",sync_))return false;
        sides_[0]=path("/user/hand/left");sides_[1]=path("/user/hand/right");
        if(!sides_[0] || !sides_[1] || sides_[0]==sides_[1])return false;
        XrActionSetCreateInfo si{XR_TYPE_ACTION_SET_CREATE_INFO};
        strcpy_s(si.actionSetName,"desk");strcpy_s(si.localizedActionSetName,"Pointer and keyboard");
        if(set_(instance_,&si,&actions_)!=XR_SUCCESS) {actions_={};return false;}
        grip_=create("controller","Controller on the keyboard",XR_ACTION_TYPE_POSE_INPUT);
        if(get("xrGetActionStatePose",pose_))
            aim_=create("aim","Aim the gold ray",XR_ACTION_TYPE_POSE_INPUT);
        if(aim_ && get("xrGetActionStateBoolean",boolean_))
            press_=create("select","Click",XR_ACTION_TYPE_BOOLEAN_INPUT);
        if(!grip_ && !aim_)return false;
        bool any=suggest("/interaction_profiles/khr/simple_controller","select/click");
        any|=suggest("/interaction_profiles/valve/index_controller","trigger/click");
        any|=suggest("/interaction_profiles/oculus/touch_controller","trigger/value");
        any|=suggest("/interaction_profiles/microsoft/motion_controller","trigger/value");
        any|=suggest("/interaction_profiles/htc/vive_controller","trigger/click");
        if(frame_)any|=suggest("/interaction_profiles/valve/frame_controller_valve","trigger/value");
        if(!any)return false;
        XrSessionActionSetsAttachInfo ai{XR_TYPE_SESSION_ACTION_SETS_ATTACH_INFO};
        ai.countActionSets=1;ai.actionSets=&actions_;
        if(attach_(session,&ai)!=XR_SUCCESS)return false;
        for(unsigned i=0;i<2;++i) {
            grips_[i]=makeSpace(session,grip_,i);
            aims_[i]=makeSpace(session,aim_,i);
        }
        return aims_[0] || aims_[1] || (grips_[0] && grips_[1]);
    }
    bool sync(XrSession session,XrTime when) noexcept {
        if(when<=0 || !prepare(session))return false;
        if(last_==when)return synced_;
        last_=when;
        const XrActiveActionSet active{actions_,XR_NULL_PATH};
        XrActionsSyncInfo si{XR_TYPE_ACTIONS_SYNC_INFO};
        si.countActiveActionSets=1;si.activeActionSets=&active;
        return synced_=sync_(session,&si)==XR_SUCCESS; // NOT_FOCUSED is a positive result
    }
public:
    void bind(XrInstance instance,bool frame,PFN_xrGetInstanceProcAddr find=xrGetInstanceProcAddr) noexcept {
        instance_=instance;frame_=frame;find_=find;
    }
    // Advertise input before the runtime grants focus. Attaching with
    // the first focused pose can rebuild the runtime's bindings during
    // play and cannot help a runtime that waits for an action set.
    // We still request no pose or button state before focus.
    bool prepare(XrSession session) noexcept {
        if(!instance_ || !session)return false;
        if(!std::exchange(tried_,true))ready_=make(session);
        return ready_;
    }
    bool read(XrSession session,XrSpace room,XrTime when,float (&out)[2][3]) noexcept {
        if(!sync(session,when) || !grips_[0] || !grips_[1])return false;
        for(int i=0;i<2;++i) {
            XrSpaceLocation l{XR_TYPE_SPACE_LOCATION};
            constexpr auto needed=XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_POSITION_VALID_BIT;
            if(locate_(grips_[i],room,when,&l)!=XR_SUCCESS || (l.locationFlags&needed)!=needed)return false;
            out[i][0]=l.pose.position.x;out[i][1]=l.pose.position.y;out[i][2]=l.pose.position.z;
        }
        return true;
    }
    HandAims aim(XrSession session,XrSpace room,XrTime when) noexcept {
        HandAims result{};
        if(!room || !sync(session,when) || !aim_)return result;
        for(unsigned i=0;i<2;++i) {
            if(!aims_[i])continue;
            XrActionStateGetInfo info{XR_TYPE_ACTION_STATE_GET_INFO};
            info.subactionPath=sides_[i];info.action=aim_;
            XrActionStatePose active{XR_TYPE_ACTION_STATE_POSE};
            if(pose_(session,&info,&active)!=XR_SUCCESS || !active.isActive)continue;
            XrSpaceLocation at{XR_TYPE_SPACE_LOCATION};
            constexpr auto needed=XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|
                XR_SPACE_LOCATION_POSITION_TRACKED_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT;
            if(locate_(aims_[i],room,when,&at)!=XR_SUCCESS || (at.locationFlags&needed)!=needed)continue;
            const auto& p=at.pose.position;
            const auto& q=at.pose.orientation;
            if(!std::isfinite(p.x+p.y+p.z) || !(std::abs(q.x*q.x+q.y*q.y+q.z*q.z+q.w*q.w-1)<.002f))continue;
            auto& hand=result.hands[i];
            hand.pose=at.pose;hand.tracked=true;
            info.action=press_;
            XrActionStateBoolean trigger{XR_TYPE_ACTION_STATE_BOOLEAN};
            if(press_ && boolean_(session,&info,&trigger)==XR_SUCCESS && trigger.isActive) {
                hand.button=true;hand.down=trigger.currentState!=0;
            }
        }
        return result;
    }
    void close() noexcept {
        for(auto spaces:{grips_,aims_})for(unsigned i=0;i<2;++i)if(spaces[i]) {
            destroy_(spaces[i]);spaces[i]={};
        }
        if(actions_) {drop_(actions_);actions_={};}
        grip_=aim_=press_={};tried_=ready_=synced_=false;last_=0;
    }
};
}
