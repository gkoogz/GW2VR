// Combined, clock-driven rehearsal of the production input path. No hooks,
// desktop windows, keyboard events, headset, GPU or live client. The only
// window is a sentinel. Every input/output boundary below is an in-memory sink.
#if !defined(GW2VR_REHEARSAL) || defined(GW2VR_SIM)
#error Only build this as the offline rehearsal target.
#endif
#include <windows.h>
#include <dxgi.h>
#include <psapi.h>
#include <intrin.h>
#include <Nexus.h>
#include <imgui.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdio>
#include <deque>
#include <stdexcept>
#include <string>
#include <vector>
#include <CameraTrack.h>
#include <WalkAnchor.h>
#include "FrameLens.h"

namespace replay {
constexpr float rad=.017453292519943295f;
const auto window=reinterpret_cast<HWND>(uintptr_t(1234));
struct Gui {bool KeyCtrl{},KeyAlt{},KeySuper{},KeyShift{},WantCaptureMouse{},WantTextInput{};} io;
void check(bool pass,const char* what) {if(!pass) throw std::runtime_error(what);}
static int failures{};
static void expect(bool pass,const char* what) {
    if(!pass) {std::fprintf(stderr,"FAIL %s\n",what);++failures;}
}
struct State {
    uint64_t time{1000};
    double sourceSeconds{1.};
    bool traceEdges{};
    std::string deliveredEdges;
    POINT beforeE{};
    bool right{},left{},focus{true},hidden{},look{},reject{},escape{},a{},d{};
    bool physicalArrow{};
    bool w{},s{},quantized{};
    float walkX{},walkZ{};
    unsigned physicalLeft{};
    int key{},downs{},ups{},moves{},tries{},aChanges{},dChanges{},received{},attempted{};
    int lastX{},lastY{},vert{};
    unsigned rightDown{},rightUp{};
    std::deque<MSG> queue;
    std::deque<ULONG> tags;
    std::array<std::byte,1300> link{};
    NexusLinkData_t nexus{};
    template<class T> void put(size_t offset,const T& value) {
        std::memcpy(link.data()+offset,&value,sizeof(value));
    }
} g;
static uint64_t millis() {return g.time;}
static HWND focus() {return g.focus?window:nullptr;}
static SHORT key(int k) {
    const bool down=(k==VK_RBUTTON && g.right) || (k==VK_LBUTTON && g.left) ||
        (k=='W' && g.w) || (k=='S' && g.s) ||
        (k=='A' && g.a) || (k=='D' && g.d) || (k==VK_ESCAPE && g.escape) ||
        (k==VK_CONTROL && io.KeyCtrl) || (k==VK_SHIFT && io.KeyShift) || (k==VK_LEFT && g.physicalArrow);
    return down?SHORT(-32768):SHORT(0);
}
static HWND capture() {return nullptr;}
static BOOL cursor(PCURSORINFO info) {
    info->flags=g.hidden?0:CURSOR_SHOWING;info->ptScreenPos={500,400};return TRUE;
}
static BOOL rect(HWND w,RECT* r) {*r={0,0,2560,1440};return w==window;}
static BOOL convert(HWND w,POINT*) {return w==window;}
static BOOL post(HWND w,UINT code,WPARAM value,LPARAM flags) {
    check(w==window,"foreign window");
    g.queue.push_back({w,code,value,flags,DWORD(g.time),{500,400}});
    return TRUE;
}
static UINT mouse(UINT n,INPUT* m,int bytes) {
    check(n==1 && bytes==sizeof(INPUT) && m->type==INPUT_MOUSE && m->mi.dwFlags==MOUSEEVENTF_MOVE &&
          !m->mi.dx && !m->mi.dy && m->mi.dwExtraInfo,"unexpected input");
    g.tags.push_back(ULONG(m->mi.dwExtraInfo));return 1;
}
static UINT WINAPI read(HRAWINPUT,UINT,LPVOID,PUINT,UINT) {return sizeof(RAWINPUT);}
static LRESULT CALLBACK next(HHOOK,int,WPARAM,LPARAM) {return 0;}
static LRESULT gameKey(HWND w,UINT code,WPARAM k,LPARAM) {
    check(w==window && (k==VK_LEFT || k==VK_RIGHT),"unexpected key");
    const int sign=k==VK_LEFT?1:-1;
    if(code==WM_KEYDOWN) {
        // A released grip may finish the turn it already asked for.
        check(!g.key && !g.left && g.focus && g.hidden && g.look && !g.escape && !g.physicalArrow &&
              !io.WantCaptureMouse && !io.WantTextInput,"turn outside a verified hold");
        g.key=sign;++g.downs;
    } else {
        check(code==WM_KEYUP && g.key==sign,"unpaired key release");
        g.key=0;++g.ups;
    }
    return 1;
}
static void* data(const char* name) {
    if(!std::strcmp(name,DL_NEXUS_LINK)) return &g.nexus;
    if(!std::strcmp(name,DL_MUMBLE_LINK)) return g.link.data();
    return nullptr;
}
}
namespace ImGui {static replay::Gui& rehearsalIO() {return replay::io;}}
#define GetIO rehearsalIO
#define GetTickCount64 replay::millis
#define GetForegroundWindow replay::focus
#define GetCursorInfo replay::cursor
#define GetAsyncKeyState replay::key
#define GetKeyState replay::key
#define GetSystemMetrics(...) 0
#define GetCapture replay::capture
#define GetClientRect replay::rect
#define ClientToScreen replay::convert
#define ScreenToClient replay::convert
#define GetMessageExtraInfo() 0
#define PostMessageW replay::post
#define SendMessageW replay::post
#define SendInput replay::mouse
#define CallNextHookEx replay::next
#define MapVirtualKeyW(...) 0u
// An XR submit can complete after the window thread resolved a point.
// Test-only scheduling boundary. The real resolver still runs exactly once.
#include <PointerPresentation.h>
namespace replay {
struct Publication {
    vr::PresentedPick next{};
    bool armed{};
    unsigned swaps{};
} publication;
static vr::AimSource afterResolve(vr::AimSource source) noexcept {
    if(publication.armed && source==vr::AimSource::Presented) {
        publication.armed=false;
        vr::presentedPick.store(publication.next);
        ++publication.swaps;
    }
    return source;
}
}
#define resolveWorld(...) ::replay::afterResolve(::vr::resolveWorld(__VA_ARGS__))
#include <LabHeadInput.h>
#undef resolveWorld
#undef MapVirtualKeyW
#undef CallNextHookEx
#undef SendInput
#undef SendMessageW
#undef PostMessageW
#undef GetMessageExtraInfo
#undef ScreenToClient
#undef ClientToScreen
#undef GetClientRect
#undef GetCapture
#undef GetSystemMetrics
#undef GetKeyState
#undef GetAsyncKeyState
#undef GetCursorInfo
#undef GetForegroundWindow
#undef GetTickCount64
#undef GetIO

// Reuse ActionAim's moving sloped-plane fixture with the sentinel window.
#define REQUIRE(expr) ::replay::check(bool(expr),#expr)
#include "PresentedPick.inl"
#undef REQUIRE

namespace replay {
namespace ax=vr::axis;
struct Adapter : vr::lab::HeadInputWindows {
    static HWND window(AddonAPI_t*) {return replay::window;}
    static double seconds() {return g.sourceSeconds;}
};
static MSG dispatch(MSG m) {
    ax::cameraMessage(HC_ACTION,PM_REMOVE,reinterpret_cast<LPARAM>(&m));
    if(g.traceEdges){
        if(m.message==WM_LBUTTONDOWN)g.deliveredEdges+="D";
        if(m.message==WM_LBUTTONUP)g.deliveredEdges+="U";
        if(m.message==WM_RBUTTONDOWN)g.deliveredEdges+="R";
        if(m.message==WM_RBUTTONUP)g.deliveredEdges+="r";
        if(m.message==WM_KEYDOWN && m.wParam=='E'){
            g.deliveredEdges+="E";g.beforeE=ax::lastHover.load();
        }
        if(m.message==WM_KEYUP && m.wParam=='E')g.deliveredEdges+="e";
    }
    if(m.message==WM_RBUTTONDOWN)++g.rightDown;
    if(m.message==WM_RBUTTONUP)++g.rightUp;
    if(m.message==WM_LBUTTONDOWN) {
        check(!g.look && (!g.left || !ax::orbitWindow),"duplicate camera capture");
        if(g.left)++g.physicalLeft;
        ++g.tries;g.look=true;
    }
    if(m.message==WM_MOUSEMOVE && g.look && !g.reject) g.hidden=true;
    if(m.message==WM_LBUTTONUP) {g.look=false;g.hidden=false;}
    return m;
}
static MSG event(UINT code,WPARAM value=0) {
    return dispatch({window,code,value,MAKELPARAM(500,400),DWORD(g.time),{500,400}});
}
static RAWMOUSE raw(int dx,int dy,USHORT button=0,ULONG tag=0,HANDLE device=nullptr) {
    event(WM_INPUT);
    RAWINPUT in{};
    in.header.dwType=RIM_TYPEMOUSE;in.header.dwSize=sizeof(in);in.header.wParam=RIM_INPUT;
    in.header.hDevice=device;
    auto& mouse=in.data.mouse;
    mouse.lLastX=dx;mouse.lLastY=dy;mouse.usButtonFlags=button;mouse.ulExtraInformation=tag;
    UINT bytes=sizeof(in);
    check(ax::readMouse(nullptr,RID_INPUT,&in,&bytes,sizeof(RAWINPUTHEADER))==sizeof(in),"raw packet");
    return mouse;
}
static void drain() {
    for(int i=0;!g.queue.empty();++i) {
        check(i<30,"message loop");
        auto m=g.queue.front();g.queue.pop_front();dispatch(m);
    }
    while(!g.tags.empty()) {
        const auto m=raw(0,0,0,g.tags.front());g.tags.pop_front();
        if(m.lLastX || m.lLastY) {
            check(g.hidden && g.look && g.focus && !io.WantCaptureMouse && !io.WantTextInput,
                  "unowned view motion");
            g.lastX+=m.lLastX;g.lastY+=m.lLastY;++g.moves;
        }
    }
}
static void right(bool down,int leading=0) {
    if(g.right==down) return;
    g.right=down;
    const auto m=raw(leading,0,down?RI_MOUSE_RIGHT_BUTTON_DOWN:RI_MOUSE_RIGHT_BUTTON_UP);
    const auto receipt=event(down?WM_RBUTTONDOWN:WM_RBUTTONUP,down?MK_RBUTTON:0);
    if(down) {
        ++g.attempted;
        if(!m.usButtonFlags && receipt.message==WM_NULL && ax::grip.owns(window)) ++g.received;
    }
    drain();
    if(!down) check(!g.key,"key held on mouse up");
}
static void strafe(int sign) {
    const auto change=[](bool& isDown,int k,int& changes,bool on) {
        if(isDown==on) return;
        isDown=on;
        const UINT action=on?WM_KEYDOWN:WM_KEYUP;
        const auto result=event(action,k);
        check(result.message==action && result.wParam==WPARAM(k),"strafe intercepted");
        ++changes;
    };
    change(g.a,'A',g.aChanges,sign<0);change(g.d,'D',g.dChanges,sign>0);
}
static float delta(float a,float b) {return std::remainder(a-b,360.f);}
static float quantile(std::vector<float> samples,float fraction) {
    if(samples.empty()) return 0;
    std::sort(samples.begin(),samples.end());
    return samples[size_t(fraction*(samples.size()-1))];
}
constexpr vr::OrbitSample standardArm{15.24f,7.08f,.05f,true};
struct Config {
    const char* name;
    int hz{60},xr{80},responseDelay{0},keyDelay{0};
    float response{.56f},turnRate{144},gain{.221f},age{50};
    int bodyStepMs{},phase{};
    bool coarseClock{},lensAim{};
    vr::OrbitSample arm=standardArm;
};
struct ViewSample {
    int ms;
    float yaw,pitch,x,z;
};
struct Coverage {
    float close{1},mid{1},distant{1};
    vr::StereoFraming::Aim aim{};
};
// Geometry only. Use the actual Frame lenses for both seats. The game
// pivot, arm and offset come from the camera/seat difference in that take.
// This tests frustum inclusion, never occlusion or the presence of meshes.
static Coverage overlap(const ViewSample& src,float desk,float yaw,float pitch,
                        vr::SeatFit* fit=nullptr,vr::OrbitSample arm=standardArm) {
    vr::WalkAvatar avatar{{src.x,0,src.z},true};
    good_render::Camera c{};
    c.fov=2*std::atan(.7004084f);c.aspect=16.f/9;
    const float x=-std::sin(src.yaw*rad),z=std::cos(src.yaw*rad);
    const float sy=std::sin(src.pitch*rad),cy=std::cos(src.pitch*rad);
    c.front[0]=x*cy;c.front[1]=sy;c.front[2]=z*cy;
    c.up[0]=-x*sy;c.up[1]=cy;c.up[2]=-z*sy;
    c.position[0]=src.x-arm.reach*c.front[0]-arm.side*z;
    c.position[1]=arm.rise-arm.reach*sy;
    c.position[2]=src.z-arm.reach*c.front[2]+arm.side*x;
    vr::WalkAnchor seat;
    auto observer=seat.measure(c,avatar,15.3f,9.2f,desk*rad,0);
    if(fit) {
        const auto& l=vr::audit::frameLenses[0];
        const auto& r=vr::audit::frameLenses[1];
        fit->apply(c,observer,{},vr::StereoFraming::from(std::atan(l.down),std::atan(l.up),
                                                       std::atan(r.down),std::atan(r.up),
                                                       std::atan(l.left),std::atan(r.right)));
    }
    check(observer.valid,"fixed-distance seat");
    Coverage coverage;
    if(fit) coverage.aim=fit->aim(observer,c);
    for(const auto& panel:vr::audit::frameLenses) {
        vr::Eye eye;
        eye.left=panel.left;eye.right=panel.right;
        eye.up=panel.up;eye.down=panel.down;
        const float u=yaw*rad*.5f,v=pitch*rad*.5f;
        eye.orientation[0]=std::cos(u)*std::sin(v);eye.orientation[1]=std::sin(u)*std::cos(v);
        eye.orientation[2]=-std::sin(u)*std::sin(v);eye.orientation[3]=std::cos(u)*std::cos(v);
        eye.position[0]=panel.x*.5f*std::cos(2*u);eye.position[2]=-panel.x*.5f*std::sin(2*u);
        check(observer.apply(c,eye),"stereo observer");
        auto lens=vr::ConeOverlap::measure(eye,1.2451705f,.7004084f);
        check(lens.valid(),"invalid stereo frustum");
        coverage.close=std::min(coverage.close,lens.close);
        coverage.distant=std::min(coverage.distant,lens.distant);
        // The central 40 by 40 degree region, at 20 metres axial depth.
        eye.left=eye.down=-std::tan(20*rad);eye.right=eye.up=-eye.left;
        coverage.mid=std::min(coverage.mid,vr::ConeOverlap::fraction(eye,1.2451705f,.7004084f,20.f));
    }
    return coverage;
}
struct Rig {
    vr::lab::HeadInputFor<Adapter> control;
    AddonAPI_t api{};
    vr::DeskTurn desk;
    vr::CameraTrack tracker;
    Config c;
    vr::SceneClock::Sample delivered;
    uint32_t tick{101},ui{8},map{50};
    float body{171},source{171},pitch{},x{},z{},waitX{},waitY{},head{},tilt{},seenDesk{},view{};
    int previousTime{},xrFrame{},frameIndex{};
    std::deque<std::array<float,2>> delayed;
    std::deque<int> keys;
    std::deque<ViewSample> scenes;
    bool silent{},fresh{true},published{true},clear{true};
    void (*theaterStep)(Rig&){};
    float pitchMin=-90,pitchMax=90;
    const char* blocked{};
    Rig(Config cfg): c(cfg) {
        g=State{};io={};
        ax::gameWindow=window;
        ax::messages=reinterpret_cast<HHOOK>(uintptr_t(3));ax::gazeMessage=WM_APP+20;
        ax::original=read;ax::target=reinterpret_cast<void*>(uintptr_t(1));ax::first=0;ax::limit=UINTPTR_MAX;
        ax::validThrough=g.time+400;ax::manualUntil=ax::turnUntil=ax::aimUntil=ax::lastOrbitEnd=0;
        ax::grip.native=false;ax::grip.send=gameKey;ax::physicalButtons=ax::pressKeys=0;
        ax::manualDrag=false;ax::pendingMouse.clear();ax::tap.clear();
        ax::worldPointer=true;
        g.nexus.IsGameplay=true;api.DataLink_Get=data;
        control.automaticAim();control.splitSteering(true);control.levelMouse(true);
        desk.yaw=desk.previous=body*rad;
        delayed.resize(c.responseDelay);keys.resize(c.keyDelay);
    }
    ~Rig() {control.stop();}
    void updateGame(float dt) {
        keys.push_back(g.key);
        const int intent=keys.front();keys.pop_front();
        if(!silent) {
            const auto ticks=[&](int t){return (t+c.phase)/c.bodyStepMs;};
            const float seconds=c.bodyStepMs ?
                (ticks(nextTime)-ticks(previousTime))*c.bodyStepMs*.001f : dt;
            body+=intent*c.turnRate*seconds;
        }
        g.nexus.IsMoving=g.d!=g.a || g.w!=g.s;
        if(g.quantized) {x=g.walkX;z=g.walkZ;}
        else {
            const float side=(int(g.d)-int(g.a))*dt*5.f;
            x+=std::cos(body*rad)*side;z+=std::sin(body*rad)*side;
        }
        delayed.push_back({-g.lastX*c.gain,-g.lastY*c.gain});g.lastX=g.lastY=0;
        const auto counts=delayed.front();delayed.pop_front();
        waitX+=counts[0];waitY+=counts[1];
        source+=waitX*c.response;pitch+=waitY*c.response;
        if(theaterStep) pitch=std::clamp(pitch,pitchMin,pitchMax);
        waitX*=1-c.response;waitY*=1-c.response;
        // MumbleLink is an independent, sample-and-hold producer.
        if(fresh) {
            ++tick;
            const float f[]{-std::sin(source*rad)*std::cos(pitch*rad),std::sin(pitch*rad),
                            std::cos(source*rad)*std::cos(pitch*rad)};
            const float b[]{-std::sin(body*rad),0,std::cos(body*rad)};
            g.put(4,tick);g.put(8,x);g.put(16,z);g.put(20,b);g.put(568,f);
            g.put(1136,map);g.put(1140,uint8_t(5));g.put(1156,ui);g.put(1188,Adapter::pid());
        }
    }
    int nextTime{},eventMs{},packetSize{4096},interval{};
    int next() const {return interval ? previousTime+interval : int(std::lround((frameIndex+1)*1000./c.hz));}
    uint64_t clock(int ms) const {
        return 1000+(c.coarseClock ? (ms*8/125)*125/8 : ms);
    }
    void dragLeft(bool down,int dx,int dy) {
        if(g.left!=down) {
            g.left=down;
            const auto flag=down?RI_MOUSE_LEFT_BUTTON_DOWN:RI_MOUSE_LEFT_BUTTON_UP;
            const auto m=raw(0,0,USHORT(flag));
            check(m.usButtonFlags==flag,"physical left event swallowed");
            event(down?WM_LBUTTONDOWN:WM_LBUTTONUP,down?MK_LBUTTON:0);
            drain();
        }
        if(down && (dx || dy)) {
            const bool grabbed=g.hidden;
            const auto m=raw(dx,dy);
            check(m.lLastX==dx,"native drag X was replaced");
            if(grabbed) {
                if(m.lLastY) ++g.vert;
                g.lastX+=m.lLastX;g.lastY+=m.lLastY;
            }
            const int cx=500+(dx>0?8:-8);
            dispatch({window,WM_MOUSEMOVE,WPARAM(MK_LBUTTON|(io.KeyShift?MK_SHIFT:0)),MAKELPARAM(cx,401),
                      DWORD(g.time),{cx,401}});
            drain();
        }
    }
    template<typename Pose> void step(Pose pose,bool hold,int dx,int side,int leading=0,bool left=false) {
        const int time=next();nextTime=time;++frameIndex;
        const float dt=.001f*(time-previousTime);
        g.sourceSeconds=1.+.001*time;
        g.time=eventMs ? 1000+eventMs : clock(time);
        ax::validThrough=g.time+400;
        updateGame(dt);
        while(xrFrame*1000<=time*c.xr) {
            const auto sample=pose(xrFrame*1000.f/c.xr);
            head=sample[0];tilt=sample[1];
            const float cy=std::cos(head*rad*.5f),sy=std::sin(head*rad*.5f);
            const float cp=std::cos(tilt*rad*.5f),sp=std::sin(tilt*rad*.5f);
            if(published && vr::headSample.enabled()) {
                vr::headSample.publish(vr::headSample.ticket(),std::min(g.time,clock(xrFrame*1000/c.xr)),
                    0,cy*sp,sy*cp,-sy*sp,cy*cp,1000000000ll+int64_t(xrFrame)*1000000000/c.xr);
            }
            ++xrFrame;
        }
        if(left) dragLeft(hold,dx,dx*2);
        else right(hold,leading);
        strafe(side);
        while(!left && hold && dx) {
            const int packet=std::clamp(dx,-packetSize,packetSize);
            const auto m=raw(packet,packet/4);
            dx-=packet;
            check(!ax::grip.owns(window) || (!m.lLastX && !m.lLastY),"mouse and headset mixed");
            event(WM_MOUSEMOVE,MK_RBUTTON);
        }
        ax::actions.frame(g.time);
        if(theaterStep){
            theaterStep(*this);
            drain();
            previousTime=time;
            return;
        }
        control.heading(desk.yaw);
        const auto sample=[&] {control.tick(&api,blocked,{.78f,.74f},unsigned(c.age),delivered);};
        sample();
        if(control.needsPatch() && control.patch(clear)) sample();
        const auto mode=vr::DeskTurn::mode(true,ax::grip.holding(window) || control.handlesLeft(),
                                             ax::turning(),control.holdsHeading());
        const float front[]{-std::sin(source*rad),0,std::cos(source*rad)};
        const auto shown=desk.present(mode,front,control.takeDeskMotion(),0.f,control.mousePan());
        const float position[]{x,0,z};
        tracker.record(1,time,position,shown.angle,-1,-1,position,time,nullptr,shown.pan);
        seenDesk=tracker.at(1,time).desk/rad;
        scenes.push_back({time,source,pitch,x,z});
        while(scenes.size()>1 && scenes[1].ms<=time-c.age) scenes.pop_front();
        view=scenes.front().yaw;
        drain();
        previousTime=time;
    }
    void finish() {
        right(false);strafe(0);control.stop();drain();
        check(!g.look && !g.hidden && !g.key && g.downs==g.ups && !ax::grip.owns(window) &&
              !ax::orbitWindow && !ax::releaseQueued && g.tags.empty() && g.queue.empty() &&
              !vr::headSample.enabled(),"input survived teardown");
    }
};
using Pose=std::array<float,2>;
static Pose still(float) {return {0,0};}
static Pose gaze(float ms) {
    const float t=std::clamp(ms-500.f,0.f,8000.f)*.0062831853f;
    return {42*std::sin(.625f*t)+11*std::sin(1.5f*t),12*std::sin(.875f*t)};
}
struct Result {
    float mean{},p95{},peak{},frame95{},framePeak{},bodyError{},endError{},travel{},pitch95{};
    int accepted{},attempts{},commands{},starts{},handovers{},errors{},steps{};
    int strokes{},engaged{},answered{};
};
static FILE* trace{};
static FILE* series{};
static Result route(Config c,bool pan=true,bool look=true,bool regrip=false,bool quiet=false,
                    std::vector<float>* headings=nullptr) {
    Rig r(c);
    std::vector<float> sourceError,frameError,pitchError;
    std::vector<float> nearArea,centreArea,farArea;
    float bodyError=0,travel=0;
    vr::SeatFit fitted;
    if(c.lensAim) r.control.frameStereo(overlap({0,0,-13,0,0},0,0,0,&fitted,c.arm).aim);
    std::vector<float> fitNear,fitCentre,fitFar;
    int oldX=0,changes=0,errors=0;
    int baseline=0,counts=0,strokes=0,engaged=0,answered=0;
    float travelled=0;
    auto finishHold=[&] {
        if(counts>=24) {
            ++strokes;
            engaged+=g.downs>baseline;
            answered+=travelled>.1f;
        }
        counts=0;baseline=g.downs;travelled=0;
    };
    while(r.next()<9501) {
        const int t=r.next(),u=std::clamp(t-500,0,8000);
        const bool active=t>=400 && t<9100;
        const bool held=active && (!regrip || t%720<625);
        const int side=active?((u/425)%2?1:-1):0;
        const float phase=u*.0062831853f;
        const int x=pan?int(std::lround((22*std::sin(.75f*phase)+2.5f*std::sin(1.75f*phase))/c.gain)):0;
        const int dx=held?x-oldX:0;oldX=x;
        if(held && !g.right) finishHold();
        counts+=std::abs(dx);
        const float last=r.body;
        r.step(look?gaze:still,held,dx,side);
        if(headings) headings->insert(headings->end(),{r.body,r.x,r.z});
        travel+=std::abs(r.body-last);
        travelled+=std::abs(r.body-last);
        const float difference=delta(r.body,r.desk.yaw/rad);
        const float err=delta(r.source,r.desk.yaw/rad+r.head);
        const float rendered=delta(r.view,r.seenDesk+r.head);
        if(active) {
            bodyError=std::max(bodyError,std::abs(difference));
            sourceError.push_back(std::abs(err));frameError.push_back(std::abs(rendered));
            pitchError.push_back(std::abs(r.pitch-r.tilt));
            if(!quiet) {
                const auto lens=overlap(r.scenes.front(),r.seenDesk,r.head,r.tilt,nullptr,c.arm);
                nearArea.push_back(lens.close);centreArea.push_back(lens.mid);farArea.push_back(lens.distant);
                const auto guard=overlap(r.scenes.front(),r.seenDesk,r.head,r.tilt,&fitted,c.arm);
                fitNear.push_back(guard.close);fitCentre.push_back(guard.mid);fitFar.push_back(guard.distant);
            }
            if(std::strstr(r.control.message(),"Unexpected") || std::strstr(r.control.message(),"stopped")) ++errors;
        }
        if(trace && !quiet) std::fprintf(trace,"%s,%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,\"%s\"\n",
            c.name,t,int(held),side,dx,g.key,r.head,r.body,r.desk.yaw/rad,r.source,err,rendered,difference,
            r.seenDesk,r.view,t-r.scenes.front().ms,r.control.message());
    }
    finishHold();
    changes=g.aChanges+g.dChanges;
    r.finish();
    check(changes>=38,"missing strafe swaps");
    float mean=0;for(const auto v:sourceError) mean+=v;
    Result m{mean/sourceError.size(),quantile(sourceError,.95f),quantile(sourceError,1),
             quantile(frameError,.95f),quantile(frameError,1),bodyError,std::abs(delta(r.body,r.desk.yaw/rad)),
             travel,quantile(pitchError,.95f),g.received,g.attempted,g.downs,g.tries,changes,errors,int(sourceError.size())};
    m.strokes=strokes;m.engaged=engaged;m.answered=answered;
    if(quiet) return m;
    std::printf("%-15s holds %2d/%2d presses %3d starts %2d travel %6.1f body %5.2f end %5.2f source avg/p95/max %5.2f %5.2f %5.2f scene p95/max %5.2f %5.2f pitch95 %5.2f\n",
        c.name,m.accepted,m.attempts,m.commands,m.starts,m.travel,m.bodyError,m.endError,m.mean,m.p95,m.peak,m.frame95,m.framePeak,m.pitch95);
    std::printf("frustum %-12s p05 near/centre/far %.2f %.2f %.2f, centre min %.2f\n",
        c.name,quantile(nearArea,.05f)*100,quantile(centreArea,.05f)*100,quantile(farArea,.05f)*100,
        quantile(centreArea,0)*100);
    if(!quiet) {
        std::printf("Frame fit %-10s p05 near/centre/far %.2f %.2f %.2f, centre min %.2f\n",
            c.name,quantile(fitNear,.05f)*100,quantile(fitCentre,.05f)*100,
            quantile(fitFar,.05f)*100,quantile(fitCentre,0)*100);
        expect(quantile(fitNear,.05f)>quantile(nearArea,.05f),"calibrated seat lost nearby stereo coverage");
        if(c.lensAim)
            expect(quantile(fitCentre,0)>.95f && quantile(fitNear,.05f)>.90f &&
                   quantile(fitFar,.05f)>.35f,"Frame coverage degraded during strafe");
    }
    if(!std::strcmp(c.name,"pulsed") || !std::strcmp(c.name,"combined"))
        expect(m.frame95<12 && m.framePeak<22 && quantile(centreArea,0)>.95f,"combined view lag");
    if(!std::strcmp(c.name,"slow"))
        expect(m.frame95<36 && quantile(centreArea,.05f)>.9f,"slow game view lag");
    if(!pan) expect(!m.commands && !m.travel,"headset steered avatar during straight strafe");
    return m;
}
static void lossCases() {
    // Actual down packets can precede WM_RBUTTONDOWN by an entire poll.
    // A cursor twitch before that packet must never count as a drag.
    for(int variant=0;variant<4;++variant) {
        Rig r({"single"});
        while(r.next()<500) r.step(still,false,0,0);
        const auto start=r.body;
        const int t0=r.next();
        const int duration=variant==3?1800:900;
        int first=0;
        while(r.next()<t0+duration) {
            const int t=r.next()-t0;
            r.fresh=variant!=2 || t<50 || t>=225;
            r.silent=variant==3 && t<410;
            const int dx=variant==0?0:variant==1?(t<80?8:0):variant==2?(t>=250 && t<350?9:0):
                         (t<310 || (t>=650 && t<890)?11:0);
            r.step(still,true,dx,t%800<400?1:-1,variant==0 && !t?35:0);
            if(!first && g.key && !r.silent) first=t;
        }
        r.finish();
        std::printf("case %d, first %4d ms, turn %6.2f deg, starts %d, arrows %d\n",variant,first,start-r.body,g.tries,g.downs);
        const int expectedStart=variant==3 ? 650 : variant==2 ? 250 : 0;
        expect(g.downs && start-r.body>2 && first>=expectedStart && first<=expectedStart+50,"missed fresh physical stroke");
    }
}
static void snap(Config c) {
    Rig r(c);
    // Shoulder checks with complete stops. A steady heading after the
    // pan is especially sensitive to an over-eager gaze prediction.
    auto pose=[](float ms)->Pose {
        const float time=std::max(0.f,ms-1000.f);
        const int n=int(time/800);
        const float step=.5f-.5f*std::cos(3.14159265f*std::min(1.f,(time-800*n)/300));
        return {(n%2 ? 1-step:step)*60,0};
    };
    float beyond=0,rest=0,largest=0,maxAt=0;
    int settle=0;
    while(r.next()<7300) {
        const int t=r.next(),u=(t-1000)%800,n=(t-1000)/800;
        const int x=t>1000 && u<255 ? (n%4<2?4:-4):0;
        r.step(pose,t>=300,x,t%900<450?-1:1);
        const auto err=delta(r.source,r.desk.yaw/rad+r.head);
        if(t>=1000 && u>=300) {
            beyond=std::max(beyond,(n%2?-1:1)*err);
            if(std::abs(err)>2) settle=std::max(settle,u-300);
            if(u>600) rest=std::max(rest,std::abs(err));
        }
        if(t>=1000 && std::abs(err)>largest) {largest=std::abs(err);maxAt=float(t);}
    }
    r.finish();
    std::printf("snap %-8s worst %.2f at %.0f, extra %.2f, settle %d ms, rest %.2f\n",c.name,largest,maxAt,beyond,settle,rest);
    expect(beyond<(c.hz>=60?4.f:8.f) && settle<=100 && rest<.45f,"shoulder check failed to brake");
}
static void entry() {
    Rig r({"after-left"});
    // A native left orbit ends with a desk heading different from body.
    r.desk.yaw=r.desk.previous=(r.body+32)*rad;r.source=r.body+32;
    const float begin=r.body;
    while(r.next()<2400) {
        const int t=r.next();
        const float view=r.desk.yaw;
        r.step(gaze,t>=500,t>=1400 && t<1850?-7:0,t%740<370?-1:1);
        // As in the game itself, right hold turns the character to where
        // the player already looks. The picture must not swing to him.
        if(t<500) check(r.body==begin,"left orbit turned the character");
        if(t<1400) expect(std::abs(delta(r.desk.yaw/rad,view/rad))<.02f,"right hold swung the view");
        if(t>=1300 && t<1400) expect(std::abs(delta(r.desk.yaw/rad,r.body))<5,"body did not turn to the view");
    }
    r.finish();
    std::printf("mismatch after a left drag: %.2f deg\n",delta(r.desk.yaw/rad,r.body));
    expect(std::abs(delta(r.desk.yaw/rad,r.body))<5,"offset from previous left drag");
}
static void recorded() {
    // Relative X counts binned to 80 source frames of one 1.33 s drag.
    // No pointer locations, character positions, device or account IDs.
    // Play both directions, varying the phase of the 40 ms body updates.
    static constexpr int dx[]={
        -4,-22,-23,-22,-31,-28,-22,-14,-10,-18,-20,-24,-32,-33,-38,-33,
        -25,-13,-6,-10,-16,-15,-15,-18,-19,-29,-20,-13,-6,-17,-27,-35,
        -36,-29,-21,-8,-1,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,
        -2,-2,-5,-12,-13,-15,-15,-15,-14,-10,-9,-6,-1,0,-1,-1,-2,-1,0,0,0,0,0,0,0,0};
    static_assert(std::size(dx)==80);
    // Capture ages from the same interval. HMD positions and A/D swaps
    // are simulated. The original recording had no independent head yaw.
    static constexpr int ages[]={
        47,31,47,47,47,63,62,78,47,63,79,47,31,46,31,47,62,47,47,47,
        46,62,32,47,31,47,31,47,31,47,32,47,31,47,31,47,47,47,47,47,
        47,47,31,46,62,47,62,78,63,78,31,46,47,47,47,63,31,47,31,47,
        63,63,63,47,47,46,46,47,47,78,47,62,31,47,31,47,47,47,47,47};
    // These offsets are ticks of the coarse game clock. Several input
    // batches have identical stamps even though the headset clock advanced.
    static constexpr int times[]={
        16,16,47,63,78,94,109,125,141,156,172,188,203,219,234,266,
        266,297,297,328,344,359,375,391,406,422,438,453,469,484,500,516,
        531,563,578,594,594,625,641,656,672,688,703,719,734,750,766,781,
        797,828,828,859,859,891,906,922,938,953,969,984,1000,1016,1047,1047,
        1078,1078,1109,1109,1141,1156,1172,1188,1203,1219,1234,1250,1266,1297,1297,1328};
    static_assert(std::size(ages)==std::size(dx) && std::size(times)==std::size(dx));
    std::vector<float> angle,errors,diffs;
    int admitted=0,responded=0,attempts=0;float peak=0;
    for(int delay:{0,1,2}) for(int phase=0;phase<40;phase+=4) for(int sign:{-1,1}) {
        Rig r({"field",60,80,0,delay,.335f,120,.2394f,47,40,phase,true});
        r.packetSize=1;
        const auto begin=r.body;
        for(int i=-30;i<120;++i) {
            const bool down=i>=0 && i<80;
            r.eventMs=down?500+times[i]:0;
            r.c.age=down?float(ages[i]):47.f;
            r.step(gaze,down,down?sign*dx[i]:0,down?(i%40<20?-1:1):0);
            if(down) {
                const float err=std::abs(delta(r.view,r.seenDesk+r.head));
                errors.push_back(err);peak=std::max(peak,err);
                if(trace) std::fprintf(trace,"record-%d-%d-%d,%d,1,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,\"%s\"\n",
                    delay,phase,sign,r.previousTime,i%40<20?-1:1,sign*dx[i],g.key,r.head,r.body,r.desk.yaw/rad,r.source,
                    delta(r.source,r.desk.yaw/rad+r.head),delta(r.view,r.seenDesk+r.head),delta(r.body,r.desk.yaw/rad),
                    r.seenDesk,r.view,r.previousTime-r.scenes.front().ms,r.control.message());
            }
        }
        angle.push_back(sign*(r.body-begin));
        diffs.push_back(std::abs(delta(r.desk.yaw/rad,r.body)));
        r.finish();
        admitted+=g.received;attempts+=g.attempted;responded+=g.downs && angle.back()>150;
    }
    std::printf("field %d/%d accepted %d responded, turn %.1f..%.1f, desk drift %.2f, scene p95 %.2f peak %.2f\n",
        admitted,attempts,responded,quantile(angle,0),quantile(angle,1),quantile(diffs,1),quantile(errors,.95f),peak);
    // Every count of this stroke arrives: about 192 degrees in 1.3 s. The
    // former body-led view stopped near 110. The picture trails a flick of
    // up to 500 degrees per second, but not a deliberate turn.
    expect(admitted==60 && responded==60 && quantile(angle,0)>185 && quantile(angle,1)<205 &&
           quantile(diffs,1)<5.f && quantile(errors,.95f)<45,"recorded drag replay");
}
// Sweep the phase between input and a 40 ms body update. A one-frame
// correction must also work when no movement arrives after the first packet.
// Test slow, one-count-at-a-time movement separately from a faster pan.
static void smallAdjustments() {
    int total=0,lost=0,opposite=0;
    float largest=0,drift=0;
    for(int hz:{30,45,60,80,120}) for(int delay:{0,1,2}) for(int phase=0;phase<40;phase+=2)
    for(int duration:{0,160,700}) for(int degrees:{2,4}) {
        Rig r({"trim",hz,80,0,delay,.335f,120,.2394f,47,40,phase,true});
        int previous=0;
        const auto start=r.body;
        const int sign=phase%4==0?1:-1;
        while(r.next()<1700) {
            const int t=r.next();
            const float part=std::clamp(float(t-500)/std::max(1,duration),0.f,1.f);
            const int x=sign*int(std::lround(part*degrees/.22f));
            r.step(gaze,t>300 && t<1520,x-previous,t%650<325?-1:1);
            previous=x;
            if(g.key*sign>0) ++opposite;
        }
        r.finish();
        ++total;
        const float travel=sign*(start-r.body);
        // The view takes every count. The body may ignore a nudge smaller
        // than one of its own steps.
        if(std::abs(sign*delta(start,r.desk.yaw/rad)-previous*sign*.22f)>.02f || (degrees==4 && travel<.1f)) ++lost;
        largest=std::max(largest,travel);
        drift=std::max(drift,std::abs(delta(r.desk.yaw/rad,r.body)));
    }
    std::printf("small pans %d/%d, wrong direction %d, max %.2f, desk error %.2f deg\n",total-lost,total,opposite,largest,drift);
    expect(!lost && !opposite && largest<9.61f && drift<6.1f,"short correction dropped or overshot");
}
static void matrix(bool calibrated=false) {
    std::printf("Controller matrix, %s. Comparing body angle and position every tick.\n",calibrated?"Frame":"neutral");
    std::vector<float> p95,peak,drift,total,finalDrift;
    int lost=0,accepted=0,attempts=0,resets=0,errors=0,strokes=0,engaged=0,answered=0,different=0;
    for(int hz:{30,45,60,80,120}) for(int step:{0,40}) for(int keyDelay:{0,1,2})
    for(float smoothing:{.335f,.65f,1.f}) for(bool swap:{false,true}) {
        Config c{"matrix",hz,80,0,keyDelay,smoothing,120,.2394f,47,step,17,true,calibrated};
        std::vector<float> turned,steady;
        auto m=route(c,true,true,swap,true,&turned);
        route(c,true,false,swap,true,&steady);
        if(turned!=steady) ++different;
        strokes+=m.strokes;engaged+=m.engaged;answered+=m.answered;
        if(m.travel<180 || !m.commands) ++lost;
        accepted+=m.accepted;attempts+=m.attempts;resets+=m.starts>1;errors+=m.errors>0;
        p95.push_back(m.frame95);peak.push_back(m.framePeak);drift.push_back(m.bodyError);
        finalDrift.push_back(m.endError);total.push_back(m.travel);
        if(series && !calibrated) std::fprintf(series,"%d,%d,%d,%.3f,%d,%d,%d,%d,%d,%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f\n",
            hz,step,keyDelay,smoothing,int(swap),m.steps,m.attempts,m.accepted,m.strokes,m.engaged,m.answered,
            int(turned!=steady),m.commands,m.starts,m.mean,m.travel,m.bodyError,m.peak,m.p95,m.frame95,m.framePeak,m.endError);
    }
    std::printf("matrix %zu runs %d/%d reserved, %d weak turns, %d recaptures, %d warnings, scene p95 median/max %.2f/%.2f, peak %.2f, desk peak/final %.2f/%.2f, travel %.1f..%.1f\n",
        p95.size(),accepted,attempts,lost,resets,errors,quantile(p95,.5f),quantile(p95,1),quantile(peak,1),
        quantile(drift,1),quantile(finalDrift,1),quantile(total,0),quantile(total,1));
    std::printf("matrix %d demanded holds, %d engaged, %d body responses, %d altered by headset\n",
        strokes,engaged,answered,different);
    expect(attempts==accepted && !resets && !lost && !errors,"capture lost during combined route");
    expect(strokes==engaged && strokes==answered && !different,"hold missed or head changed the strafe");
    // The view leads during a stroke. The body closes up when it ends.
    expect(quantile(drift,1)<25.f && quantile(finalDrift,1)<7.5f,"body was left behind the view");
    expect(quantile(p95,.5f)<12 && quantile(p95,1)<40,"camera delay outside regression limits");
}
// Pair each irregular game loop with the same timestamps, mouse and
// movement keys while keeping the head level. Include periodic 54-64 ms
// hitches and three game-camera models including time-based smoothing.
static void irregular() {
    std::vector<float> errors,delay;
    int missed=0,changed=0,dropped=0,stale=0;
    float worstDrift=0;
    for(int seed=1;seed<=48;++seed) for(int keyDelay:{0,1,2}) for(int mode:{0,1,2}) {
        std::vector<float> path;
        for(int look=0;look<=1;++look) {
            Rig r({"jitter",60,80,0,keyDelay,.335f,120,.2394f,47,40,seed*3,true});
            r.ui|=64;  // in-combat flag. No physical keys or live game.
            r.packetSize=2;
            uint32_t rnd=uint32_t(seed)*991;
            auto dice=[&](int mod) {rnd=1664525u*rnd+1013904223u;return int((rnd>>8)%unsigned(mod));};
            int last=0,k=0,loss=0;
            std::vector<float> turns;
            while(r.previousTime<9500) {
                r.interval=12+dice(11);
                if(k%78==42) r.interval+=42;
                const int t=r.next();
                const bool active=t>=500 && t<9100;
                const float u=std::clamp(t-500,0,8000)*.0062831853f;
                const int x=int(std::lround(95*std::sin(.75f*u)+13*std::sin(1.75f*u)));
                const bool held=active && (t<4850 || t>=5010);
                r.c.age=31.f+16*dice(3)+(k%78==43?48.f:0.f);
                if(mode==1) r.c.response=t>=3100 && t<6200?.6f:.335f;
                if(mode==2) r.c.response=1-std::exp(-.024f*r.interval);
                r.step(look?gaze:still,held,held?x-last:0,active?(t%790<395?-1:1):0);
                if(look && trace) std::fprintf(trace,"jitter-%d-%d-%d,%d,%d,%d,%d,%d,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%.3f,%d,\"%s\"\n",
                    seed,keyDelay,mode,t,int(held),int(g.d)-int(g.a),held?x-last:0,g.key,r.head,r.body,r.desk.yaw/rad,r.source,
                    delta(r.source,r.desk.yaw/rad+r.head),delta(r.view,r.seenDesk+r.head),delta(r.body,r.desk.yaw/rad),
                    r.seenDesk,r.view,t-r.scenes.front().ms,r.control.message());
                last=x;
                turns.push_back(r.body);
                if(active && look) {
                    errors.push_back(std::abs(delta(r.source,r.desk.yaw/rad+r.head)));
                    delay.push_back(std::abs(delta(r.view,r.seenDesk+r.head)));
                    worstDrift=std::max(worstDrift,std::abs(delta(r.body,r.desk.yaw/rad)));
                    if(held && !g.look && t>650 && (t<4850 || t>5180)) ++loss;
                }
                ++k;
            }
            r.finish();
            if(!look) path=std::move(turns);
            else {
                changed+=path!=turns;
                dropped+=loss>0;
                const auto span=std::minmax_element(turns.begin(),turns.end());
                missed+=g.received!=2 || *span.second-*span.first<20.f;
                stale+=g.tries>1;
                if(trace && (loss || g.received!=2 || path!=turns || g.tries>1)) std::printf("bad %d-%d-%d: starts %d missed %d changed %d lost %d endgap %.2f\n",
                    seed,keyDelay,mode,g.tries,int(g.received!=2),int(path!=turns),loss,delta(r.body,r.desk.yaw/rad));
            }
        }
    }
    std::printf("jitter: missed %d, changed %d, drop %d, restart %d, desk %.2f, source p95/peak %.2f/%.2f, scene p95/peak %.2f/%.2f\n",
        missed,changed,dropped,stale,worstDrift,quantile(errors,.95f),quantile(errors,1),quantile(delay,.95f),quantile(delay,1));
    expect(!missed && !changed && !dropped && !stale && worstDrift<30.f,"irregular pan lost grip or mixed head with steering");
    expect(quantile(errors,.95f)<12.f && quantile(delay,.95f)<18.f && quantile(delay,1)<45.f,"irregular game camera delay");
}
static void guardCases() {
    for(int which=0;which<8;++which) {
        Rig r({"stop"});
        if(which>=6) {r.map=350;r.ui=8|16|64;}
        while(r.next()<650) r.step(gaze,r.next()>=400,r.next()>=470?20:0,1);
        check(g.key && g.hidden,"missing steering before interruption");
        switch(which) {
        case 0: r.ui|=1;break;                         // world map
        case 1: io.WantTextInput=true;break;            // chat
        case 2: io.WantCaptureMouse=true;break;         // panel
        case 3: g.focus=false;ax::windowMessage(window,WM_KILLFOCUS);break; // sent, never queued
        case 4: r.published=false;vr::headSample.invalidate();break;
        case 5: g.escape=true;event(WM_KEYDOWN,VK_ESCAPE);break;
        case 6: r.ui|=32u;break;                       // Mumble chat focus
        case 7: r.ui&=~8u;break;                       // no game focus
        }
        const int before=g.downs;
        for(int k=0;k<22;++k) {
            r.step(gaze,true,0,1);
            check(!g.key && !g.look && !ax::grip.holding(window),"input survived a pause");
        }
        right(false);
        g.focus=r.published=true;g.escape=false;io={};r.ui=8;
        for(int k=0;k<30;++k) r.step(gaze,false,0,-1);
        check(g.downs==before,"motion replayed after a pause");
        r.finish();
    }
    {
        Rig r({"interleave"});
        while(r.next()<700) r.step(gaze,r.next()>=400,r.next()>530?30:0,1);
        check(g.key,"no turn before close regrip");
        right(false);
        const auto downs=g.downs;
        right(true);raw(0,18); // new vertical-only drag with no intervening frame
        const float view=r.desk.yaw;
        for(int i=0;i<45;++i) r.step(gaze,true,0,i<10?-1:1);
        std::printf("regrip turns %d, body %.2f from the view\n",g.downs-downs,delta(r.body,r.desk.yaw/rad));
        expect(r.desk.yaw==view && g.downs<=downs+2 && std::abs(delta(r.body,view/rad))<5,
               "A new grip moved the view or left the body behind");
        r.finish();
    }
    {
        Rig r({"retry"});
        while(r.next()<500) r.step(still,false,0,0);
        // Four captures rejected by the game's cursor. A later, fresh
        // stroke follows while the same right button is still down.
        g.reject=true;
        while(r.next()<1470) r.step(still,true,0,1);
        const int attempts=g.tries;
        check(!g.downs,"body input without a hidden camera");
        g.reject=false;
        while(r.next()<2400) {
            const auto t=r.next();
            r.step(still,true,t>1510 && t<1640?9:0,-1);
        }
        std::printf("retry after %d failed captures: turns %d, new starts %d\n",attempts,g.downs,g.tries-attempts);
        expect(attempts==4 && g.downs && g.tries-attempts==1,"did not retry camera on fresh stroke");
        r.finish();
    }
    {
        Rig r({"silence"});
        while(r.next()<550) r.step(still,false,0,0);
        r.silent=true;
        while(r.next()<920) r.step(still,true,15,1);
        check(!g.key,"silent body kept key down");
        const auto downs=g.downs;
        r.silent=false;
        while(r.next()<1420) r.step(still,true,r.next()<1170?-13:0,-1);
        std::printf("reversal after silence: new turns %d\n",g.downs-downs);
        expect(g.downs>downs && std::abs(delta(r.body,r.desk.yaw/rad))<8,"Body did not catch up after an interruption");
        r.finish();
    }
    {
        Rig r({"arrow"});
        while(r.next()<700) r.step(gaze,r.next()>=400,0,1);
        g.physicalArrow=true;
        for(int i=0;i<15;++i) r.step(gaze,true,-18,i<7?1:-1);
        g.physicalArrow=false;
        expect(!g.downs,"real arrow overridden");
        for(int i=0;i<60;++i) r.step(gaze,true,0,-1);
        expect(g.downs && std::abs(delta(r.body,r.desk.yaw/rad))<5,"no steering after physical arrow release");
        r.finish();
    }
    std::puts("gates: map, text entry, mouse capture, focus, missing headset, Escape");
}
// A right drag has to feel immediate even before GW2 hides its cursor or
// while no clear world pixel is free. The view answers the hand at once.
// The avatar turns only inside a confirmed capture.
static void firstStroke() {
    for(int hz : {30,60,90,120})for(int sign : {-1,1})for(int mode : {0,1,2,3}){
        Rig r({"first",hz});
        while(r.next()<500) r.step(still,false,0,0);
        g.physicalArrow=mode==1;
        r.clear=mode!=2;
        const float start=r.desk.yaw/rad;
        const int dx=sign*(mode==3?2:8);
        r.step(still,true,dx,sign);
        const auto moved=[&]{return delta(r.desk.yaw/rad,start);};
        // Two counts can still be a tap with an unsteady hand.
        const float expected=mode==3?0.f:-.22f*dx;
        if(std::abs(moved()-expected)>.01f || g.downs)
            std::printf("first %d mode %d dx %d expected %.2f actual %.2f downs %d\n",
                        hz,mode,dx,expected,moved(),g.downs);
        expect(std::abs(moved()-expected)<.01f && !g.downs,
               "First stroke was late, lost or turned the avatar early");
        if(!mode){
            r.step(still,true,0,sign);
            expect(std::abs(moved()-expected)<.01f,"First delta was spent twice on camera acquisition");
        }
        if(mode==2) {
            for(int i=0;i<40;++i)r.step(still,true,dx*4,sign);
            expect(std::abs(moved())<=30.02f && !g.downs,"View ran away from a camera that cannot follow");
        }
        g.physicalArrow=false;
        r.finish();
    }
}
// The controller alone against a body which answers late and in steps.
// Follow slow pans, flicks, reversals and half-turns without hunting,
// and never leave the body behind once the hand rests.
static void followBody() {
    float worst=0,longest=0;int hunts=0,most=0;
    for(int hz:{20,30,45,60,90,120})for(int wait:{15,45,80,130})for(int tick:{0,33,40})
    for(float turnRate:{51.f,120.f,180.f})for(int shape=0;shape<6;++shape) {
        vr::SplitTurn turn;
        turn.engage();
        std::deque<std::pair<double,int>> keys;
        double now=10;
        float body=170,view=170;
        int held=0,changes=0,side=0,flips=0;
        double carry=0,alignedAt=0,rest=0;
        const auto path=[&](double t)->float {
            switch(shape) {
            case 0:return float(18*std::min(t,2.));
            case 1:return 90*float(std::clamp(t/.18,0.,1.));
            case 2:return float(60*std::sin(std::min(t,3.1415926)*2));
            case 3:return 175*float(std::clamp(t/.4,0.,1.));
            case 4:return 2.f*float(t>.1);
            default:return 0;
            }
        };
        const double stop=shape==0?2.:shape==1?.18:shape==2?3.1415926:shape==3?.4:.1;
        if(shape==5)body-=40;          // a left orbit came first
        float last=0;
        for(int i=0;i<hz*8;++i) {
            const double dt=1./hz;
            now+=dt;
            // Body steps on its own clock, after a transport delay.
            keys.push_back({now+wait*.001,held});
            static int active;if(!i)active=0;
            while(!keys.empty() && keys.front().first<=now){active=keys.front().second;keys.pop_front();}
            carry+=dt;
            if(!tick){body+=active*turnRate*float(dt);carry=0;}
            else while(carry>=tick*.001){body+=active*turnRate*tick*.001f;carry-=tick*.001;}
            const float next=path(now-10);
            const float stroke=next-last;last=next;
            view+=stroke;
            const auto step=turn.update(now,std::remainder(body,360.f)*rad,std::remainder(view,360.f)*rad,true,stroke*rad);
            if(step.direction!=held) {
                if(step.direction) {++changes;if(side && side!=step.direction && now-10>stop+.3)++flips;side=step.direction;}
                held=step.direction;
            }
            const float error=std::abs(delta(view,body));
            if(now-10>stop) {
                if(error>8)alignedAt=0;
                else if(!alignedAt)alignedAt=now-10-stop;
            }
            rest=error;
        }
        worst=std::max(worst,float(rest));hunts+=flips>1;most=std::max(most,flips);
        const float distance=shape==3?175.f:shape==1?90.f:40.f;
        if(alignedAt)longest=std::max(longest,float(alignedAt)-distance/turnRate);
        if(turnRate<150 && (rest>9 || flips>2 || !alignedAt))
            std::printf("follow hz %d wait %d tick %d rate %.0f shape %d rest %.2f flips %d changes %d\n",
                hz,wait,tick,turnRate,shape,rest,flips,changes);
        // GW2 turns at 120 degrees per second on foot. Bound the faster and
        // laggier combinations too, but they may need another look.
        expect(turnRate>150 ? rest<=18 && flips<=5 && !held : rest<=10.5f && flips<=3 && alignedAt>0 && !held,
               "Body hunted or never reached the view");
    }
    std::printf("body follow: rest error max %.2f deg, extra time %.2f s, repeated reversals %d (most %d)\n",worst,longest,hunts,most);
    // Blocked character: release, wait, then try again only while wanted.
    vr::SplitTurn turn;turn.engage();
    double now=5;int down=0,presses=0;
    for(int i=0;i<180;++i) {now+=1./60;const auto s=turn.update(now,0,60*rad,true,0);presses+=s.direction && !down;down+=s.direction!=0;if(!s.direction)down=0;expect(down*1000/60<=400,"Held a key against a blocked body");}
    expect(presses>=2 && presses<=5,"Blocked turn did not retry sparingly");
    // Something else turns the character while the hand rests.
    turn.halt();
    for(int i=0;i<60;++i) {now+=1./60;const auto s=turn.update(now,i*rad,0,true,0);expect(!s.direction,"Fought a turn the player did not ask for");}
}
// Exercise the real queue, the private left capture, split steering
// and the head controller together. No Windows or game input is sent.
static void castDuringStrafe() {
    unsigned total=0,worst=0;
    for(int hz:{30,60,80}) {
        Rig r({"instant",hz,80});
        ax::clearField();ax::actions.gameplay=true;
        const auto initial=ax::actions.starts.load(),initialMismatch=ax::actions.mismatch.load();
        unsigned casts=0;
        int releasedAt=-1;
        for(int i=0;i<9*hz;++i) {
            const bool hold=i>hz/2;
            r.step(gaze,hold,hold?((i/hz)%2?4:-4):0,(i/hz)%2?-1:1);
            if(!hold)continue;
            if(releasedAt>=0 && g.look && g.hidden) {
                worst=std::max(worst,unsigned(r.previousTime-releasedAt));
                releasedAt=-1;
            }
            check(ax::grip.owns(window),"Lost right grip between E presses");
            const float feet[]{r.x,0,r.z},seat[]{r.x,8.35f,r.z-9.54f};
            auto camera=vr::PointerView::direction(0,-.39f).head;
            camera.position[0]=r.x;camera.position[1]=7.08f;camera.position[2]=r.z-13.49f;
            vr::HeadPoseSample pose{true,g.time,3};
            auto h=vr::PointerRig::locate(pose,{}, {},0,seat,feet,false,4);
            vr::pointerRig.store(h);
            const auto p=h.projection(camera,{1.12f,.63f},.060f);
            auto request=vr::PointerInput::bind({{0,0,500.5f/2560,400.5f/1440},p},camera,h);
            request.travel=ax::hand.travel.load();
            ax::submitPointer(request);
            if(i%(hz/2)!=0 || i>=8*hz)continue;
            check(releasedAt<0 && g.look && g.hidden,"Head camera failed to resume between E presses");
            const auto hover=p.contact(500.5f/2560,400.5f/1440);
            const auto down=event(WM_KEYDOWN,'E');
            drain();
            check(down.message==WM_LBUTTONUP && !g.look && !g.hidden && !g.key,
                  "Active turn survived instant-cast handoff");
            const auto pixel=ax::lastHover.load();
            check(pixel.x==int(hover.x*2560) && pixel.y==int(hover.y*1440),"Skill target missed projected point");
            event(WM_KEYUP,'E');drain();
            check(ax::grip.owns(window) && g.right && g.d!=g.a && vr::headSample.enabled(),
                  "Release dropped grip, strafe or head pose");
            releasedAt=r.previousTime;
            ++casts;
        }
        check(casts==14 && casts==ax::actions.starts.load()-initial &&
              ax::actions.mismatch==initialMismatch && releasedAt<0 && g.downs>0,
              "Missing E, stale target or no independent steering");
        total+=casts;
        r.finish();ax::clearField();ax::actions.gameplay=false;vr::pointerRig.store({});
    }
    check(worst<=40,"Unnecessary camera backoff after action");
    std::printf("PASS: %u instant casts during right pan, A/D and headset sway, 30/60/80 Hz. Longest private camera restart %u ms.\n",total,worst);
}
// Q-008. Short world strokes with simultaneous strafe. A count on the
// down packet is horizontal only. The usual step(dx) would also add Y.
static void shortGripAudit() {
    for(bool look:{false,true})for(bool split:{false,true})for(int gain:{100,200})
    for(int dx:{8,9})for(int duration:{210,220}) {
        Rig r({"tap",100,80});
        const auto pose=look?gaze:still;
        ax::clearField();ax::actions.gameplay=true;
        r.control.splitSteering(split,float(gain));
        r.interval=10;
        while(r.next()<500)r.step(pose,false,0,-1);
        const int first=r.next();
        const auto turns=ax::grip.turns.load(),taps=ax::grip.taps.load();
        const float start=r.body;
        r.step(pose,true,0,-1,dx);
        check(ax::grip.owns(window)==split,"unexpected right owner");
        while(r.next()<first+duration)r.step(pose,true,0,-1);
        const auto commands=ax::grip.turns.load()-turns;
        if(split)check(!ax::grip.panel && ax::grip.travel==dx,"world stroke changed");
        r.step(pose,false,0,-1);
        const auto accepted=ax::grip.taps.load()-taps;
        const auto drift=delta(r.body,start);
        check(g.a && !g.d && !g.right,"lost strafe or right-up");
        r.finish();
        ax::clearField();ax::actions.gameplay=false;
        std::printf("look %d split %d gain %d X %d ms %d commands %u turn %.2f tap %u right %u/%u\n",
            int(look),int(split),gain,dx,duration,commands,drift,accepted,g.rightDown,g.rightUp);
        check(g.rightDown==g.rightUp && g.rightDown<=1,"right edges unbalanced");
        if(!split)check(!commands && !accepted && g.rightDown==1,"native right changed owner");
        else {
            check(g.rightDown==accepted,"tap and outgoing pair disagree");
            if(dx>8 || duration>=220)check(!accepted,"over-limit world tap");
            if(gain==100 && dx==8 && duration==210)check(accepted==1,"ordinary tap lost");
            if(gain==200 && dx==8 && duration==210)check(commands && std::abs(drift)>.1f,"turn control missing");
            expect(!commands || !accepted,"a single hold both steered and clicked");
        }
    }
}

// Q-009. The key target, retained point and forwarded hover should all
// belong to the same presentation. Change only the submit schedule.
static void publicationAudit() {
    using namespace vr;
    (void)&pick_test::run; // Only the shared fixture is needed here.
    for(bool orbit:{false,true})for(int change:{0,1,2})for(bool moving:{false,true}) {
        Rig r({"publish"});
        ax::clearField();ax::actions.gameplay=true;ax::castPoint.clear();
        constexpr int x=1241,y=924,w=pick_test::w,h=pick_test::h;
        pick_test::Pair a(x,y,.30f,1.f,orbit,g.time-40);
        pick_test::Pair b(x,y,.32f,1.f,orbit,g.time-20);
        pick_test::Pair now(x,y,.34f,1.f,orbit,g.time);
        ++b.f.sequence;
        auto input=now.input;
        input.travel=ax::hand.travel.load();
        a.f.grid.travel=b.f.grid.travel=input.travel;
        pointerRig.store(now.rig);
        ax::submitPointer(input);
        const auto ring=[](const pick_test::Frame& f,uint64_t t) {
            PointerPresentation pair{};
            pair.observe(0,&f,t);pair.observe(1,&f,t);
            return pair.take(true);
        };
        const auto old=ring(a.f,g.time-20),next=ring(b.f,g.time);
        PointerMap::Pixel p{},q{};
        check(old.pixel(input,g.time,input.travel,x,y,w,h,p) &&
              next.pixel(input,g.time,input.travel,x,y,w,h,q) &&
              (p.x!=q.x || p.y!=q.y),"two distinct submitted contacts required");
        presentedPick.store(old);
        publication={change==2?PresentedPick{}:next,change!=0,0};
        const auto matched=ax::actions.presented.load(),bad=ax::actions.mismatch.load();
        event(WM_KEYDOWN,'E');drain();
        const auto target=ax::actions.target.load();
        const auto hover=ax::lastHover.load();
        const bool held=ax::castPoint.live(g.time) && ax::castPoint.point.same(old);
        check(publication.swaps==unsigned(change!=0) && !publication.armed &&
              ax::actions.presented==matched+1 && target.delivered,"missed interleaving or key");
        const bool first=target.pixel.x==p.x && target.pixel.y==p.y;
        const bool sent=hover.x==p.x && hover.y==p.y;
        const auto mismatches=ax::actions.mismatch.load()-bad;
        const auto deadline=ax::castPoint.until;
        const auto tDown=g.time;
        auto aUp=p,bUp=q;
        if(moving) {
            // Wait beyond both the input poll and presentation freshness.
            // The retained world contact must move in screen space.
            g.time+=245;
            ax::actions.frame(g.time);
            input.source.position[0]+=.40f;
            now.rig.time=g.time;
            pointerRig.store(now.rig);
            ax::submitPointer(input);
            check(old.project(input,w,h,aUp) && next.project(input,w,h,bUp) &&
                  (aUp.x!=bUp.x || aUp.y!=bUp.y) && (aUp.x!=p.x || aUp.y!=p.y),
                  "release needs a new camera and distinct targets");
        }
        const auto arrived=ax::actions.arrived.load(),badBeforeUp=ax::actions.mismatch.load();
        event(WM_KEYUP,'E');drain();
        // No new input. Check the existing release before the held-move test.
        const auto up=ax::actions.target.load();
        const auto hoverUp=ax::lastHover.load();
        const auto mismatchUp=ax::actions.mismatch.load()-badBeforeUp;
        const bool registered=ax::actions.arrived.load()==arrived+1 && up.delivered;
        const bool targetA=up.pixel.x==aUp.x && up.pixel.y==aUp.y;
        const bool targetB=up.pixel.x==bUp.x && up.pixel.y==bUp.y;
        const bool hoverA=hoverUp.x==aUp.x && hoverUp.y==aUp.y;
        const bool sameUp=hoverUp.x==up.pixel.x && hoverUp.y==up.pixel.y;
        std::printf("up orbit %d swap %d moving %d registered %d targetA %d targetB %d hoverA %d agree %d mismatch %u\n",
            int(orbit),change,int(moving),int(registered),int(targetA),int(targetB),int(hoverA),int(sameUp),mismatchUp);
        expect(registered && sameUp && hoverA && !mismatchUp && ax::castPoint.until==deadline,
               "release lost the held point or extended the deadline");
        // Simulate a later unpressed hover with fresh producer data.
        // The key's 40 ms target has aged out. CastPoint can still apply.
        g.time=tDown+310;
        ax::actions.frame(g.time);
        input.source.position[0]+=.50f;
        now.rig.time=g.time;
        pointerRig.store(now.rig);
        ax::submitPointer(input);
        PointerMap::Pixel ref{},other{};
        check(old.project(input,w,h,ref) && next.project(input,w,h,other) &&
              (ref.x!=other.x || ref.y!=other.y) && (ref.x!=p.x || ref.y!=p.y),
              "later camera failed to separate targets");
        MSG move{window,WM_MOUSEMOVE,0,MAKELPARAM(x,y)};
        ax::keepCastPoint(window,move);
        const bool kept=move.lParam==MAKELPARAM(ref.x,ref.y);
        std::printf("orbit %d swap %d targetA %d heldA %d hoverA %d lateA %d mismatches %u\n",
            int(orbit),change,int(first),int(held),int(sent),int(kept),mismatches);
        expect(first && held && sent && kept && !mismatches,"split cast identity");
        // A new key takes the latest ring. The old point can never win here.
        const auto fresh=ring(b.f,g.time);
        presentedPick.store(fresh);
        event(WM_KEYDOWN,'R');drain();
        const auto renewed=ax::actions.target.load();
        expect(renewed.delivered && ax::castPoint.point.same(fresh) &&
               renewed.pixel.x==other.x && renewed.pixel.y==other.y,
               "old cast stole the next key");
        // An epoch change cannot carry the point through to its release.
        now.rig.epoch=++input.epoch;
        pointerRig.store(now.rig);
        ax::submitPointer(input);
        event(WM_KEYUP,'R');drain();
        expect(!ax::castPoint.until && ax::actions.mismatch==bad,"stale cast survived a new epoch");
        r.finish();
        ax::castPoint.clear();ax::clearField();ax::actions.gameplay=false;
        pointerRig.store({});publication={};
    }
}

static void run() {
    castDuringStrafe();
    firstStroke();
    followBody();
    guardCases();
    lossCases();
    smallAdjustments();
    matrix();
    matrix(true);
    recorded();
    irregular();
    route({"pulsed",60,80,0,1,.335f,120,.2394f,47,40,0,true});
    snap({"rapid"});
    snap({"swap",80,80,0,1,.35f,144,.221f,60});
    snap({"30hz",30,80,0,1,.56f,144,.221f,70});
    entry();
    route({"steady"},true,false);
    route({"no-pan"},false,true);
    route({"combined"});
    Config frame{"Frame"};frame.lensAim=true;
    route(frame);
    route(frame,false,true);
    route(frame,true,true,true);
    // Shorter wheel reach reconstructed from the headset session.
    // Apply the same two-eye visibility thresholds to both setups.
    frame.name="Wide";
    frame.arm={14.189f,6.35f,0,true};
    route(frame);route(frame,false,true);route(frame,true,true,true);
    route({"swaps",60,80,0,1},true,true,true);
    route({"reversals",80,80,0,1,.45f,144,.221f,45});
    route({"slow",30,80,0,1,.55f,144,.221f,70});
    route({"fast",120,80,0,1,1.f,144,.221f,32});
    route({"late",60,80,1,2,.65f,144,.221f,62});
    route({"strong",60,80,0,1,.34f,180,.2394f,70});
}
}
#include "DisplayPanTests.inl"

#include "DragRecoveryTests.inl"
#include "LeftDragTests.inl"
#include "MouseResponse.inl"
#include "MovingPanTests.inl"
#include "CornerMotion.inl"
#include "PanBoundary.inl"
#include "PointerParity.inl"
#include "RaisedOwner.inl"
#include "DepthOrbitTests.inl"
#include "LockedCameraInput.inl"
#include "PanTiltInput.inl"
int main(int argc,char** argv) try {
    if(argc==2 && std::string(argv[1])=="--pan-tilt") {
        replay::pan_tilt::run();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--locked-camera-return") {
        replay::locked_input::run();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--depth-orbit") {
        replay::theater_orbit::run();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--raised-owner") {
        replay::raised_owner::run();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--pointer-parity") {
        replay::pointer_parity::run();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--pan-boundary") {
        replay::pan_boundary::run();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--corner") {
        replay::corner::run();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--input-grip") {
        replay::shortGripAudit();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--input-pick") {
        replay::publicationAudit();
        return replay::failures?1:0;
    }
    if(argc==2 && (std::string(argv[1])=="--moving" || std::string(argv[1])=="--moving-trace")) {
        replay::movingPan(std::string(argv[1])=="--moving-trace");
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--response") {
        replay::dragResponse();
        return replay::failures?1:0;
    }
    if(argc==2 && (std::string(argv[1])=="--left" || std::string(argv[1])=="--left-trace")) {
        replay::leftMatrix(std::string(argv[1])=="--left-trace");
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--sensitivity") {
        replay::sensitivitySuite(true);
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--pause") {
        replay::interruptions();
        replay::expiry();
        return replay::failures?1:0;
    }
    if(argc==2 && (std::string(argv[1])=="--display" || std::string(argv[1])=="--display-trace")) {
        replay::displaySuite(std::string(argv[1])=="--display-trace");
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--presented") {
        replay::presentedSuite();
        return replay::failures?1:0;
    }
    if(argc==2 && std::string(argv[1])=="--trace") {
        if(fopen_s(&replay::trace,"strafe.csv","w")) return 2;
        if(fopen_s(&replay::series,"strafe-runs.csv","w")) {std::fclose(replay::trace);return 2;}
        std::fprintf(replay::trace,"route,ms,held,strafe,mouse,turn,head,body,desk,source,sourceError,sceneError,bodyError,seenDesk,view,ageMs,status\n");
        std::fprintf(replay::series,"fps,bodyStepMs,keyDelayFrames,blend,regrip,frames,attempts,accepted,strokes,engaged,responded,headChangedTurn,commands,captures,sourceMean,travel,deskPeak,sourcePeak,sourceP95,sceneP95,scenePeak,deskFinal\n");
    }
    replay::run();
    if(replay::trace) std::fclose(replay::trace);
    if(replay::series) std::fclose(replay::series);
    return replay::failures?1:0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL at %llu ms: %s\n",replay::g.time,e.what());return 1;
}
