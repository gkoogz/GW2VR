#pragma once
#include "Observer.h"
#include "HudPlacement.h"
#include "PointerField.h"
#include "PointerPatch.h"

namespace vr {
struct PointerFrustum {
    float left{},right{},up{},down{};
    static PointerFrustum tangents(const Eye& l,const Eye& r) noexcept {
        struct Fov {float left,right,up,down;};
        const auto angles=[](const Eye& eye) {
            return Fov{std::atan(eye.left),std::atan(eye.right),std::atan(eye.up),std::atan(eye.down)};
        };
        return common(angles(l),angles(r));
    }
    // Both eyes must be able to see the point. FOV angles can be
    // quite asymmetric even on headsets with square swapchains.
    template<class Fov> static PointerFrustum common(const Fov& l,const Fov& r) noexcept {
        const float a=-std::max(l.left,r.left),b=std::min(l.right,r.right);
        const float c=std::min(l.up,r.up),d=-std::max(l.down,r.down);
        for(float angle:{a,b,c,d})
            if(!(angle>.20f && angle<1.52f)) return {};
        // Reserve room for the body of the wedge at the lens rim.
        return {std::tan(a-.025f),std::tan(b-.025f),std::tan(c-.025f),std::tan(d-.025f)};
    }

    bool valid() const noexcept {
        for(float v:{left,right,up,down})
            if(!(v>0 && std::isfinite(v))) return false;
        return true;
    }
};

// The same spherical patch and physical head centre as HudDraw.
// The desktop owns button coordinates. The world continuation through
// an uncovered pixel must start in exactly that direction as well.
struct PointerPanel {
    HudPlacement panel{};
    HudPlacement::Point centre{}; // the head, seen from the sheet's own origin
    explicit operator bool() const noexcept {return panel.halfWidth>0;}
    static PointerPanel locate(const HudPlacement& layout,const Eye& left,const Eye& right,float scale) noexcept {
        const auto mid=[&](int k){return .5f*scale*(left.position[k]+right.position[k]);};
        const HudPlacement::Point p{mid(0),mid(1),-mid(2)};
        if(!(scale>0 && std::hypot(p.x,p.y,p.z)<HudPlacement::distance*.9f && layout.before(p)))return {};
        return {layout,layout.local(p)};
    }
};

// One immutable transform for a game frame. The game thread may receive
// an entire sweep, including its button down, before the next render.
// Evaluate the actual hand position in that transform, even at the edges.
// No depth map or graphics context crosses into the message queue.
struct PointerProjection {
    Lens game{},desk{};
    CameraDelta seat{},head{};
    PointerFrustum bounds{};
    float inverseMetres{};
    PointerPanel ui{};
    CameraDelta deskFrame{};
    explicit operator bool() const noexcept {return game.valid() && desk.valid() && bounds.valid();}

    // Limit the orientation of the whole pointing plane. A per-ray
    // blend back toward the headset can reverse the order of neighbours,
    // e.g. when only the right-hand side passes behind the observer.
    // The centre stays on the desk through ordinary head movements.
    void alignDesk() noexcept {
        orient(seat.rotation,false);
        if(ui)orient(deskFrame.rotation,true);
    }
    void orient(float* d,bool panel) const noexcept {
        const auto* h=head.rotation;
        float trace=0;
        for(int i=0;i<9;++i) trace+=d[i]*h[i];
        const float angle=std::acos(std::clamp(.5f*(trace-1.f),-1.f,1.f));
        constexpr float pi=3.141592654f;
        const float limit=panel ? pi/2 : std::min(pi/4,.85f*std::atan(std::min(bounds.left,bounds.right)));
        // Preserve the desk until a near-side turn. As the wearer looks
        // behind the panel, bring the entire field around with the head.
        const float start=(panel ? .965f : .9f)*limit,peak=2*limit-start;
        if(angle<=start) return;
        // Match the slope at both joins. At the antipode both the
        // correction and its derivative vanish, independent of turn side.
        const float f=std::clamp((angle-peak)/(pi-peak),0.f,1.f);
        const float excess=angle-start;
        const float a=angle<peak ? angle-.5f*excess*excess/(peak-start)
                                 : limit*(1-f*f*(3-2*f));
        if(a<.00001f) {std::copy_n(h,9,d);return;}
        // Shortest rotation from the visor to the desk, in game axes.
        float axis[3]{};
        for(int i=0;i<3;++i) {
            const int j=(i+1)%3,k=(i+2)%3;
            for(int n=0;n<9;n+=3) axis[i]+=h[n+j]*d[n+k]-h[n+k]*d[n+j];
        }
        const float norm=std::hypot(axis[0],axis[1],axis[2]);
        if(!(norm>.000001f)) {std::copy_n(h,9,d);return;}
        for(auto& v:axis) v/=norm;
        const float c=std::cos(a),s=std::sin(a);
        for(int n=0;n<9;n+=3) {
            const float t=axis[0]*h[n]+axis[1]*h[n+1]+axis[2]*h[n+2];
            for(int i=0;i<3;++i) {
                const int j=(i+1)%3,k=(i+2)%3;
                d[n+i]=c*h[n+i]+s*(axis[j]*h[n+k]-axis[k]*h[n+j])+(1-c)*axis[i]*t;
            }
        }
    }

    struct Ray {float v[3]{}; float length{};};
    Ray direction(float u,float v) const noexcept {
        Ray ray;
        if(ui) {
            const auto p=ui.panel.point(u,v);
            const auto* r=deskFrame.rotation;
            for(int i=0;i<3;++i)
                ray.v[i]=(p.x-ui.centre.x)*r[i]+(p.y-ui.centre.y)*r[i+3]+(p.z-ui.centre.z)*r[i+6];
        } else {
            const auto* r=seat.rotation;
            const float dx=(2*u-1)*desk.tanX,dy=(1-2*v)*desk.tanY;
            for(int i=0;i<3;++i) ray.v[i]=dx*r[i]+dy*r[i+3]+r[i+6];
        }
        // A continuous angular taper at the four visor limits. This
        // radial map is increasing even as an outer corner passes 90°.
        const auto* h=head.rotation;
        auto dot=[&](int k){return ray.v[0]*h[k]+ray.v[1]*h[k+1]+ray.v[2]*h[k+2];};
        const float x=dot(0),y=dot(3),z=dot(6);
        const float mx=std::abs(x)/(x<0?bounds.left:bounds.right);
        const float my=std::abs(y)/(y<0?bounds.down:bounds.up);
        float side=std::max(mx,my);
        // Round the four corners over the outer 8% of the boundary.
        // The bound stays outside max(mx,my), for all visor aspect ratios.
        if(ui && side>.00001f && side>.94f*z) {
            const float width=.04f*(mx+my);
            const float blend=std::max(0.f,width-std::abs(mx-my));
            side+=.25f*blend*blend/width;
        }
        const float inside=ui?.97f:.75f,margin=1-inside;
        if(side>inside*z && side>.000001f) {
            const float arc=(std::atan2(side,z)-std::atan(inside))*(1+inside*inside);
            // Leave a small slope at the rim. Even at the antipode
            // arc < 4.61 in panel mode, hence .97+.008+.0046*arc < 1.
            const float tail=ui?.0046f:0.f;
            const float soft=ui?.008f:margin;
            const float gain=(inside+tail*arc+soft*arc*(1-tail)/(soft+arc*(1-tail)))/side;
            for(int k=0;k<3;++k) ray.v[k]=(x*h[k]+y*h[k+3])*gain+h[k+6];
        } else if(ui && z>0) {
            for(float& vi:ray.v)vi/=z;
        }
        ray.length=std::hypot(ray.v[0],ray.v[1],ray.v[2]);
        return ray;
    }

    // Find the nearest observable point when a ray leaves the desktop
    // image. Minimize squared distance to the game frustum in homogeneous
    // coordinates, with a small cost for changing the measured range.
    // A single convex objective avoids a jump as an intersection turns
    // into a near miss at the top or side of a frame.
    PointerContact contact(float u,float v) const noexcept {
        if(!*this || !(u>=0 && u<1 && v>=0 && v<1)) return {};
        const auto ray=direction(u,v);
        const auto* t=seat.translation;
        const float a=game.tanX,b=game.tanY,wanted=ray.length*inverseMetres;
        PointerContact hit{};
        auto evaluate=[&](float q) {
            const float x=ray.v[0]+t[0]*q,y=ray.v[1]+t[1]*q,z=ray.v[2]+t[2]*q;
            const float nearZ=std::max(.08f,.30f*q),ax=std::abs(x),ay=std::abs(y);
            // At fixed q the closest Z is the largest of the free
            // solution and the stationary points on the active planes.
            const float depth=std::max({nearZ,z,(z+a*ax)/(1+a*a),(z+b*ay)/(1+b*b),
                                        (z+a*ax+b*ay)/(1+a*a+b*b)});
            const float px=std::clamp(x,-depth*a,depth*a),py=std::clamp(y,-depth*b,depth*b);
            hit={.5f+.5f*px/(depth*a),.5f-.5f*py/(depth*b),q>0 ? depth/q:-1.f};
            float slope=(x-px)*t[0]+(y-py)*t[1]+(z-depth)*t[2];
            if(nearZ>.08f && depth==nearZ)
                slope-=.30f*(z-depth+a*(ax-std::abs(px))+b*(ay-std::abs(py)));
            constexpr float regularizer=.032f;
            return slope+regularizer*regularizer*(q-wanted);
        };
        // In the common case the first test accepts the exact contact.
        const float slope=evaluate(wanted);
        if(slope!=0) {
            float lo=slope<0 ? wanted:0.f;
            float hi=slope>0 ? wanted:std::max(wanted,.6f*ray.length);
            if(lo>0 || evaluate(0)<0) {
                for(int i=0;i<20;++i) {
                    const float q=.5f*(lo+hi);
                    if(evaluate(q)>0) hi=q;
                    else lo=q;
                }
            }
        }
        if(!std::isfinite(hit.x) || !std::isfinite(hit.y) || !std::isfinite(hit.z)) return {};
        constexpr float end=1.f-0x1p-24f;
        return {std::clamp(hit.x,0.f,end),std::clamp(hit.y,0.f,end),hit.z};
    }

    // A different depth can move the pick a long way across the
    // desktop even though both depths are on the same observer ray.
    // Limit that change along the projected line, before the divide.
    // Do not low-pass the hand, the direction or the camera rotation.
    static float refineRange(const CameraDelta& d,Lens lens,float a,float b,
                             float from,float to,float step) noexcept {
        if(from==to || !(to>=0 && to<12.5f)) return from;
        const auto* r=d.rotation;
        const auto* t=d.translation;
        auto dir=[&](int i){return a*r[i]+b*r[i+3]+r[i+6];};
        const float z0=dir(2)+from*t[2],z1=dir(2)+to*t[2];
        if(!(z0>.15f && z1>.15f)) return from;
        auto delta=[&](int i) {
            return (dir(i)+to*t[i])/z1-(dir(i)+from*t[i])/z0;
        };
        const float distance=std::max(std::abs(delta(0))/lens.tanX,std::abs(delta(1))/lens.tanY)*.5f;
        if(distance<=step) return to;
        const float f=step/distance;
        return from+(to-from)*(f*z0)/((1-f)*z1+f*z0);
    }

    PointerGrid grid(PointerContact tip,float u,float v,int width,int height) const noexcept {
        if(!*this || !tip.z) return {};
        PointerGrid out{};
        out.x=u;out.y=v;out.width=width;out.height=height;
        const float q=tip.z>0 ? 1.f/tip.z:0;
        const auto* t=seat.translation;
        const float x=(2*tip.x-1)*game.tanX-t[0]*q;
        const float y=(1-2*tip.y)*game.tanY-t[1]*q;
        const float z=1-t[2]*q;
        auto forward=[&](const float* r){return x*r[6]+y*r[7]+z*r[8];};
        // When looking back over the shoulder the desk would be
        // edge-on or reversed. Use the visor axes for the edge guide.
        const auto* r=forward(seat.rotation)>.25f*std::hypot(x,y,z) ? seat.rotation:head.rotation;
        const float distance=forward(r);
        if(!(distance>0 && std::isfinite(distance))) return {};
        for(int k=0;k<3;++k) {
            const float scale=2*distance/(k==0 ? game.tanX:k==1 ? game.tanY:1.f);
            out.across[k]=scale*desk.tanX*r[k];
            out.down[k]=-scale*desk.tanY*r[k+3];
        }
        return out;
    }
};

// A measured, locally planar patch supports small pointer motion between
// two presents. Perspective makes inverse axial depth affine in pixel
// coordinates. Fit that plane at the actual contact and reject any patch
// crossing a depth edge. Only these coefficients reach the input thread.
struct PointerSurface {
    float n[3]{};
    float centreX{},centreY{},radiusX{},radiusY{};
    explicit operator bool() const noexcept {return radiusX>0 && radiusY>0;}

    static PointerSurface fit(const PointerPatch& patch,Lens oldLens,Lens lens,
                              const CameraDelta& old,PointerContact hit) noexcept {
        const auto& box=patch.box;
        if(!patch.pixels || patch.stride<box.cols || box.width<=0 || box.height<=0 ||
           box.cols<13 || box.rows<13 || !oldLens.valid() || !lens.valid() ||
           !(hit.z>.3f && hit.z<150))return {};
        const auto* r=old.rotation;
        const float x=(2*hit.x-1)*lens.tanX,y=(1-2*hit.y)*lens.tanY;
        auto component=[&](int k){
            return (r[k]*x+r[3+k]*y+r[6+k])*hit.z+old.translation[k];
        };
        const float z=component(2);
        if(!(z>.3f))return {};
        const float u=.5f+.5f*component(0)/(z*oldLens.tanX);
        const float v=.5f-.5f*component(1)/(z*oldLens.tanY);
        if(!(u>0 && u<1 && v>0 && v<1))return {};
        const int px=int(u*box.width),py=int(v*box.height);
        const int ax=std::min({box.width/40,px-box.left,box.left+box.cols-1-px});
        const int ay=std::min({box.height/24,py-box.top,box.top+box.rows-1-py});
        if(ax<6 || ay<6)return {};
        auto sample=[&](int a,int b){
            return patch.read((px+a+.5f)/box.width,(py+b+.5f)/box.height);
        };
        const float c=sample(0,0),dx=(sample(ax,0)-sample(-ax,0))/(2*ax),
                    dy=(sample(0,ay)-sample(0,-ay))/(2*ay);
        if(!(c>0 && std::abs(z*c-1)<.01f))return {};
        for(int j=-4;j<=4;++j) for(int i=-4;i<=4;++i) {
            const int a=i*ax/4,b=j*ay/4;
            const float value=sample(a,b);
            if(!(value>0 && std::abs(value-(c+a*dx+b*dy))<.0018f*c))return {};
        }
        // Express the normal in the CURRENT game camera, never in the
        // axes of the frame which happened to finish the GPU readback.
        const float nx=dx*.5f*box.width/oldLens.tanX,ny=-dy*.5f*box.height/oldLens.tanY;
        const float nz=c+dx*(.5f*box.width-px-.5f)+dy*(.5f*box.height-py-.5f);
        PointerSurface surface{};
        for(int k=0;k<3;++k)
            surface.n[k]=r[3*k]*nx+r[3*k+1]*ny+r[3*k+2]*nz;
        surface.centreX=hit.x;surface.centreY=hit.y;
        surface.radiusX=float(ax)/box.width;surface.radiusY=float(ay)/box.height;
        return surface;
    }

    PointerContact move(const PointerProjection& p,const PointerField& from,float u,float v) const noexcept {
        // Anchor the new ray to the depth actually shown in the headset.
        // This never changes the displayed point of a stationary hand.
        if(!*this || (u==from.sourceX && v==from.sourceY) || !(p.inverseMetres>0) ||
           std::abs(u-from.sourceX)>.05f || std::abs(v-from.sourceY)>.06f)return {};
        const auto slope=[&](PointerProjection::Ray ray){
            return (n[0]*ray.v[0]+n[1]*ray.v[1]+n[2]*ray.v[2])/ray.length;
        };
        const float a=slope(p.direction(from.sourceX,from.sourceY)),b=slope(p.direction(u,v));
        if(!(a>0 && b>.8f*a && b<1.2f*a))return {};
        auto local=p;
        local.inverseMetres*=b/a;
        const auto hit=local.contact(u,v);
        if(!(hit.z>0 && std::abs(hit.x-centreX)<=radiusX && std::abs(hit.y-centreY)<=radiusY))return {};
        return hit;
    }
};

struct PointerMap {
    PointerField field{};
    PointerProjection projection{};
    PointerSurface surface{};
    struct Pixel { int x{},y{}; };
    // A cast may need the same finite intersection after the camera moves.
    // Never reconstruct its range from the projected client pixel.
    Pixel pixel(int x,int y,int width,int height,PointerContact* contact=nullptr) const noexcept {
        if(contact)*contact={};
        if(x<0 || y<0 || x>=width || y>=height) return {x,y};
        const float u=(x+.5f)/width,v=(y+.5f)/height;
        if(projection) {
            auto hit=surface.move(projection,field,u,v);
            if(!hit.z)hit=projection.contact(u,v);
            if(hit.z) {
                if(contact)*contact=hit;
                return {std::min(width-1,int(hit.x*width)),std::min(height-1,int(hit.y*height))};
            }
        }
        const auto at=field.at(u,v);
        return {PointerField::pixel(x,width,at.x),PointerField::pixel(y,height,at.y)};
    }
};
} // namespace vr
