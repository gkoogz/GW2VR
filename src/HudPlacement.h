#pragma once
#include "Observer.h"
#include <algorithm>
#include <cmath>

namespace vr {
// One seat-relative sheet for panels, skill icons, XP and overlays.
// The base tilt keeps the same lower bearing at every size. An optional
// symmetric vertical stretch bows the middle of both rims. Translation in
// seat space comes last so it cannot change the tilt or the artwork.
struct HudPlacement {
    static constexpr float rad=.017453292519943295f;
    static constexpr float distance=2.2f;
    static constexpr float minDrop=0.f,maxDrop=88.f;
    static constexpr float liftLimit=1.25f;
    static constexpr float minSize=70.f,maxSize=130.f;
    static constexpr float nearest=-.6f,farthest=2.f; // metres along the floor, never closer than FocusNotice
    static constexpr float defaultDrop=51.5f,defaultTop=20.f;
    static constexpr float defaultArc=.5f*(defaultDrop+defaultTop)*rad;
    static constexpr float defaultCurve=40.f;
    static constexpr float skillCenter=.945f;
    static constexpr float flatPivot=.5f;
    float halfWidth{},halfHeight{},sine{},cosine{};
    float angleX{},angleY{},curve{};
    // Slides the finished sheet along the floor, away from the seat. Its
    // size, tilt and height above the floor stay as they are.
    float forward{};
    float metres=distance; // distance to the centre before sliding the sheet
    float lift{},bulge{}; // metres up in seat space, extra centre height as a fraction

    static HudPlacement fit(float aspect,float size,float drop,float curvature=defaultCurve,
                            float slide=0,float up=0,float bow=0) noexcept {
        if(!(aspect>=.25f && aspect<=6.f && std::isfinite(size) && std::isfinite(drop) &&
             std::isfinite(curvature) && std::isfinite(slide)))return {};
        const float scale=std::clamp(size,minSize,maxSize)*.01f;
        return shape(aspect,std::tan(defaultArc)*scale,std::clamp(drop,minDrop,maxDrop)*rad,
                     curvature,slide,distance,true,up,bow);
    }
    // One surface equation for the game, HUD, pointer and add-on windows.
    // The theater uses the headset's binocular aperture and a centre angle.
    static HudPlacement shape(float aspect,float tangent,float angle,float curvature,
                              float slide,float metres,bool pinBottom,float up=0,float bow=0) noexcept {
        if(!(aspect>.05f && aspect<=16 && tangent>0 && metres>0 && std::isfinite(tangent) &&
             std::isfinite(angle) && std::isfinite(curvature) && std::isfinite(slide) &&
             std::isfinite(metres) && std::isfinite(up) && std::isfinite(bow)))return {};
        const float half=std::min(tangent,2.30f/aspect);
        const float k=curvature<.5f ? 0.f:std::min(curvature,100.f)*.01f;
        float extent=std::atan(half),span=0;
        if(k>0) {
            // Use a sphere of radius distance/k, tangent to the flat
            // sheet at its centre. Its centre moves behind the viewer
            // as the curve relaxes. Solve for the surface angle seen
            // along a specified ray, then use Mercator along latitude.
            const auto surface=[k](float a){return a-std::asin((1-k)*std::sin(a));};
            const float limit=std::atan(2.30f)*(1-k)+72*rad*k;
            span=std::min(std::asinh(std::tan(surface(extent))),surface(limit)/aspect);
            // A very wide desktop can hit the horizontal limit. Move
            // the whole sheet to keep the bottom centre at its setting.
            extent=std::atan2(std::tanh(span),1/std::cosh(span)-(1-k));
        }
        const float tilt=angle-(pinBottom?extent:0.f);
        HudPlacement panel{half*aspect,half,std::sin(tilt),std::cos(tilt),span*aspect,span,k,
                           std::clamp(slide,nearest,farthest),metres,std::clamp(up,-liftLimit,liftLimit),
                           .01f*std::clamp(bow,0.f,100.f)};
        // Do not swing the controls through the seat when a steep tilt
        // meets a close screen. Bound the middle 40% (the skill row) by
        // its widest longitude and tallest latitude. Only limit approach.
        const float top=1+panel.bulge;
        float z=1,y=half*top;
        if(k>0) {
            z+=(std::cos(.4f*panel.angleX)/std::cosh(span*top)-1)/k;
            y=std::tanh(span*top)/k;
        }
        const float nearEdge=metres*(z*panel.cosine-y*std::abs(panel.sine));
        panel.forward=std::max(panel.forward,.06f-nearEdge);
        return panel;
    }
    struct Point { float x,y,z; };
    bool mesh() const noexcept {return curve>0 || bulge>0;}
    // Reparameterize latitude on the original sphere or plane. Each column
    // stays strictly monotone, so a hit can recover its exact source pixel.
    float stretch(float u) const noexcept {
        const float x=2*u-1;
        return 1+bulge*std::max(0.f,1-x*x);
    }
    // Relative to the sheet's own origin. See placed() for seat coordinates.
    Point point(float u,float v) const noexcept {
        const float column=2*(flatPivot-v)*stretch(u);
        float x=(2*u-1)*halfWidth,y=column*halfHeight,z=1;
        if(curve>0) {
            const float longitude=(2*u-1)*angleX,t=column*angleY;
            const float r=1/std::cosh(t);
            x=std::sin(longitude)*r/curve;
            y=std::tanh(t)/curve;
            z=1+(std::cos(longitude)*r-1)/curve;
        }
        return {metres*x,metres*(y*cosine-z*sine),metres*(z*cosine+y*sine)};
    }
    Point placed(float u,float v) const noexcept {
        const auto p=point(u,v);
        return {p.x,p.y+lift,p.z+forward};
    }
    // The gold wedge rides a uniformly reduced copy of this same
    // surface. Its midpoint stays low in view. Only the displacement
    // from the centre rotates, keeping each tangent parallel to the
    // desktop HUD even when looking down. Use the physical client UV,
    // never the terrain sample or the projected desktop click.
    static constexpr Point neutralEmitter{0,.34f,.76f}; // right, down, forward in metres
    static constexpr float emitterScale=.082f;
    // Bound travel once for the whole near sheet. Clamping individual
    // points would introduce a ridge and a speed change near the edges.
    float handScale() const noexcept {
        const float flat=std::hypot(halfWidth,halfHeight*(1+bulge));
        const float extent=metres*(curve>0?
            std::sqrt(std::max(0.f,2.f-2.f*std::cos(angleX)/std::cosh(angleY*(1+bulge))))/curve:flat);
        return extent*emitterScale>.31f ? .31f/extent : emitterScale;
    }
    Point emitter(float u,float v,const Eye& left,const Eye& right) const noexcept {
        if(!(halfWidth>0 && u>=0 && u<=1 && v>=0 && v<=1))return neutralEmitter;
        // Use one head basis for both eyes, including canted displays.
        // Opposite quaternion signs can represent the same rotation.
        Eye head{};
        head.left=head.down=-1;head.right=head.up=1;
        float dot=0,sum=0;
        for(int i=0;i<4;++i)dot+=left.orientation[i]*right.orientation[i];
        for(int i=0;i<4;++i){
            const float a=left.orientation[i]+(dot<0?-1:1)*right.orientation[i];
            head.orientation[i]=a;sum+=a*a;
        }
        if(!(sum>.01f && std::isfinite(sum)))return neutralEmitter;
        const float norm=1/std::sqrt(sum);
        for(auto& a:head.orientation)a*=norm;
        float m[16]{};
        if(!eyePointMatrix({{1,1},1,0,.08f},head,m))return neutralEmitter;
        const auto p=point(u,v),c=point(.5f,.5f);
        const float motion=handScale();
        auto delta=[&](int i) {
            return motion*((p.x-c.x)*m[i]+(p.y-c.y)*m[i+4]+(p.z-c.z)*m[i+12]);
        };
        return {neutralEmitter.x+delta(0),neutralEmitter.y-delta(1),neutralEmitter.z+delta(3)};
    }
    // The same physical position seen from the sheet's own origin.
    Point local(Point p) const noexcept {return {p.x,p.y-lift,p.z-forward};}
    // A near control has the same client coordinates and bearing from
    // the seat. Scale the panel translations too, even on a tilted HUD.
    HudPlacement atRange(float ratio) const noexcept {
        HudPlacement out=*this;
        if(ratio>=.95f && ratio<1.f){
            out.metres*=ratio;
            out.forward*=ratio;
            out.lift*=ratio;
        }
        return out;
    }
    // True while a head at this position still has the sheet in front of it.
    bool before(Point p) const noexcept {
        p=local(p);
        const float spare=.1f*metres;
        const float ahead=p.z*cosine-p.y*sine;
        if(!(curve>0))return ahead<metres-spare;
        // The inside of the sphere that touches the sheet at its centre.
        // Someone behind the middle of that sphere has all of the sheet ahead.
        const float radius=metres/curve,middle=metres-radius;
        if(ahead<=middle)return true;
        return std::hypot(p.x,p.y+middle*sine,p.z-middle*cosine)<radius-spare;
    }
    // Only the eye offset is scaled back out of GW2's world-scale setting.
    bool matrix(const Eye& input,float scale,float out[16]) const noexcept {
        if(!(halfWidth>0 && halfHeight>0 && scale>0.f && std::isfinite(scale)))return false;
        Eye eye=input;
        for(auto& p:eye.position)p*=scale;
        eye.position[1]-=lift;
        eye.position[2]+=forward; // -Z is forward for an eye
        return eyePointMatrix({{1,1},1,0,.08f},eye,out);
    }
    // Project the exact contact. The near emitter is positioned separately.
    bool pointer(const Eye& input,float scale,float u,float v,float out[16]) const noexcept {
        float m[16]{};
        if(!(u>=0 && u<=1 && v>=0 && v<=1) || !matrix(input,scale,m))return false;
        constexpr float step=.001f;
        const Point p=point(u,v),l=point(u-step,v),r=point(u+step,v);
        const Point t=point(u,v-step),b=point(u,v+step);
        for(unsigned i=0;i<4;++i){
            auto project=[&](Point a){return a.x*m[i]+a.y*m[i+4]+a.z*m[i+12];};
            out[i]=(project(r)-project(l))/(4*step);
            out[i+4]=(project(t)-project(b))/(4*step);
            out[i+8]=0;
            out[i+12]=project(p)+m[i+8]-(2*u-1)*out[i]-(1-2*v)*out[i+4];
        }
        return true;
    }
};
} // namespace vr
