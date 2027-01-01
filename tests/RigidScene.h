#pragma once
#include <cstdio>
#include <share.h>
#include "../src/LiveSwitch.h"
#include "DrawCamera.h"
#include "Snapshot.h"
#include "SceneEvidence.h"
#include "SurfaceMesh.h"
#include "WalkAnchor.h"
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstring>
#include <vector>

namespace vr::scenery {
// Camera space and world space here are left-handed and in metres.
// Do not retain a game resource, a mesh, or any part of a constant buffer.
struct Point {
    float x{},y{},z{};
    Point operator+(Point v) const noexcept {return {x+v.x,y+v.y,z+v.z};}
    Point operator-(Point v) const noexcept {return {x-v.x,y-v.y,z-v.z};}
    Point operator*(float n) const noexcept {return {x*n,y*n,z*n};}
    float dot(Point v) const noexcept {return x*v.x+y*v.y+z*v.z;}
    float norm2() const noexcept {return dot(*this);}
    Point cross(Point b) const noexcept {return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    static Point read(const float* p) noexcept {return {p[0],p[1],p[2]};}
    void write(float* p) const noexcept {p[0]=x;p[1]=y;p[2]=z;}
};
inline bool nearPoint(Point a,Point b,float metres) noexcept {
    return (a-b).norm2()<=metres*metres;
}
struct Rigid {
    Point x,y,z,p;
    static Rigid from(const good_render::Camera& camera) noexcept {
        const auto forward=Point::read(camera.front),up=Point::read(camera.up);
        return {up.cross(forward),up,forward,Point::read(camera.position)};
    }
    Point rotate(Point v) const noexcept {return x*v.x+y*v.y+z*v.z;}
    Point unrotate(Point v) const noexcept {return {v.dot(x),v.dot(y),v.dot(z)};}
    Point local(Point v) const noexcept {return unrotate(v-p);}
    Point world(Point v) const noexcept {return rotate(v)+p;}
    Rigid inverse() const noexcept {
        return {{x.x,y.x,z.x},{x.y,y.y,z.y},{x.z,y.z,z.z},unrotate(p)*-1.f};
    }
    Rigid then(const Rigid& destination) const noexcept {
        return {destination.rotate(x),destination.rotate(y),destination.rotate(z),destination.world(p)};
    }
    bool sameAxes(const Rigid& b,float epsilon) const noexcept {
        return nearPoint(x,b.x,epsilon) && nearPoint(y,b.y,epsilon) && nearPoint(z,b.z,epsilon);
    }
    bool agrees(const Rigid& b,float epsilon,float metres) const noexcept {
        return sameAxes(b,epsilon) && nearPoint(p,b.p,metres);
    }
    void write(good_render::Camera& c) const noexcept {
        // Write only to the private packet. The game camera used by
        // mouse steering, MumbleLink, and the game itself is unchanged.
        p.write(c.position);
        y.write(c.up);
        z.write(c.front);
        const float view[]={x.x,y.x,z.x,0,x.y,y.y,z.y,0,x.z,y.z,z.z,0,
                            -x.dot(p),-y.dot(p),-z.dot(p),1};
        std::memcpy(c.view,view,sizeof view);
        for(unsigned i=0;i<4;++i) for(unsigned j=0;j<4;++j) {
            double v=0;
            for(unsigned k=0;k<4;++k) v+=double(c.view[i*4+k])*c.projection[k*4+j];
            c.view_projection[i*4+j]=float(v);
        }
    }
};

// A matrix is a candidate only if its fourth coordinate really is
// perspective depth and z obeys this scene's calibrated clip equation.
// Rows are local axes expressed in view space. Matrix order, alignment,
// program identity and material name never decide the camera.
struct Placement {
    Rigid model{};
    Point scale{};
    static bool extract(const float* a,bool transpose,const ClipSource& clip,Placement& out) noexcept {
        auto read=[&](unsigned r,unsigned c){return a[transpose?4*c+r:4*r+c];};
        const float z=clip.zScale;
        const float b=read(3,2)-read(3,3)*z;
        if(!(std::abs(b-clip.zBias)<=.01f*std::abs(clip.zBias)+2.e-6f*std::abs(read(3,3)))) return false;
        // Recover the optical scale from the columns of a world
        // projection. For a uniformly scaled rotation the x/y/w columns
        // before projection are perpendicular and have the same length.
        // A tiny slope error can move a remote map origin by decimetres
        // and make the same matrix pass or fail as the camera turns.
        // Only refine a verified perspective close to the measured lens.
        Lens lens=clip.lens;
        const auto column=[&](unsigned c){return Point{read(0,c),read(1,c),read(2,c)};};
        const Point ux=column(0),vy=column(1),wz=column(3);
        const float xx=ux.norm2(),yy=vy.norm2(),ww=wz.norm2();
        const auto perpendicular=[](float dot,float a,float b){return dot*dot<=1.e-10f*a*b;};
        if(ww>1.e-12f && ww<1.e12f && xx>0 && yy>0 &&
           perpendicular(ux.dot(vy),xx,yy) && perpendicular(ux.dot(wz),xx,ww) && perpendicular(vy.dot(wz),yy,ww)) {
            const float tx=std::sqrt(ww/xx),ty=std::sqrt(ww/yy);
            if(std::abs(tx-lens.tanX)<.002f*lens.tanX && std::abs(ty-lens.tanY)<.002f*lens.tanY)
                lens={tx,ty};
        }
        Point v[3];float scale[3];
        for(unsigned i=0;i<3;++i) {
            const float w=read(i,3);
            if(!(std::abs(read(i,2)-w*z)<=.00003f*(1.f+std::abs(w)))) return false;
            v[i]={read(i,0)*lens.tanX,read(i,1)*lens.tanY,w};
            const float n=v[i].norm2();
            if(!(n>1.e-12f && n<1.e12f)) return false;
            scale[i]=std::sqrt(n);
            v[i]=v[i]*(1.f/scale[i]);
        }
        if(std::abs(v[0].dot(v[1]))>.0002f || std::abs(v[1].dot(v[2]))>.0002f ||
           std::abs(v[0].dot(v[2]))>.0002f) return false;
        const Point p{read(3,0)*lens.tanX/clip.unitsPerMeter,
                      read(3,1)*lens.tanY/clip.unitsPerMeter,read(3,3)/clip.unitsPerMeter};
        if(!(p.norm2()<1.e8f)) return false;
        out={{v[0],v[1],v[2],p},{scale[0],scale[1],scale[2]}};
        return true;
    }
    static constexpr unsigned searched=1024; // bytes, no projection lies deeper
    static bool read(const uint8_t* data,size_t bytes,const ClipSource& clip,Placement& out) noexcept {
        if(!data || bytes<64 || !clip.valid()) return false;
        const auto limit=std::min<size_t>(bytes,searched);
        for(size_t start=0;start+64<=limit;start+=16) {
            float matrix[16];
            std::memcpy(matrix,data+start,sizeof matrix);
            if(extract(matrix,false,clip,out) || extract(matrix,true,clip,out)) return true;
        }
        return false;
    }
    static bool read(const std::vector<uint8_t>& bytes,const ClipSource& clip,Placement& out) noexcept {
        return read(bytes.data(),bytes.size(),clip,out);
    }
    bool sameScale(const Placement& b) const noexcept {
        return nearPoint(scale,b.scale,.00005f*std::min({scale.x,scale.y,scale.z}));
    }
};

inline bool skinSemantic(const char* name) noexcept {
    return !_strnicmp(name,"BLENDIND",8) || !_strnicmp(name,"BLENDWEIGHT",11) ||
           !_strnicmp(name,"BONE",4) || !_strnicmp(name,"JOINT",5) || !_strnicmp(name,"SKIN",4);
}
// Reject ordinary vertex fields without five locale-dependent prefix scans.
// Only skip impossible ASCII prefixes. The original comparison still decides
// every potential match, including non-ASCII declarations and short names.
inline bool skinCandidate(const char* name) noexcept {
    const unsigned first=static_cast<unsigned char>(name[0]);
    if(first>=128)return skinSemantic(name);
    switch(first|32u) {
    case 'b': {
        const unsigned second=static_cast<unsigned char>(name[1]);
        if(second>=128)return skinSemantic(name);
        if((second|32u)=='l')return !_strnicmp(name,"BLENDIND",8) || !_strnicmp(name,"BLENDWEIGHT",11);
        return (second|32u)=='o' && !_strnicmp(name,"BONE",4);
    }
    case 's': return !_strnicmp(name,"SKIN",4);
    case 'j': return !_strnicmp(name,"JOINT",5);
    default: return false;
    }
}
inline bool skinned(const Snapshot& s) noexcept {
    if(switches::classifyLayout.on()) {
        for(const auto& a:s.layout)if(skinCandidate(a.semantic.c_str()))return true;
    } else {
        for(const auto& a:s.layout)if(skinSemantic(a.semantic.c_str()))return true;
    }
    return false;
}
inline bool rigidDraw(const Snapshot& s) noexcept {
    return !s.surfaceOnly && s.overlay==OverlayBlend::None && s.material && !s.material->refractive &&
           !s.material->screenInputs && s.vs && s.instanceCount==1 && !s.instanceStride &&
           s.instances.empty() && !skinned(s);
}

// A lookup hint, never evidence of placement. Do not use a raw pointer
// or the offset of a recycled buffer as a persistent object identity.
inline uint64_t signature(const Snapshot& s,bool includeVertices=true) noexcept {
    uint64_t h=uint64_t(s.stride)*31+s.triangles().size();
    auto add=[&](uint64_t n){h=(h^n)*1099511628211ull;};
    add(s.vertexRange()?s.vbBytes:s.vb.size());
    const auto sample=[&](const auto& bytes) {
        const auto size=bytes.size();
        add(size);
        for(size_t i=0;i<24 && i<size;++i) add(bytes[(size-1)*i/23]);
    };
    sample(s.triangles());sample(s.vs->code);
    if(includeVertices && !s.vb.empty()) sample(s.vb);
    return h?h:1;
}

// Independent rigid draws may carry the same camera or different model
// matrices. A single prop or a repeated foliage draw cannot steer either
// eye. Failure, ambiguity, or large changes preserve the reported camera.
struct Landmark {
    uint64_t key{};
    Placement placement{};
    unsigned draw{};
};
// A view-projection contains the pose used to draw this sample, even
// when the camera report describes an adjacent game frame. The full
// scene and the independent animation stream use the same geometric
// checks. Never infer a pose from the contents of a single prop.
struct ViewRegistration {
    struct Vote {
        Rigid pose;
        uint64_t key;
        uintptr_t program;
        Point anchor{};
    };
    // A game camera can also roll around its arm (impact, shake, etc.).
    // A few tenths of a degree is already several pixels near the edge.
    // When a full rigid rotation closes on the same pivot, use all three
    // axes from the draws. Never flatten the camera, move the eye or
    // learn the world scale from the offset of a tilted view.
    static bool turnAtPivot(const Rigid& reported,const Rigid& pose,const OrbitSample& orbit,Point residual) noexcept {
        const float tolerance=.004f+.00075f*std::min(orbit.reach,16.f);
        const auto nearLevel=[](const Rigid& r) {
            const float flat=r.z.x*r.z.x+r.z.z*r.z.z;
            return flat>.01f && r.x.y*r.x.y<.025f*.025f*flat;
        };
        return orbit.valid && orbit.reach>1 && residual.norm2()<=tolerance*tolerance &&
               !pose.sameAxes(reported,.00004f) && pose.agrees(reported,.125f,3.2f) &&
               nearLevel(reported) && nearLevel(pose);
    }
    // Resolve the metric scale near the avatar. A fractional depth-fit
    // error is multiplied by the distance to world zero. During a turn
    // the orbit radius can also change slightly, so prefer a measurement
    // from a frame whose camera and projection agree before correction.
    struct Metric {
        float units{};
        bool known(float source) const noexcept {
            return units>0 && std::abs(source-units)<.0015f*units;
        }
        bool adjust(Rigid& pose,const Rigid& reported,const OrbitSample& orbit,float source,
                    bool moving=false,unsigned votes=0) noexcept {
            const float reach=orbit.reach;
            if(!(reach>1 && source>0)) return false;
            const auto ref=reported.p+(reported.z-pose.z)*reach+(pose.x-reported.x)*orbit.side;
            const float q=pose.p.norm2();
            if(!(q>16)) return false;
            // During a long shake there may be no upright frame to calibrate
            // against yet. Trust this packet only if the *unfitted* camera
            // in native inches already agrees about the pivot. No latching.
            if(!known(source) && votes>=24 && std::abs(source-wholeInch(39.37f))<.00015f &&
               turnAtPivot(reported,pose,orbit,pose.p-ref)) return true;
            const float fit=ref.dot(pose.p)/q;
            // A step toward world zero can look exactly like a change
            // of scale. Retain a calibrated scale during locomotion.
            if(!(moving && known(source)) && std::abs(fit-1.f)<.0015f && pose.sameAxes(reported,.000015f) &&
               nearPoint(pose.p*fit,ref,.0015f))
                units=source/fit;
            const float ratio=known(source) ? source/units : fit;
            if(std::abs(ratio-1.f)<.0015f) pose.p=pose.p*ratio;
            return known(source);
        }
    };
    static Point axis(Point v) noexcept {
        if(std::abs(v.x)>.865f) return {std::copysign(1.f,v.x),0,0};
        if(std::abs(v.y)>.865f) return {0,std::copysign(1.f,v.y),0};
        if(std::abs(v.z)>.865f) return {0,0,std::copysign(1.f,v.z)};
        return {};
    }
    // Collect the broader candidates before the vote. An adjacent
    // camera report during a quick turn can miss by more than 7 deg.
    // The nearest signed axis is still unique inside this window.
    static bool plausible(const Rigid& pose,const Rigid& reported,bool wide=false) noexcept {
        return pose.agrees(reported,wide?.5f:.125f,wide?12.f:3.2f) &&
               nearPoint(pose.x.cross(pose.y),pose.z,.0006f);
    }
    static bool consensus(std::vector<Vote>& votes,bool global,Rigid& pose,unsigned& count) {
        std::sort(votes.begin(),votes.end(),[](const Vote& a,const Vote& b){return a.key<b.key;});
        const auto end=std::unique(votes.begin(),votes.end(),[](auto& a,auto& b){return a.key==b.key;});
        const auto n=unsigned(end-votes.begin());
        if(n<(global?4u:8u)) return false;
        // Majority vote without quadratic pairwise comparisons.
        int support=0;
        Rigid leader;
        const float angle=global?.00012f:.0004f;
        const float metres=global?.012f:.025f;
        for(auto i=votes.begin();i!=end;++i) {
            if(!support) leader=i->pose;
            support+=i->pose.agrees(leader,angle,metres)?1:-1;
        }
        if(!support) return false;
        uintptr_t first=0;
        bool diverse=false;
        unsigned agreed=0;
        Point distinct[3]{};
        unsigned origins=0;
        Rigid mean{};
        for(auto i=votes.begin();i!=end;++i) if(i->pose.agrees(leader,angle,metres)) {
            if(!first) first=i->program;
            if(first!=i->program) diverse=true;
            if(!global && origins<3) {
                bool separate=true;
                for(unsigned j=0;j<origins;++j)
                    if(nearPoint(distinct[j],i->anchor,2.f)) separate=false;
                if(separate) distinct[origins++]=i->anchor;
            }
            const float w=1.f/float(++agreed);
            mean.x=mean.x+(i->pose.x-mean.x)*w;
            mean.y=mean.y+(i->pose.y-mean.y)*w;
            mean.z=mean.z+(i->pose.z-mean.z)*w;
            mean.p=mean.p+(i->pose.p-mean.p)*w;
        }
#ifdef GW2VR_RIG
        // Rig only: why the comparison with the last scene gives no answer.
        if(!global) {
            static FILE* log=nullptr;static unsigned lines=0;
            if(!log) log=_fsopen("D:/GW2VR/Claude/swarm/scratch/motion/relative.txt","w",_SH_DENYNO);
            if(log && ++lines<6000) {
                std::fprintf(log,"%u votes, %u agree, %u places, programs differ %d, first places",n,agreed,origins,int(diverse));
                unsigned shown=0;
                for(auto i=votes.begin();i!=end && shown<4;++i,++shown) std::fprintf(log," (%.2f %.2f %.2f | pose %.3f %.3f %.3f)",i->anchor.x,i->anchor.y,i->anchor.z,i->pose.p.x,i->pose.p.y,i->pose.p.z);
                std::fputc('\n',log);std::fflush(log);
            }
        }
#endif
        // Many different draw calls can be submeshes of a single
        // rigid actor. A moving actor cannot register the whole scene.
        if(!diverse || agreed<(global?4u:8u) || agreed*4<n*3 || (!global && origins<3)) return false;
        // Keep the camera orthonormal before computing its inverse.
        mean.z=mean.z*(1.f/std::sqrt(mean.z.norm2()));
        mean.x=mean.y.cross(mean.z);
        mean.x=mean.x*(1.f/std::sqrt(mean.x.norm2()));
        mean.y=mean.z.cross(mean.x);
        pose=mean;
        count=agreed;
        return true;
    }
    static void project(std::vector<Vote>& votes,const Rigid& reported,
                        const Rigid& local,uint64_t key,uintptr_t program) {
        if(reported.p.norm2()<=16.f || !program) return;
        // A world projection maps the world axes to a signed permutation.
        // Infer it afresh, including on a map change or a new program.
        const auto world=local.then(reported);
        const Rigid basis{axis(world.x),axis(world.y),axis(world.z),{}};
        const auto pose=local.inverse().then(basis);
        if(plausible(pose,reported,true)) votes.push_back({pose,key,program});
    }
    static bool apply(const Rigid& reported,const Rigid& pose,const OrbitSample& orbit,
                      bool direct,bool calibrated,Registration& stats,good_render::Camera& camera,Point step={},
                      const WalkAvatar::View* previous=nullptr,bool swept=true,[[maybe_unused]] const float* way=nullptr) noexcept {
        const float reach=orbit.reach;
        const auto pivot=reported.p+reported.z*reach-reported.x*orbit.side;
        const auto other=pose.p+pose.z*reach-pose.x*orbit.side;
        const float radians=std::sqrt((pose.z-reported.z).norm2());
        // Only a direct world vote with an independent scale measurement
        // and many distinct bindings can pass the wider gate. A relative
        // match to moving submeshes can never do so. Keep the pivot fixed
        // across the turn, allowing the arm to shorten along the view
        // direction as GW2 interpolates between samples.
        const bool wide=direct && calibrated && stats.inliers>=12;
        if(step.norm2()>0 && direct) stats.travel.measured=1;
        auto shift=other-pivot;
        // The camera report can lead or trail the draw by one tick.
        // A translating pivot needs an independently measured step in
        // that direction. Do not widen the static gate or let relative
        // landmarks, crowd movement or a nearby prop move the camera.
        bool translated=false;
        bool segment=false;
        if(wide && step.norm2()>0) {
            const auto movement=step*(step.dot(shift)<0?-1.f:1.f);
            const auto residual=shift-movement;
            const float error=.004f+.18f*std::sqrt(step.norm2());
            const float along=residual.dot(pose.z);
            const auto across=residual-pose.z*along;
            if(residual.norm2()<shift.norm2() && across.norm2()<=error*error &&
               std::abs(along)<=error+std::min(.65f,reach*radians*.14f)) {
                shift=residual;
                translated=true;
            } else {
                // A render tick may fall between two avatar reports. Test
                // the pivot against the *line* swept by the measured step.
                // The fit validates the draw's camera. Never move the eyes,
                // extrapolate an avatar or snap the view to a fixed step.
                // Require close cross-track agreement independent of the
                // turn angle. A pure arm change cannot justify lateral drift.
                const float fraction=shift.dot(step)/step.norm2();
                const auto offLine=shift-step*fraction;
                const float tolerance=.003f+std::min(.007f,.04f*std::sqrt(step.norm2()));
                if(std::abs(fraction)<=1.65f && offLine.norm2()<=tolerance*tolerance &&
                   (step*fraction).norm2()>.004f*.004f && shift.norm2()<=.60f*.60f) {
                    shift=offLine;
                    translated=true;
                    segment=true;
                }
            }
        }
        const bool pivotTurn=wide && swept && stats.inliers>=24 && turnAtPivot(reported,pose,orbit,shift);
        const bool orientation=pivotTurn || std::abs(pose.x.y-reported.x.y)<.001f;
        const float travel=wide ? shift.dot(pose.z) : 0.f;
        const auto lateral=shift-pose.z*travel;
        const float allowance=.012f+std::min(.085f,radians*reach*.35f);
        const bool plausibleArm=(translated || radians>(direct?.000035f:.0005f)) &&
             std::abs(travel)<=allowance+std::min(.65f,reach*radians*.14f) &&
             lateral.norm2()<=allowance*allowance;
        // Collision, stairs or an abrupt direction change can invalidate
        // the straight-step model. The independently reported last view
        // must agree in position *and* rotation with this packet's own
        // world matrices. A previous camera never replaces current data.
        const bool earlier=wide && previous && previous->valid && !pose.agrees(reported,.00004f,.004f);
        const bool last=earlier && nearPoint(pose.p,Point::read(previous->p),.002f) &&
             nearPoint(pose.z,Point::read(previous->forward),.00004f) &&
             nearPoint(pose.y,Point::read(previous->up),.00004f);
        const bool prior=!plausibleArm && last;
        // His step already explained these draws: the walk, left as it was.
        const bool walked=plausibleArm && translated;
        // The camera also moves without a step of his: he jumps on the spot,
        // it settles after he stopped, or the wheel moves it. A step is a way
        // along the ground only. A render tick between two camera reports
        // then lies on the straight way from the last report to this one,
        // and its axes lie as far between theirs (the head turns the game
        // camera a little in every frame). As above the fit validates the
        // draw's own camera. Nothing is extrapolated and a view beside that
        // way stays refused. Not swept: the other view is a second report of
        // the same tick, which the draws match in every component or not at
        // all.
        float part=0;
        bool between=false;
        if(swept && earlier && !last && !walked) {
            const auto from=Point::read(previous->p),way=reported.p-from;
            const auto front=Point::read(previous->forward),up=Point::read(previous->up);
            const auto turnFront=reported.z-front,turnUp=reported.y-up;
            const float length2=way.norm2();
            if(length2>.004f*.004f && length2<=.60f*.60f && turnFront.norm2()<=.03f*.03f && turnUp.norm2()<=.03f*.03f) {
                part=(pose.p-from).dot(way)/length2;
                const float tolerance=.003f+std::min(.007f,.04f*std::sqrt(length2));
                between=part>0 && part<1 && (pose.p-from-way*part).norm2()<=tolerance*tolerance &&
                    nearPoint(pose.z,front+turnFront*part,.0002f) && nearPoint(pose.y,up+turnUp*part,.0002f);
            }
            // Also a long way: a wall pushed the camera, the head turned
            // quickly, the frame was slow. The camera then runs on an arc and
            // its arm changes, so position and view each have a share of the
            // way of their own, and both must lie on it. In 79 refused cameras
            // of one session every one lay between the reports, 75 within
            // these bounds; a camera as wrong as the report passes in 9%.
            // Where the view is the report's and only the place lags behind, 670
            // cameras of three recordings lay up to 0.24 of the way beside it.
            if(!between && switches::longWay.on() && length2>.004f*.004f && length2<=64.f && turnFront.norm2()<=.35f*.35f) {
                const float metres=std::sqrt(length2),turn2=turnFront.norm2(),turned=std::sqrt(turn2);
                const float place=(pose.p-from).dot(way)/length2;
                const float view=turned>.0003f?(pose.z-front).dot(turnFront)/turn2:0.f;
                const float spare=.002f/std::max(metres,.002f),spareView=.0003f/std::max(turned,.0003f);
                const float beside=.008f+(stats.inliers>=24?.3f:.13f)*metres+.19f*reach*turn2,off=.0002f+.19f*turn2;
                between=place>-spare && place<1+spare && view>-spareView && view<1+spareView &&
                    (pose.p-from-way*place).norm2()<=beside*beside &&
                    nearPoint(pose.z,front+turnFront*view,off) &&
                    nearPoint(pose.y,up+turnUp*std::clamp(view,0.f,1.f),off+.0002f+.3f*turn2);
                if(between) part=std::clamp(place,0.f,1.f);
            }
        }
#ifdef GW2VR_RIG
        // Rig only: every camera the draws disagree with, taken or refused, with
        // the two reports it should lie between. For scratch/motion/hops.py.
        if(direct && calibrated && swept && !pose.agrees(reported,.0008f,.02f)) {
            static FILE* log=nullptr;static unsigned lines=0;
            if(!log) log=_fsopen("D:/GW2VR/Claude/swarm/scratch/motion/hops.txt","w",_SH_DENYNO); // readable while the game runs
            if(log && lines<20000) {
                ++lines;
                const bool sure=switches::longWay.on() && stats.inliers>=24 && radians>.0005f;
                const bool taken=reach>1.f && plausible(pose,reported,wide) && (plausibleArm || prior || between || sure || pivotTurn) && orientation;
                std::fprintf(log,"%d %d %d %d %d %u %.3f",int(taken),int(plausibleArm),int(prior),int(between),int(plausible(pose,reported,wide)),stats.inliers,reach);
                auto put=[&](const Point& a) {std::fprintf(log," %.5f %.5f %.5f",a.x,a.y,a.z);};
                put(reported.p);put(reported.z);put(reported.y);put(pose.p);put(pose.z);put(pose.y);put(step);
                if(previous && previous->valid) {std::fprintf(log," 1");put(Point::read(previous->p));put(Point::read(previous->forward));put(Point::read(previous->up));put(Point::read(previous->travel));}
                else std::fprintf(log," 0");
                // His own way since the last picture, also when no last report is kept.
                std::fprintf(log," %d %d %.4f %.4f %.4f",int(switches::longWay.on()),int(switches::doubleReport.on()),way?way[0]:0.f,way?way[1]:0.f,way?way[2]:0.f);
                std::fputc('\n',log);std::fflush(log);
            }
        }
#endif
        // The measured camera is read from the matrices the game drew this very
        // picture with. Where so many different draws agree on it to twelve
        // millimetres it is the camera of the picture, and the report is what
        // is wrong, whatever a wall or a slow frame did in between. (A wall
        // moves the pivot and the arm by different shares: one in five long
        // ways left the bounds above.) Still upright and within reach.
        // Only where the view differs as well: a wrong scale of the world shifts
        // the measured camera, with every draw agreeing, but never turns it.
        const bool certain=!pivotTurn && !plausibleArm && !prior && !between && switches::longWay.on() && swept && wide && stats.inliers>=24 && radians>.0005f;
        if(certain && previous && previous->valid) {
            const auto from=Point::read(previous->p),way=reported.p-from;
            part=way.norm2()>.004f*.004f?std::clamp((pose.p-from).dot(way)/way.norm2(),0.f,1.f):1.f;
        } else if(certain) part=1;
        const bool witnessed=plausibleArm || prior || between || certain || pivotTurn;
        if(!(reach>1.f && plausible(pose,reported,wide) && witnessed && orientation)) {
            stats.refusal=!(reach>1.f && plausible(pose,reported,wide)) ? 1 : witnessed ? 2 :
                !(step.norm2()>0) ? 3 : !translated ? 4 : 5;
            if(stats.travel.measured) {
                if(pose.agrees(reported,.00004f,.004f)) stats.travel.aligned=1;
                else stats.travel.rejected=1;
            }
            return false;
        }
        stats.travel.translated=translated;
        stats.travel.segment=segment || between;
        stats.travel.previous=prior || between;
        stats.corrected=1;
        stats.refusal=0;
        // The draws of a tick between two reports, or of the last one, show
        // him where he was then: back by the rest of his own way, a jump or
        // a fall included. The camera was told apart by its own report, so
        // this is his place in these draws and not a guess along a step.
        // Also where a turn of the camera would have explained them alone:
        // the head turns it a little in every frame.
        stats.behind=between || (last && !walked) || (certain && previous && previous->valid);
        (stats.behind ? Point::read(previous->travel)*(part-1.f) : translated ? other-pivot-shift : Point{}).write(stats.pivot);
        (other-pivot).write(stats.slip);
        stats.displacement=std::sqrt((pose.p-reported.p).norm2());
        stats.degrees=2*std::asin(.5f*radians)*57.29578f;
        pose.write(camera);
        return true;
    }
};

// A world drawn at the moment of an earlier report shows him where he was then.
// Its camera is set back to that moment, and so must be the feet its parts are
// put on the seat by, or they stand behind the body by that way. He was carried
// with the pivot of the camera, unless a wall or the wheel moved it as well:
// further than he can have come. Then it is his own way back to that report.
inline void seatWithDraws(WalkAvatar& avatar,const Registration& fit) noexcept {
    if(!fit.corrected || !avatar.valid) return;
    const auto slip=Point::read(fit.slip);
    const auto back=slip.norm2()<=avatar.room*avatar.room ? slip : fit.behind ? Point::read(fit.pivot) : Point{};
    (Point::read(avatar.position)+back).write(avatar.position);
}

class CameraFit : private ViewRegistration {
    using Entry=Landmark;
    Metric metric_{};
    std::vector<Entry> anchors_,working_;
    std::vector<Point> actors_;
    std::vector<Vote> absolute_,relative_;
    Point lastAvatar_{};
    unsigned seq_{},corrected_{};
    uint64_t time_{};
    bool doubtful_{}; // landmarks were placed with a disputed camera
    static bool keyLess(const Entry& a,const Entry& b) {return a.key<b.key;}
    const Entry* unique(uint64_t key) const {
        auto i=std::lower_bound(anchors_.begin(),anchors_.end(),Entry{key,{}},keyLess);
        if(i==anchors_.end() || i->key!=key || (i+1!=anchors_.end() && (i+1)->key==key)) return nullptr;
        return &*i;
    }
public:
    // The full scene has the opaque report. Its ticket belongs to the
    // closing world callback, whose camera may have moved during effects.
    static bool sameReport(const good_render::Camera& opaque,const Calibration& source,
                           const good_render::Moment& end) noexcept {
        return end.moment==good_render::MOMENT_WORLD_FINISHED && end.camera && !end.map &&
               end.width==source.width && end.height==source.height && end.z_far==source.zFar &&
               std::memcmp(&opaque,end.camera,sizeof opaque)==0;
    }
    static void publish(const DrawCamera::Ticket& view,const good_render::Camera& camera,
                        const Registration& fit,bool same) noexcept {
        if(!view)return;
        if(fit.corrected || (same && fit.aligned && !fit.conflict))
            view->publish(camera,fit.corrected!=0);
        else view->note(DrawCamera::Miss::Scene);
    }
    void reset() noexcept {
        seq_=corrected_=0;time_=0;metric_={};doubtful_=false;
        anchors_.clear();working_.clear();absolute_.clear();relative_.clear();actors_.clear();
    }
    const std::vector<Point>& actors() const noexcept {return actors_;}
    const std::vector<Landmark>& landmarks() const noexcept {return anchors_;}
    Registration update(good_render::Camera& camera,const WalkAvatar& avatar,
                        const std::vector<Snapshot>& draws,const SurfaceMesh& mesh,
                        unsigned sequence,uint64_t now) {
        Registration stats;
        const Point feet=Point::read(avatar.position);
        if(!sequence || sequence!=seq_+1 || now<time_ || now-time_>400 || !nearPoint(feet,lastAvatar_,6.f)) reset();
        seq_=sequence;time_=now;lastAvatar_=feet;
        working_.clear();absolute_.clear();relative_.clear();actors_.clear();
        const auto reported=Rigid::from(camera);
        if(!avatar.valid || !nearPoint(reported.x.cross(reported.y),reported.z,.001f)) {
            reset();
            return stats;
        }
        float sourceUnits=0;
        for(const auto& part:mesh.parts) {
            if(part.draw>=draws.size()) continue;
            const auto& s=draws[part.draw];
            // A skeleton can veto nearby accessories. It never votes
            // for the scene transform or becomes scenery itself. Check the
            // entire bounded source packet, even beyond the rigid vote
            // budget. Many draws may be parts of just one character.
            if(skinned(s)) {
                Placement local;
                if(Placement::read(s.cb,part.source,local))
                    actors_.push_back(local.model.p);
                continue;
            }
            if(stats.examined>=1536 || !rigidDraw(s) || s.triangles().size()<12) continue;
            ++stats.examined;
            Placement local;
            if(!Placement::read(s.cb,part.source,local)) continue;
            ++stats.matrices;
            const auto key=signature(s);
            working_.push_back({key,local,part.draw});
            if(s.transientGeometry) continue;
            const auto program=reinterpret_cast<uintptr_t>(s.vs.get());
            project(absolute_,reported,local.model,key,program);
            if(!sourceUnits && !absolute_.empty()) sourceUnits=part.source.unitsPerMeter;
            // Model-relative matrices vote by recovering the same model
            // in the preceding scene. Repeated shapes cannot vote twice.
            if(const auto* anchor=doubtful_?nullptr:unique(key);anchor && local.sameScale(anchor->placement)) {
                const auto pose=local.model.inverse().then(anchor->placement.model);
                if(plausible(pose,reported)) relative_.push_back({pose,key,program,anchor->placement.model.p});
            }
        }
        stats.absolute=unsigned(absolute_.size());
        stats.relative=unsigned(relative_.size());
        Rigid chosen=reported,absolute,relative;
        unsigned a=0,b=0;
        const bool direct=consensus(absolute_,true,absolute,a);
        const bool matched=consensus(relative_,false,relative,b);
        const auto orbit=OrbitSample::read(camera.position,camera.front,avatar.position);
        const auto step=Point::read(avatar.step);
        stats.travel.moving=avatar.moving || step.norm2()>0;
        const bool calibrated=direct && orbit.valid &&
            metric_.adjust(absolute,reported,orbit,sourceUnits,stats.travel.moving!=0,a);
        if((direct || (matched && corrected_<3)) && orbit.valid && orbit.reach>1.f &&
           !(direct && matched && !absolute.agrees(relative,.0008f,.065f))) {
            const auto& proposal=direct?absolute:relative;
            stats.inliers=direct?a:b;
            if(apply(reported,proposal,orbit,direct,calibrated,stats,camera,step,&avatar.previous,true
#ifdef GW2VR_RIG
                ,avatar.way
#endif
                ))
                chosen=proposal;
        }
#ifdef GW2VR_RIG
        const auto away=(absolute.p-chosen.p);
        const float measured[8]{direct?1.f:matched?2.f:0.f,
            direct?std::sqrt((absolute.z-chosen.z).norm2())*57.29578f:0.f,direct?std::sqrt(away.norm2()):0.f,
            direct?std::sqrt((absolute.z-reported.z).norm2())*57.29578f:0.f,orbit.reach,sourceUnits,metric_.units,
            matched?std::sqrt((relative.z-chosen.z).norm2())*57.29578f:-1.f};
        std::copy_n(measured,8,stats.check);
#endif
        // Scale errors grow with the distance to world zero. Compare positions
        // only with a calibrated scale, and require more than landmarks from
        // the preceding scene in favour of either view.
        doubtful_=direct && !stats.corrected && orbit.valid && orbit.reach>1.f &&
            !(matched && relative.agrees(reported,.0035f,.05f)) &&
            !absolute.agrees(reported,.0035f,calibrated?.05f:1.e6f);
        stats.conflict=doubtful_;
        // Match the animation path's independent, current-frame proof.
        // A conflicting relative vote leaves inliers at zero above.
        stats.aligned=!stats.corrected && !stats.conflict && direct && calibrated && stats.inliers>=12 &&
                      absolute.agrees(reported,.00004f,.004f);
#ifdef GW2VR_FRAME_AUDIT
        if(sequence<=600 && GetFileAttributesA(GW2VR_AUDIT_DIR "motion-survey")!=INVALID_FILE_ATTRIBUTES) {
            FILE* fit=nullptr;
            if(!fopen_s(&fit,GW2VR_AUDIT_DIR "fit.tsv","a") && fit) {
                const auto clip=mesh.parts.empty()?ClipSource{}:mesh.parts[0].source;
                auto detail=[&](const Rigid& pose) {
                    const auto q=reported.local(pose.p);
                    const auto v=reported.unrotate(pose.z);
                    const auto offset=q+(v-Point{0,0,1})*orbit.reach;
                    std::fprintf(fit,"\t%.7f\t%.7f\t%.7f\t%.7f\t%.7f\t%.7f\t%.7f\t%.7f",
                        std::atan2(v.x,v.z)*57.29578f,v.y*57.29578f,q.x,q.y,q.z,offset.x,offset.y,offset.z);
                };
                std::fprintf(fit,"%u\t%llu\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%u\t%.8f\t%.8f\t%.9g\t%.9g\t%.8f\t%.8f\t%.8f\t%.8f",
                    sequence,now,stats.examined,stats.matrices,stats.absolute,stats.relative,a,b,
                    stats.inliers,stats.corrected,clip.unitsPerMeter,clip.lens.tanX,clip.zScale,clip.zBias,
                    std::atan2(reported.z.x,reported.z.z)*57.29578f,reported.z.y,orbit.reach,reported.z.norm2());
                detail(direct?absolute:reported);
                detail(matched?relative:reported);
                std::fprintf(fit,"\n");
                std::fclose(fit);
            }
        }
#endif
        corrected_=stats.corrected && !direct?corrected_+1:0;
        for(auto& e:working_) e.placement.model=e.placement.model.then(chosen);
        std::sort(working_.begin(),working_.end(),keyLess);
        anchors_.swap(working_);
        for(auto& p:actors_) p=chosen.world(p);
        actors_.erase(std::remove_if(actors_.begin(),actors_.end(),[](Point p){return p.norm2()<.0625f;}),actors_.end());
        std::sort(actors_.begin(),actors_.end(),[](Point a,Point b){
            if(a.x!=b.x) return a.x<b.x;
            return a.y==b.y?a.z<b.z:a.y<b.y;
        });
        actors_.erase(std::unique(actors_.begin(),actors_.end(),[](Point a,Point b){
            return a.x==b.x && a.y==b.y && a.z==b.z;
        }),actors_.end());
        return stats;
    }
};
} // namespace vr::scenery
