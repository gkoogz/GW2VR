#pragma once
#include "View.h"
#include <DirectXMath.h>
#include <algorithm>
#include <atomic>
#include <cmath>
#include <cstdint>

namespace vr {
// Area of an XR image plane inside the source camera's four side planes.
// Each point is at an axial distance from the actual eye, not the avatar.
// We clip a unit square in eye-image space, so perspective foreshortening
// in the source camera cannot weight the answer. No depth map is involved.
struct ConeOverlap {
    // Describes the existing camera controller. Never infer button
    // presses from pose, or read input on the stereo thread.
    // The first eight IDs are part of the existing world journal format.
    // Only append IDs. A stale or absent report remains Unknown.
    enum class Activity : uint8_t {Unknown, Still, Moving, Hold, HoldMoving, Turn, TurnMoving, Manual,
        Inactive, Panel, World, Pose, Modifier, Resuming, Count};
    static constexpr Activity activity(bool moving,bool grip,bool steering) noexcept {
        if(grip && steering) return moving?Activity::TurnMoving:Activity::Turn;
        if(grip) return moving?Activity::HoldMoving:Activity::Hold;
        return moving?Activity::Moving:Activity::Still;
    }
    struct Point { double u,v; };
    static float fraction(const Eye& eye,float horizontalTangent,float verticalTangent,float distance) noexcept {
        using namespace DirectX;
        const auto& q=eye.orientation;
        const auto& p=eye.position;
        const auto orientation=XMVectorSet(q[0],q[1],q[2],q[3]);
        if(!(std::abs(XMVectorGetX(XMVector4LengthSq(orientation))-1.f)<.002f) ||
            !(eye.left<eye.right && eye.down<eye.up && horizontalTangent>0.f &&
              verticalTangent>0.f && distance>0.f)) return -1.f;
        for(float t:{eye.left,eye.right,eye.up,eye.down,horizontalTangent,verticalTangent,distance,p[0],p[1],p[2]})
            if(!std::isfinite(t)) return -1.f;
        XMFLOAT3 x,y,z;
        const auto basis=XMMatrixRotationQuaternion(XMQuaternionNormalize(orientation));
        XMStoreFloat3(&x,basis.r[0]);
        XMStoreFloat3(&y,basis.r[1]);
        XMStoreFloat3(&z,basis.r[2]);
        Point a[10]{{0,0},{1,0},{1,1},{0,1}},b[10];
        Point* input=a;
        Point* output=b;
        int n=4;
        // XR forward is -Z. Inside each plane has positive signed distance.
        for(int plane=0;plane<4;++plane) {
            const double sign=(plane&1) ? -1. : 1.;
            const double h=plane<2 ? horizontalTangent : verticalTangent;
            const auto dot=[&](XMFLOAT3 v){return sign*(plane<2?v.x:v.y)-h*v.z;};
            const double ax=dot(x)*distance,ay=dot(y)*distance;
            const double c=dot({p[0],p[1],p[2]})-dot(z)*distance+ax*eye.left+ay*eye.down;
            const double du=ax*(double(eye.right)-eye.left),dv=ay*(double(eye.up)-eye.down);
            const auto side=[&](Point t){return c+du*t.u+dv*t.v;};
            int out=0;
            Point previous=input[n-1];
            double last=side(previous);
            for(int i=0;i<n;++i) {
                const Point current=input[i];
                const double value=side(current);
                if((last<0.)!=(value<0.)) {
                    const double t=last/(last-value);
                    output[out++]={previous.u+t*(current.u-previous.u),previous.v+t*(current.v-previous.v)};
                }
                if(value>=0.) output[out++]=current;
                previous=current;
                last=value;
            }
            // A half-plane adds at most one vertex to a convex polygon.
            if(out<3) return 0.f;
            n=out;
            std::swap(input,output);
        }
        double twiceArea=0.;
        for(int i=0,j=n-1;i<n;j=i++)
            twiceArea+=input[j].u*input[i].v-input[i].u*input[j].v;
        return float(std::clamp(.5*std::abs(twiceArea),0.,1.));
    }
    struct Reading {
        float close{-1.f},distant{-1.f};
        // Optical axis separation in radians and the fraction of the
        // central 40 x 40 degree field at 20 m. A negative value means
        // unavailable. Neither is a measurement of visible meshes.
        float angle{-1.f},centre{-1.f};
        bool valid() const {return close>=0.f && close<=1.f && distant>=0.f && distant<=1.f;}
        bool central() const {return valid() && angle>=0 && angle<=3.141593f && centre>=0 && centre<=1;}
    };
    static Reading measure(const Eye& eye,float h,float v) noexcept {
        Reading result{fraction(eye,h,v,5.f),fraction(eye,h,v,100.f)};
        if(!result.valid()) return result;
        // Work in the delivered scene's own camera space. A fresh game
        // yaw alone cannot tell us whether an older pair is aligned.
        const auto& q=eye.orientation;
        const auto sum=q[0]*q[0]+q[1]*q[1];
        const auto n=sum+q[2]*q[2]+q[3]*q[3];
        result.angle=std::acos(std::clamp(1.f-2.f*sum/n,-1.f,1.f));
        constexpr float half=.363970234f; // tan(20 degrees)
        if(eye.left<=-half && eye.down<=-half && eye.right>=half && eye.up>=half) {
            Eye centre=eye;
            centre.left=centre.down=-half;centre.right=centre.up=half;
            result.centre=fraction(centre,h,v,20.f);
        }
        return result;
    }
    static Reading both(Reading a,Reading b) noexcept {
        if(!a.valid() || !b.valid()) return {};
        Reading result{std::min(a.close,b.close),std::min(a.distant,b.distant)};
        if(a.central() && b.central()) {
            result.angle=std::max(a.angle,b.angle);
            result.centre=std::min(a.centre,b.centre);
        }
        return result;
    }
};
} // namespace vr
