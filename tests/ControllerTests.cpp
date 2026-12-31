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
float handX[2]{-.15f,.15f};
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
    a->pose.position={handX[right],names.at(name)=="aim"?-.20f:-.35f,-.3f};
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
    REQUIRE(!actions.prepare(XR_NULL_HANDLE) && actions.prepare(session) && actions.prepare(session));
    REQUIRE(attachments==1 && syncs==0 && spaces.size()==4);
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
// A controller has a physical baseline from the eyes. Converging at a
// GUI pixel says nothing about alignment beyond it. Hold the flat panel
// and known target fixed while measuring the two in world metres.
void onAxis() {
    const auto panel=HudPlacement::shape(1,.55f,0,0,0,2.2f,false);
    Eye left{},right{};
    left.position[0]=-.032f;right.position[0]=.032f;
    HeadPoseSample h{true,4000,6};
    h.orientation[3]=1;
    const float at[3]{},feet[]{0,-1,5};
    const Lens lens{1.5f,.95f};
    auto r=PointerRig::locate(h,left,right,0,at,feet,false,10);
    auto camera=PointerView::direction(0,0).head;
    r.ui=PointerPanel::locate(panel,left,right,1.f);
    const pane::Point hand{.24f,-.18f,.40f};
    r.bindPanel(panel,left,right,1.f,true,handSurface(2,1,r.epoch));
    REQUIRE(r.fromHand(hand));
    const auto error=[&](float z) {
        const float t=(z-hand.z)/(2.2f-hand.z);
        const float distance=t*std::hypot(hand.x,hand.y,2.2f-hand.z);
        const auto p=r.projection(camera,lens,1.f/distance);
        const auto hit=p.contact(.5f,.5f);
        REQUIRE(hit.z>0);
        // Compare lateral coordinates in the same forward plane.
        return std::hypot((2*hit.x-1)*z*lens.tanX-(1-t)*hand.x,
                          (1-2*hit.y)*z*lens.tanY-(1-t)*hand.y);
    };
    const float gui=error(2.2f),world=error(10.f);
    std::printf("Controller centre. Screen error %.6f m, far error %.6f m.\n",gui,world);
    REQUIRE(gui<.0001f && world<.0002f);
}
// In this fixture the world plane, the cameras, the physical hand and
// the exact distance are known. Project a point from the measured hand
// through the designated button independently, then compare with both
// the renderer and the client's integer mouse pixel. The world camera
// is translated and rotated independently of the viewing direction.
void terrain() {
    constexpr int w=3840,h=2160;
    constexpr float d2r=HudPlacement::rad;
    const Lens lens{1.5f,1.08f};
    unsigned contacts=0;
    float worst=0;
    for(bool orbit:{false,true})for(bool visible:{false,true})
    for(float scale:{.5f,1.f,2.f})for(float angle:{-.79f,.43f,2.7f})
    for(float tilt:{-30.f,0.f,30.f})for(float curve:{0.f,52.f,100.f})
    for(float side:{-.24f,.24f}) {
        const auto sheet=HudPlacement::shape(1.5f,.48f,.06f,curve,.18f,2.2f,false,.14f,35.f);
        const auto pane=pane::Pane::hud(sheet);
        const float pitch=d2r*tilt;
        const float seat[]{-8.f,3.5f,5.6f},feet[]{-2.f,1.f,-1.f};
        Eye eyes[2]{};
        for(int j=0;j<2;++j) {
            auto& e=eyes[j];
            e.position[0]=(.07f+(j?.034f:-.034f))/scale;
            e.position[1]=.04f/scale;e.position[2]=-.065f/scale;
        }
        HeadPoseSample head{true,100,13};
        head.yaw=side*.5f;
        head.orientation[1]=std::sin(.5f*head.yaw);head.orientation[3]=std::cos(.5f*head.yaw);
        auto base=PointerRig::locate(head,eyes[0],eyes[1],angle,seat,feet,orbit,11,{.3f,tilt,100});
        const auto key=handSurface(orbit?1:2,1,13);
        base.bindPanel(sheet,eyes[0],eyes[1],scale,visible,key);
        const auto sourceYaw=angle+.08f,sourcePitch=pitch-.07f;
        auto source=PointerView::direction(sourceYaw,sourcePitch).head;
        source.position[0]=seat[0]+.06f;source.position[1]=seat[1]-.105f;source.position[2]=seat[2]+.05f;
        const auto plain=base.projection(source,lens,.1f);
        REQUIRE(plain && bool(plain.ui)==visible);
        auto r=base;
        const pane::Point start{side,-.18f,.40f};
        REQUIRE(r.fromHand(start));
        REQUIRE(!r.fromHand({NAN,0,0}) && !r.fromHand({0,5,0}));
        for(int x:{1513,1919,2333})for(int y:{899,1192})
        for(float metres:{1.8f,4.f,16.f,44.f}) {
            const float u=(x+.5f)/w,v=(y+.5f)/h;
            const auto q=pane.point(u,v);
            const float dx=q.x-start.x,dy=q.y-start.y,dz=q.z-start.z;
            const float f=metres/std::hypot(dx,dy,dz);
            const float px=start.x/scale+dx*f,py=start.y/scale+dy*f,pz=start.z/scale+dz*f;
            const float ahead=pz*std::cos(pitch)-py*std::sin(pitch);
            const float wx=px*std::cos(angle)-ahead*std::sin(angle)+seat[0]-source.position[0];
            const float wy=py*std::cos(pitch)+pz*std::sin(pitch)+seat[1]-source.position[1];
            const float wz=px*std::sin(angle)+ahead*std::cos(angle)+seat[2]-source.position[2];
            const float sx=wx*std::cos(sourceYaw)+wz*std::sin(sourceYaw);
            const float forward=wz*std::cos(sourceYaw)-wx*std::sin(sourceYaw);
            const float sy=wy*std::cos(sourcePitch)-forward*std::sin(sourcePitch);
            const float sz=forward*std::cos(sourcePitch)+wy*std::sin(sourcePitch);
            const float eu=.5f+.5f*sx/(sz*lens.tanX),ev=.5f-.5f*sy/(sz*lens.tanY);
            REQUIRE(eu>0 && eu<1 && ev>0 && ev<1 && sz>.4f);
            const auto map=r.projection(source,lens,1/metres);
            const auto at=map.contact(u,v);
            const float error=std::hypot(w*(at.x-eu),h*(at.y-ev));
            worst=std::max(worst,error);
            REQUIRE(error<.03f && std::abs(at.z-sz)<.0001f);
            const auto projected=PointerInput::bind(PointerMap{{},map,{}},source,r).updated(r,109);
            const auto pixel=projected.pixel(x,y,w,h);
            REQUIRE(std::abs(pixel.x-int(w*eu))<=1 && std::abs(pixel.y-int(h*ev))<=1);
            ++contacts;
        }
        const auto untouched=base.projection(source,lens,.1f);
        REQUIRE(plain.contact(.4f,.5f).x==untouched.contact(.4f,.5f).x);
    }
    std::printf("%u independent 4K terrain contacts. Worst geometric error %.6f pixel.\n",contacts,worst);
}
void shapes() {
    unsigned count=0;
    for(float ratio:{1.f,4.f/3,16.f/9})for(float curve:{0.f,48.f,100.f})
    for(float bow:{0.f,30.f,75.f})for(float tilt:{20.f,51.5f,66.f}) {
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
    float sheetX{},sheetY{};
    REQUIRE(controllers.sheetPoint(w,sheetX,sheetY) && int(1280*sheetX)==640 && int(720*sheetY)==180);
    // Exactly the same logical pixel from a different hand must not
    // pick up the old world's already presented hit.
    const auto firstMotion=a::hand.travel.load();
    controllers.send({{},.5f,.25f,GetTickCount64(),controllers.mouse(),1,2,false});
    receive(take(WM_MOUSEMOVE),640,180);
    REQUIRE(a::hand.travel.load()!=firstMotion);
    send(.5f);receive(take(WM_MOUSEMOVE),640,180);
    auto own=controllers.displayed.load();
    REQUIRE(controllers.accepted(own.time+180,1) && !controllers.accepted(own.time+181,1));
    REQUIRE(!controllers.accepted(own.time,2));
    REQUIRE(!controllers.accepted(own.time-1,1));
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
    own=controllers.displayed.load();
    own.time-=350;controllers.displayed=own;
    send(.74f,true);
    REQUIRE(drain().empty());
    const auto heldPoint=controllers.displayed.load();
    REQUIRE(heldPoint.time>own.time && heldPoint.u==.5f && heldPoint.down);
    raw(7,-6);
    receive(take(WM_LBUTTONUP),640,180);
    REQUIRE(!controllers.displayed.load() && !controllers.active());
    REQUIRE(a::panelPoint(w,p) && p.x>640 && p.x<=652 && p.y<180 && p.y>=168);
    REQUIRE(controllers.sheetPoint(w,sheetX,sheetY) && int(1280*sheetX)==p.x && int(720*sheetY)==p.y);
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
    REQUIRE(!controllers.sheetPoint(w,sheetX,sheetY));
    send(.25f,true);
    a::menuPointer=false;a::worldPointer=true;
    a::enableFor(w,false,true);
    REQUIRE(drain().empty());
    a::submitPointer(PointerInput::screen(7,.25f,.25f,a::hand.travel.load()),nullptr);
    send(.25f);receive(take(WM_MOUSEMOVE),320,180);
    send(.25f,true);take(WM_LBUTTONDOWN);
    send(.25f);take(WM_LBUTTONUP);
    // Through the real dispatch hook the very same point must land on
    // the projected world pixel for a hover, press and release. A panel
    // over that pixel instead gets its own original client coordinate.
    a::enableFor(w,false,false);
    const auto tick=GetTickCount64();
    const auto shape=HudPlacement::shape(1,.55f,0,0,0,2.2f,false);
    const auto panel=pane::Pane::hud(shape);
    Eye left{},right{};
    left.position[0]=-.032f;right.position[0]=.032f;
    HeadPoseSample head{true,tick,12};
    head.orientation[3]=1;
    const float seat[3]{},feet[]{0,-1,5};
    const Lens lens{1.45f,.91f};
    const auto key=handSurface(2,1,12);
    auto base=PointerRig::locate(head,left,right,0,seat,feet,false,17);
    base.bindPanel(shape,left,right,1.f,true,key);
    const auto source=PointerView::direction(0,0).head;
    constexpr float u=640.5f/1280,v=360.5f/720;
    const auto aimed=point(panel,u,v);
    const auto msg=[&](bool click) {
        controllers.send({aimed.line,u,v,GetTickCount64(),controllers.mouse(),key,2,click});
    };
    pointerRig.store(base);
    const auto mouseProjection=base.projection(source,lens,.1f);
    auto request=PointerInput::bind({{0,0,u,v},mouseProjection},source,base);
    request.travel=a::hand.travel.load();
    a::submitPointer(request);
    auto game=base;
    REQUIRE(game.fromHand(aimed.line.from));
    const auto goal=game.projection(source,lens,.1f).contact(u,v);
    const int gx=int(goal.x*1280),gy=int(goal.y*720);
    REQUIRE(std::abs(gx-640)>20 && std::abs(gy-360)>15);
    msg(false);receive(take(WM_MOUSEMOVE),gx,gy);
    const auto accepted=controllers.displayed.load();
    REQUIRE(accepted.side==2 && accepted.surface==key);
    TrackedHands xrHand;
    xrHand.begin();
    const auto shownRig=xrHand.world(base,GetTickCount64());
    REQUIRE(shownRig.origin[0]==game.origin[0] && shownRig.origin[1]==game.origin[1]);
    REQUIRE(currentPointerRig(GetTickCount64()).origin[0]==shownRig.origin[0]);
    auto reset=base;
    reset.handSurface=handSurface(2,1,13);
    REQUIRE(forPointer(reset,GetTickCount64()).origin[0]==base.origin[0]);
    msg(true);receive(take(WM_LBUTTONDOWN),gx,gy);
    msg(false);receive(take(WM_LBUTTONUP),gx,gy);
    auto cover=std::make_shared<HudFrame>();
    cover->width=1280;cover->height=720;cover->generation=17;cover->time=GetTickCount64();cover->lens=lens;
    cover->coverage.resize(320*180,16);cover->skills=SkillArea::fallback(1280,720);
    request.travel=a::hand.travel.load();
    a::submitPointer(request,cover);
    msg(false);receive(take(WM_MOUSEMOVE),640,360);
    msg(true);receive(take(WM_LBUTTONDOWN),640,360);
    msg(false);receive(take(WM_LBUTTONUP),640,360);
    raw(2,0);
    REQUIRE(currentPointerRig(GetTickCount64()).origin[0]==base.origin[0]);
    REQUIRE(drain().empty());
    // Join the action, surface, emitter and hidden input queue. No direct
    // HandContact construction from this point. The frame of reference is
    // a stationary, recentered seated headset. Use the application's
    // world units in the test anchor and real metres at the hand.
    struct Seated {
        Eye relative(const XrView& v,const Settings& s) const {
            const auto& p=v.pose.position;
            const auto& q=v.pose.orientation;
            return {{q.x,q.y,q.z,q.w},{p.x/s.worldScale,p.y/s.worldScale,p.z/s.worldScale}};
        }
    };
    a::worldPointer=false;a::menuPointer=true;
    a::enableFor(w,true);
    fake::profiles.clear(); // independent instance after the binding fallback tests
    fake::missing=fake::missingRightAim=fake::rejectTrigger=false;
    fake::trigger[0]=fake::trigger[1]=false;
    ControllerActions input;
    input.bind(fake::instance,true);
    REQUIRE(input.prepare(fake::session));
    XrTime stamp=200;
    Settings sessionSettings;
    TrackedHands stream;
    for(float scale:{.5f,1.f,2.f})for(unsigned side:{1u,0u}) {
        sessionSettings.worldScale=scale;
        const float sign=side?1.f:-1.f;
        fake::handX[side]=sign*.15f;
        const auto sheet=handSurface(0,2);
        auto frame=[&](unsigned age=0,bool submitted=true) {
            stream.begin();
            stream.sample(input.aim(fake::session,fake::room,++stamp),Seated{},sessionSettings);
            stream.meet(shape,sheet,GetTickCount64()-age);
            if(!submitted)REQUIRE(stream.aimed().side==side+1 && stream.aimed().down);
            HudPlacement::Point emitter{};
            stream.paint(emitter,left,right,scale);
            stream.finish(submitted);
            return emitter;
        };
        // Decreasing age gives strictly ordered samples. At each end
        // of the gesture, span the 90 ms mouse guard without sleeping.
        frame(235);frame(130);
        REQUIRE(drain().empty() && !controllers.active());
        fake::handX[side]=sign*.218f;
        frame(125);
        const auto hover=take(WM_MOUSEMOVE);
        const auto owner=controllers.displayed.load();
        REQUIRE(owner.side==side+1 && owner.surface==sheet && owner.mouse==controllers.mouse());
        const auto emitter=frame(123);
        REQUIRE(take(WM_MOUSEMOVE).lParam==hover.lParam);
        REQUIRE(stream.visible().side==side+1 && controllers.triggerHands==3);
        REQUIRE(std::abs(emitter.x-sign*.218f)<.00001f && std::abs(emitter.y-.20f)<.00001f &&
                std::abs(emitter.z-.30f)<.00001f);
        fake::trigger[side]=true;
        frame(121);
        REQUIRE(take(WM_LBUTTONDOWN).lParam==hover.lParam);
        fake::handX[side]=sign*.30f;
        frame(119);
        REQUIRE(drain().empty() && controllers.gameButton);
        raw(4,2);
        REQUIRE(take(WM_LBUTTONUP).lParam==hover.lParam);
        REQUIRE(!controllers.gameButton && !controllers.active());
        // Reconnect with the trigger still held. Only a new deliberate
        // movement or press can acquire the pointer again.
        fake::lostFocus=true;frame(115);
        REQUIRE(drain().empty() && !controllers.available);
        fake::lostFocus=false;
        frame(110);frame(14);
        REQUIRE(drain().empty() && !controllers.active() && controllers.available);
        fake::trigger[side]=false;
        frame(7);
        REQUIRE(drain().empty());
        fake::trigger[side]=true;
        frame(0,false); // A dropped submission must never become a click.
        REQUIRE(drain().empty() && !controllers.active() && !controllers.available);
        fake::trigger[side]=false;
        stream.close();
    }
    input.close();
    REQUIRE(!controllers.active() && !controllers.gameButton && !a::trigger.load().window);
    std::puts("Six continuous XR-to-window handoffs. Both hands, three scales, mouse during press, lost focus and dropped pair.");
    REQUIRE(!inputs && !passedThrough);
    a::enableFor(nullptr);
    REQUIRE(UnhookWindowsHookEx(a::messages));
    DestroyWindow(w);
}
}
int main() {
    fake::xr();onAxis();terrain();shapes();arbitration();windowQueue();
    std::puts("PASS: action set, eligibility, controls, handoff, presentation and the isolated game queue.");
}
