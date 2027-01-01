// Geometry of the floating windows: drawing and pointing must agree, the
// controls must stay in reach, and the right thing must get the click.
#include "Observer.h"
#include "panes/Types.h"
#include "panes/RoomEye.h"
#include <cstdio>
#include <cstdlib>
#include <random>

using namespace vr;
using namespace vr::pane;
namespace {
constexpr float rad=HudPlacement::rad;
void require(bool ok,const char* why) {
    if(!ok) {std::fprintf(stderr,"FAILED: %s\n",why);std::exit(1);}
}
std::mt19937 dice(4711);
float any(float a,float b) {return std::uniform_real_distribution<float>(a,b)(dice);}
template<size_t N> float pick(const float (&v)[N]) {return v[dice()%N];}
constexpr float curves[]{0,.004f,.1f,.4f,1};

// Degrees between two directions, in doubles.
double apart(float ay,float ap,float by,float bp) {
    const double x=std::sin(.5*(double(ap)-bp)),y=std::sin(.5*std::remainder(double(ay)-by,2*3.14159265358979));
    return 2*std::asin(std::min(1.,std::sqrt(x*x+std::cos(double(ap))*std::cos(double(bp))*y*y)))/rad;
}
double apart(const Point& p,float yaw,float pitch) {
    float a,b;
    direction(p,a,b);
    return apart(a,b,yaw,pitch);
}
float length(Point p) {return std::hypot(p.x,p.y,p.z);}
Pane anyPane() {
    const float aspect=any(.5f,3);
    return Pane::window(any(-3.2f,3.2f),any(-1.2f,1.f),any(.8f,2.2f),Limits::width(any(16,110),aspect),aspect,pick(curves));
}

void rays() {
    float worst=0,range=0;
    int tried=0;
    for(int i=0;i<10000;++i) {
        auto pane=anyPane();
        const bool hud=i%4==0;
        if(hud) {
            const auto shape=HudPlacement::fit(any(1.2f,2.4f),any(70,130),any(32,67),100*pick(curves),any(-.6f,2));
            pane=Pane::hud(shape,any(.8f,2.2f));
            if(i%8==0)pane.yaw=any(-3.2f,3.2f);
        }
        const float u=hud?any(0,1):any(-.05f,1.05f),v=hud?any(0,1):any(-.05f,1.2f);
        const auto p=pane.point(u,v);
        // From the seat, or from a head that moved.
        Sight s;
        if(i%3)s.from={any(-.15f,.15f),any(-.15f,.15f),any(-.15f,.15f)};
        const Point d{p.x-s.from.x,p.y-s.from.y,p.z-s.from.z};
        direction(d,s.yaw,s.pitch);
        // Someone who stands behind a sheet that hangs around him sees nothing of it.
        const float size=pane.distance/HudPlacement::distance;
        if(hud && !pane.shape.before({s.from.x/size,s.from.y/size,s.from.z/size}))continue;
        ++tried;
        // A flat sheet cannot be hit along its own plane.
        const auto level=pane.moved(0,0).point(u,v);
        if(pane.shape.curve<.005f && level.z<.3f*length(level))continue;
        float gotU=-9,gotV=-9,gotRange=-9;
        require(pane.meets(s,gotU,gotV,gotRange),"A ray to a point of a pane must meet it");
        // The last degree towards the pole of a full ball has no room for more.
        const float slack=std::cosh((1-2*v)*pane.shape.angleY);
        worst=std::max(worst,std::max(std::abs(gotU-u),std::abs(gotV-v))/slack);
        range=std::max(range,std::abs(gotRange-length(d)));
        const auto back=along(s,gotRange);
        require(length({back.x-p.x,back.y-p.y,back.z-p.z})<2e-4f,"The contact must be the point itself");
    }
    std::printf("rays: %d, worst %.7f, range %.7f m\n",tried,worst,range);
    require(tried>9000 && worst<1e-4f && range<1e-4f,"ray(point(u,v)) must return u and v");
    const auto pane=Pane::window(0,0,1.9f,60,1.6f,0);
    float u,v,r;
    require(!pane.meets({{},3.1f,0},u,v,r) && !Pane{}.meets({{},0,0},u,v,r),"A flat pane behind the player, or none, is never met");
}

void hudIsAPane() {
    // Invert the same curved or planar geometry used by each eye. Include
    // a leaning observer and the theater's different reference distance.
    unsigned hits=0;
    for(float curve:{0.f,1.f,40.f,81.f,100.f})for(float arch:{0.f,35.f,100.f})
    for(float lift:{-1.25f,0.f,.67f,1.25f})for(float tilt:{0.f,32.f,51.5f,88.f})
    for(int mode=0;mode<2;++mode){
        const auto shape=mode?HudPlacement::shape(1.65f,.58f,(tilt-40)*rad,curve,.3f,2,false,lift,arch):
                              HudPlacement::fit(16.f/9,100,tilt,curve,.3f,lift,arch);
        const auto pane=Pane::hud(shape);
        for(float u:{.001f,.25f,.5f,.84f,.999f})for(float v:{.001f,.23f,.50f,.945f,.999f}){
            const auto p=shape.placed(u,v);
            const auto drawn=pane.point(u,v);
            require(std::hypot(p.x-drawn.x,p.y-drawn.y,p.z-drawn.z)<1e-5f,"Menu and HUD moved apart");
            Sight s{{.035f,.04f,.09f}};
            const Point ray{p.x-s.from.x,p.y-s.from.y,p.z-s.from.z};
            direction(ray,s.yaw,s.pitch);
            float a,b,d;
            require(pane.meets(s,a,b,d) && std::abs(a-u)<.0001f && std::abs(b-v)<.0001f &&
                    std::abs(d-length(ray))<.0002f,"Raised or bowed panel lost the ray");
            ++hits;
        }
    }
    std::printf("Raised or bowed panel contacts verified %u.\n",hits);
    for(int i=0;i<500;++i) {
        const auto shape=HudPlacement::fit(any(1,2.4f),any(70,130),any(32,67),any(0,100),any(-.6f,2));
        const auto pane=Pane::hud(shape);
        const float u=any(0,1),v=any(0,1);
        const auto a=shape.point(u,v),b=pane.point(u,v);
        require(std::abs(a.x-b.x)<1e-5f && std::abs(a.y-b.y)<1e-5f && std::abs(a.z+shape.forward-b.z)<1e-5f,"The HUD must be a pane of its own");
        // Nearer, but the same picture on the retina.
        const auto close=Pane::hud(shape,1.7f).point(u,v);
        require(std::abs(length(close)/length(b)-1.7f/2.2f)<1e-4f,"A nearer sheet must shrink");
        float yaw,pitch;
        direction(b,yaw,pitch);
        require(apart(close,yaw,pitch)<1e-3,"A nearer sheet must keep its angular size");
    }
    const auto p=Pane::window(.7f,.2f,1.9f,64,1.6f,.4f);
    require(std::abs(p.width()-64)<1e-3f && std::abs(p.aspect()-1.6f)<1e-4f && std::abs(p.pitch()-.2f)<1e-5f,"Size and place of a window");
    float yaw,pitch;
    direction(p.point(.5f,.5f),yaw,pitch);
    require(std::abs(yaw-.7f)<1e-5f && std::abs(pitch-.2f)<1e-5f && std::abs(length(p.point(.5f,.5f))-1.9f)<1e-5f,"Yaw to the right and pitch up are positive");
}

// The matrix a shader gets must put the sheet where a plain projection of
// the point in the room does.
void eyes() {
    double worst=0;
    for(int i=0;i<2000;++i) {
        const auto pane=anyPane();
        const float world=(i%3==0)?.4f:(i%3==1)?1.f:2.5f;
        // Look at the pane, more or less, with some roll.
        const float yaw=pane.yaw+any(-.4f,.4f),pitch=pane.pitch()+any(-.3f,.3f),roll=any(-.3f,.3f);
        const float cy=std::cos(-yaw/2),sy=std::sin(-yaw/2),cx=std::cos(pitch/2),sx=std::sin(pitch/2),cz=std::cos(roll/2),sz=std::sin(roll/2);
        Eye eye;
        const float q[]{cy*sx,sy*cx,-sy*sx,cy*cx}; // turn, then tilt
        eye.orientation[0]=q[0]*cz+q[1]*sz;eye.orientation[1]=q[1]*cz-q[0]*sz;
        eye.orientation[2]=q[2]*cz+q[3]*sz;eye.orientation[3]=q[3]*cz-q[2]*sz;
        const Point at{any(-.2f,.2f)+(i&1?.032f:-.032f),any(-.2f,.2f),any(-.2f,.2f)};
        eye.position[0]=at.x/world;eye.position[1]=at.y/world;eye.position[2]=-at.z/world;
        eye.left=i&1?-1.f:-1.4f;eye.right=i&1?1.4f:1.f;eye.down=-1.3f;eye.up=1.1f;
        Eye turned;
        float scale=0,m[16]{};
        pane.eye(eye,world,turned,scale);
        require(pane.shape.matrix(turned,scale,m),"A window must have a matrix");
        const float u=any(0,1),v=any(0,1);
        const auto a=pane.shape.point(u,v),b=pane.point(u,v);
        // As HudPlacement::pointer reads it: slot 2 is the constant one.
        double clip[4];
        for(int k=0;k<4;++k)clip[k]=double(a.x)*m[k]+double(a.y)*m[k+4]+double(a.z)*m[k+12]+m[k+8];
        // By hand: the point from the eye, turned back by its orientation.
        const double x=b.x-at.x,y=b.y-at.y,z=-(double(b.z)-at.z);
        const double qx=-eye.orientation[0],qy=-eye.orientation[1],qz=-eye.orientation[2],qw=eye.orientation[3];
        const double tx=2*(qy*z-qz*y),ty=2*(qz*x-qx*z),tz=2*(qx*y-qy*x);
        const double vx=x+qw*tx+qy*tz-qz*ty,vy=y+qw*ty+qz*tx-qx*tz,vz=z+qw*tz+qx*ty-qy*tx;
        if(vz>-.2)continue;
        const double wantX=(2*vx/-vz-(eye.right+eye.left))/(eye.right-eye.left),wantY=(2*vy/-vz-(eye.up+eye.down))/(eye.up-eye.down);
        worst=std::max(worst,std::max(std::abs(clip[0]/clip[3]-wantX),std::abs(clip[1]/clip[3]-wantY)));
    }
    std::printf("eyes: worst %.7f of half a picture\n",worst);
    require(worst*1518<.05,"Matrix and direct projection must give the same pixel"); // half of 3036
}

void lowest(const Pane& pane,float& low,float& top) {
    low=90;top=-90;
    for(int i=0;i<=20;++i) {
        float yaw,pitch;
        direction(pane.point(i*.05f,1+Limits::skirt/pane.height()),yaw,pitch);
        low=std::min(low,pitch/rad);
        direction(pane.point(i*.05f,0),yaw,pitch);
        top=std::max(top,pitch/rad);
    }
}
// How steep an upper corner stands, seen from the side, in degrees.
float steep(const Pane& pane) {
    const auto p=pane.moved(0,pane.pitch()).point(0,0);
    return std::atan2(p.y,p.z)/rad;
}
void limits() {
    float lowSeen=90,topSeen=-90;
    for(float curve:{0.f,.004f,.1f,.4f,1.f})for(float aspect:{.3f,.5f,1.f,1.6f,2.4f,6.f})for(float width:{5.f,16.f,40.f,72.f,110.f,300.f})
        for(float pitch:{-1.5f,-.9f,0.f,.9f,1.5f}) {
            const auto p=Pane::window(9.f,pitch,1.9f,width,aspect,curve).settled();
            float low,top;
            lowest(p,low,top);
            lowSeen=std::min(lowSeen,low);topSeen=std::max(topSeen,top);
            require(p.pitch()<=60.01f*rad,"The middle must stay below 60 degrees");
            require(p.width()>15.99f && p.width()<110.01f && p.height()>8.99f && p.height()<80.01f,"Sizes must stay within the limits");
            require(std::abs(p.aspect()-aspect)<1e-3f && std::abs(p.yaw)<=3.1416f,"Limits must keep the shape, and yaw must wrap");
            const auto again=p.settled();
            require(std::abs(again.pitch()-p.pitch())<1e-5f && std::abs(again.width()-p.width())<1e-3f,"Settling twice must change nothing");
        }
    std::printf("limits: lowest control %.2f, highest edge %.2f\n",lowSeen,topSeen);
    require(lowSeen>-72.01f && lowSeen<-71.9f && topSeen<78.01f && topSeen>77.9f,"Controls must stay in reach, and not sooner than needed");
    const auto free=Pane::window(1,.1f,1.9f,64,1.6f,.4f),kept=free.settled();
    require(std::abs(kept.pitch()-.1f)<1e-6f && std::abs(kept.width()-64)<1e-3f,"A pane within the limits must not move");
    require(Limits::width(110,.3f)<=24.01f && Limits::width(16,6)>=53.99f,"Where both apply, the height wins");
}

// Shapes that real programs have: tool strips, tall columns.
void oddShapes() {
    for(float aspect:{.03f,.1f,12.f,13.f,20.f,48.f,1000.f})for(float curve:{0.f,.4f,1.f}) {
        const auto p=Pane::window(0,-.2f,1.9f,64,aspect,curve).settled();
        const auto s=sizes(1920,aspect,13.1f);
        require(p.width()<110.01f && p.height()<80.01f && s.opening<110.01f && s.reading<110.01f,"No shape may go beyond the largest size");
        Scene one;
        one.count=1;one.items[0].id=1;one.items[0].place=p;
        Sight at;
        direction(p.point(1,1),at.yaw,at.pitch);
        require(hit(one,at).part==Part::Corner,"The corner of any shape must be in reach");
    }
}
// A large window high up has upper corners near the zenith.
void overhead() {
    double jump=0,slip=0;
    int tried=0;
    for(float curve:{0.f,.4f,.7f,1.f})for(float aspect:{.8f,1.3f,1.8f,2.4f})for(float width:{70.f,90.f,103.f,110.f}) {
        const auto start=Pane::window(.5f,1.4f,1.9f,width,aspect,curve).settled();
        require(steep(start)<88.01f,"The upper corners must stay before the zenith");
        Grab grab;
        grab.corner(start);
        float yaw,pitch,topYaw,topPitch,midYaw,midPitch;
        direction(start.point(1,1),yaw,pitch);
        direction(start.point(0,0),topYaw,topPitch);
        direction(start.point(.5f,.5f),midYaw,midPitch);
        jump=std::max(jump,apart(grab.to(yaw,pitch).point(.5f,.5f),midYaw,midPitch));
        // Pulled smaller, away from every limit.
        const auto less=grab.to(yaw-.1f,pitch+.1f);
        if(less.pitch()>59.9f*rad)continue;
        float low,top;
        lowest(less,low,top);
        if(top>77.9f || steep(less)>87.9f)continue;
        ++tried;
        slip=std::max(slip,apart(less.point(0,0),topYaw,topPitch));
    }
    std::printf("overhead: jump %.4f, corner %.4f degrees, %d pulled\n",jump,slip,tried);
    require(jump<.05 && slip<.05 && tried>5,"A window overhead must not jump when its corner is taken");
}
// One broken number from outside must not stay.
void broken() {
    const auto pane=Pane::window(.3f,.1f,1.9f,64,1.6f,.4f);
    for(float x:{std::nanf(""),INFINITY,-INFINITY}) {
        for(const auto& p:{pane.moved(x,0),pane.moved(0,x),pane.sized(x,1.6f),pane.sized(64,x)})
            require(std::isfinite(length(p.point(.3f,.7f))),"A window must keep its place");
        Grab grab;
        grab.bar(pane,.5f,1.05f);
        require(std::isfinite(length(grab.to(x,0).point(0,0))) && std::isfinite(length(grab.to(0,x).point(0,0))),"A drag must keep the window");
        float yaw=.2f,pitch=.1f;
        steer(yaw,pitch,x,0);steer(yaw,pitch,0,x);
        require(yaw==.2f && pitch==.1f,"The pointer must keep its direction");
        Eye eye;
        eye.position[1]=x;
        require(!View::from(eye,eye,1,2000).valid(),"A head without a place sees nothing");
    }
}

void dragging() {
    // Level, diagonal and all the way round, taken anywhere on the bar.
    double worst=0;
    for(int path=0;path<300;++path) {
        const auto start=Pane::window(any(-3,3),any(-.5f,.5f),any(.8f,2.1f),any(16,110),any(.6f,2.5f),pick(curves)).settled();
        const float width=start.width(),height=start.height();
        const float u=.5f+any(-.5f,.5f)*Controls::barWidth(width)/width,v=1+Controls::down/height;
        Grab grab;
        require(!grab,"Nothing is held before the press");
        grab.bar(start,u,v);
        float yaw,pitch;
        direction(start.point(u,v),yaw,pitch);
        const auto still=grab.to(yaw,pitch);
        require(bool(grab) && apart(still.point(.5f,.5f),start.yaw,start.pitch())<1e-3,"A press alone must not move the window");
        const float byYaw=path%3==2?6.5f:any(-3,3),byPitch=path%3==0?0:any(-.7f,.7f);
        for(int i=0;i<=20;++i) {
            const float a=yaw+byYaw*i/20,b=pitch+byPitch*i/20;
            const auto pane=grab.to(a,b);
            require(std::abs(pane.width()-width)<1e-3f,"Dragging must keep the size");
            // At a limit the pointer goes on alone.
            float low,top;
            lowest(pane,low,top);
            if(low<-71.95f || top>77.95f || pane.pitch()>59.95f*rad || steep(pane)>87.95f)continue;
            worst=std::max(worst,apart(pane.point(u,v),a,b));
        }
        grab.end();
        require(!grab,"The release ends it");
    }
    std::printf("bar: worst %.5f degrees\n",worst);
    require(worst<.1,"The grabbed point must stay under the pointer");
}
void resizing() {
    double corner=0,handle=0;
    int moved=0;
    for(int i=0;i<600;++i) {
        const float aspect=any(.5f,3),curve=pick(curves);
        const auto start=Pane::window(any(-3,3),any(-.4f,.4f),any(.8f,2.1f),any(20,90),aspect,curve).settled();
        // Taken a little beside the corner. It must not jump there.
        const float du=any(-1.2f,1.2f),dv=any(-1.2f,1.2f);
        Grab grab;
        grab.corner(start,1+du/start.width(),1+dv/start.height());
        float yaw,pitch,topYaw,topPitch;
        direction(start.point(1+du/start.width(),1+dv/start.height()),yaw,pitch);
        require(std::abs(grab.to(yaw,pitch).width()-start.width())<.02f,"A press on the corner must not resize");
        direction(start.point(0,0),topYaw,topPitch);
        // Where the handle of a wider or narrower window would be.
        const float width=Limits::width(any(18,105),aspect);
        Pane want=start.sized(width,aspect);
        for(int k=0;k<40;++k) { // walk its corner onto the old one
            float a,b;
            direction(want.point(0,0),a,b);
            want=want.moved(want.yaw+std::remainder(topYaw-a,6.2831853f),want.pitch()+topPitch-b);
        }
        if(apart(want.point(0,0),topYaw,topPitch)>1e-3)continue; // no such window, the corner is too high
        float low,top;
        lowest(want,low,top);
        if(low<-71.9f || top>77.9f || want.pitch()>59.9f*rad || steep(want)>87.9f)continue;
        direction(want.point(1+du/width,1+dv/want.height()),yaw,pitch);
        const auto got=grab.to(yaw,pitch);
        ++moved;
        corner=std::max(corner,apart(got.point(0,0),topYaw,topPitch));
        handle=std::max(handle,apart(got.point(1+du/got.width(),1+dv/got.height()),yaw,pitch));
        require(std::abs(got.aspect()-aspect)<1e-3f,"Resizing must keep the shape");
        // Across the diagonal only a part counts, and pulling past the
        // other corner leaves the smallest window.
        direction(start.point(-.5f,-.5f),yaw,pitch);
        require(std::abs(grab.to(yaw,pitch).width()-Limits::width(0,aspect))<.05f,"Pulling inwards must end at the smallest size");
    }
    std::printf("corner: %d resizes, worst %.5f and %.5f degrees\n",moved,corner,handle);
    require(moved>300 && corner<.1 && handle<.1,"Both corners must stay where they belong");
}

void sizing() {
    struct Row {float width,height,opening,reading;};
    // At 2125 pixels per eye. Section 5.3 of the design.
    constexpr Row table[]{{800,500,40,54},{1280,800,64,86.4f},{1920,1080,72,110},{2560,1440,72,110},{1280,1400,41.1f,73.1f}};
    for(const auto& r:table) {
        const auto s=sizes(r.width,r.width/r.height,13.1f);
        require(std::abs(s.opening-r.opening)<.1f && std::abs(s.reading-r.reading)<.1f,"Sizes must match the table");
    }
    for(float eye:{1275.f,2125.f,3036.f})for(float aspect:{.3f,.6f,.914f,1.6f,2.4f,6.f})for(float width:{200.f,800.f,1280.f,1920.f,2560.f,5120.f}) {
        const auto s=sizes(width,aspect,13.1f*eye/2125);
        require(s.reading>=1.35f*s.opening-.01f,"Reading size must always be a real gain");
        require(s.reading<110.01f && s.reading/aspect<80.01f && s.opening>15.99f && s.opening/aspect<=std::max(45.01f,16.01f/aspect),"Sizes must fit");
    }
    require(!(sizes(0,1,13).opening>0) && !(sizes(800,1.6f,0).opening>0),"Nonsense must give no size");
}

View facing(float yaw,float pitch) {
    Eye l,r;
    const float q[]{std::cos(yaw/2)*std::sin(pitch/2),-std::sin(yaw/2)*std::cos(pitch/2),
                    std::sin(yaw/2)*std::sin(pitch/2),std::cos(yaw/2)*std::cos(pitch/2)};
    std::copy_n(q,4,l.orientation);
    for(int i=0;i<4;++i)r.orientation[i]=-q[i]; // the same turn
    l.left=-1.4f;l.right=1;r.left=-1;r.right=1.4f;
    l.up=r.up=1.1f;l.down=r.down=-1.3f;
    l.position[0]=-.03f;r.position[0]=.03f;l.position[1]=r.position[1]=.2f;l.position[2]=r.position[2]=-.1f;
    return View::from(l,r,2,2125);
}
void looking() {
    for(int i=0;i<500;++i) {
        const float yaw=any(-3.1f,3.1f),pitch=any(-1.1f,1.1f);
        const auto view=facing(yaw,pitch);
        require(view.valid() && apart(view.yaw(),view.pitch(),yaw,pitch)<.01,"The head must look where both eyes look");
        require(std::abs(view.at.y-.4f)<1e-5f && std::abs(view.at.z-.2f)<1e-5f && std::abs(view.at.x)<1e-5f,"The head is between the eyes, in metres");
        require(view.left<1 && view.left>.93f && view.right<1 && view.right>.93f,"Only what both eyes see counts");
        require(view.sees(yaw,pitch) && !view.sees(yaw+3,pitch),"Ahead is in view, behind is not");
        float a=any(-3.1f,3.1f),b=any(-1.3f,1.3f);
        const float oldA=a,oldB=b;
        const bool in=view.sees(a,b,.97f);
        require(view.rim(a,b)==!in,"Rim and view must agree");
        require(in?a==oldA && b==oldB:view.sees(a,b,.9705f) && !view.sees(a,b,.9695f),"Outside goes to the rim, inside stays");
    }
    float a=3.14159f,b=0;
    require(facing(0,0).rim(a,b) && facing(0,0).sees(a,b),"Exactly behind there still is a rim");
    require(std::abs(facing(0,0).pixelsPerDegree-2125/2.4f*rad)<.01f,"Pixels per degree in the middle");
    // Lenses that point five degrees outwards see less in common.
    Eye l,r;
    l.orientation[1]=std::sin(2.5f*rad);r.orientation[1]=-l.orientation[1];l.orientation[3]=r.orientation[3]=std::cos(2.5f*rad);
    const auto canted=View::from(l,r,1,2000);
    require(std::abs(std::atan(canted.right)/rad-(45-5-1.43f))<.1f && std::abs(canted.left-canted.right)<1e-3f,"Canted lenses");
    const auto pane=Pane::window(.2f,.1f,1.9f,40,1.6f,.4f);
    require(pane.inView(facing(.2f,.1f))==1 && pane.inView(facing(2.8f,0))==0,"Share in view");
    const float part=pane.inView(facing(.2f+.75f,.1f));
    require(part>.2f && part<.8f,"A window at the edge is partly in view");
}

Scene room() {
    Scene s;
    s.sheet=Pane::hud(HudPlacement::fit(16/9.f,100,51.5f,40,0));
    s.pointer=true;
    return s;
}
Sight at(const Pane& pane,float u,float v) {
    Sight s;
    direction(pane.point(u,v),s.yaw,s.pitch);
    return s;
}
Sight du(const Pane& pane,float x,float y) {return at(pane,.5f+x/pane.width(),1+y/pane.height());} // from the lower edge
void hits() {
    auto s=room();
    auto& back=s.items[1];auto& front=s.items[0];
    back.id=7;back.place=Pane::window(0,-.1f,1.9f,64,1.6f,.4f);
    front.id=9;front.place=Pane::window(.3f,-.1f,1.88f,40,1.6f,.4f);
    s.count=2;
    const auto shared=at(front.place,.3f,.5f);
    require(hit(s,shared).id==9 && hit(s,shared).part==Part::Content,"The front window gets the click");
    front.inert=true;
    require(hit(s,shared).id==7,"A click goes through a window that takes none");
    front.inert=false;
    std::swap(front,back);
    require(hit(s,shared).id==7,"The order is that of drawing");
    std::swap(front,back);
    require(!hit(s,{{},2,0}),"Beside everything there is nothing");
    // Its lower controls lie in front of the window behind it as well.
    require(hit(s,du(front.place,0,Controls::down)).part==Part::Bar && hit(s,du(front.place,0,Controls::down)).id==9,"Controls belong to their window's place in the stack");
    // A floating window hides add-on windows, the panel hides both.
    float u,v;
    require(onSheet(s,shared,u,v),"This sight meets the game's rectangle");
    s.menus[0]={u-.05f,v-.05f,u+.05f,v+.05f};s.menuCount=1;
    require(hit(s,shared).id==9 && !hit(s,shared).menu,"A window is in front of the add-on windows");
    const auto was=s.count;
    s.count=0;
    require(!hit(s,shared) && hit(s,shared).menu,"Beside the windows an add-on window gets its click");
    s.count=was;
    s.items[2]=s.items[1];s.items[1]=s.items[0];
    s.items[0]={};s.items[0].id=3;s.items[0].whole=Part::Tile;s.items[0].place=Pane::window(shared.yaw,shared.pitch,1.5f,12,1.6f,0);
    s.count=3;
    require(hit(s,shared).part==Part::Tile && hit(s,shared).id==3 && !hit(s,shared).menu,"A tile is in front of everything");
    require(!hit(s,du(s.items[0].place,0,Controls::down)) || hit(s,du(s.items[0].place,0,Controls::down)).id!=3,"Tiles have no bar");
    // A panel listed behind the windows must still win.
    std::swap(s.items[0],s.items[2]);
    require(hit(s,shared).part==Part::Tile,"The panel wins wherever it stands in the list");

    // Controls of one window, at the smallest and at other sizes.
    for(float width:{16.f,24.f,40.f,110.f})for(float aspect:{.6f,1.6f})for(float curve:{0.f,.4f,1.f}) {
        auto one=room();
        one.count=1;
        auto& item=one.items[0];
        item.id=1;item.place=Pane::window(-.4f,.1f,1.9f,Limits::width(width,aspect),aspect,curve);
        const auto& p=item.place;
        const float w=p.width(),half=.5f*Controls::barWidth(w);
        const auto part=[&](float x,float y) {return hit(one,du(p,x,y)).part;};
        require(part(0,-2)==Part::Content && part(-.5f*w+.1f,-.1f)==Part::Content,"Inside is content");
        require(part(0,Controls::down)==Part::Bar && part(half+.9f,Controls::down)==Part::Bar && part(half+1.1f,Controls::down)==Part::None,"Bar");
        require(part(0,.45f)==Part::Bar && part(0,.2f)==Part::None && part(0,3.1f)==Part::None,"Bar, up and down");
        require(part(Controls::closeAt(w),Controls::down)==Part::Close && part(Controls::closeAt(w)-1.5f,Controls::down)==Part::None,"X");
        require(part(.5f*w,0)==Part::Corner && part(.5f*w-.8f,-.8f)==Part::Corner && part(.5f*w+1.8f,0)==Part::None,"Corner, also over the content");
        // No spot belongs to two controls.
        const float x=Controls::closeAt(w)+Controls::closeReach;
        require(x<=-half-Controls::barMore && half+Controls::barMore<=.5f*w-Controls::cornerReach,"Controls must not overlap");
        item.popups[0]={.9f,.8f,1.4f,1.5f};item.popupCount=1;
        require(hit(one,at(p,1.2f,.9f)).part==Part::Popup && part(.5f*w,0)==Part::Corner,"A pop-up may leave its window, the controls stay on top");
    }
}

void pointers() {
    // Sixty pixels at once or one by one.
    double worst=0;
    for(int i=0;i<2000;++i) {
        auto s=room();
        Hand h;
        h.serial=s.handSerial=5;h.zone=Zone::Free;
        s.ringYaw=any(-3.1f,3.1f);s.ringPitch=any(-1.35f,1.35f);s.ringX=100;s.ringY=-50;
        const float turn=any(0,6.28f),pull=any(0,60),dx=pull*std::cos(turn),dy=pull*std::sin(turn);
        h.x=100+dx;h.y=-50+dy;
        const auto once=pointerAt(s,h);
        float yaw=s.ringYaw,pitch=s.ringPitch;
        for(int k=0;k<50;++k)steer(yaw,pitch,dx/50,dy/50);
        worst=std::max(worst,apart(once.yaw,once.pitch,yaw,pitch));
        require(std::abs(once.pitch)<=80.01f*rad,"The pointer reaches 80 degrees up and down");
    }
    std::printf("pointer: worst %.4f degrees\n",worst);
    require(worst<.2,"Travel in one step or in fifty must end at the same place");
    auto s=room();
    s.ringYaw=1;s.handSerial=4;
    Hand h;
    h.serial=5;h.startYaw=-.5f;h.startPitch=.2f;h.x=20;h.y=-10;
    const auto p=pointerAt(s,h);
    require(std::abs(p.yaw-(-.5f+rad/std::cos(.2f)))<1e-4f && std::abs(p.pitch-(.2f+.5f*rad))<1e-4f,"A ring of an older hand does not count. Right is right and up is up");
    // On the used window the real cursor is the pointer.
    s.items[0].id=s.user.id=3;s.items[0].place=Pane::window(2,0,1.9f,50,1.6f,.4f);s.count=1;
    h.onContent=true;h.u=.25f;h.v=.75f;
    require(hit(s,pointerAt(s,h)).id==3 && std::abs(hit(s,pointerAt(s,h)).u-.25f)<1e-3f,"On the used window the cursor's place counts");
}

void gold() {
    auto s=room();
    // Seen from where the eyes are, a ring on the sheet stands before
    // another part of a nearer window than from the seat.
    const Point eyes{.25f,.1f,.1f};
    const auto look=[&](float u,float v) {
        const auto p=s.sheet.point(u,v);
        Sight g{eyes};
        direction({p.x-eyes.x,p.y-eyes.y,p.z-eyes.z},g.yaw,g.pitch);
        return g;
    };
    const auto plain=goldSight(s,.4f,.3f);
    float u,v;
    require(onSheet(s,plain,u,v) && std::abs(u-.4f)<1e-4f && std::abs(v-.3f)<1e-4f,"Without a shown ring its pixel counts");
    s.gold={true,.4f,.3f,look(.4f,.3f)};
    auto g=goldSight(s,.45f,.35f);
    require(onSheet(s,g,u,v) && std::abs(u-.45f)<1e-4f && std::abs(v-.35f)<1e-4f && g.from.x==eyes.x,"A ring at its place follows the hand on the sheet");
    // Even a small shift to the rim can move a ring just inside a pane.
    // Put the window edge between the unadjusted pixel and that ring.
    const auto unshifted=s.gold.sight;
    s.gold.sight.yaw+=.55f*rad;
    const auto where=along(s.gold.sight,1.6f);
    direction(where,u,v);
    s.items[0].id=7;s.count=1;
    for(int i=0;i<=200;++i) {
        s.items[0].place=Pane::window(u+float(i)*.1f*rad,v,1.6f,20,1.6f,.4f);
        if(underGold(s) && !hit(s,unshifted))break;
    }
    require(underGold(s) && !hit(s,unshifted),"The two sights must straddle the window edge");
    require(hit(s,goldSight(s,.4f,.3f)).id==7,"Sub-degree rim adjustment sent the visible click through a window");
    const auto tiny=goldSight(s,.4001f,.3f);
    require(apart(tiny.yaw,tiny.pitch,s.gold.sight.yaw,s.gold.sight.pitch)<.03,"A small mouse move lost the rim offset");
    // The head is turned: the ring waits at the rim, far from its pixel.
    for(float turned:{60.f,90.f,120.f}) {
        const float yaw=turned*rad;
        s.gold.sight={eyes,yaw,-.1f};
        g=goldSight(s,.4f,.3f);
        require(apart(g.yaw,g.pitch,yaw,-.1f)<1e-3,"The ring as shown counts");
        const auto a=look(.4f,.3f),b=look(.41f,.3f);
        g=goldSight(s,.41f,.3f);
        require(std::abs(g.yaw-(yaw+b.yaw-a.yaw))<1e-4f,"Travel since then moves it on");
        // A window that lies there gets the click although nobody moved.
        const auto p=along(s.gold.sight,1.9f);
        direction(p,u,v);
        s.items[0].id=2;s.items[0].place=Pane::window(u,v,1.9f,40,1.6f,.4f);s.count=1;
        require(underGold(s) && hit(s,goldSight(s,.4f,.3f)).id==2,"A window under a resting ring gets the click");
        s.pointer=false;
        require(!underGold(s),"Not while the pointer must stay at home");
        s.pointer=true;s.count=0;
        require(!underGold(s),"Nothing open, nothing under it");
    }
    // A spot faces the seat and lies at the contact.
    const Sight ray{eyes,.3f,-.2f};
    const auto spot=Pane::spot(ray,1.8f);
    const auto want=along(ray,1.8f),got=spot.point(.5f,.5f);
    require(length({want.x-got.x,want.y-got.y,want.z-got.z})<1e-4f && spot.width()<3,"A spot must lie at the contact");
    // When a queued message has a newer client pixel, its contact must
    // predict the next published ray for the same pair of eyes. Check
    // Settings with no rim correction as well as the live theater.
    unsigned n=0;
    for(float aspect:{1.f,4.f/3,16.f/9,21.f/9})for(float curve:{0.f,40.f,100.f})
    for(float turn:{-1.6f,-.71f,0.f,.71f,1.6f})for(bool limit:{false,true}) {
        auto view=facing(turn,.12f);
        view.at=eyes;
        s.sheet=Pane::hud(HudPlacement::fit(aspect,100,32,curve,1.33f,.38f,55));
        showGold(s,view,.4f,.3f,limit);
        for(float x:{.0001f,.05f,.3999f,.4f,.4001f,.9f,.9999f})for(float y:{.01f,.3f,.99f}) {
            const auto a=goldSight(s,x,y,true);
            auto next=s;
            showGold(next,view,x,y,limit);
            const auto& b=next.gold.sight;
            require(apart(a.yaw,a.pitch,b.yaw,b.pitch)<.0001 && a.from.x==b.from.x &&
                    a.from.y==b.from.y && a.from.z==b.from.z,"Client pixel and rendered hand used different views");
            ++n;
        }
    }
    std::printf("Native input and published ray: %u pairs.\n",n);
}
}

static void theaterEye() {
    unsigned checked=0;
    for(float aspect:{1.f,4.f/3,16.f/9,21.f/9})for(float curve:{0.f,40.f,100.f})
    for(float pitch:{-60.f,-20.f,0.f,20.f,60.f})for(float lift:{-1.25f,0.f,1.25f})
    for(float size:{.70f,1.f,1.30f})for(float bow:{0.f,80.f,100.f})for(float slide:{-.6f,0.f,2.f}) {
        vr::pane::Scene sc;
        sc.sheet=Pane::hud(HudPlacement::shape(aspect,size*.94f/aspect,pitch*rad,curve,slide,2,false,lift,bow));
        sc.eye=RoomEye::place(sc.sheet);
        if(!sc.eye.valid())std::printf("Eye out of reach: %g curve %g pitch %g lift %g size %g bow %g slide %g\n",
                                      aspect,curve,pitch,lift,size,bow,slide);
        require(sc.eye.valid(),"Room control unavailable");
        const Sight at{{},sc.eye.yaw,sc.eye.pitch()};
        const auto h=hit(sc,at);
        require(h.part==Part::RoomEye && h.id && std::abs(h.range-sc.eye.distance)<.001f,"Disc target and icon separated");
        sc.pointer=true;sc.gold={true,.5f,.5f,at};
        require(!underGold(sc) && !hit(sc,at,false),"Clamped in-game hand can activate passthrough");
        require(sc.eye.yaw<0 && std::abs(sc.eye.pitch())<Limits::reach*rad,"Eye beyond pointer limits");
        sc.panel=true;require(!hit(sc,at),"Eye takes over the switcher");
        sc.panel=false;sc.items[0].id=42;sc.items[0].place=sc.eye;sc.count=1;
        require(hit(sc,at).id==42,"Button covers a floating window");
        ++checked;
    }
    std::printf("Room button geometry in %u Depth layouts\n",checked);
    RoomEye state;
    const Hit eye{menuIds-1,Part::RoomEye};
    const auto edge=[&](Event::Kind kind,bool here=true,bool available=true,uint64_t age=0) {
        Event e{kind,here?eye:Hit{}};e.time=1000-age;
        return state.take(e,available,1000);
    };
    using K=Event::Kind;
    require(!edge(K::Release) && !state.on(),"A window release was stolen or opened the room");
    edge(K::Press);edge(K::Cancel);edge(K::Release);require(!state.on(),"Cancel ignored");
    edge(K::Press);require(edge(K::Release,false) && !state.on(),"Click away opened the room or leaked");
    edge(K::Press,true,true,501);edge(K::Release);require(!state.on(),"Old press opened room");
    edge(K::Press);edge(K::Release,true,false);require(!state.on(),"Disabled control opened room");
    edge(K::Press);edge(K::Release);require(state.on(),"Missed click");
    state.reset();require(!state.on() && !state.pressed(),"Previous session survived");
}

int main() {
    theaterEye();
    rays();
    hudIsAPane();
    eyes();
    limits();
    oddShapes();
    overhead();
    broken();
    dragging();
    resizing();
    sizing();
    looking();
    hits();
    pointers();
    gold();
    std::puts("Pane geometry passed");
}
