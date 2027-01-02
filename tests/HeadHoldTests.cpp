// Exercise the real free-look hold with an in-memory Nexus record and
// relative-motion sink. No game, headset, desktop or user32 calls.
#ifndef GW2VR_OFFLINE_HEAD_TEST
#error HeadHoldTests requires the offline platform boundary.
#endif
#include "LabHeadInput.h"
#include "DragAxis.h"
#include "DeskTurn.h"
#include "Settings.h"
#include <cstdio>
#include <fstream>
#include <stdexcept>
#include <string>

namespace {
using vr::headSample;
constexpr float rad=.017453292519943295f;
void require(bool ok,const char* message) {
    if(!ok) throw std::runtime_error(message);
}
void storedGain() {
    namespace fs=std::filesystem;
    const auto folder=fs::temp_directory_path()/("gw2vr-grip-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    require(fs::create_directory(folder),"Cannot isolate settings test");
    const auto path=folder/"settings.txt";
    {
        std::ofstream old(path);
        old<<"3\n2.8 2 -0.1 1 0 0.25 5\n1 2 0.65 1\n1 0 1 1 2 15.3 9.2 1 0 1 1\n";
    }
    auto settings=vr::Settings::read(path);
    require(settings.arrowTurn && settings.turnSensitivity==100 && settings.behind==15.3f &&
        settings.above==9.2f && settings.worldCursor && settings.detail==2 && settings.wheelZoom,"Previous settings changed");
    {
        std::ofstream old(path,std::ios::app);
        old<<" 125\n";
    }
    settings=vr::Settings::read(path);
    require(settings.turnSensitivity==125 && settings.wheelZoom && settings.behind==15.3f &&
        settings.above==9.2f,"Pre-wheel settings did not migrate");
    {
        std::ofstream legacy(path);
        legacy<<"3\n2.8 2 -0.1 1 0 0.25 5\n1 2 0.65 1\n1 0 1 1 2 15.3 9.2 1 1 1 1 125 0\n";
    }
    settings=vr::Settings::read(path);
    require(!settings.cameraOrigin && !settings.wheelZoom && settings.behind==15.3f && settings.above==9.2f,
            "Retired camera must use Fixed Mode and preserve old values for downgrade");
    for(float value:{25.f,167.f,200.f,-5.f,401.f}) {
        settings.turnSensitivity=value;
        settings.wheelZoom=!settings.wheelZoom;
        require(settings.write(path),"Unable to persist mouse scale");
        const auto saved=vr::Settings::read(path);
        require(saved.arrowTurn && saved.behind==15.3f && saved.worldCursor &&
            saved.wheelZoom==settings.wheelZoom &&
            saved.turnSensitivity==std::clamp(value,25.f,200.f),"Right-drag gain round trip");
    }
    settings.turnSensitivity=std::numeric_limits<float>::quiet_NaN();
    settings.clamp();
    require(settings.turnSensitivity==100.f,"Invalid mouse scale");
    fs::remove(folder/"settings.txt.bak");
    require(fs::remove(path) && fs::remove(folder),"Unable to remove test fixture");
}
struct World {
    uint64_t ms{1000};
    uint32_t tick{60},map{50},ui{8},process{749};
    uint8_t type{5},mount{};
    bool held{},hidden{},focus{true},capture{},dropBeforeSend{},reject{},keep{},latched{};
    bool orbiting{},acceptMask{},pointing{};
    vr::lab::HeadFocus focusBlock{};
    bool right{},allowSplit{},shift{},aiming{};
    bool rejectStart{},rejectMove{},releasing{};
    unsigned denied{};
    unsigned actions{};
    uint64_t keyUntil{}; // a tapped skill key is still down
    bool ctrl{},keepCtrl{}; // Ctrl is down; a drag the game has goes on under it
    int rawX{},arrow{},keyPresses{};
    unsigned orbitMoves{},starts{};
    unsigned leftId{},leftMoves{};
    unsigned droppedStarts{},silentStarts{};
    bool captureOnRetry{};
    float response{},pending{},gain=.2394f;
    unsigned sent{},attempted{},buttonChecks{};
    int totalX{},totalY{};
    float camera{},pitch{},body{},walked{};
    NexusLinkData_t nexus{};
    std::byte mumble[1300]{};

    template<class T> void put(size_t offset,const T& v) {
        std::memcpy(mumble+offset,&v,sizeof(v));
    }
    void write() {
        const float forward[]{-std::sin(camera*rad)*std::cos(pitch*rad),std::sin(pitch*rad),
                              std::cos(camera*rad)*std::cos(pitch*rad)};
        const float character[]{-std::sin(body*rad),0.f,std::cos(body*rad)};
        put(4,tick); put(16,walked); put(20,character); put(568,forward);
        put(1136,map); put(1140,type); put(1156,ui); put(1188,process); put(1192,mount);
    }
} w;
vr::PopupGuard menu;
void* link(const char* name) {
    if(!std::strcmp(name,DL_NEXUS_LINK)) return &w.nexus;
    if(!std::strcmp(name,DL_MUMBLE_LINK)) return w.mumble;
    return nullptr;
}
struct Fake {
    static uint32_t pid() {return 749;}
    static uint64_t now() {return w.ms;}
    static double seconds() {return .001*w.ms;}
    static bool held() {return w.held && (!w.dropBeforeSend || !w.buttonChecks++);}
    static bool keep(bool) {w.keep=true;return true;}
    static bool latched(bool) {return w.latched;}
    static void release() {w.keep=w.latched=false;}
    static bool captured() {return w.capture;}
    static void permit(bool on) {w.allowSplit=on;}
    static bool grip(bool window) {return window && w.right && w.allowSplit;}
    static bool preparingGrip(bool) {return false;}
    static unsigned gripId() {return 1;}
    static uint64_t stroke() {return 0;}
    static bool canFinish(bool window) {return window && !w.right && !w.held && w.hidden && w.orbiting;}
    static void finish(int direction) {
        if(direction) require(!w.right && w.hidden && w.focus && w.orbiting && !w.capture,"Finished a turn without free look");
        if(direction && w.arrow!=direction) ++w.keyPresses;
        w.arrow=direction;
    }
    static int motion() {int x=w.rawX;w.rawX=0;return x;}
    static bool canTurn(bool window,unsigned) {return window && w.right && w.allowSplit && w.hidden && w.orbiting;}
    static void turn(int step,unsigned=0) {
        if(step) require(w.right && w.allowSplit && w.hidden && w.focus && w.orbiting && !w.capture,
            "Turn key without focused free look");
        if(step && w.arrow!=step) ++w.keyPresses;
        w.arrow=step;
    }
    static bool idleButtons() {return !w.held;}
    static bool targeting(bool window=true) {return window && w.aiming;}
    static bool menuOpen() {return menu.blocks(w.ms);}
    static unsigned pointerSequence() {return w.actions;}
    static bool keyTap() {return w.ms<w.keyUntil;}
    static bool underCtrl(bool window) {return window && w.ctrl && w.keepCtrl && w.orbiting && w.hidden;}
    static bool window(AddonAPI_t* host) {return host!=nullptr;}
    static bool game(bool window) {return window && w.focus && (!w.ctrl || underCtrl(window));}
    static vr::lab::HeadFocus focusState(bool window) {
        return window && w.focus ? w.focusBlock : vr::lab::HeadFocus::Background;
    }
    static bool focused(bool window) {return focusState(window)==vr::lab::HeadFocus::Ok;}
    static bool turning() {return w.held && !w.pointing;}
    static bool turnKey() {return false;}
    static bool lateralKey() {return false;}
    static void leftConfirm(unsigned,bool,bool) {}
    static unsigned leftRead(bool,int& x) {x=0;return w.leftId;}
    static bool leftMove(bool win,unsigned id,int x,int y) {
        require(id && id==w.leftId && (x||y) && win && w.held && !w.right && w.hidden &&
                w.focus && !w.capture && !w.orbiting,"Shared motion outside native left hold");
        ++w.leftMoves;
        return true; // The next frame supplies the observed camera response.
    }
    static bool nativeFreeLook(bool) {return w.held && !w.right && w.hidden && !w.orbiting;}
    static bool shiftOnly(bool) {return w.shift && !w.right;}
    static bool hidden() {return w.hidden;}
    static bool visible() {return !w.hidden;}
    static bool ready(bool window) {return game(window) && !w.held && !w.aiming && !w.releasing;}
    static bool owns(bool) {return w.orbiting;}
    static bool repeatMove(bool window,unsigned id,uint64_t through) {
        require(ready(window) && w.right==bool(id) && !w.capture && owns(window) && visible() &&
                now()<through,"Drag retry outside gameplay");
        if(w.captureOnRetry)w.hidden=true;
        return true;
    }
    static void cancel() {if(w.orbiting) w.hidden=false;w.orbiting=false;}
    static bool orbit(bool window,int x,int y,bool begin) {
        require(ready(window) && !w.capture && !w.held,"Automatic motion outside gameplay");
        if(begin?w.rejectStart:w.rejectMove) {++w.denied;return false;}
        ++w.orbitMoves;
        if(begin) {
            ++w.starts;
            if(w.captureOnRetry)w.orbiting=true;
            else if(w.starts>w.droppedStarts) w.orbiting=w.hidden=true;
            return true;
        }
        require(w.hidden && w.orbiting,"Relative motion before game capture");
        if(w.starts<=w.silentStarts) return true;
        if(w.response) {w.pending-=x*w.gain;w.pitch-=y*w.gain;return true;}
        if(w.acceptMask || w.orbiting) {
            w.camera-=x*.1f;
            w.pitch-=y*.1f;
        }
        return true;
    }
    static bool send(INPUT& m) {
        require(w.focus && (w.held||w.latched) && w.hidden && !w.capture,"Move outside hold");
        require(m.type==INPUT_MOUSE && m.mi.dwFlags==MOUSEEVENTF_MOVE && !m.mi.mouseData &&
                (m.mi.dx || m.mi.dy) && std::abs(m.mi.dx)<=64 && std::abs(m.mi.dy)<=64,
                "Unexpected event type, flags or counts");
        ++w.attempted;
        if(w.reject) return false;
        w.totalX+=m.mi.dx; w.totalY+=m.mi.dy; ++w.sent;
        return true;
    }
};
struct Run {
    vr::lab::HeadInputFor<Fake> input;
    AddonAPI_t api{};
    Run() {
        w=World{};menu.clear();
        w.nexus.IsGameplay=true;
        api.DataLink_Get=&link;
        require(!input.on() && !headSample.enabled(),"Input not initially disabled");
    }
    ~Run() { input.stop(); }
    void frame(float yaw=0,float pitch=0,const char* blocked=nullptr,bool updateCamera=true,bool pose=true) {
        w.ms+=16;
        w.buttonChecks=0;
        if(updateCamera) ++w.tick;
        if(w.nexus.IsMoving) w.walked+=.04f;
        w.write();
        if(pose && headSample.enabled()) {
            const float y=yaw*rad*.5f,p=pitch*rad*.5f;
            const float cy=std::cos(y),sy=std::sin(y),cp=std::cos(p),sp=std::sin(p);
            headSample.publish(headSample.ticket(),w.ms-2,0,cy*sp,sy*cp,-sy*sp,cy*cp,int64_t(w.ms)*1000000);
        }
        input.tick(&api,blocked,{.9f,.7f});
    }
    void release() {
        w.held=w.hidden=false;
        frame();
        require(!headSample.enabled() && !input.tracking(),"Release kept tracking active");
    }
    void begin(float angle=0) {
        input.setEnabled(true);
        release();
        w.held=true;
        frame();
        require(headSample.enabled() && !input.tracking(),"Acquisition must not freeze camera turns");
        w.hidden=true;
        for(unsigned i=0;i<6;++i) frame(angle);
        require(input.tracking(),"Active headset look must hold the desk axis");
    }
    void latched(const char* why) {
        require(!headSample.enabled() && !input.tracking(),why);
        const unsigned sent=w.sent;
        w.focus=true;w.hidden=true;w.reject=false;w.dropBeforeSend=false;w.ui=8;w.mount=0;w.type=5;w.process=749;
        w.nexus.IsGameplay=true;
        for(unsigned i=0;i<12;++i) frame(float(i));
        require(w.sent==sent && !headSample.enabled(),"Failed hold resumed without a fresh press");
    }
};

#include "LockedPitchTests.inl"
void horizontal() {
    RAWINPUT event{};
    event.header.dwType=RIM_TYPEMOUSE;
    event.header.dwSize=sizeof(event);
    auto& mouse=event.data.mouse;
    mouse.lLastX=-137;mouse.lLastY=255;
    mouse.usButtonFlags=RI_MOUSE_WHEEL;
    mouse.usButtonData=120;
    const auto before=event;
    auto filter=[&](bool focus,bool right,bool left,bool hidden,UINT n=sizeof(RAWINPUT),UINT cmd=RID_INPUT) {
        return vr::horizontalDrag(&event,n,cmd,sizeof(RAWINPUTHEADER),focus,right,left,hidden);
    };
    require(!filter(false,true,false,true) && !filter(true,false,false,true)
            && !filter(true,true,false,false) && !filter(true,true,false,true,0)
            && !filter(true,true,false,true,UINT(-1)) && !filter(true,true,false,true,sizeof(RAWINPUT),RID_HEADER)
            && !std::memcmp(&before,&event,sizeof(event)),"Changed a blocked raw input packet");
    event.header.dwType=RIM_TYPEKEYBOARD;
    require(!filter(true,true,false,true),"Keyboard changed");
    event=before; event.header.wParam=RIM_INPUTSINK;
    require(!filter(true,true,false,true),"Background input changed");
    event=before;mouse.usFlags=MOUSE_MOVE_ABSOLUTE;
    require(!filter(true,true,false,true),"Absolute input changed");
    event=before;mouse.usButtonFlags=RI_MOUSE_RIGHT_BUTTON_UP;
    require(!filter(true,true,false,true),"Release changed");
    event=before;
    auto expected=event;expected.data.mouse.lLastY=0;
    require(filter(true,true,false,true) && !std::memcmp(&event,&expected,sizeof(event)),
            "Right drag must preserve every byte except vertical motion");
    event=before;
    require(filter(true,false,true,true) && !std::memcmp(&event,&expected,sizeof(event)),
            "Left drag must preserve every byte except vertical motion");
    event=before;
    require(filter(true,true,true,true) && !std::memcmp(&event,&expected,sizeof(event)),
            "Both-button movement leaked vertical motion");
    for(int flags:{RI_MOUSE_LEFT_BUTTON_DOWN,RI_MOUSE_RIGHT_BUTTON_DOWN,
                      RI_MOUSE_LEFT_BUTTON_UP,RI_MOUSE_RIGHT_BUTTON_UP}) {
        event=before;mouse.usButtonFlags=USHORT(flags);
        auto chord=event;chord.data.mouse.lLastY=0;
        require(filter(true,true,true,true) && !std::memcmp(&event,&chord,sizeof(event)),
                "Button handoff lost transitions or let pitch through");
    }
    event=before;mouse.usButtonFlags=RI_MOUSE_LEFT_BUTTON_UP;
    require(!filter(true,false,true,true),"Left release changed");
}
void cameraPitch() {
    const HWND game=reinterpret_cast<HWND>(uintptr_t(1));
    const RECT layouts[]={{0,0,2560,1440},{10,39,1399,1002},{-2010,-1131,-10,-2}};
    for(auto bounds:layouts) {
        float pitch=-12,turn=0;
        vr::DragPitch check;
        check.observe(pitch,false,0,0,0);
        const LONG centre=(bounds.top+bounds.bottom)/2;
        for(int frame=0;frame<240;++frame) {
            const int dx=frame%3==0?-3:6;
            const int dy=frame<120?-42:51;
            MSG move{};
            move.hwnd=game;move.message=WM_MOUSEMOVE;move.wParam=frame%2?MK_RBUTTON:MK_LBUTTON;
            move.pt={500,600};
            move.lParam=MAKELPARAM(500+dx,centre-bounds.top+dy);
            auto old=move;
            require(!vr::levelCameraMove(move,game,false,true,bounds) &&
                    !vr::levelCameraMove(move,game,true,false,bounds) &&
                    !vr::levelCameraMove(move,nullptr,true,true,bounds) && move.lParam==old.lParam,
                    "Unfocused, visible or wrong-window motion changed");
            move.wParam=MK_LBUTTON|MK_RBUTTON;
            require(vr::levelCameraMove(move,game,true,true,bounds) &&
                    move.wParam==(MK_LBUTTON|MK_RBUTTON) && LOWORD(move.lParam)==LOWORD(old.lParam) &&
                    bounds.top+short(HIWORD(move.lParam))==centre,"Both-button movement leaked pitch");
            move=old;
            move.wParam=old.wParam|MK_SHIFT;
            require(vr::levelCameraMove(move,game,true,true,bounds) &&
                    move.wParam==(old.wParam|MK_SHIFT) && LOWORD(move.lParam)==LOWORD(old.lParam) &&
                    bounds.top+short(HIWORD(move.lParam))==centre,"Shift moved pitch or lost mouse flags");
            move=old;
            move.message=WM_MOUSEWHEEL;
            require(!vr::levelCameraMove(move,game,true,true,bounds),"Wheel changed");
            move.message=WM_MOUSEMOVE;
            require(vr::levelCameraMove(move,game,true,true,bounds),"Missed recenter move");
            require(LOWORD(move.lParam)==LOWORD(old.lParam) && move.wParam==old.wParam &&
                    move.pt.y==old.pt.y && move.pt.x==old.pt.x,"Changed horizontal motion or physical point");
            pitch+=float(bounds.top+short(HIWORD(move.lParam))-centre)*.15f;
            turn+=float(int(LOWORD(move.lParam))-500)*.15f;
            require(!check.observe(pitch,true,0,1,0),"Ended in mid-drag");
        }
        require(!check.observe(pitch,false,0,0,0) && check.observe(pitch,false,0,0,0) &&
                check.peak==0 && check.moves==240 && turn>100,"Vertical motion leaked or turn lost");
        check.observe(-10,true,4,0,1);
        check.observe(-8,false,0,0,0);
        require(check.observe(-12,false,0,0,0) && check.peak==4 && check.raw==4 && check.missed==1,
                "Missed a transient camera pitch excursion");
    }
    std::puts("PASS: 720 diagonal moves on three layouts, horizontal turn, zero pitch drift, delayed drift detected.");
}
void walk() {
    Run r;
    w.nexus.IsMoving=true;
    r.begin();
    // A moving player looks around, checks the ground and returns. Camera
    // feedback follows the previous frame's counts. Body remains forward.
    for(int i=1;i<=480;++i) {
        const int step=i<=240?i:480-i;
        w.camera=-.15f*w.totalX; w.pitch=-.15f*w.totalY;
        r.frame(1.5f*step,-.3f*std::min(50,step));
        require(headSample.enabled() && w.totalX==-10*step && w.totalY==2*std::min(50,step),
                "Uncoupled walking turn drifted or stopped");
    }
    require(w.walked>19.f && !w.body && w.sent==480,"Walking sweep incomplete");
    const auto ticket=headSample.ticket();
    r.release();
    headSample.publish(ticket,w.ms,0,0,0,0,1);
    require(!headSample.read().valid,"Late pose survived release");
    r.begin(117);
    require(w.sent==480,"Head moved on re-engagement");
    r.frame(118.5f);
    require(w.totalX==-10 && w.sent==481,"Hold did not reset its neutral angle");
    r.input.setEnabled(false);
    require(!headSample.enabled() && !r.input.on(),"Disabling input left it armed");
}
void preconditions() {
    Run r;
    w.held=true;
    r.frame();
    r.input.setEnabled(true);
    r.frame();
    require(!headSample.enabled(),"Existing press started a hold");
    r.release(); w.capture=true; w.held=true; r.frame();
    r.latched("Panel click armed input");
    w.capture=false;
    r.release(); w.hidden=true; r.frame(); w.held=true; r.frame();
    r.latched("Hidden starting cursor armed input");
    r.release(); w.held=true; r.frame();
    for(int i=0;i<95;++i) r.frame(float(i));
    r.latched("Free-look timeout failed");
    require(!w.attempted,"Movement during acquisition");
}
template<class Change> void interrupt(Change change) {
    Run r;
    r.begin();
    r.frame(1.5f);
    require(w.sent==1,"First move missing");
    change();
    r.frame(3);
    r.latched("Interrupted hold stayed active");
    require(w.sent==1,"Movement after interruption");
}
void latchedLook() {
    Run r;
    r.input.levelMouse(true);
    r.begin();
    r.frame(2,4);
    require(w.totalX && !w.totalY,"Left hold introduced pitch");
    r.release();
    w.totalX=w.totalY=w.sent=0;
    r.input.setLatch();
    w.hidden=true;
    for(int i=0;i<30;++i) r.frame(5);
    require(!r.input.tracking() && !w.sent && !w.keep,"Started without real drag");
    auto begin=[&] {
        w.hidden=w.held=false;r.frame();
        w.held=w.hidden=true;
        for(int i=0;i<30;++i) r.frame();
        require(w.keep && !r.input.tracking(),"Did not arm on deliberate drag");
        w.held=false;r.frame();r.frame();
        require(w.keep && !r.input.tracking(),"Polled release raced game messages");
        w.latched=true;r.frame();
    };
    w.hidden=false;r.frame();w.held=w.hidden=true;
    for(int i=0;i<6;++i) r.frame();
    w.held=false;r.frame();
    require(!w.keep && !r.input.tracking(),"Short click latched");
    begin();
    require(r.input.tracking() && !w.sent,"No free look on physical release");
    for(int i=1;i<=120;++i) {
        w.camera=-.15f*w.totalX; w.pitch=-.15f*w.totalY;
        r.frame(std::min(i,50)*.9f,-.3f*std::min(i,40));
    }
    require(r.input.tracking(),r.input.message());
    require(std::abs(w.camera-45)<1 && std::abs(w.pitch+12)<1 && !w.body,"Free camera missed head pose");
    const auto n=w.sent;
    w.held=true; r.frame(47);
    w.held=false;
    for(int i=0;i<24;++i) r.frame();
    require(!r.input.tracking() && w.sent==n,"Steering resumed during mouse use");
    begin();
    require(r.input.tracking(),"Rearming failed");
    const auto beforeFocusLoss=w.sent;
    w.focus=false; r.frame(5);
    require(!r.input.tracking() && !w.latched && w.sent==beforeFocusLoss,"Steering sent movement after focus loss");
}
void interruptions() {
    interrupt([]{w.focus=false;});
    interrupt([]{w.hidden=false;});
    interrupt([]{w.map=51;});
    interrupt([]{w.nexus.IsGameplay=false;});
    interrupt([]{w.ui|=64u;});
    interrupt([]{w.ui|=16u;});
    interrupt([]{w.ui|=1u;});
    interrupt([]{w.ui|=32u;});
    interrupt([]{w.mount=1;});
    interrupt([]{w.type=2;});
    interrupt([]{w.process=99;});
    interrupt([]{w.tick=2;});
    interrupt([]{headSample.invalidate();});
    interrupt([]{w.camera=9.f;w.body=9.f;});
    interrupt([]{w.dropBeforeSend=true;});
    interrupt([]{w.reject=true;});
    Run r;
    r.begin();
    r.frame(3,0,"Stale scene");
    r.latched("Stale scene kept input active");
    r.begin();
    for(int i=0;i<9;++i) r.frame(0,0,nullptr,false);
    r.latched("Stale game tick accepted");
    r.begin();
    for(int i=0;i<7;++i) r.frame(0,0,nullptr,true,false);
    r.latched("Stale headset accepted");
    r.begin();
    for(int i=1;i<=16;++i) r.frame(float(i*4));
    r.latched("Unresponsive camera accepted");
}
void automaticOrbit(bool mask) {
    Run r;
    w.acceptMask=mask;
    w.nexus.IsMoving=true;
    w.mount=3;
    r.input.automaticAim();
    for(int i=0;i<30;++i) r.frame(0,0);
    require(!w.orbitMoves && !w.starts,"Stationary aligned view generated input");
    for(int i=0;i<170;++i) {
        if(r.input.needsPatch()) r.input.patch(i>64);
        if(i<=64) require(!w.starts,"Orbit started over an obscured scene");
        r.frame(40,-10);
    }
    require(!w.held && !w.sent && r.input.tracking() && std::abs(w.camera-40)<1 &&
            std::abs(w.pitch+10)<1 && w.starts==1,"No automatic game camera response");
    const auto before=w.orbitMoves;
    w.held=true;
    r.frame(30,-10);
    require(!w.orbiting && !r.input.tracking() && w.orbitMoves==before,"Mouse takeover failed");
    w.held=false; w.camera=65;
    r.input.heading(25*rad); // 40 deg head yaw plus 25 deg of physical turn.
    for(int i=0;i<110;++i) {
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame(-20,-10);
    }
    require(r.input.tracking() && std::abs(w.camera-5)<1,"Manual turn double-counted headset yaw");
    w.capture=true;r.frame();
    require(!w.orbiting && !r.input.tracking(),"Camera stayed active over menu");
    require(r.input.activity()==vr::ConeOverlap::Activity::Panel,"Menu was scored as active tracking");
    w.capture=false;w.focus=false;
    const auto paused=w.orbitMoves;
    for(int i=0;i<80;++i) r.frame(55);
    require(w.orbitMoves==paused,"Motion crossed into another window");
    require(r.input.activity()==vr::ConeOverlap::Activity::Inactive,"Focus loss was scored as turn lag");
}
void stableLensHandoff() {
    Run r;
    const auto optics=vr::StereoFraming::from(-1.0498f,.861f,-1.045f,.866f);
    const auto aim=optics.aim(2.63f,-3.f,70*rad);
    r.input.automaticAim();r.input.heading(0);r.input.frameStereo(aim);
    auto track=[&](float yaw,float pitch) {
        for(int i=0;i<200;++i) {
            if(r.input.needsPatch()) r.input.patch(true);
            r.frame(yaw,pitch);
        }
        const auto correction=aim.offset(yaw*rad,pitch*rad);
        require(std::abs(w.camera-(yaw+correction.yaw/rad))<1 &&
                std::abs(w.pitch-(pitch+correction.pitch/rad))<1,
                "camera missed the requested lens centre");
        require(!w.orbiting && !r.input.tracking(),"calibrated steady gaze kept the cursor");
        const auto asked=w.starts;
        for(int i=0;i<80;++i) r.frame(yaw,pitch);
        require(w.starts==asked,"lens correction repeatedly grabbed a quiet cursor");
    };
    track(0,0);
    track(45,30);
    w.focus=false;r.frame(-40,-15);
    require(r.input.activity()==vr::ConeOverlap::Activity::Inactive,"focus guard not classified");
    w.focus=true;
    track(-40,-15);
    r.input.frameStereo({});
    for(int i=0;i<140;++i) {
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame();
    }
    require(std::abs(w.camera)<1 && std::abs(w.pitch)<1 && !w.orbiting,
            "exact camera retained the fitted observer correction");
}
void worldFocusAndLobby() {
    Run r;
    r.input.automaticAim();
    r.input.splitSteering(true);
    r.input.heading(0);
    auto frames=[&](int count,float yaw) {
        while(count-->0) {
            if(r.input.needsPatch()) r.input.patch(true);
            r.frame(yaw,0);
        }
    };
    w.map=24;
    w.nexus.IsMoving=true;
    frames(130,40);
    require(r.input.tracking() && std::abs(w.camera-40)<1,"No initial field tracking");
    w.nexus.IsGameplay=false;
    frames(18,-90);
    require(!w.orbiting && !w.allowSplit && !w.arrow,"Camera moved while loading");
    w.nexus.IsGameplay=true;
    w.map=350;
    w.ui=8|16;
    w.nexus.IsMoving=true;
    frames(170,-76);
    require(r.input.tracking() && w.allowSplit && std::abs(w.camera+76)<1,
        "Focused competitive lobby suspended headset and right grip");
    w.right=true;
    const auto start=w.starts;
    for(int k=1;k<=140;++k) {
        w.ui=8|16|(k&1 ? 64:0)|6;
        frames(1,-76.f-k*.69f);
    }
    frames(55,-172);
    require(r.input.tracking() && w.starts==start && std::abs(w.camera+172)<1 &&
            !w.keyPresses && !w.arrow,"Looking behind turned the character or lost the grip");
    w.right=false;
    for(auto flags : {24u|1u,24u|32u,16u,16u|64u}) {
        const auto moves=w.orbitMoves;
        w.ui=flags;frames(22,70);
        require(!w.orbiting && !w.allowSplit && !w.arrow && w.orbitMoves==moves,
                "Map, chat or background window permitted head motion");
        const float target=w.camera<-150.f ? -128.f : -169.f;
        w.ui=24;frames(145,target);
        require(r.input.tracking() && std::abs(w.camera-target)<1 && w.orbitMoves>moves,
                "Focus restoration left steering idle");
    }
    w.process=750;
    frames(10,-100);
    require(!r.input.tracking() && !w.allowSplit,"Foreign process allowed camera steering");
    std::puts("PASS: field to competitive lobby, held strafe to -172 degrees, combat, map, chat, focus, PID.");
}
void walkingTurns() {
    Run r;
    w.nexus.IsMoving=true;
    r.input.automaticAim();
    vr::DeskTurn desk;
    w.camera=170.f;
    auto frame=[&](float yaw) {
        r.input.heading(desk.yaw);
        if(r.input.needsPatch()) r.input.patch(true);
        const auto actual=w.camera*rad;
        r.frame(yaw,-10);
        const auto mode=r.input.holdsHeading()?vr::DeskDrag::FreeLook:vr::DeskDrag::Relative;
        desk.sample(mode,-std::sin(actual),std::cos(actual));
    };
    auto error=[&](float a,float b){return std::abs(std::remainder(a-b,360.f));};
    for(int i=0;i<96;++i) frame(38);
    require(r.input.tracking() && error(w.camera,208)<1.f,"Initial independent head turn failed");
    float expected=170;
    for(int pass=0;pass<8;++pass) {
        const auto moves=w.orbitMoves;
        const auto ticket=headSample.ticket();
        w.held=true;
        const float delta=(pass&1)?-1.5f:2.f;
        for(int i=0;i<165;++i) {
            w.camera+=delta;w.body=w.camera;
            expected+=delta;
            frame(38.f*std::cos(i*.07f));
            require(!w.orbiting && !r.input.tracking() && w.orbitMoves==moves,"Head fought a walking drag");
            require(ticket && ticket==headSample.ticket() && headSample.read().stamp==w.ms-2,"Manual drag discarded fresh pose");
            require(error(desk.yaw/rad,expected)<.05f,"Mouse yaw lost or applied twice");
        }
        w.held=false;
        const float look=(pass&1)?38.f:-32.f;
        for(int i=0;i<100;++i) {
            frame(look);
            if(i==4) require(w.orbitMoves>moves+1,"No steering within five ticks after a walking drag");
            require(error(desk.yaw/rad,expected)<.05f,"Desk snapped when orbit resumed");
        }
        require(r.input.tracking() && error(w.camera,expected+look)<1.f,"Gaze did not resume at new heading");
    }
    require(w.walked>80.f,"Motion simulation did not run");
    std::printf("PASS: 8 sustained moving turns, %.1f simulated metres, no headset commands during 1320 held frames.\n",w.walked);
}
// The headset session reported the interval and net camera and body yaw
// at each trip, not the intermediate frames. Recreate those endpoints
// after capturing the game camera. Stress both directions and yaw wrap.
void mountedTurnReports() {
    struct Report {unsigned interval; float camera, body;};
    constexpr Report seen[]={{187,-11.37f,-13.60f},{125,15.74f,13.60f},{47,9.35f,13.60f}};
    unsigned failed{},cases{};
    for(const auto& e:seen) for(float sign:{1.f,-1.f}) {
        Run r;
        w.nexus.IsMoving=true;
        w.mount=7; w.type=9; w.ui=0x18;
        const float d=std::copysign(1.f,sign*e.camera);
        const float base=d*178.f;
        w.camera=w.body=base;
        r.input.automaticAim();r.input.splitSteering(true);r.input.heading(base*rad);
        const auto frame=[&](float yaw,unsigned elapsed=16) {
            if(r.input.needsPatch())r.input.patch(true);
            w.ms+=elapsed;w.ms-=16;
            r.frame(yaw);
        };
        for(int i=0;i<12;++i)frame(0);
        for(int i=0;i<8 && !w.orbiting;++i)frame(d*40);
        require(w.orbiting && !w.keyPresses,"No free camera before the mounted report");
        frame(d*40); // confirmed capture and first relative command
        const auto began=w.ms;
        // Split a long interval into fresh ticks and supply the measured
        // net movement at the endpoint. The camera lag is simulated.
        while(w.ms+40<began+e.interval) {
            w.camera=base;
            frame(d*40,32);
        }
        w.camera=base+sign*e.camera;
        w.body=base+sign*e.body;
        frame(d*40,unsigned(began+e.interval-w.ms));
        const auto moved=w.orbitMoves,started=w.starts;
        require(!w.orbiting && !w.arrow && !r.input.tracking(),"Possible linked turn did not immediately pause");
        // Changing movement mode cannot carry a queued motion through
        // the pause. Exercise dismount on just one of the mirrored cases.
        if(sign<0)w.mount=0;
        for(int i=0;i<12;++i)frame(d*41);
        require(w.orbitMoves==moved && !w.arrow,"Warning did not leave a quiet period");
        for(int i=0;i<84;++i)frame(d*61);
        const bool resumed=r.input.tracking() && w.orbiting && w.starts==started+1 &&
            std::abs(w.camera-base-d*61)<1.f && w.body==base+sign*e.body && !w.keyPresses;
        std::printf("%s: mount %u ms, camera %+.2f body %+.2f, restarts %u, final yaw error %.2f deg.\n",
            resumed?"PASS":"FAIL",e.interval,sign*e.camera,sign*e.body,w.starts-started,
            std::abs(w.camera-base-d*61));
        failed+=!resumed;++cases;
    }
    require(!failed && cases==6,"A single mounted heading change disabled headset steering");
}
// The other route into the same guard is a real left drag. The player
// must keep the button until release. Never restart inside that gesture.
void mountedLeftHandoff() {
    Run r;
    r.input.automaticAim();r.input.levelMouse(true);r.input.splitSteering(true);r.input.heading(0);
    w.nexus.IsMoving=true;
    auto frame=[&](float yaw) {
        if(r.input.needsPatch())r.input.patch(true);
        r.frame(yaw);
    };
    for(int i=0;i<24;++i)frame(0);
    for(unsigned lap=1;lap<=12;++lap) {
        float sign=(lap&1)?1.f:-1.f;
        w.mount=7;
        w.held=true;
        frame(0);
        w.hidden=true;
        w.leftId=lap;
        const auto moves=w.leftMoves,starts=w.starts;
        for(unsigned i=0;i<6 && moves==w.leftMoves;++i)frame(sign*32);
        require(w.leftMoves==moves+1,"No shared headset change on a new native drag");
        w.body+=sign*13.6f;w.camera+=sign*11.37f;
        frame(sign*32);
        for(unsigned j=0;j<32;++j)frame(sign*48);
        require(w.held && w.hidden && !w.orbiting && w.starts==starts && w.leftMoves==moves+1,
                "A paused left drag continued to steer or reacquired the camera before release");
        w.held=w.hidden=false;
        if(lap%3==0)w.mount=0;
        for(unsigned j=0;j<96;++j)frame(sign*69);
        require(w.orbiting && w.starts==starts+1 && r.input.tracking() &&
                std::abs(w.camera-sign*69)<1 && !w.keyPresses,
                "Single mounted step under a native left drag prevented tracking on release");
        for(unsigned j=0;j<80;++j)frame(0);
        require(w.orbiting && std::abs(w.camera)<1,"Failed to return to the seated heading");
    }
    std::puts("PASS: 12 alternating native left holds with coincident mount steps, four releases on foot.");
}
void separationPolicy() {
    vr::FreeLookCheck fast,slow;
    fast.begin(0);fast.sentYaw(10,0);
    require(fast.coupled(60,10,10*rad) && fast.shortWindow() && !fast.ambiguous,"Quick linked pair");
    vr::FreeLookRecovery walking,riding,gradual;
    require(!walking.pause(60,fast,false) && walking.stopped(),"A cold, linked turn on foot got a mount retry");
    require(riding.pause(60,fast,true) && riding.quiet(259) && !riding.quiet(260),"Mounted quiet interval");
    require(!riding.pause(9000,fast,true) && riding.stopped(),"Time refreshed a retry without new evidence");
    slow.begin(0);slow.sentYaw(1,0);
    for(unsigned i=1;i<=5;++i){
        const unsigned now=i*100;
        const float angle=1.75f*i;
        const bool linked=slow.coupled(now,angle,angle*rad);
        require(linked==(i==5),"Slow linked turn classification");
        if(!linked)slow.sentYaw(now,angle);
    }
    require(!slow.shortWindow() && !gradual.pause(500,slow,true) && gradual.stopped(),
            "Sustained linked motion incorrectly treated as one mount turn");
    std::puts("PASS: no mount allowance for a sustained turn, on foot, or an unverified retry.");
}
void recheckSeparation(bool reallyLinked,bool mounted=false) {
    Run r;
    w.mount=mounted?3:0;
    // Mounted: a nearly identical heading step, which used to stop for good.
    // On foot: the older ambiguous step, over four degrees apart.
    const float first=mounted?13.1f:6.3f;
    w.nexus.IsMoving=true;
    r.input.automaticAim();r.input.splitSteering(true);r.input.heading(0);
    auto frame=[&](float yaw) {
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame(yaw);
    };
    for(int i=0;i<12;++i) frame(0);
    w.right=true;
    for(int i=0;i<20;++i) frame(0);
    require(w.orbiting,"Recheck fixture failed to acquire camera");
    frame(22);
    w.camera=first;w.body=13.7f;frame(22);
    require(!w.orbiting && !w.arrow && !r.input.tracking(),"First coupling warning did not stop input");
    const auto moves=w.orbitMoves,starts=w.starts;
    for(int i=0;i<12;++i) {
        w.rawX=18;
        frame(22);
        require(w.orbitMoves==moves && !w.arrow,"Movement during guarded pause");
    }
    for(int i=0;i<80;++i) {
        if(reallyLinked) w.body=13.7f+w.camera-first;
        frame(45);
    }
    require(!w.keyPresses && w.starts==starts+1,"Recheck retried or replayed turns");
    if(reallyLinked) {
        const unsigned stopped=w.orbitMoves;
        for(int i=0;i<200;++i) frame(75);
        require(!w.orbiting && !r.input.tracking() && w.orbitMoves==stopped,
                "Repeated coupling did not stop steering");
        const auto pose=headSample.read();
        require(pose.valid && pose.stamp==w.ms-2 && !w.allowSplit && !w.arrow,
                "A stopped steering guard took the cursor's live pose with it");
        w.focus=false;frame(82);
        require(!headSample.enabled() && !w.orbiting,"Camera observer retained a background pose");
        w.focus=true;
        for(int i=0;i<8;++i)frame(83);
        require(headSample.read().valid && headSample.read().epoch!=pose.epoch && !w.allowSplit &&
                !w.arrow && !r.input.tracking() && w.orbitMoves==stopped,
                "Focus recovery either lost the pointer or restarted a linked turn");
        w.nexus.IsGameplay=false;frame(84);
        require(!headSample.enabled(),"Loading kept the last world's pose");
        w.map=42;w.nexus.IsGameplay=true;
        for(int i=0;i<8;++i)frame(86);
        require(headSample.read().valid && !w.allowSplit && w.orbitMoves==stopped,
                "World transition confused pointer tracking with steering permission");
        w.right=false;w.held=true;w.hidden=true;
        for(int i=0;i<15;++i) {w.camera+=2;w.body+=2;frame(75);}
        w.held=w.hidden=false;
        for(int i=0;i<40;++i) frame(75);
        require(w.orbitMoves==stopped,"Native coupled movement released the stop");
        w.held=w.hidden=true;
        for(int i=0;i<16;++i) {w.camera+=2;frame(75);}
        require(w.orbitMoves==stopped,"Motion during an intentional physical drag");
        w.held=w.hidden=false;
        for(int i=0;i<100;++i) frame(75);
        require(w.orbiting && std::abs(w.camera-75)<1,"Physical evidence did not release the stop");
    } else {
        require(w.orbiting && r.input.tracking() && std::abs(w.camera-45)<1 && w.body==13.7f,
                "Single independent character turn permanently disabled steering");
        // Later free motion earned another single recheck. Duplicate
        // movement inside a recovery must never earn one.
        frame(65);w.camera+=9;w.body+=9;frame(65);
        require(!w.orbiting,"Second independent warning missed");
        for(int i=0;i<80;++i) frame(75);
        require(r.input.tracking() && std::abs(w.camera-75)<1 && w.starts==starts+2,
                "Proven free look did not restore recovery");
    }
    std::printf("PASS: guarded camera recheck, mounted %d, real coupling %d. No replayed steering.\n",int(mounted),int(reallyLinked));
}
// Reconstruct the class of failure seen on arrival in Lion's Arch. The
// recording contains totals, not a per-tick path. During a continuous drag
// the moving avatar kept up after the last turn key had already ended.
void movingDrag() {
    for(int sign:{-1,1}) {
        Run r;
        w.nexus.IsMoving=true;
        r.input.automaticAim();r.input.splitSteering(true,130.f);
        float desk=sign*167.f;
        w.camera=w.body=desk;
        auto frame=[&](float yaw) {
            r.input.heading(std::remainder(desk,360.f)*rad);
            if(r.input.needsPatch())r.input.patch(true);
            r.frame(yaw);
            desk+=r.input.takeDeskMotion()/rad;
        };
        for(int i=0;i<16;++i)frame(0);
        w.right=true;
        for(int i=0;i<16;++i)frame(0);
        require(w.orbiting && !w.arrow,"Moving drag did not acquire camera");
        const unsigned starts=w.starts;
        const auto ticket=headSample.ticket();
        const float origin=desk;
        constexpr int strokes[]={14,10,10,10,10,10,10,10,10,9,7,7,7,7,7};
        for(unsigned i=0;i<15;++i) {
            w.ms+=7;
            w.rawX=-sign*strokes[i];
            w.body=desk+sign*(i==0?-1.55f:.65f);
            w.camera=desk+sign*2.6f*i/15.f;
            frame(sign*2.6f*(i+1)/15.f);
            if(!w.orbiting)std::printf("Lost grip at %u, body %+.1f, desk %+.1f, camera %+.1f. %s\n",
                i,w.body-origin,desk-origin,w.camera-origin,r.input.message());
            require(w.orbiting,"Following a deliberate right drag tripped the steering guard");
        }
        require(std::abs(desk-origin-sign*39.468f)<.02f,"Right drag lost physical travel");
        require(w.orbiting && w.starts==starts && w.allowSplit && ticket && headSample.ticket()==ticket,
                "Following a right drag falsely stopped independent head steering");
        w.right=false;
        const float end=w.body;
        for(int i=0;i<164;++i)frame(sign*169.f);
        require(r.input.tracking() && std::abs(std::remainder(w.camera-desk-sign*169.f,360.f))<1.f &&
                w.body==end && !w.arrow,"Rear view did not return after moving right drag");
    }
    std::puts("PASS: moving right drag across north then a rear look in both directions.");
}
void skyRecovery() {
    for(float angle:{-71.64f,33.29f,72.f}) {
        Run r;
        w.nexus.IsMoving=true;
        w.pitch=angle;w.camera=74.595f;w.body=139.065f;
        w.shift=true;
        r.input.automaticAim();r.input.splitSteering(true);r.input.heading(w.body*rad);
        auto frame=[&]{
            if(r.input.needsPatch()) r.input.patch(true);
            r.frame(0,-6);
        };
        for(int i=0;i<30;++i) frame();
        require(!w.orbitMoves && w.allowSplit,"Shift either made a click or prevented a later right hold");
        w.right=true;
        for(int i=0;i<150;++i) frame();
        require(w.orbiting && r.input.tracking() && !w.keyPresses && std::abs(w.camera-w.body)<1 &&
                std::abs(w.pitch+6)<1 && w.body==139.065f,"Camera stayed aimed above or below the VR view");
        std::printf("PASS: Shift then right. Camera pitch %.2f -> %.2f, yaw %.2f, no character movement.\n",
            angle,w.pitch,w.camera);
    }
}
void straightStrafe(float blend) {
    Run r;
    r.input.automaticAim();
    r.input.splitSteering(true);
    vr::GripTrace measured;
    for(int i=0;i<100;++i) {
        const float start=-.92f,offset=float(i)*.05f;
        measured.put(std::cos(start)*offset,std::sin(start)*offset,start,.2f,start+.19f,start,false);
    }
    require(measured.count==100 && std::abs(measured.lateral-4.95f)<.0001f &&
        measured.maxForward<.0001f && measured.peakError<.0101f,"Grip measurement axes");
    measured.view(.4f,.92f,63);
    measured.view(.25f,1.f,47);
    measured.view(.9f,-1.f,150);
    measured.put(0,0,-179*rad,0,0,179*rad,false);
    measured.put(0,0,1.f,0,0,1.f,false);
    require(measured.measured==2 && measured.below95==1 && measured.oldest==63 &&
        measured.leastCentre==.92f && measured.peakScene==.4f &&
        std::abs(measured.bodyError-2*rad)<.0001f && measured.lastBodyError==0,"Grip coverage or wrapped body alignment");
    vr::DeskTurn desk;
    vr::GripTrace sweep;
    sweep.put(1,2,0,170*rad,170*rad,0,false);
    sweep.put(2.5f,2,0,179*rad,178*rad,0,false);
    sweep.put(4,2,0,-155*rad,-156*rad,0,false);
    sweep.put(2.5f,2,0,179*rad,178*rad,0,false);
    sweep.put(1,2,0,170*rad,170*rad,0,false);
    require(std::abs(sweep.headChange/rad-35)<.001f && std::abs(sweep.cameraChange/rad-34)<.001f &&
        sweep.maxLateral==3 && !sweep.maxForward && !sweep.bodySpan,"A return through north hid an excursion");
    w.camera=w.body=174.f;
    w.nexus.IsMoving=true;w.response=blend;w.gain=.2394f;
    float left{},ahead{},peak{},sum{};unsigned samples{};
    auto frame=[&](float yaw,float pitch,int mouse=0,const char* blocked=nullptr) {
        w.camera+=w.response*w.pending;
        w.pending*=1-w.response;
        w.body+=w.arrow*2.4f;
        w.rawX+=mouse;
        r.input.heading(desk.yaw);
        if(r.input.needsPatch()) r.input.patch(true);
        const auto actual=w.camera*rad;
        r.frame(yaw,pitch,blocked);
        desk.steer(r.input.takeDeskMotion());
        desk.sample(r.input.holdsHeading()?vr::DeskDrag::FreeLook:vr::DeskDrag::Relative,
                    -std::sin(actual),std::cos(actual));
        return std::abs(std::remainder(w.camera-w.body-yaw,360.f));
    };
    for(int i=0;i<30;++i) frame(0,0);
    w.right=true;
    for(int i=0;i<24;++i) frame(0,0);
    require(w.orbiting && !w.arrow,"Stationary right hold must own free look");
    const auto starts=w.starts;
    for(int i=0;i<720;++i) {
        const auto yaw=95.f*std::sin(i*6.28318530718f/240.f);
        float error=frame(yaw,18.f*std::sin(i*6.28318530718f/180.f));
        const float offset=(w.body-174.f)*rad;
        left+=.04f*std::cos(offset);ahead+=.04f*std::sin(offset);
        require(w.orbiting && !w.keyPresses && w.starts==starts,"Free look dropped or commanded a body turn");
        require(std::abs(std::remainder(desk.yaw/rad-174.f,360.f))<.01f,"Head yaw leaked into desk");
        peak=std::max(peak,error);sum+=error;++samples;
    }
    require(left>28.7f && std::abs(ahead)<.0001f && peak<14.f && sum/samples<5.f,"Straight strafe tracking failed");
    std::printf("PASS: %.2f m straight strafe, %.4f m forward drift. 3 x +/-95 deg shoulder sweeps, response %.3f, mean error %.2f, peak %.2f deg, %u commands.\n",
        left,ahead,blend,sum/samples,peak,w.orbitMoves);
    for(int i=0;i<52;++i) frame(0,0);
    const auto before=w.body;
    for(int i=0;i<95;++i) frame(40.f*std::sin(i*.023f),-6,i<42?-9:0);
    const float positive=w.body;
    require(positive-before>40 && positive-before<122 && !w.arrow,"No measured turn under free look or key stuck");
    for(int i=0;i<125;++i) frame(42,-10,i<40?9:0);
    require(positive-w.body>40 && !w.arrow,"Opposite mouse direction failed");
    require(std::abs(std::remainder(desk.yaw/rad-w.body,360.f))<5.f,"Mouse steering and desk disagree");
    require(std::abs(std::remainder(w.camera-desk.yaw/rad-42,360.f))<1.2f && std::abs(w.pitch+10)<1.f,"Combined turn did not settle");
    frame(42,-10,-40);
    require(w.arrow==1,"Fresh drag failed");
    w.right=false;
    for(int i=0;i<60;++i)frame(42,-10);
    require(!w.arrow && w.orbiting && std::abs(std::remainder(desk.yaw/rad-w.body,360.f))<5.f,
            "Physical release retained key, abandoned the turn or dropped free look");
    w.right=true;frame(42,-10,30);require(w.arrow==-1,"Quick regrip failed");
    frame(42,-10,0,"Map open.");
    require(!w.arrow && !w.allowSplit && !w.orbiting,"Map kept turn or camera");
    const int beforeResume=w.keyPresses;
    for(int i=0;i<90;++i) frame(-30,12);
    require(w.orbiting && w.allowSplit && w.keyPresses<=beforeResume+2 &&
        std::abs(std::remainder(w.camera-desk.yaw/rad+30,360.f))<1.5f,"Grip lost through temporary interruption");
    for(int i=0;i<3;++i) {
        headSample.invalidate();
        r.input.tick(&r.api,nullptr,{.9f,.7f});
        require(!w.allowSplit && !w.arrow && !w.orbiting,"Stale headset kept turn permissions");
        for(int k=0;k<90;++k) frame(i==1?-25.f:30.f,-10);
        require(w.orbiting && w.allowSplit && !w.arrow &&
             std::abs(std::remainder(w.camera-desk.yaw/rad-(i==1?-25.f:30.f),360.f))<1.5f,
             "No fresh gaze after tracking interruption during hold");
    }
    std::printf("PASS: independent physical turns %.1f and %.1f deg, %d key presses, release, regrip and map.\n",
                positive-before,w.body-positive,w.keyPresses);
}
void gripAfterFailure() {
    Run r;
    r.input.automaticAim();r.input.heading(0);r.input.splitSteering(true);
    w.nexus.IsMoving=true;w.droppedStarts=4;
    for(int i=0;i<200 && w.starts<4;++i) {
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame(30);
    }
    require(w.starts==4,"Missing the fourth failed attempt");
    for(int i=0;i<14;++i) r.frame(30);
    w.right=true;
    for(int i=0;i<6;++i) {
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame(30);
    }
    require(w.orbiting && w.orbitMoves>5 && !w.keyPresses,"Right grip inherited an old retry delay");
    std::puts("PASS: right grip reacquired free look after four previous capture failures.");
}
void clickThrough() {
    Run r; r.input.automaticAim(); r.input.heading(0);
    auto frame=[&](float yaw) {
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame(yaw);
    };
    for(int i=0;i<14;++i) frame(35);
    require(r.input.tracking(),"Did not enter tracking before press");
    const auto before=w.orbitMoves;
    w.held=w.pointing=true;
    for(int i=0;i<5;++i) {
        w.camera+=.9f;
        frame(57);
        require(w.orbitMoves==before && r.input.holdsHeading() && !w.orbiting,
                "Pointing added residual head motion to the desk");
    }
    w.held=w.pointing=false;
    for(int i=0;i<5;++i) {
        frame(57);
        require(r.input.holdsHeading(),"Desktop heading moved upon a target click");
    }
    require(w.orbitMoves>before+1,"Failed to resume from a held gaze after click");
    w.held=true;w.focus=false;
    frame(70);
    require(!headSample.enabled() && !w.orbiting,"Held input kept the pose feed after lost focus");
    std::puts("PASS: point vs drag, stale head travel ignored on click and live pose during mouse handoff.");
}
void castSteering() {
    for(bool right:{false,true}) for(int pause:{0,1,3}) {
        Run r;
        r.input.automaticAim();
        r.input.splitSteering(true);
        r.input.heading(0);
        w.right=right;w.nexus.IsMoving=true;
        auto frame=[&](float yaw) {
            if(r.input.needsPatch())r.input.patch(true);
            r.frame(yaw);
        };
        for(int i=0;i<18;++i)frame(39);
        require(w.orbiting && r.input.tracking(),"No camera before instant cast");
        w.orbiting=w.hidden=false; // input queue closes the private camera
        ++w.actions;
        const auto before=w.orbitMoves;
        w.aiming=true;
        if(right)w.rawX=12;
        for(int i=0;i<pause;++i) {
            frame(48);
            require(!w.orbiting && headSample.enabled() && r.input.holdsHeading() &&
                    w.orbitMoves==before && w.arrow==0 && (!right || w.allowSplit),
                    "Casting lost the desk, revoked the grip or moved the camera");
            require(!right || w.rawX==12,"Mouse delta spent during instant cast");
        }
        w.aiming=false;
        for(int i=0;i<3;++i)frame(52);
        require(w.orbitMoves>=before+2 && w.orbiting && r.input.holdsHeading(),
                "Instant cast triggered lost-focus camera backoff");
        if(right)require(!w.rawX && w.keyPresses,"Held right lost first steering motion after cast");
    }
    std::puts("PASS: input release during movement, including right grip, missed render tick and first steering count.");
}
// Drive both steering passes in the same presentation like Addon. A failed
// readback costs 55 ms, even if the client could not take a press at all.
void castProbe() {
    for(bool right:{false,true}) for(int timing:{0,1,2}) {
        Run r;
        r.input.automaticAim();r.input.splitSteering(true);r.input.heading(0);
        w.right=right;w.nexus.IsMoving=true;
        auto probe=[&](bool clear) {
            if(!r.input.needsPatch())return false;
            if(r.input.patch(clear))r.input.tick(&r.api,nullptr,{.9f,.7f});
            return true;
        };
        for(int i=0;i<18;++i) {r.frame(39);probe(true);}
        require(w.orbiting && r.input.tracking(),"No camera before the protected pick");
        const auto starts=w.starts;
        w.orbiting=w.hidden=false;
        ++w.actions;w.aiming=true;
        if(right)w.rawX=12;
        for(int i=0;i<3;++i) {
            r.frame(56);
            require(!probe(false),"A protected target asked for a camera readback");
            require(w.starts==starts && !w.arrow && (!right || w.rawX==12),
                    "A protected target lost its click or steering counts");
        }
        w.aiming=false;
        // The target can expire between the first pass and the probe.
        if(timing!=1)r.frame(56);
        if(timing==2) {
            // A second target can also arrive during the readback.
            require(r.input.needsPatch(),"No probe after targeting ended");
            w.aiming=true;
            require(!r.input.patch(false),"A second target admitted a camera press");
            w.aiming=false;
            r.frame(56);
        }
        require(probe(true) && w.orbiting && w.starts==starts+1 && !w.rawX,
                "A protected pick delayed the first clear, eligible frame");
    }
    std::puts("PASS: no camera readback during a pick, same-frame expiry and no spurious retry delay.");
}
// A right click opened a menu. Looking around must not press on the world
// outside it, while a real right drag still takes the camera at once.
void menuPause() {
    const auto hud=[](uint64_t at,uint64_t id,bool list) {
        auto f=std::make_shared<vr::HudFrame>();
        f->width=1280;f->height=720;f->generation=3;f->sequence=id;f->time=at;
        f->coverage.resize(320*180);
        if(list)for(int y=90;y<130;++y)for(int x=80;x<110;++x)f->coverage[size_t(y)*320+x]=0x50;
        return f;
    };
    for(int kind=0;kind<4;++kind) {
        Run r;
        r.input.automaticAim();r.input.splitSteering(true);r.input.heading(0);
        auto frame=[&](float yaw) {
            if(r.input.needsPatch())r.input.patch(true);
            r.frame(yaw);
        };
        for(int i=0;i<24;++i)frame(0);
        require(!w.starts,"Camera moved without a head turn");
        uint64_t id=1;
        const auto clicked=w.ms;
        menu.arm(hud(w.ms-60,id++,false),.26f,.5f,w.ms);
        // Kind 0 opens a menu and picks from it. 1 has nothing to open.
        // 2 steers with the right button. 3 leaves the menu alone.
        const auto until=clicked+(kind==0?6000:kind==2?1200:0);
        while(w.ms<until) {
            if(w.ms>=clicked+200)menu.update(hud(w.ms-60,id++,true),w.ms);
            frame(18);
            require(!w.starts && headSample.enabled() && r.input.holdsHeading(),
                    "Head camera pressed outside an open menu");
        }
        if(kind==0) {
            require(!std::strcmp(r.input.message(),"Game menu open."),"No reason shown for the pause");
            menu.press(w.ms);
            for(int i=0;i<40 && !w.starts;++i)frame(18);
            require(w.starts==1 && w.ms<until+420,"No camera after the menu was used");
        } else if(kind==1) {
            for(int i=0;i<60 && !w.starts;++i) {
                menu.update(hud(w.ms-60,id++,false),w.ms);
                frame(18);
            }
            require(w.starts==1 && w.ms>=clicked+vr::PopupGuard::opening && w.ms<clicked+700,
                    "A click without a menu kept the head camera");
        } else if(kind==2) {
            w.right=true;
            for(int i=0;i<6 && !w.starts;++i)frame(18);
            require(w.starts==1,"A right drag had to wait for a menu");
        } else {
            for(int i=0;i<1200 && !w.starts;++i) {
                if(w.ms>=clicked+200)menu.update(hud(w.ms-60,id++,true),w.ms);
                frame(18);
            }
            require(w.starts==1 && w.ms>=clicked+15000 && w.ms<clicked+15400,"The pause has no end");
        }
    }
    std::puts("PASS: open menu holds the head camera, no menu releases it, steering and a press win, 15 s limit.");
}
// What the guard reads from the interface, without a game or a clock.
void menuEvidence() {
    using vr::PopupChange;
    const auto frame=[](uint64_t at,uint64_t id) {
        auto f=std::make_shared<vr::HudFrame>();
        f->width=1280;f->height=720;f->generation=3;f->sequence=id;f->time=at;
        f->coverage.resize(320*180);
        return f;
    };
    const auto fill=[](vr::HudFrame& f,int l,int t,int r,int b,uint8_t c) {
        for(int y=t;y<b;++y)for(int x=l;x<r;++x)f.coverage[size_t(y)*320+x]=c;
    };
    const float u=.25f,v=.5f;
    auto chat=frame(1000,1);
    fill(*chat,60,80,120,110,9);
    auto lit=frame(1300,2);*lit=*chat;lit->sequence=2;lit->time=1300;
    fill(*lit,70,89,95,93,0x50); // a highlighted name
    auto open=frame(1330,3);*open=*chat;open->sequence=3;open->time=1330;
    fill(*open,82,90,112,130,0x50);
    require(PopupChange::compare(*chat,*lit,u,v).added<PopupChange::menu &&
            PopupChange::compare(*chat,*open,u,v).added==960 &&
            !PopupChange::compare(*chat,*open,.9f,.1f).added,"Menu area");
    require(PopupChange::nearInterface(*chat,121.5f/320,.5f) && !PopupChange::nearInterface(*chat,.6f,.5f),"Near the chat");
    vr::PopupGuard g;
    require(!g.blocks(1),"Guard without a click");
    g.arm(chat,u,v,1100);g.update(lit,1360);
    require(g.blocks(1500) && !g.blocks(1100+g.opening+1),"Highlight counted as a menu");
    g.arm(chat,u,v,1100);g.update(open,1400);
    require(g.blocks(9000) && g.opened==1,"Menu missed");
    auto gone=frame(9100,9);*gone=*chat;gone->sequence=9;gone->time=9100;
    g.update(gone,9150);
    require(!g.blocks(9151) && g.closed==1,"Closed menu still counted");
    // A menu inside a bag window covers nothing new. Without any picture
    // of the interface there is no evidence at all. Both wait 4 s.
    auto bag=frame(1000,1);fill(*bag,40,60,130,140,0x50);
    auto later=frame(1500,4);*later=*bag;later->sequence=4;later->time=1500;
    g.arm(bag,u,v,1100);g.update(later,1560);
    require(g.blocks(4900) && !g.blocks(5200),"Menu over a window");
    g.arm(nullptr,u,v,1100);
    require(g.blocks(4900) && !g.blocks(5200),"No interface picture");
    g.arm(chat,u,v,1100);g.update(open,1400);g.press(2000);
    require(g.blocks(2200) && !g.blocks(2251),"Press on the menu");
    g.arm(chat,u,v,1100);g.update(open,1400);
    auto travelled=frame(1500,5);travelled->generation=4;
    g.update(travelled,1510);
    require(!g.blocks(1520),"Guard survived a map change");
    g.arm(chat,u,v,1100);g.clear();
    require(!g.blocks(1101),"Guard survived Escape");
    // Over an opaque inventory, a shortcut and its disappearance do not
    // change a single coverage cell. Positive row evidence is independent
    // of the aggregate coverage, and expires if the HUD stops arriving.
    const auto rows=[&](unsigned seq,uint64_t when,bool active, unsigned left=320) {
        auto item=frame(when,seq);item->coverage=bag->coverage;
        if(active)require(item->relief.add(left,360,left+196,467,.03f,true,true),"Shortcut shape");
        // A second card can stay visible over the same inventory.
        require(item->relief.popup(320,228,596,338),"Companion tip");
        return item;
    };
    const auto openCount=g.opened.load(),closedCount=g.closed.load();
    g.arm(bag,u,v,1100);
    for(unsigned k=0;k<208;++k){
        const auto tick=1200+100*k;
        g.update(rows(k+2,tick,k!=50),tick+30);
        require(g.blocks(tick+55),"Head drag dismissed a visible shortcut or a single missing sample");
    }
    require(g.opened==openCount+1,"Lost or repeatedly opened the same list");
    g.update(rows(210,22000,false),22025);
    g.update(rows(211,22100,false),22120);
    require(!g.blocks(22140) && g.closed==closedCount+1,"Tooltip kept a dismissed list alive");
    g.arm(bag,u,v,1100);g.update(rows(2,1220,true),1270);
    require(!g.blocks(1900),"Old panel froze the camera without newer pictures");
    g.arm(bag,u,v,1100);g.update(rows(2,1220,true),1230);
    g.press(1240);g.update(rows(3,1350,true),1380);
    require(!g.blocks(1500),"Native evidence defeated a physical press");
    for(unsigned left:{320u,850u}){
        g.arm(bag,u,v,1100);
        for(unsigned k=0;k<44;++k){
            const auto tick=1200+100*k;
            g.update(rows(k+2,tick,left!=320,left),tick+20);
        }
        require(!g.blocks(5600),"Unrelated tooltip or distant list latched steering");
    }
    g.arm(bag,u,v,1100);g.update(rows(2,1220,true),1230);
    g.update(travelled,1510);
    require(!g.blocks(1520),"Shortcut ownership crossed a generation");
    // Start VR with the native list already painted. The hand can be
    // outside the game or without terrain depth for the whole test.
    vr::PopupGuard start;
    for(unsigned k=0;k<60;++k){
        const auto t=38000+100*k;
        start.observe(rows(k+1,t,true),t+5);
        require(start.blocks(t+20),"A list present on entry lost protection during head movement");
    }
    start.press(43930);
    start.observe(rows(62,44000,true),44010);
    require(!start.blocks(44190),"Incoming menus won against the player's press");
    start.observe(rows(63,44260,true),44265);
    require(!start.blocks(44300),"Old menu adopted twice in one generation");
    auto fresh=rows(1,44400,true);fresh->generation+=1;
    start.observe(fresh,44420);
    require(start.blocks(44440) && !start.blocks(44880),"Map entry or stale menu");
    vr::PopupGuard empty;
    empty.observe(rows(1,45200,false),45230);
    require(!empty.blocks(45231),"Entry hold delayed an ordinary turn");
    empty.observe(rows(1,45200,false),45240);
    empty.observe(rows(2,45300,true),45330);
    require(empty.blocks(45340),"A repeated first picture consumed the entry window");
    empty.clear();empty.observe(rows(3,45400,true),45410);
    require(!empty.blocks(45411),"Escape did not return the camera");
    empty.leave();empty.observe(rows(9,45500,true),45510);
    require(empty.blocks(45520),"Same-map focus return missed a still-open menu");
    empty.leave();
    empty.observe(rows(10,45600,false),45640);
    empty.observe(rows(11,45700,false),45740);
    empty.observe(rows(12,45800,true),45840);
    require(!empty.blocks(45850),"An unrelated panel captured the camera mid-session");
    empty.arm(nullptr,u,v,47000);
    empty.observe(rows(3,47100,true),47130);
    empty.observe(rows(4,47400,true),47420);
    require(empty.opened==3 && empty.blocks(47520) && !empty.blocks(47860),
            "A tap preceding the first hand sample lost the visible list or ignored expiry");
    // HudExtract::reset() resets its own counter. A late high sequence
    // after this restart must never displace the fresh low numbers.
    vr::PopupGuard reset;
    auto item=rows(812,48000,true);item->capturedSeconds=10.0;
    reset.observe(item,48020);
    auto second=rows(1,48350,true);second->capturedSeconds=10.35;
    reset.observe(second,48370);
    require(reset.blocks(48500),"A same-world reader reset dropped an active list");
    auto old=rows(814,48600,true);old->capturedSeconds=9.99;
    reset.observe(old,48620);
    require(!reset.blocks(48850),"A backwards picture extended a list");
    std::puts("PASS: immediate clear view, resumed focus, missed first picture, duplicate and restarted reader.");
    std::puts("PASS: pre-existing menu, no pointer samples, click priority, one adoption and fresh map.");
    std::puts("PASS: painted shortcut, dropped evidence, stale HUD, physical press, tooltip, far list and travel.");
    std::puts("PASS: menu coverage, highlight, bag window, press, map change and Escape.");
}
// A skill key took the camera press while the head turns. The game shows its
// cursor a frame or more later. The next press must follow on the first
// frame it can, without a pause for a start that could not have worked.
void restartAfterKey() {
    unsigned worst=0,late=0;
    for(int hiddenFrames:{1,2,4,7,10,16,20,30,45}) {
        Run r;
        r.input.automaticAim();
        r.input.splitSteering(true);
        r.input.heading(0);
        w.nexus.IsMoving=true;
        auto frame=[&](float yaw) {
            if(r.input.needsPatch())r.input.patch(true);
            r.frame(yaw);
        };
        for(int i=0;i<18;++i)frame(39);
        require(w.orbiting && r.input.tracking(),"No capture before the key");
        w.orbiting=false;w.hidden=true; // the press is gone, the cursor is not back yet
        ++w.actions;w.aiming=true;frame(42);w.aiming=false;
        const auto starts=w.starts;
        for(int i=1;i<hiddenFrames;++i)frame(42.f+3.f*i);
        require(w.starts==starts && !w.orbiting,"Pressed for the camera under a hidden cursor");
        w.hidden=false;
        unsigned frames=0;
        while(!w.orbiting && frames<40) {frame(60);++frames;}
        (hiddenFrames<=7?worst:late)=std::max(hiddenFrames<=7?worst:late,frames);
        std::printf("%d:%u ",hiddenFrames,frames);
    }
    std::printf("\nCamera press after a skill key: at most %u frames after the game's cursor is back, %u when it was hidden for 160 to 720 ms.\n",worst,late);
    require(worst<=1,"The camera waited after the game's cursor was back");
    // A cursor that stays away longer was a failed press each time before:
    // the third one paused for 360 ms, so the press came up to 22 frames late.
    require(late<=4,"A long hidden cursor still costs a long pause");
}
// A skill key tapped while the head turns: down, and 64 to 400 ms later up.
// Each edge takes the camera's press away and shows the game its cursor for
// a frame. How often is the game window pressed for one tap, how long did a
// press live that the key's release took away, and when is the camera back.
void tappedKey(bool wait) {
    unsigned pressesShort=0,taken=0,longestTaken=0,backLong=0,worstBack=0,mostChecks=0;
    for(int tap:{64,96,128,160,208,400}) {
        unsigned checks=0;
        Run r;
        r.input.automaticAim();
        r.input.splitSteering(true);
        r.input.heading(0);
        w.nexus.IsMoving=true;
        float yaw=39;
        // Every answered question is a readback of the game's picture on
        // its render thread.
        auto frame=[&] {
            if(r.input.needsPatch()) {++checks;r.input.patch(true);}
            r.frame(yaw+=1.f);
        };
        for(int i=0;i<18;++i) {if(r.input.needsPatch())r.input.patch(true);r.frame(39);}
        require(w.orbiting && r.input.tracking(),"No capture before the tap");
        checks=0;
        const auto starts=w.starts;
        const auto down=w.ms;
        // An edge: our press is gone, the cursor is back a frame later, and
        // the pointer has the game for 40 ms.
        auto edge=[&] {
            w.orbiting=false;w.hidden=true;
            ++w.actions;w.aiming=true;frame();w.hidden=false;frame();w.aiming=false;
        };
        if(wait)w.keyUntil=down+250;
        edge();
        uint64_t pressed=0;
        unsigned held=0;
        while(w.ms<down+tap) {
            frame();
            if(w.orbiting && !pressed)pressed=w.ms;
        }
        w.keyUntil=0;
        if(pressed && tap<=208) {held=unsigned(w.ms-pressed);++taken;longestTaken=std::max(longestTaken,held);}
        edge();
        unsigned frames=0;
        while(!w.orbiting && frames<40) {frame();++frames;}
        require(w.orbiting,"The camera did not come back after the tap");
        const unsigned back=unsigned(w.ms-down);
        std::printf("%d ms: %u press%s, %u looks at the picture, back after %u ms%s.  ",tap,w.starts-starts,w.starts-starts>1?"es":"",checks,back,
                    pressed?" (one taken away by the release)":"");
        mostChecks=std::max(mostChecks,checks);
        if(tap<=208) {pressesShort+=w.starts-starts;worstBack=std::max(worstBack,back-tap);}
        else backLong=pressed?unsigned(pressed-down):0;
    }
    std::printf("\nTapped skill key, %s: %u presses for five taps of 64 to 208 ms, %u of them taken away by the key's release after at most %u ms, camera back at most %u ms after the release. Key held 400 ms: camera pressed %u ms after the key went down.\n",
                wait?"waiting for the key to come up":"as before",pressesShort,taken,longestTaken,worstBack,backLong);
    if(wait) {
        require(pressesShort==5 && !taken,"A tap still cost a press that its own release took away");
        require(backLong>=250 && backLong<=250+48,"A held key must get its camera a quarter second after it went down");
        require(worstBack<=96,"The camera came back late after the key's release");
        require(mostChecks<=5,"Waiting for the key asked the game's picture for a place to press again and again");
    }
}
// Ctrl held for two seconds in the middle of a head turn (it shows names in
// the game). As before, the head camera lets go at once and the game camera
// stands until the key is up. With the hold kept, the drag the game already
// has goes on, also through a rest of the head. Nothing presses under the
// key either way.
void ctrlHold(bool keep) {
    Run r;
    r.input.automaticAim();
    r.input.splitSteering(true);
    r.input.heading(0);
    float yaw=39;
    auto frame=[&](float step) {
        if(r.input.needsPatch())r.input.patch(true);
        r.frame(yaw+=step);
    };
    for(int i=0;i<18;++i)frame(0);
    require(w.orbiting && r.input.tracking(),"No capture before Ctrl");
    for(int i=0;i<30;++i)frame(.25f);
    const float before=std::abs(yaw-w.camera);
    w.keepCtrl=keep;w.ctrl=true;
    const auto starts=w.starts;
    float worst=0;
    unsigned held=0;
    for(int i=0;i<125;++i) {frame(.25f);worst=std::max(worst,std::abs(yaw-w.camera));held+=w.orbiting;}
    require(w.starts==starts,"A camera press under Ctrl");
    // The head rests for 0.6 s, still under Ctrl, then turns on.
    for(int i=0;i<38;++i)frame(0);
    const bool rested=w.orbiting;
    for(int i=0;i<30;++i)frame(.25f);
    const float after=std::abs(yaw-w.camera);
    require(w.starts==starts,"A camera press under Ctrl after the head rested");
    // A skill key takes the press away under Ctrl: no new one until it is up.
    w.orbiting=false;w.hidden=false;
    ++w.actions;w.aiming=true;frame(.25f);w.aiming=false;
    for(int i=0;i<30;++i)frame(.25f);
    require(w.starts==starts && !w.orbiting,"A camera press under Ctrl after a skill key");
    w.ctrl=false;
    unsigned frames=0;
    while(!w.orbiting && frames<80) {frame(.25f);++frames;}
    require(w.orbiting,"The camera did not come back after Ctrl");
    char report[700];
    r.input.report(report,sizeof report);
    std::printf("Ctrl held 2 s in a head turn of 15 deg/s, %s: the game camera was held on %u of 125 frames, at most %.1f deg behind the head (%.1f before the key), %s through a rest of 0.6 s, %.1f deg behind after it. Camera pressed again %u frames after the key came up.\n",
                keep?"hold kept":"as before",held,worst,before,rested?"held":"let go",after,frames);
    if(keep) {
        require(held==125 && rested,"The hold did not last under Ctrl");
        require(worst<before+1 && after<before+1,"The game camera fell behind the head under Ctrl");
        require(std::strstr(report,"holds kept under Ctrl 1."),"The kept hold was not counted once");
    } else {
        require(!held && !rested && worst>25,"Ctrl no longer rests the head camera");
        require(std::strstr(report,"holds kept under Ctrl 0."),"A hold was counted as kept");
    }
}
// The game's camera is still running on when it takes our button (the drive
// leaves those ticks out). Those degrees are not an answer to our counts and
// must not end up in the sensitivity the hold teaches for the next one.
void strayCalibration(int from,float blend) {
    Run r;r.input.automaticAim();r.input.heading(0);
    w.response=blend;w.gain=.2394f;
    const float tail[]{5.5f,3.2f,1.2f,.4f};
    int since=-1;
    auto tick=[&](float yaw) {
        const float delta=w.pending*w.response;
        w.camera+=delta;w.pending-=delta;
        if(w.orbiting && since<0) since=0;
        if(since>=0) {
            if(since>=from && since<from+4) w.camera-=tail[since-from];
            ++since;
        }
        r.frame(yaw);
        if(r.input.needsPatch() && r.input.patch(true)) r.input.tick(&r.api,nullptr,{.9f,.7f});
    };
    for(int i=0;i<30;++i) tick(8);
    require(since>0,"No capture");
    for(int i=0;i<40;++i) tick(8+i*.8f);
    char report[400]{};
    r.input.report(report,sizeof report);
    for(int i=0;i<80 && w.orbiting;++i) tick(39.2f);
    const auto learned=r.input.learned().x;
    std::printf("Camera running on from tick %d of the hold, response %.3f: starts %u, camera %.1f of 39.2 deg, learned %.4f of %.4f deg per count. %s\n",
                from,blend,w.starts,w.camera,learned,w.gain,std::strstr(report,"camera still"));
    require(!w.orbiting,"The hold did not rest");
    // Ticks the drive took for its own answer cannot be told apart here:
    // such a hold still learns 0.79 to 0.90 of the true value (printed).
    const char* count=std::strstr(report,"left out ");
    const bool leftOut=count && std::atoi(count+9)>0;
    require(from<99 || std::abs(learned/w.gain-1)<.02f,"A clean hold must still teach the sensitivity");
    require(!leftOut || !learned,"Stray camera motion was learned as mouse sensitivity");
}
// A single key can end the add-on's free look between the initial
// readiness check and the attempt to capture or move. The game cursor
// may still be hidden when we go to acquire the next camera drag.
void cameraHandoff() {
    unsigned lost{},disabled{},late{},wrong{},samples{},denied{},stops{};
    for(bool right:{false,true})for(int kind=0;kind<4;++kind)for(int gap:{1,2,3,5}) {
        Run r;
        r.input.automaticAim();
        r.input.splitSteering(true);
        r.input.heading(0);
        w.right=right;w.nexus.IsMoving=true;
        auto frame=[&](float yaw) {
            if(r.input.needsPatch())r.input.patch(true);
            r.frame(yaw);
        };
        for(int i=0;i<18;++i)frame(39);
        require(w.orbiting && r.input.tracking(),"No capture before simulated camera handoff");
        const auto token=headSample.ticket();
        const auto epoch=headSample.read().epoch;
        if(kind!=2) {
            // A successful first cast returned its hover. The button
            // can have been consumed before the cursor is visible again.
            w.orbiting=w.hidden=false;
            ++w.actions;w.aiming=true;frame(42);w.aiming=false;
        }
        if(kind==0)w.hidden=true;
        if(kind==1)w.rejectStart=true;
        if(kind==2)w.rejectMove=true;
        if(kind==3)w.releasing=true;
        const auto before=w.denied;
        for(int i=0;i<gap;++i) {
            frame(60.f+float(i));
            ++samples;
            const auto h=headSample.read();
            lost+=headSample.ticket()!=token || h.epoch!=epoch || !h.valid || h.stamp!=w.ms-2;
            disabled+=right && !w.allowSplit;
            wrong+=w.arrow!=0 || (kind!=2 && w.orbiting);
        }
        denied+=w.denied>before;
        w.hidden=w.orbiting;
        w.releasing=w.rejectStart=w.rejectMove=false;
        // An immediate follow-up action must keep its pose and stop
        // camera output, even when re-gripping on the same game tick.
        if(w.orbiting)Fake::cancel();
        ++w.actions;w.aiming=true;
        if(right)w.rawX=12;
        const auto moves=w.orbitMoves;
        frame(62);
        const auto h=headSample.read();
        ++samples;
        lost+=headSample.ticket()!=token || h.epoch!=epoch || !h.valid || h.stamp!=w.ms-2;
        wrong+=w.orbitMoves!=moves || w.orbiting || w.arrow || (right && w.rawX!=12);
        w.aiming=false;
        for(int i=0;i<6;++i)frame(63);
        late+=!w.orbiting || !w.hidden || (right && (w.rawX || !w.keyPresses));
        w.focus=false;frame(70);
        stops+=!headSample.enabled() && !w.orbiting && !w.arrow && !w.allowSplit;
    }
    std::printf("Camera handoff. Pose gaps %u/%u, lost grips %u, late recoveries %u/32, "
                "incorrect outputs %u, refused calls %u, clean focus stops %u.\n",
                lost,samples,disabled,late,wrong,denied,stops);
    require(!lost && !disabled && !late && !wrong && denied==16 && stops==32,
            "Camera handoff dropped tracking, consumed a stroke, or issued a stale command");
}
void focusReasons() {
    using vr::lab::HeadFocus;
    Run r;
    r.input.automaticAim();
    // Turn until the split grip holds an arrow key, then lose the game.
    r.input.splitSteering(true);r.input.heading(0);
    w.nexus.IsMoving=true;w.response=.5f;w.gain=.2394f;
    const auto turn=[&](int mouse) {
        w.camera+=w.response*w.pending;w.pending*=1-w.response;w.body+=w.arrow*2.4f;
        w.rawX+=mouse;
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame(20);
    };
    for(int i=0;i<60;++i) turn(0);
    w.right=true;
    for(int i=0;i<60 && !w.arrow;++i) turn(i<30?0:30);
    require(w.orbiting && w.arrow,"The turn to interrupt never began");
    w.focus=false;
    r.frame(20,0,"Waiting for a fresh geometry pair.");
    require(!w.orbiting && !w.arrow && !headSample.enabled(),"A turn or drag survived the loss of focus");
    require(!std::strcmp(r.input.message(),"Guild Wars 2 is in the background."),"An old picture hid the real cause");
    require(r.input.activity()==vr::ConeOverlap::Activity::Inactive,"The background was scored as the world");
    w.right=false;w.rawX=0;
    const auto moves=w.orbitMoves,starts=w.starts;
    const auto keys=w.keyPresses;
    for(int i=0;i<60;++i) r.frame(float(i));
    require(w.orbitMoves==moves && w.starts==starts && w.keyPresses==keys,"Input was sent to a game in the background");
    const struct {HeadFocus block;const char* text;} reasons[]{
        {HeadFocus::TextInput,"Text input."},{HeadFocus::Escape,"Escape held."},{HeadFocus::Swapped,"Mouse buttons swapped."}};
    w.focus=true;
    for(const auto& reason:reasons) {
        w.focusBlock=reason.block;r.frame(30);
        require(!std::strcmp(r.input.message(),reason.text),"Two causes share one message");
        r.frame(30,0,"Map open.");
        require(!std::strcmp(r.input.message(),"Map open."),"A closed world lost its own message");
    }
    w.focusBlock=HeadFocus::Ok;
    r.input.heading(w.body*rad);
    for(int i=0;i<150;++i) turn(0);
    require(w.starts>starts && std::abs(w.camera-w.body-20)<1.5f,"Tracking did not resume after the return");
}
void pressLatency() {
    Run r;
    r.input.automaticAim();
    r.input.heading(0);
    for(int i=0;i<24;i++) r.frame(0,0);
    r.frame(-15);
    require(!w.starts && r.input.needsPatch() && r.input.patch(true),"No safe start on first look");
    w.held=true;
    r.input.tick(&r.api,nullptr,{.9f,.7f});
    require(!w.starts && !w.orbitMoves,"Late physical click lost to head motion");
    w.held=false;
    r.frame(-16);
    require(r.input.patch(true),"Late click consumed permission on next frame");
    r.input.tick(&r.api,nullptr,{.9f,.7f});
    require(w.starts==1 && w.orbitMoves==1 && w.orbiting,"Used a second post-render to start the drag");
    r.frame(-19);
    require(w.orbitMoves==2 && w.camera<0,"No movement on first confirmed hidden frame");
    w.held=true;
    r.frame(20);
    require(!w.orbiting && w.orbitMoves==2,"Late drag fought user");
    std::puts("PASS: rechecked same-frame orbit, last-moment press and next-tick first movement.");
}
void quietCursor() {
    Run r;
    r.input.automaticAim();
    r.input.heading(0);
    auto frame=[&](float yaw) {
        if(r.input.needsPatch()) r.input.patch(true);
        r.frame(yaw,-7);
    };
    for(int i=0;i<110;i++) frame(35);
    require(!w.orbiting && !w.hidden && headSample.enabled() && w.starts==1 &&
            std::abs(w.camera-35)<1,"Settled camera did not release the cursor");
    for(int i=0;i<90;i++) frame(35.4f);
    require(w.starts==1,"Jitter kept seizing the cursor");
    for(int i=0;i<95;i++) frame(-32);
    require(w.starts==2 && !w.orbiting && std::abs(w.camera+32)<1,"No reacquisition after quiet release");
    w.nexus.IsMoving=true;
    for(int i=0;i<85;i++) frame(-60);
    require(w.starts==3 && w.orbiting && std::abs(w.camera+60)<1,"Walking lost independent look");
    w.held=true;
    frame(-70);
    require(!w.orbiting && !w.hidden,"A held mouse button did not get the camera");
    w.held=false;
    for(int i=0;i<9;i++) frame(-78);
    require(w.orbiting && w.starts==4,"Mouse handoff delayed reacquisition");
    std::puts("PASS: cursor release while still, jitter, walking hold, mouse takeover and reacquisition.");
}
void reacquire(bool hidden) {
    Run r;r.input.automaticAim();r.input.heading(0);
    if(hidden) w.silentStarts=2;else w.droppedStarts=2;
    w.nexus.IsMoving=true;
    auto tick=[&](float yaw) {
        r.frame(yaw);
        if(r.input.needsPatch() && r.input.patch(true)) r.input.tick(&r.api,nullptr,{.9f,.7f});
    };
    for(int i=0;i<17;++i) tick(0);
    const auto token=headSample.ticket();
    for(int i=0;i<134;++i) {
        tick(32);
        require(headSample.ticket()==token,"Missed capture stopped the warm pose feed");
    }
    require(w.starts==3 && r.input.tracking() && std::abs(w.camera-32)<1,
            "Two missed captures required a mouse or head movement");
    w.held=true;tick(39);
    w.held=false;w.capture=true;
    const auto starts=w.starts;
    for(int i=0;i<170;++i) tick(55);
    require(!w.orbiting && w.starts==starts,"Retry started over a panel");
    std::printf("PASS: two %s attempts, stationary gaze recovered at %.1f degrees.\n",hidden?"silent":"uncaptured",w.camera);
}
void repeatedFailure() {
    Run r;r.input.automaticAim();r.input.heading(0);w.droppedStarts=1000;
    for(int i=0;i<625;++i) {
        r.frame(30);
        if(r.input.needsPatch() && r.input.patch(true)) r.input.tick(&r.api,nullptr,{.9f,.7f});
    }
    require(w.starts>=3 && w.starts<=10 && !w.orbiting && w.orbitMoves==w.starts,"Missing bounded capture backoff");
    std::printf("PASS: persistent capture loss, %u attempts in 10 s, no motion delivered.\n",w.starts);
}
#ifdef GW2VR_TEST_ORBIT_CLOCK
void observedReacquisition() {
    namespace fs=std::filesystem;
    auto& clock=vr::audit::orbitClock;
    using End=vr::audit::OrbitClock::End;
    const auto folder=fs::temp_directory_path()/("gw2vr-orbit-"+std::to_string(GetCurrentProcessId())+"-"+std::to_string(GetTickCount64()));
    require(fs::create_directory(folder),"Cannot isolate observation test");
    auto first=folder/"test.tsv",next=folder/"next.tsv";
    require(clock.begin(first.string().c_str(),1),"Cannot open observation");
    require(!clock.begin(first.string().c_str(),2),"Overwrote active take");
    reacquire(false); // Two missed captures followed by one visible turn.
    reacquire(true);  // Two silent handoffs followed by one visible turn.
    vr::audit::OrbitAttempt probe;
    int issued=0;
    require(!probe.press(0,0,[&]{++issued;return false;}),"Press refusal changed");
    auto yes=[&]{++issued;return true;};
    require(probe.press(0,0,yes),"Probe press");
    probe.ready(.02f,0,122); // an earlier movement is visible before the offer
    require(probe.move(.03f,0,123,yes),"Probe movement");
    probe.signal(123);
    {
        Run r;r.input.automaticAim();r.input.heading(0);
        w.captureOnRetry=true;w.nexus.IsMoving=true;
        for(int i=0;i<60;++i) {
            r.frame(i<17?0.f:32.f);
            if(r.input.needsPatch() && r.input.patch(true))r.input.tick(&r.api,nullptr,{.9f,.7f});
        }
        require(w.starts==1 && w.hidden && r.input.tracking(),"Delayed ownership did not resume");
    }
    // The press can be responsible for a change one tick later even if
    // the offer is ignored. Same-tick capture and move prove no quiet gap.
    require(probe.press(0,0,yes),"Nudge press");
    probe.ready(0,0,456);
    require(probe.move(0,0,456,yes),"Nudge offer");
    probe.signal(457);
    require(probe.press(0,0,yes) && issued==6,"Observer changed call count");
    clock.close();
    require(!clock.begin(first.string().c_str(),2) && clock.begin(next.string().c_str(),2),
            "Reopened a completed observation");
    const auto stale=probe.ticket;
    require(probe.press(0,0,yes),"Fresh press");
    clock.ready(stale,true);
    probe.finish(End::Manual);
    clock.close();
    clock.close();
    for(int i:{1,2}) {
        std::ifstream input(i==1?first:next);
        std::string mark;long long frequency{};int take{};
        require(input>>mark>>take>>frequency && mark=="orbit-clock-v1" && take==i && frequency>0,
                "Wrong clock or take");
        unsigned id{},retries{},flags{},end{},lost{},count{},refused{},missed{},silent{},answered{},repeated{};
        long long a{},b{},c{},d{},e{},f{};
        while(input>>mark && mark!="end") {
            require(mark==std::to_string(++id) && (input>>a>>b>>c>>d>>e>>f>>retries>>flags>>end) &&
                    a>0 && a<=b && b<=f && (!c || (b<=c && c<=f)) &&
                    (!d || (c && c<=d && d<=e && e<=f)),"Nonmonotone attempt");
            auto kind=End(end);
            if(i==2)require(id==1 && !c && !flags && kind==End::Manual,"Late callback crossed takes");
            if(i==1 && id==8)require(flags==11 && kind==End::AnswerSignal,"Lost contaminated signal");
            if(i==1 && id==9)require(kind==End::AnswerSignal && retries==1,"Missed actual repeat");
            if(i==1 && id==10)require(kind==End::AnswerSignal && flags==16,"Press nudge counted as independent");
            if(i==1 && id==11)require(kind==End::Stopped,"Last pending request vanished");
            refused+=kind==End::Refused;
            missed+=kind==End::CaptureLost;
            silent+=kind==End::Unanswered;
            answered+=kind==End::AnswerSignal;
            repeated+=retries;
        }
        require(mark=="end" && input>>count>>lost && count==id && lost==0,"Incomplete observation");
        if(i==1)require(id==11 && missed==2 && silent==2 && answered==5 && refused==1 && repeated==1,
                        "Lost retry, timeout or failed attempt");
        else require(id==1,"Stale row after restart");
    }
    fs::remove(first);fs::remove(next);fs::remove(folder);
    std::puts("PASS: orbit handoff timestamps, failures, repeated presses, contamination and stale session.");
}
#endif
void warmTurns(float gain,float blend) {
    Run r;r.input.automaticAim();r.input.heading(0);
    w.nexus.IsMoving=true;w.response=blend;w.gain=gain;
    auto tick=[&](float yaw) {
        const float delta=w.pending*w.response;
        w.camera+=delta;w.pending-=delta;
        r.frame(yaw);
        if(r.input.needsPatch() && r.input.patch(true)) r.input.tick(&r.api,nullptr,{.9f,.7f});
    };
    for(int i=0;i<82;++i) tick(std::min(i*.8f,38.f));
    require(r.input.tracking() && std::abs(w.camera-38)<1,"Cold moving camera did not settle");
    float peak=0;unsigned first=0;
    for(unsigned pass=0;pass<6;++pass) {
        const float sign=(pass&1)?-1.f:1.f;
        const auto moves=w.orbitMoves;
        w.held=true;
        for(int i=0;i<22;++i) {
            w.camera+=sign*.45f; w.body+=sign*.45f;
            r.input.heading(w.body*rad);
            tick(sign*(38.f-std::max(i-12,0)*2.2f));
            require(w.orbitMoves==moves && !w.orbiting,"Generated motion inside a held drag");
        }
        w.held=false;
        for(int i=0;i<60;++i) {
            const float yaw=sign*std::max(-38.f,38.f-(10+i)*2.2f);
            tick(yaw);
            if(w.orbitMoves==moves+2) first=std::max(first,unsigned(i+1));
            if(i==2) require(w.orbitMoves>=moves+2,"No relative motion after drag release");
            peak=std::max(peak,std::abs(w.camera-w.body-yaw));
        }
        require(r.input.tracking() && std::abs(w.camera-w.body+sign*38)<1.f,
                "Moving turn lost camera or rotated the desk");
    }
    std::printf("PASS: 6 walking turns at %.3f deg/count, %.3f response. First correction within %u ticks, peak %.1f deg.\n",gain,blend,first,peak);
}
void delayedStart() {
    Run r;
    r.input.setLatch();
    r.frame();
    w.held=true;
    // A real press can precede the first mouse movement by several frames.
    for(int i=0;i<16;i++) r.frame(30,-12);
    w.hidden=true;
    for(int i=0;i<14;i++) r.frame(30,-12);
    require(w.keep && !w.sent,"Late drag with off-centre head failed to arm");
    w.held=false;w.latched=true;
    r.frame(30,-12);
    w.nexus.IsMoving=true;
    for(int i=0;i<540;++i) {
        w.camera=-.15f*w.totalX;w.pitch=-.15f*w.totalY;
        r.frame(std::min(390.f,30.f+i*.8f),-12);
    }
    require(r.input.tracking() && std::abs(w.camera-390.f)<1 && std::abs(w.pitch+12)<1 &&
            w.walked>20.f && !w.body,"Off-centre walking sweep failed");
    char report[400]{};
    r.input.report(report,sizeof report);
    require(std::strstr(report,"Cone steering tracking")!=nullptr,"Active steering not reported");
    std::puts(report);
    w.capture=true;
    r.frame();
    require(!w.keep && !w.latched && !r.input.tracking(),"Panel kept latched mouse");
}
// Fixed never claims a camera gesture. A steering stop must not freeze
// the headset used for the hand, including a fast switch from orbit.
void depthOwnership() {
    using vr::DepthDrive;
    for(const float gain:{50.f,100.f,170.f}) {
        Run r;
        r.input.automaticAim();
        r.input.depthCamera(DepthDrive::Head);
        r.input.orbitResponse(100,{0,0,gain});
        r.input.heading(0);
        for(int i=0;i<150;++i) {
            if(r.input.needsPatch()) r.input.patch(true);
            r.frame(24,-7);
        }
        const float target=2*std::atan(gain*.01f*std::tan(12*rad))/rad;
        std::printf("True Depth gain %.0f, measured %.3f/%.3f, expected %.3f/%.3f, moves %u, %s\n",
            gain,w.camera,w.pitch,target,-7*gain*.01f,w.orbitMoves,r.input.message());
        require(w.orbitMoves && std::abs(w.camera-target)<1.1f &&
                std::abs(w.pitch+7*gain*.01f)<1,"Orbit gain did not reach native camera");
        require(std::abs(headSample.read().yaw/rad-24)<.01f,"Steering scaled physical head");
        // A stationary avatar can legitimately release a completed orbit.
        // Now demand a real in-flight drag for testing the mode handoff.
        w.nexus.IsMoving=true;
        for(int i=0;i<120 && !w.orbiting;++i) {
            if(r.input.needsPatch())r.input.patch(true);
            r.frame(-32,5);
        }
        require(w.orbiting,"Test never entered a live camera drag");
        r.input.depthCamera(DepthDrive::Mouse);
        const auto start=w.starts,moves=w.orbitMoves;
        for(unsigned i=0;i<360;++i) {
            r.input.depthCamera(DepthDrive::Mouse);
            r.input.splitSteering(true,180);
            w.nexus.IsMoving=i%47<21;
            w.held=i%79<24;
            w.right=i%79>44;
            w.hidden=w.held || w.right;
            w.leftId=w.held?14:0;
            w.rawX=int(i%9)-4;
            w.camera=-41+float(i)/3;
            const float angle=float(i)-179.f;
            r.frame(angle,std::sin(angle*rad)*25,i==82?"Map open.":nullptr);
            require(!r.input.needsPatch() && !w.allowSplit && !r.input.tracking() &&
                    !w.orbiting && !w.arrow && !w.leftMoves && !w.sent && !w.attempted &&
                    w.orbitMoves==moves && w.starts==start && !r.input.takeDeskMotion() &&
                    !r.input.handlesLeft() && !r.input.holdsHeading(),"Head took the fixed camera");
            if(i)require(headSample.read().valid &&
                std::abs(std::remainder(headSample.read().yaw-angle*rad,6.283185307f))<.0001f,
                "No physical motion for Fixed pointer");
        }
        w.held=w.right=w.hidden=false;w.leftId=0;w.camera=w.pitch=0;
        r.input.depthCamera(DepthDrive::Separate);
        r.input.heading(0);
        for(int i=0;i<145;++i) {
            if(r.input.needsPatch())r.input.patch(true);
            r.frame(20,5);
        }
        require(w.orbitMoves>moves && std::abs(w.camera-20)<1.1f,"True VR did not recover its own steering");
    }
}
}
int main() try {
    storedGain();depthOwnership();
    horizontal(); cameraPitch(); pitchReturn(); pitchBoundaries(); forcedPitchDuringPlay();
    pitchFeedback(); pitchCoast(); pitchInterrupted();
    walk(); preconditions(); interruptions(); latchedLook(); delayedStart();
    mountedTurnReports();separationPolicy();mountedLeftHandoff();
    for(bool mounted:{false,true}) {
        recheckSeparation(false,mounted);
        recheckSeparation(true,mounted);
    }
    movingDrag();skyRecovery();
    gripAfterFailure();straightStrafe(.34f);straightStrafe(.50f);straightStrafe(1.f);
    automaticOrbit(true);automaticOrbit(false);stableLensHandoff();worldFocusAndLobby();walkingTurns();clickThrough();castSteering();restartAfterKey();tappedKey(false);tappedKey(true);ctrlHold(false);ctrlHold(true);
    for(int from:{99,0,1,2,4}) for(float blend:{.335f,.46f}) strayCalibration(from,blend);
    cameraHandoff();castProbe();menuEvidence();menuPause();focusReasons();pressLatency();quietCursor();
    reacquire(true);reacquire(false);repeatedFailure();
#ifdef GW2VR_TEST_ORBIT_CLOCK
    observedReacquisition();
#endif
    for(float gain:{.15f,.2394f,.28f}) for(float blend:{.29f,.335f,.46f}) warmTurns(gain,blend);
    std::puts("PASS: offline headset hold, uncoupled walking, reacquisition, feedback and interruption guards.");
    return 0;
} catch(const std::exception& e) {
    std::fprintf(stderr,"FAIL: %s\n",e.what());
    return 1;
}
