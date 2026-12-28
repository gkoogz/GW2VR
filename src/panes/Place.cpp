#include "Place.h"
#include "../PointerProjection.h"

namespace vr::pane {
namespace {
constexpr float rad=HudPlacement::rad,pi=3.14159265358979f;
constexpr float flat=.005f; // less curvature than this is none

Point ahead(float yaw,float pitch) noexcept {
    const float c=std::cos(pitch);
    return {c*std::sin(yaw),std::sin(pitch),c*std::cos(yaw)};
}
Point cross(Point a,Point b) noexcept {return {a.y*b.z-a.z*b.y,a.z*b.x-a.x*b.z,a.x*b.y-a.y*b.x};}
float dot(Point a,Point b) noexcept {return a.x*b.x+a.y*b.y+a.z*b.z;}
float angle(Point a,Point b) noexcept {
    const auto c=cross(a,b);
    return std::atan2(std::hypot(c.x,c.y,c.z),dot(a,b)); // exact for small angles too
}
// Undoes, or with inverse=false applies, a head turn. Seat space has forward
// positive, an eye has it negative.
Point turned(const float q[4],Point p,bool inverse) noexcept {
    const float s=inverse?-1.f:1.f,x=s*q[0],y=s*q[1],z=s*q[2],w=q[3];
    const Point v{p.x,p.y,-p.z},a{x,y,z},t=cross(a,v),u=cross(a,t);
    return {v.x+2*(w*t.x+u.x),v.y+2*(w*t.y+u.y),-(v.z+2*(w*t.z+u.z))};
}
void shaped(HudPlacement& s,float width,float aspect) noexcept {
    const float a=width*pi/360;
    s.halfWidth=a;s.halfHeight=a/aspect;
    s.angleX=a*s.curve;s.angleY=s.angleX/aspect;
}
// The point (u,v) of this pane onto one direction. The tilt turns the sheet
// around the seat, so this is exact.
Pane onto(const Pane& pane,float u,float v,float yaw,float pitch) noexcept {
    const auto p=pane.moved(0,0).point(u,v);
    const float n=std::hypot(p.x,p.y,p.z),r=std::hypot(p.y,p.z);
    if(!(r>0))return pane;
    const float tilt=std::asin(std::clamp(n*std::sin(pitch)/r,-1.f,1.f))-std::atan2(p.y,p.z);
    return pane.moved(yaw-std::atan2(p.x,p.z*std::cos(tilt)-p.y*std::sin(tilt)),tilt);
}
}

Point along(const Sight& s,float range) noexcept {
    const auto d=ahead(s.yaw,s.pitch);
    return {s.from.x+range*d.x,s.from.y+range*d.y,s.from.z+range*d.z};
}
void direction(Point p,float& yaw,float& pitch) noexcept {
    yaw=std::atan2(p.x,p.z);
    pitch=std::atan2(p.y,std::hypot(p.x,p.z));
}
void steer(float& yaw,float& pitch,double dx,double dy) noexcept {
    if(!std::isfinite(dx) || !std::isfinite(dy))return; // the ring adds up, so one bad step would stay
    constexpr float gain=Limits::perPixel*rad;
    yaw=float(std::remainder(yaw+gain*dx/std::max(std::cos(pitch),.5f),2.*pi));
    pitch=float(std::clamp(pitch-gain*dy,-double(Limits::reach*rad),double(Limits::reach*rad)));
}

View View::from(const Eye& l,const Eye& r,float worldScale,unsigned eyeWidth) noexcept {
    View view;
    float turn=0,sum=0;
    for(int i=0;i<4;++i)turn+=l.orientation[i]*r.orientation[i];
    for(int i=0;i<4;++i) {
        view.q[i]=l.orientation[i]+(turn<0?-1:1)*r.orientation[i];
        sum+=view.q[i]*view.q[i];
    }
    if(!(sum>.01f && std::isfinite(sum) && worldScale>0))return {};
    for(auto& a:view.q)a/=std::sqrt(sum);
    const float half=.5f*worldScale;
    view.at={half*(l.position[0]+r.position[0]),half*(l.position[1]+r.position[1]),-half*(l.position[2]+r.position[2])};
    if(!std::isfinite(view.at.x+view.at.y+view.at.z))return {};
    // Lenses may point a little outwards. Count their angles from the head.
    struct Fov {float left,right,up,down;};
    const auto lens=[&](const Eye& e) {
        float yaw,pitch;
        direction(turned(view.q,turned(e.orientation,{0,0,1},false),true),yaw,pitch);
        return Fov{std::atan(e.left)+yaw,std::atan(e.right)+yaw,std::atan(e.up)+pitch,std::atan(e.down)+pitch};
    };
    const auto both=PointerFrustum::common(lens(l),lens(r)); // the rim of the ordinary gold ring
    view.left=both.left;view.right=both.right;view.up=both.up;view.down=both.down;
    const float span=l.right-l.left;
    view.pixelsPerDegree=span>0?eyeWidth/span*rad:0.f;
    return view;
}
float View::yaw() const noexcept {
    const auto d=turned(q,{0,0,1},false);
    if(std::hypot(d.x,d.z)>.35f)return std::atan2(d.x,d.z);
    // Straight up or down the way ahead has no heading. The right side has.
    const auto s=turned(q,{1,0,0},false);
    return std::atan2(-s.z,s.x);
}
float View::pitch() const noexcept {return std::asin(std::clamp(turned(q,{0,0,1},false).y,-1.f,1.f));}
bool View::sees(float yaw,float pitch,float share) const noexcept {
    return valid() && !View(*this).rim(yaw,pitch,share);
}
bool View::rim(float& yaw,float& pitch,float share) const noexcept {
    if(!valid() || !(share>0))return false;
    auto d=turned(q,ahead(yaw,pitch),true);
    float side=std::max(std::abs(d.x)/(d.x<0?left:right),std::abs(d.y)/(d.y<0?down:up));
    if(d.z>0 && side<=share*d.z)return false;
    if(!(side>1e-6f)) {d.x=right;side=1;} // exactly behind
    direction(turned(q,{d.x*share/side,d.y*share/side,1},false),yaw,pitch);
    return true;
}

float Limits::width(float wanted,float aspect) noexcept {
    return std::clamp(std::clamp(wanted,narrow,wide),std::min(low*aspect,wide),high*aspect);
}

Pane Pane::window(float yaw,float pitch,float distance,float width,float aspect,float curve) noexcept {
    if(!(width>0 && aspect>0 && distance>0 && std::isfinite(width) && std::isfinite(aspect) &&
         std::isfinite(distance) && std::isfinite(yaw) && std::isfinite(pitch) && std::isfinite(curve)))return {};
    Pane pane;
    pane.distance=distance;
    pane.shape.curve=curve<flat?0.f:std::min(curve,1.f);
    shaped(pane.shape,width,aspect);
    return pane.moved(yaw,pitch);
}
Pane Pane::hud(const HudPlacement& shape,float distance) noexcept {
    Pane pane;
    pane.shape=shape;pane.distance=distance;
    return pane;
}
Pane Pane::spot(const Sight& sight,float range) noexcept {
    const auto p=along(sight,range);
    float yaw,pitch;
    direction(p,yaw,pitch);
    return window(yaw,pitch,std::hypot(p.x,p.y,p.z),2,1,0);
}
float Pane::pitch() const noexcept {return std::atan2(-shape.sine,shape.cosine);}

Point Pane::point(float u,float v) const noexcept {
    const float s=distance/HudPlacement::distance,cy=std::cos(yaw),sy=std::sin(yaw);
    const auto p=shape.placed(u,v);
    return {s*(p.x*cy+p.z*sy),s*p.y,s*(p.z*cy-p.x*sy)};
}
bool Pane::meets(const Sight& sight,float& u,float& v,float& range) const noexcept {
    if(!valid())return false;
    const float s=distance/HudPlacement::distance,cy=std::cos(yaw),sy=std::sin(yaw);
    // Into the sheet's own frame: turn, size, slide, tilt. In there the
    // middle of the sheet is one unit ahead.
    const auto home=[&](Point p,bool place) {
        p={p.x*cy-p.z*sy,p.y,p.z*cy+p.x*sy};
        if(place) {
            p=shape.local({p.x/s,p.y/s,p.z/s});
            p={p.x/shape.metres,p.y/shape.metres,p.z/shape.metres};
        }
        return Point{p.x,p.y*shape.cosine+p.z*shape.sine,p.z*shape.cosine-p.y*shape.sine};
    };
    const Point o=home(sight.from,true),d=home(ahead(sight.yaw,sight.pitch),false);
    float t;
    if(shape.curve>0) {
        // The inside of a ball that touches the flat sheet at its middle.
        const float k=shape.curve;
        const Point q{o.x,o.y,o.z-(1-1/k)};
        const float b=dot(q,d),c=dot(q,q)-1/(k*k);
        // The far crossing is the sheet, also for someone who stands behind
        // a small ball that was slid away from him.
        const float square=b*b-c;
        if(!(square>=0) || (c>=0 && b>=0))return false;
        const float r=std::sqrt(square);
        t=b>0?-c/(b+r):r-b;
        const Point m{k*(q.x+t*d.x),k*(q.y+t*d.y),k*(q.z+t*d.z)};
        u=.5f+std::atan2(m.x,m.z)/(2*shape.angleX);
        v=.5f-std::atanh(std::clamp(m.y,-.9999f,.9999f))/(2*shape.angleY);
    } else {
        if(!(d.z>=.05f))return false;
        t=(1-o.z)/d.z;
        if(!(t>0))return false;
        u=.5f+(o.x+t*d.x)/(2*shape.halfWidth);
        v=.5f-(o.y+t*d.y)/(2*shape.halfHeight);
    }
    if(shape.bulge>0) v=.5f+(v-.5f)/shape.stretch(u);
    range=t*shape.metres*s;
    return true;
}
void Pane::eye(const Eye& in,float worldScale,Eye& out,float& scale) const noexcept {
    // Turn the eye back instead of the sheet forwards. Then the HUD's own
    // matrix and shaders fit.
    const float sh=std::sin(.5f*yaw),ch=std::cos(.5f*yaw),cy=std::cos(yaw),sy=std::sin(yaw);
    const auto* q=in.orientation;
    const auto* p=in.position;
    Eye eye=in;
    eye.orientation[0]=ch*q[0]+sh*q[2];eye.orientation[1]=ch*q[1]+sh*q[3];
    eye.orientation[2]=ch*q[2]-sh*q[0];eye.orientation[3]=ch*q[3]-sh*q[1];
    eye.position[0]=p[0]*cy+p[2]*sy;eye.position[2]=p[2]*cy-p[0]*sy;
    scale=worldScale*HudPlacement::distance/distance;
    out=eye;
}

Pane Pane::moved(float toYaw,float toPitch) const noexcept {
    Pane pane=*this;
    if(!std::isfinite(toYaw) || !std::isfinite(toPitch))return pane;
    pane.yaw=std::remainder(toYaw,2*pi);
    pane.shape.sine=-std::sin(toPitch);
    pane.shape.cosine=std::cos(toPitch);
    return pane;
}
Pane Pane::sized(float width,float aspect) const noexcept {
    Pane pane=*this;
    if(!(aspect>0 && std::isfinite(aspect) && std::isfinite(width)))return pane;
    shaped(pane.shape,Limits::width(width,aspect),aspect);
    return pane;
}
Pane Pane::settled() const noexcept {
    if(!valid())return *this;
    const auto pane=sized(width(),aspect());
    // How far above its middle the top edge and the lowest control stand.
    const auto level=pane.moved(0,0);
    float yaw_,top,low;
    direction(level.point(.5f,0),yaw_,top);
    direction(level.point(.5f,1+Limits::skirt/pane.height()),yaw_,low);
    // The upper corners of a large window stand steeper than its middle. Past
    // the zenith a drag by the corner would have two answers and jump.
    const auto corner=level.point(0,0);
    const float ceiling=std::min(Limits::highest*rad,
                                 std::min(Limits::topEdge*rad-top,Limits::zenith*rad-std::atan2(corner.y,corner.z)));
    return pane.moved(yaw,std::max(std::min(pitch(),ceiling),Limits::lowestControl*rad-low));
}
float Pane::inView(const View& view) const noexcept {
    if(!valid() || !view.valid())return 0;
    constexpr int n=12;
    int seen=0;
    for(int y=0;y<n;++y)for(int x=0;x<n;++x) {
        const auto p=point((x+.5f)/n,(y+.5f)/n);
        float a,b;
        direction({p.x-view.at.x,p.y-view.at.y,p.z-view.at.z},a,b);
        seen+=view.sees(a,b);
    }
    return float(seen)/(n*n);
}

Sizes sizes(float logicalWidth,float aspect,float pixelsPerDegree) noexcept {
    if(!(logicalWidth>0 && aspect>0 && pixelsPerDegree>0 && std::isfinite(logicalWidth) && std::isfinite(aspect)))return {};
    const float opening=Limits::width(std::min(std::clamp(.05f*logicalWidth,36.f,72.f),45*aspect),aspect);
    // Twelve pixels of the program become ten of the headset.
    return {opening,Limits::width(std::max(1.35f*opening,logicalWidth*10/(12*pixelsPerDegree)),aspect)};
}

void Grab::bar(const Pane& pane,float u,float v) noexcept {start_=pane;u_=u;v_=v;kind_=pane.valid()?1:0;}
void Grab::corner(const Pane& pane,float u,float v) noexcept {
    start_=pane;
    u_=(u-1)*pane.width();v_=(v-1)*pane.height();
    direction(pane.point(0,0),topYaw_,topPitch_);
    kind_=pane.valid()?2:0;
}
Pane Grab::to(float yaw,float pitch) const noexcept {
    if(!kind_)return start_;
    if(kind_==1)return onto(start_,u_,v_,yaw,pitch).settled();
    const Point top=ahead(topYaw_,topPitch_),ray=ahead(yaw,pitch);
    const float shape=start_.aspect();
    const auto tried=[&](float width) {return onto(start_.sized(width,shape),0,0,topYaw_,topPitch_);};
    const auto reach=angle(top,ray);
    const auto toRay=cross(top,ray);
    const auto small=[&](const Pane& pane) {
        const auto p=pane.point(1+u_/pane.width(),1+v_/pane.height());
        // Only the part of the pull that goes along the diagonal counts.
        const auto toHandle=cross(top,p);
        const float size=std::hypot(toRay.x,toRay.y,toRay.z)*std::hypot(toHandle.x,toHandle.y,toHandle.z);
        const float share=size>0?std::max(0.f,dot(toRay,toHandle)/size):0.f;
        return angle(top,p)<reach*share;
    };
    float low=Limits::width(0,shape),high=Limits::width(1000,shape);
    for(int i=0;i<24;++i) {
        const float middle=.5f*(low+high);
        (small(tried(middle))?low:high)=middle;
    }
    return tried(.5f*(low+high)).settled();
}
} // namespace vr::pane
