// The replay platform in StrafeTests owns these inputs. Nothing goes to
// the desktop, the running game or a physical headset.
namespace replay::pan_tilt {
using namespace vr;
static void run() {
    int chunks=0,noise=0,oldPitch=0;
    for(const int sign:{-1,1})for(const int step:{1,2,3,4,6,8,12,16,24,48,96,192}) {
        TiltGesture tilt;
        uint64_t now=500;
        for(int i=0;i<512;++i) {
            const int x=(i/23%2?-1:1)*step;
            const int y=sign*(i%3?step:0);
            check(!tilt.move(x,y,++now),"Off-axis pan tilted");
            oldPitch+=std::abs(y);
            ++noise;
        }
        int sum=0;
        for(int j=0;j<192;j+=step) {
            now+=(step<4?25:1);
            const int y=tilt.move(0,step*sign,now);
            check(y*sign>=0 && std::abs(y)<=step,"Tilt burst");
            sum+=y;
        }
        check(sum==sign*135,"Tilt depended on packet batching");
        for(int i=0;i<8;++i) {
            check(!tilt.move(0,-sign,++now) && !tilt.move(0,sign,++now),"Reversal tremor");
        }
        check(tilt.move(0,-sign*15,++now)==-sign*9,"Reversal lost");
        check(!tilt.move(15,-3,++now) && !tilt.move(0,-10,++now),"Pan relock leaked");
        check(tilt.move(0,-6,++now)==-3,"Vertical rearm missed");
        now+=TiltGesture::pause+1;
        check(!tilt.move(0,9,now),"Idle drag leaked");
        check(!tilt.move(0,INT_MIN,++now) && !tilt.move(INT_MAX,1,++now) &&
              !tilt.move(0,4,++now),"Device warp counted as tilt");
        ++chunks;
    }
    std::printf("Pan: %d packets, %d absolute Y counts before, 0 after. %d signed stroke cases, 192 in -> 135 out.\n",
                noise,oldPitch,chunks);
    int angled=0;
    for(int sign:{-1,1})for(int direction:{-1,1})for(int slope:{3,4,6,8})
    for(int batch:{1,2,3,4,6,8,12,16,24,48,96}) {
        TiltGesture tilt;
        int sum=0;
        for(int j=0;j<96;j+=batch)
            sum+=tilt.move(direction*batch,sign*batch*slope,500+j);
        const int expected=sign*(96-12/(slope-2))*slope*3/4;
        check(sum==expected,"Diagonal stroke depended on packet batching");
        for(int n=0;n<64;++n) {
            check(!tilt.move(direction,0,710+n) && !tilt.move(0,sign,710+n),
                  "Separated X/Y counts leaked into a renewed pan");
        }
        ++angled;
    }
    std::printf("Diagonal tilt: %d slope, sign and batching cases, followed by separate-axis pans.\n",angled);
    TiltRoute route;
    route.set(Mode::TrueDepthFixed,50,ElevationRoute::Native);
    TiltStroke native;
    const auto a=route.read();
    check(native.physical(a,1,0,16,300)==3 && native.physical(a,1,0,16,301)==12 &&
          native.client(a,1,100,302)==15 && !native.client(a,1,100,303),"Coalesced client motion repeated");
    for(int k=0;k<8;++k)native.physical(a,1,0,1,303);
    check(native.client(a,1,8,304)==6,"Slow coalesced movement lost to quantization");
    check(native.physical(a,1,0,12,310)==9 && !native.client(a,1,-50,311),"Client warp reversed pitch");
    check(native.physical(a,1,0,12,320)==9 && !native.client(a,1,50,388),"Stale client moved pitch");
    check(native.physical(a,1,0,12,396)==9 && !native.physical(a,2,0,4,397) &&
          !native.client(a,2,20,398),"Regrip carried tilt");
    check(native.physical(a,2,0,24,399)==12 && !native.physical(a,2,0,INT_MAX,399) &&
          !native.client(a,2,20,399),"Warp inherited a pending tilt");
    for(int change=0;change<4;++change) {
        const auto original=route.read();
        native.physical(original,2,0,32,400+change);
        if(change==0)route.set(Mode::TrueDepthFixed,51,ElevationRoute::Native);
        if(change==1)route.set(Mode::TrueDepth,50,ElevationRoute::Steered);
        if(change==2)route.set(Mode::TrueDepthFixed,50,ElevationRoute::Theater);
        if(change==3)route.invalidate();
        route.set(Mode::TrueDepthFixed,50,ElevationRoute::Native);
        check(route.read()!=original && !native.client(route.read(),2,32,405) &&
              !native.physical(route.read(),2,0,6,406),"Tilt carried over a route change");
    }

    const HANDLE mouse=reinterpret_cast<HANDLE>(uintptr_t(31));
    unsigned trials=0;
    for(Mode m:{Mode::TrueDepthFixed,Mode::TrueDepth,Mode::Orbit,Mode::Fixed})for(bool useRight:{true,false}) {
        Rig r({"level pans"});
        const auto lane=elevationRoute(m,false);
        const bool assist=lane==ElevationRoute::Steered;
        r.control.depthCamera(depthDrive(m));
        ax::level=interceptVertical(lane);
        ax::tiltRoute.set(m,50,lane);
        ax::grip.allow(false);
        ax::pitchCounts.enable(assist);
        const auto press=[&](bool hold) {
            if(useRight)right(hold);
            else {
                g.left=hold;
                raw(0,0,hold?RI_MOUSE_LEFT_BUTTON_DOWN:RI_MOUSE_LEFT_BUTTON_UP,0,mouse);
                event(hold?WM_LBUTTONDOWN:WM_LBUTTONUP,hold?MK_LBUTTON:0);
                drain();
            }
            g.hidden=hold;
        };
        const auto move=[&](int x,int y) {
            return dispatch({window,WM_MOUSEMOVE,WPARAM(useRight?MK_RBUTTON:MK_LBUTTON),
                             MAKELPARAM(1280+x,720+y),DWORD(g.time),{1280+x,720+y}});
        };
        const auto step=[&](int x,int y,int expected) {
            g.time+=4;ax::validThrough=g.time+300;
            const auto packet=raw(x,y,0,0,mouse);
            const auto client=move(x,y);
            check(packet.lLastX==x && int(LOWORD(client.lParam))==1280+x,"X lost during pan");
            check(packet.lLastY==(assist?0:expected),"Wrong native pitch");
            check(int(HIWORD(client.lParam))-720==(assist?0:expected),"Wrong WM_MOUSEMOVE pitch");
            check(ax::pitchCounts.take(g.time)==(assist?expected:0),"Wrong headset pitch");
        };
        press(true);strafe(useRight?1:-1);
        for(int i=0;i<30;++i)step(i%2?16:-15,i%3?-3:7,0);
        step(0,-12,0);step(0,-8,-6);step(1,-16,-12);
        check(HIWORD(move(0,-50).lParam)==720,"Repeated client move tilted");
        step(20,2,0);step(0,8,0);step(0,20,12);
        strafe(0);press(false);
        press(true);step(0,10,0);step(0,10,6);
        ax::tiltRoute.invalidate();
        step(0,8,0);
        // Simulate a late frame while a physical pan is still held.
        // Neither native nor steered Y may bypass the gesture.
        ax::level=true;
        ax::tiltRoute.set(m,50,ElevationRoute::Theater);
        step(20,7,0);step(0,-40,0);
        ax::tiltRoute.set(m,50,lane);
        step(0,-8,0);step(0,-12,-6);
        const auto wheel=raw(4,3,RI_MOUSE_WHEEL,0,mouse);
        check(wheel.usButtonFlags==RI_MOUSE_WHEEL && wheel.lLastX==4 && !wheel.lLastY &&
              !ax::pitchCounts.take(g.time),"Wheel became a pitch command");
        if(useRight)g.left=true;
        else g.right=true;
        const auto both=raw(-6,-22,0,0,mouse);
        check(both.lLastX==-6 && !both.lLastY && !ax::pitchCounts.take(g.time),"Two buttons tilted");
        if(useRight)g.left=false;
        else g.right=false;
        step(0,-9,0);
        press(false);
        check(!g.key && g.queue.empty() && !ax::pitchCounts.take(g.time),"Release tail");
        ax::pitchCounts.enable(false);
        ++trials;
    }
    {
        Rig r({"split steering"});
        ax::pitchCounts.enable(true);
        ax::tiltRoute.set(Mode::Fixed,50,ElevationRoute::Steered);
        ax::grip.clear(window);ax::grip.aside=false;ax::grip.panel=false;
        ax::grip.move(31,6);ax::grip.move(-11,3);
        check(!ax::pitchCounts.take(g.time) && ax::grip.takeMotion()==20,"Split steering changed yaw");
        ax::grip.move(0,20);
        check(ax::pitchCounts.take(g.time)==6,"Split steering lost pitch");
        ax::grip.move(-12,1);ax::grip.move(0,-6);
        check(!ax::pitchCounts.take(g.time) && ax::grip.takeMotion()==-12,"Split steering did not relock");
        ax::grip.clear(window);
        ax::pitchCounts.enable(false);
    }
    std::printf("Checked %u left/right camera routes with strafe, relative and client messages, plus split steering.\n",trials);
}
} // namespace replay::pan_tilt
