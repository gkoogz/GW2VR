#include "MouseWindow.h"
#include "Settings.h"
#include <openxr/openxr.h>
#include "TrackedHands.h"
#include <map>
#include <set>
#include <string>
#include <cmath>

using namespace vr;
namespace fake {
template<class T> T id(unsigned n) {return reinterpret_cast<T>(uintptr_t(n));}
const auto instance=id<XrInstance>(1);
const auto session=id<XrSession>(2);
const auto room=id<XrSpace>(3);
const auto desk=id<XrActionSet>(4);
std::map<XrPath,std::string> paths;
std::map<XrAction,std::string> names;
std::set<std::string> profiles;
std::map<XrSpace,std::pair<XrAction,unsigned>> spaces;
unsigned calls{},attachments{},syncs{},drops{};
bool missing{},rejectTrigger{},loseHand{},missingRightAim{};
bool active[2]{true,true},trigger[2]{},lostFocus{},inactiveButton{};
XrResult XRAPI_CALL path(XrInstance x,const char* s,XrPath* p) {
    REQUIRE(x==instance && s && *s=='/');
    for(const auto& [key,value]:paths)if(s==value) {*p=key;return XR_SUCCESS;}
    *p=XrPath(paths.size()+1);paths.emplace(*p,s);return XR_SUCCESS;
}
unsigned side(XrPath p) {REQUIRE(p==1 || p==2);return unsigned(p-1);}
XrResult XRAPI_CALL set(XrInstance x,const XrActionSetCreateInfo* a,XrActionSet* b) {
    REQUIRE(x==instance && !std::strcmp(a->actionSetName,"desk"));
    *b=desk;return XR_SUCCESS;
}
XrResult XRAPI_CALL drop(XrActionSet s) {
    REQUIRE(s==desk && spaces.empty());++drops;names.clear();return XR_SUCCESS;
}
XrResult XRAPI_CALL action(XrActionSet s,const XrActionCreateInfo* a,XrAction* result) {
    REQUIRE(s==desk && a->countSubactionPaths==2 && side(a->subactionPaths[0])==0 && side(a->subactionPaths[1])==1);
    REQUIRE(a->actionType==(std::strcmp(a->actionName,"select")?XR_ACTION_TYPE_POSE_INPUT:XR_ACTION_TYPE_BOOLEAN_INPUT));
    *result=id<XrAction>(10+unsigned(names.size()));names.emplace(*result,a->actionName);return XR_SUCCESS;
}
XrResult XRAPI_CALL suggest(XrInstance x,const XrInteractionProfileSuggestedBinding* a) {
    REQUIRE(x==instance && a->countSuggestedBindings>=2 && a->countSuggestedBindings<=6);
    const auto& profile=paths.at(a->interactionProfile);
    for(unsigned i=0;i<a->countSuggestedBindings;++i){
        const auto p=a->suggestedBindings[i];
        const auto& component=paths.at(p.binding);
        REQUIRE(component.find(i%2?"right/":"left/")!=std::string::npos);
        const auto& name=names.at(p.action);
        if(name=="select") {
            if(rejectTrigger)return XR_ERROR_PATH_UNSUPPORTED;
            REQUIRE(component.find(profile.find("simple")!=std::string::npos?
                    "/select/click":"/trigger/")!=std::string::npos);
        } else REQUIRE(component.find(name=="aim"?"/aim/pose":"/grip/pose")!=std::string::npos);
    }
    REQUIRE(profiles.insert(profile).second);return XR_SUCCESS;
}
XrResult XRAPI_CALL attach(XrSession s,const XrSessionActionSetsAttachInfo* a) {
    REQUIRE(s==session && a->countActionSets==1 && a->actionSets[0]==desk);
    ++attachments;return XR_SUCCESS;
}
XrResult XRAPI_CALL space(XrSession s,const XrActionSpaceCreateInfo* a,XrSpace* out) {
    REQUIRE(s==session && a->poseInActionSpace.orientation.w==1);
    const auto right=side(a->subactionPath);
    if(missingRightAim && right && names.at(a->action)=="aim")return XR_ERROR_RUNTIME_FAILURE;
    *out=id<XrSpace>(20+unsigned(spaces.size()));spaces[*out]={a->action,right};
    return XR_SUCCESS;
}
XrResult XRAPI_CALL destroy(XrSpace p) {REQUIRE(spaces.erase(p)==1);return XR_SUCCESS;}
XrResult XRAPI_CALL sync(XrSession s,const XrActionsSyncInfo* a) {
    REQUIRE(s==session && a->countActiveActionSets==1 && a->activeActionSets[0].actionSet==desk);
    ++syncs;return lostFocus?XR_SESSION_NOT_FOCUSED:XR_SUCCESS;
}
XrResult XRAPI_CALL locate(XrSpace p,XrSpace base,XrTime t,XrSpaceLocation* a) {
    REQUIRE(base==room && t>0);
    const auto [name,right]=spaces.at(p);
    a->pose.orientation.w=1;
    a->pose.position={right?.15f:-.15f,names.at(name)=="aim"?-.20f:-.35f,-.3f};
    a->locationFlags=XR_SPACE_LOCATION_ORIENTATION_VALID_BIT|XR_SPACE_LOCATION_ORIENTATION_TRACKED_BIT|
                     XR_SPACE_LOCATION_POSITION_VALID_BIT|XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    if(loseHand && right)a->locationFlags&=~XR_SPACE_LOCATION_POSITION_TRACKED_BIT;
    return XR_SUCCESS;
}
XrResult XRAPI_CALL pose(XrSession s,const XrActionStateGetInfo* info,XrActionStatePose* a) {
    REQUIRE(s==session && names.at(info->action)=="aim");a->isActive=active[side(info->subactionPath)];
    return XR_SUCCESS;
}
XrResult XRAPI_CALL button(XrSession s,const XrActionStateGetInfo* info,XrActionStateBoolean* a) {
    REQUIRE(s==session && names.at(info->action)=="select");a->isActive=!inactiveButton && !rejectTrigger;
    a->currentState=trigger[side(info->subactionPath)];return XR_SUCCESS;
}
void xr() {
    ControllerActions actions;
    actions.bind(instance,true);
    float g[2][3]{};
    REQUIRE(actions.read(session,room,1,g) && g[0][1]==-.35f && g[1][0]>.14f);
    trigger[1]=true;
    auto sample=actions.aim(session,room,1);
    REQUIRE(profiles.size()==6 && syncs==1 && attachments==1 && names.size()==3);
    REQUIRE(sample.hands[0].tracked && sample.hands[1].tracked && !sample.hands[0].down && sample.hands[1].down);
    REQUIRE(sample.hands[0].pose.position.y==-.20f);
    loseHand=true;
    sample=actions.aim(session,room,2);
    REQUIRE(sample.hands[0].tracked && !sample.hands[1].tracked && !sample.hands[1].down);
    loseHand=false;inactiveButton=true;active[0]=false;
    sample=actions.aim(session,room,3);
    REQUIRE(!sample.hands[0].tracked && sample.hands[1].tracked && !sample.hands[1].button && !sample.hands[1].down);
    inactiveButton=false;active[0]=true;lostFocus=true;
    sample=actions.aim(session,room,4);
    REQUIRE(!sample.hands[0].tracked && !sample.hands[1].tracked && !actions.read(session,room,4,g));
    REQUIRE(syncs==4 && attachments==1);
    lostFocus=false;
    REQUIRE(actions.aim(session,room,5).hands[1].down);
    actions.close();actions.close();REQUIRE(drops==1);
    rejectTrigger=true;missingRightAim=true;profiles.clear();
    actions.bind(instance,false);
    sample=actions.aim(session,room,1);
    REQUIRE(profiles.size()==5 && sample.hands[0].tracked && !sample.hands[0].button && !sample.hands[1].tracked);
    REQUIRE(actions.read(session,room,1,g) && syncs==6);
    actions.close();REQUIRE(drops==2);
    missing=true;
    actions.bind(instance,false);
    const auto before=calls;
    for(int i=0;i<100;++i)REQUIRE(!actions.aim(session,room,i+1).hands[1].tracked);
    actions.close();REQUIRE(calls==before+1 && attachments==2 && drops==2);
}
} // namespace fake

XrResult XRAPI_CALL xrGetInstanceProcAddr(XrInstance x,const char* name,PFN_xrVoidFunction* out) {
    using namespace fake;
    REQUIRE(x==instance);
    *out=nullptr;++calls;
    if(missing)return XR_ERROR_FUNCTION_UNSUPPORTED;
#define RESOLVE(id,fn) if(!std::strcmp(name,"xr" #id)){auto a=&fake::fn;std::memcpy(out,&a,sizeof(a));return XR_SUCCESS;}
    RESOLVE(StringToPath,path)
    RESOLVE(CreateActionSet,set)
    RESOLVE(DestroyActionSet,drop)
    RESOLVE(CreateAction,action)
    RESOLVE(SuggestInteractionProfileBindings,suggest)
    RESOLVE(AttachSessionActionSets,attach)
    RESOLVE(CreateActionSpace,space)
    RESOLVE(DestroySpace,destroy)
    RESOLVE(LocateSpace,locate)
    RESOLVE(SyncActions,sync)
    RESOLVE(GetActionStatePose,pose)
    RESOLVE(GetActionStateBoolean,button)
#undef RESOLVE
    return XR_ERROR_FUNCTION_UNSUPPORTED;
}

namespace {
HandRay point(const pane::Pane& panel,float u,float v,bool down=false,float x=.27f) {
    HandRay ray{};
    ray.line.from={x,-.2f,.28f};
    const auto a=ray.line.from,b=panel.point(u,v);
    pane::direction({b.x-a.x,b.y-a.y,b.z-a.z},ray.line.yaw,ray.line.pitch);
    ray.tracked=ray.button=true;ray.down=down;
    return ray;
}
void shapes() {
    unsigned count=0;
    for(float ratio:{1.f,4.f/3,16.f/9})for(float curve:{0.f,.48f,1.f})
    for(float bow:{0.f,.3f})for(float tilt:{-7.f,0.f,21.f}) {
        auto panel=pane::Pane::hud(HudPlacement::fit(ratio,86.f,tilt,curve,.12f,.09f,bow));
        REQUIRE(panel.valid());
        for(float u:{.04f,.27f,.5f,.83f,.96f})for(float v:{.1f,.3f,.45f,.87f})
        for(float x:{-.24f,.24f}) {
            auto ray=point(panel,u,v,false,x);
            float a{},b{};
            REQUIRE(ray.intersects(panel,a,b) && std::abs(u-a)<.0001f && std::abs(v-b)<.0001f);
            ++count;
        }
    }
    std::printf("%u contacts across aspect, tilt, bulge, curvature and both hands.\n",count);
}
void arbitration() {
    const auto p=pane::Pane::hud(HudPlacement::fit(1,100,0));
    HandRay hands[]{point(p,.33f,.46f,false,-.25f),point(p,.66f,.45f)};
    HandChoice input;
    uint64_t now=1500,mouse=0,surface=1;
    auto choose=[&](){return input.choose(hands,p,surface,now+=11,mouse);};
    for(int i=0;i<150;++i) {
        hands[0].line.yaw+=i%2?.002f:-.002f;
        REQUIRE(!choose());
    }
    hands[1]=point(p,.61f,.55f);
    REQUIRE(choose().side==2);
    hands[1].down=true;REQUIRE(choose().down);
    hands[0].down=true;REQUIRE(choose().side==2);
    hands[0].down=false;
    ++mouse;
    REQUIRE(!choose());
    for(int i=0;i<30;++i)REQUIRE(!choose());
    hands[1].down=false;choose();
    hands[0].down=true;
    auto pressed=choose();
    REQUIRE(pressed.side==1 && pressed.down);
    hands[0].tracked=false;REQUIRE(!choose());
    hands[0].tracked=true;
    for(int i=0;i<20;++i)REQUIRE(!choose().down);
    hands[0].down=false;choose();
    hands[0].down=true;REQUIRE(choose().down);
    ++surface;REQUIRE(!choose());
    hands[0].line.yaw+=.09f;REQUIRE(!choose().down);
    now+=500;REQUIRE(!choose());
    hands[0].down=false;choose();
    hands[0]=point(p,1.04f,.6f,true);
    REQUIRE(!choose());
    hands[0]=point(p,.65f,.6f,true);REQUIRE(!choose().down);
    hands[0].down=false;choose();hands[0].down=true;
    REQUIRE(choose().down);
    float q[]{0,0,0,1};
    const auto sample=HandRay::from(q,{.1f,-.27f,.4f},true,true);
    REQUIRE(sample.down && sample.line.yaw==0 && sample.line.pitch==0);
    q[2]=NAN;REQUIRE(!HandRay::from(q,{},true,true).tracked);
    const auto origin=HandContact{sample.line}.emitter(pane::View{});
    REQUIRE(origin.x==.1f && origin.y==.27f && origin.z==.4f);
}
unsigned widgets{},ups{};
bool hoverWidget{};
bool widget(HWND,UINT m,WPARAM,LPARAM) {
    if(m==WM_LBUTTONDOWN && hoverWidget){++widgets;return true;}
    if(m==WM_LBUTTONUP){++ups;return true;}
    return hoverWidget;
}
void windowQueue() {
    namespace a=vr::axis;
    const auto w=CreateWindowExW(WS_EX_NOACTIVATE,L"STATIC",L"Test hand",WS_POPUP,
                                  25,37,1280,720,nullptr,nullptr,GetModuleHandleW(nullptr),nullptr);
    REQUIRE(w);
    likeTheGame(w);
    focus=w;
    a::original=mockRead;a::first=0;a::limit=UINTPTR_MAX;
    a::panelInput.widget=widget;
    a::menuPointer=true;
    a::enableFor(w,true);
    REQUIRE(a::messages && a::gazeMessage && a::hookThread==GetCurrentThreadId());
    auto drain=[&]() {
        MSG m{};
        std::vector<MSG> seen;
        for(int i=0;PeekMessageW(&m,w,0,0,PM_REMOVE);++i) {
            REQUIRE(i<80);
            if(m.message>=WM_MOUSEFIRST && m.message<=WM_MOUSELAST)seen.push_back(m);
        }
        return seen;
    };
    auto send=[&](float x,bool down=false,uint64_t age=0) {
        controllers.send({{},x,.25f,GetTickCount64()-age,controllers.mouse(),1,1,down});
    };
    auto take=[&](UINT m) {
        const auto list=drain();
        REQUIRE(list.size()==1 && list[0].message==m);
        return list[0];
    };
    auto receive=[&](const MSG& m,int x,int y) {
        REQUIRE(short(LOWORD(m.lParam))==x && short(HIWORD(m.lParam))==y);
        REQUIRE(m.pt.x==x+25 && m.pt.y==y+37);
    };
    drain();
    send(.53f);send(.5f);
    MSG peek{};
    REQUIRE(PeekMessageW(&peek,w,a::gazeMessage,a::gazeMessage,PM_NOREMOVE));
    REQUIRE(PeekMessageW(&peek,w,a::gazeMessage,a::gazeMessage,PM_NOREMOVE));
    REQUIRE(!controllers.displayed.load());
    receive(take(WM_MOUSEMOVE),640,180);
    POINT p{};
    REQUIRE(a::panelPoint(w,p) && p.x==640 && p.y==180);
    shiftDown=ctrlDown=true;
    send(.5f,true);send(.5f,true);send(.5f); // both edges in one game tick
    auto pair=drain();
    REQUIRE(pair.size()==2 && pair[0].message==WM_LBUTTONDOWN && pair[1].message==WM_LBUTTONUP);
    REQUIRE(pair[0].wParam==(MK_CONTROL|MK_SHIFT|MK_LBUTTON));
    receive(pair[0],640,180);receive(pair[1],640,180);
    REQUIRE(!a::trigger.load().window && !controllers.gameButton);
    shiftDown=ctrlDown=false;

    auto raw=[&](int x,int y,ULONG marker=0u) {
        RAWINPUT m{};m.header.dwType=RIM_TYPEMOUSE;m.header.dwSize=sizeof(m);m.header.wParam=RIM_INPUT;
        m.data.mouse.lLastX=x;m.data.mouse.lLastY=y;m.data.mouse.ulExtraInformation=marker;
        UINT bytes=sizeof(m);
        REQUIRE(a::readMouse(nullptr,RID_INPUT,&m,&bytes,sizeof(RAWINPUTHEADER))==sizeof(m));
    };
    send(.5f,true);
    receive(take(WM_LBUTTONDOWN),640,180);
    raw(7,-6);
    receive(take(WM_LBUTTONUP),640,180);
    REQUIRE(!controllers.displayed.load() && !controllers.active());
    REQUIRE(a::panelPoint(w,p) && p.x>640 && p.x<=652 && p.y<180 && p.y>=168);
    REQUIRE(PostMessageW(w,WM_MOUSEMOVE,0,MAKELPARAM(1210,4)));
    receive(take(WM_MOUSEMOVE),p.x,p.y);
    send(.42f,true);raw(3,0);REQUIRE(drain().empty()); // stale trigger cancelled before dequeue
    send(.5f,false,500);REQUIRE(drain().empty());
    send(.5f);take(WM_MOUSEMOVE);
    send(.5f,true);take(WM_LBUTTONDOWN);
    controllers.send({});take(WM_LBUTTONUP);
    controllers.send({});REQUIRE(drain().empty());

    // A press enters the add-on window before the hover frame. Neither
    // edge may reach the scene. Simulate ImGui catching up on next frame.
    pane::Menus menu{};menu.time=GetTickCount64();menu.count=1;menu.boxes[0]={.6f,.1f,.85f,.4f};
    pane::hub.menus.store(menu);
    send(.7f,true);REQUIRE(drain().empty() && !widgets);
    hoverWidget=true;
    a::enableFor(w,true);
    REQUIRE(drain().empty() && widgets==1 && !ups);
    send(.85f,true);REQUIRE(drain().empty());
    REQUIRE(a::panelPoint(w,p) && p.x==1088);
    send(.85f);REQUIRE(drain().empty() && widgets==1 && ups==1);
    hoverWidget=false;pane::hub.menus.store(pane::Menus{});

    // Saturation, focus and route changes discard unclaimed actions.
    for(int i=0;i<13;++i)send(.4f,!(i%2));
    REQUIRE(drain().empty());
    send(.42f);take(WM_MOUSEMOVE);
    send(.42f,true);focus=nullptr;
    REQUIRE(drain().empty() && !a::trigger.load().window);
    a::focusLost(w);focus=w;
    send(.25f,true);
    a::menuPointer=false;a::worldPointer=true;
    a::enableFor(w,false,true);
    REQUIRE(drain().empty());
    a::submitPointer(PointerInput::screen(7,.25f,.25f,a::hand.travel.load()),nullptr);
    send(.25f);receive(take(WM_MOUSEMOVE),320,180);
    send(.25f,true);take(WM_LBUTTONDOWN);
    send(.25f);take(WM_LBUTTONUP);
    REQUIRE(!inputs && !passedThrough);
    a::enableFor(nullptr);
    REQUIRE(UnhookWindowsHookEx(a::messages));
    DestroyWindow(w);
}
}
int main() {
    fake::xr();shapes();arbitration();windowQueue();
    std::puts("PASS: action set, eligibility, controls, handoff, presentation and the isolated game queue.");
}
