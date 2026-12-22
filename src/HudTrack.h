#pragma once
#include "HudFrame.h"
#include "Observer.h"
#include <array>
#include <cmath>

namespace vr {
// Keep a native name, its decorations and auxiliary lines on the same
// billboard. All bounds still address the unmodified, current artwork.
// No characters, text or images are stored between updates.
class HudTrack {
    static constexpr unsigned limit=192;
    using Label=WorldCaption;
    struct Group {
        unsigned lead{};
        Label::Contact contact{};
        float depth{};
        Label::Sight sight{};
    };
    // Adjacent rows alone are not evidence. Separate native components
    // must also share essentially the exact range supplied by the game.
    static bool companion(const Label& a,const Label& b) noexcept {
        if(std::abs(a.metres-b.metres)>.0025f)return false;
        const float h=float(std::max(a.bottom-a.top,b.bottom-b.top));
        const float gap=std::max(float(a.top)-b.bottom,float(b.top)-a.bottom);
        const float x=std::abs(a.contact.x-b.contact.x);
        if(gap>h*.75f)return false;
        if(x<=std::max(3.f,h*.5f))return true;
        // Separate pieces of a line (a guild tag, suffix or badge)
        // can have very different widths despite a common baseline.
        const unsigned narrow=std::min(a.right-a.left,b.right-b.left);
        const unsigned large=std::max(a.right-a.left,b.right-b.left);
        const float lateral=std::max(float(a.left)-b.right,float(b.left)-a.right);
        const bool inlineText=std::abs(a.metres-b.metres)<.0002f &&
            std::abs(float(a.bottom)-b.bottom)<=2 && std::abs(float(a.top)-b.top)<=2;
        return (inlineText || (gap<=-h*.33f && narrow<=1.8f*h && large>=2*narrow)) &&
               lateral>=-h*.25f && lateral<=.65f*h;
    }
    // If the visibility test is anchored lower than the printed
    // name, its error is proportional to the vertical component of
    // the camera forward vector. For this ray the world point is
    // P(h) = point + h*slope. Estimate h from two different views,
    // without a model, a rig, an actor ID or a prescribed height.
    using Sight=Label::Sight;
    static Sight sight(const HudFrame& f,const Label::Contact& p,float z) noexcept {
        Sight s{};
        const auto& c=f.camera;
        const float x=(2*p.x/f.width-1)*f.lens.tanX;
        const float y=(1-2*p.y/f.height)*f.lens.tanY;
        for(int i=0;i<3;i++){
            const int j=(i+1)%3,k=(i+2)%3;
            const float right=c.up[j]*c.front[k]-c.up[k]*c.front[j];
            const float ray=c.front[i]+right*x+c.up[i]*y;
            s.point[i]=c.position[i]+ray*z;
            s.slope[i]=ray*c.front[1];
        }
        s.time=f.time;
        return s;
    }
    static float estimate(const Sight& now,const Sight& ref,float z,float pixel) noexcept {
        if(!ref.time || ref.time>=now.time || now.time-ref.time>850)return 0;
        float r2=0,b2=0,rb=0;
        for(int i=0;i<3;i++){
            const float r=now.point[i]-ref.point[i],b=now.slope[i]-ref.slope[i];
            r2+=r*r;b2+=b*b;rb+=r*b;
        }
        // Nearly identical views do not constrain the height. Independent
        // motion usually has a large residual perpendicular to the lever.
        if(!(b2>.0004f && r2>std::max(.0009f,4*pixel*pixel) && rb<0))return 0;
        const float h=-rb/b2;
        const float residual=std::max(0.f,r2+h*rb);
        const float tolerance=std::clamp(4*pixel,.025f,.16f);
        if(!(h>.3f && h<std::min(12.f,z*1.5f) && residual<tolerance*tolerance &&
             residual<.19f*r2))return 0;
        return h;
    }
    static void update(Sight& now,const Sight& prior,float fit,float& z,Label::Contact& p,const HudFrame& f,float seconds) noexcept {
        const auto time=now.time;
        if(prior.time && time>prior.time && time-prior.time<580){
            float moved=0;
            for(int i=0;i<3;i++){
                const float r=(now.point[i]-prior.point[i])+prior.goal*(now.slope[i]-prior.slope[i]);
                moved+=r*r;
            }
            // Keep a baseline long enough to distinguish perspective
            // from raster rounding. Moving actors get a fresh baseline.
            if(fit || moved<.0144f)now=prior;
        }
        now.goal=prior.goal;
        if(fit)now.goal=prior.goal ? prior.goal+.25f*(fit-prior.goal):fit;
        // Retain continuity at acquisition in world coordinates. A
        // scalar depth residual rotates with the source camera and
        // sweeps a stationary name sideways as the camera orbits.
        const float retain=std::exp(-std::min(seconds,.04f)/.64f);
        const auto& c=f.camera;
        float x=0,y=0,d=0;
        for(int i=0;i<3;i++){
            const int j=(i+1)%3,k=(i+2)%3;
            const float right=c.up[j]*c.front[k]-c.up[k]*c.front[j];
            now.drift[i]=(prior.drift[i]-prior.slope[i]*(now.goal-prior.goal))*retain;
            x+=right*now.drift[i];
            y+=c.up[i]*now.drift[i];
            d+=c.front[i]*now.drift[i];
        }
        const float change=c.front[1]*now.goal+d;
        if(z+change<=.25f || std::abs(change)>z*.5f){
            now.offset=now.goal=now.du=now.dv=0;
            for(auto& v:now.drift)v=0;
            return;
        }
        z+=change;
        now.offset=d;
        now.du=(x*.5f*f.width/f.lens.tanX-(p.x-.5f*f.width)*d)/z;
        now.dv=(-y*.5f*f.height/f.lens.tanY-(p.y-.5f*f.height)*d)/z;
        p.dx=now.du;p.dy=now.dv;
    }
    struct Prediction {float x,y,z;const Label* previous;bool used;};
    static unsigned predict(const HudFrame& f,const HudFrame* prev,
                            std::array<Prediction,limit>& out) noexcept {
        if(!prev || !f.generation || f.generation!=prev->generation ||
           !prev->time || f.time<=prev->time || f.time-prev->time>105 ||
           prev->width!=f.width || prev->height!=f.height ||
           !f.lens.valid() || !prev->lens.valid() ||
           prev->nativeLabels>limit || prev->nativeLabels>prev->labels.size())return 0;
        CameraDelta d{};
        if(!relativeCamera(prev->camera,f.camera,d) ||
           std::hypot(d.translation[0],d.translation[1],d.translation[2])>5)return 0;
        unsigned n=0;
        for(unsigned i=0;i<prev->nativeLabels;i++){
            const auto& a=prev->labels[i];
            const auto& p=a.contact;
            if(!a.region || !p.present())continue;
            const float range=a.metres-a.sight.offset;
            const float x=(2*(p.x+p.dx-a.sight.du)/f.width-1)*prev->lens.tanX*range;
            const float y=(1-2*(p.y+p.dy-a.sight.dv)/f.height)*prev->lens.tanY*range;
            auto coord=[&](unsigned j) {
                return d.translation[j]+x*d.rotation[j]+y*d.rotation[j+3]+range*d.rotation[j+6];
            };
            const float z=coord(2);
            if(!(z>.25f && z<10000.f))continue;
            const float u=(1+coord(0)/(f.lens.tanX*z))*.5f*f.width;
            const float v=(1-coord(1)/(f.lens.tanY*z))*.5f*f.height;
            if(!std::isfinite(u) || !std::isfinite(v))continue;
            out[n++]={u,v,z,&a,false};
        }
        return n;
    }
public:
    static void stabilize(HudFrame& f,const HudFrame* prev) noexcept {
        if(!f.nativeLabels || f.nativeLabels>limit || f.nativeLabels>f.labels.size())return;
        std::array<Group,limit> groups{};
        std::array<unsigned,limit> part{};
        unsigned count=0;
        for(unsigned i=0;i<f.nativeLabels;++i){
            auto& a=f.labels[i];
            if(!a.contact.present())a.contact={.5f*(a.left+a.right),float(a.bottom)};
            unsigned k=count;
            for(unsigned j=0;j<i;++j){
                if(companion(a,f.labels[j])){k=part[j];break;}
            }
            if(k==count)groups[count++].lead=i;
            auto& g=groups[k];
            const auto& lead=f.labels[g.lead];
            // A fill can be wider than a short name or shrink as health
            // drops. Use the same text key and centre throughout the hit.
            const bool letter=a.kind==Label::Kind::Text;
            const bool wasLetter=lead.kind==Label::Kind::Text;
            if(letter!=wasLetter ? letter:a.right-a.left>lead.right-lead.left)g.lead=i;
            g.contact.y=std::max(g.contact.y,a.contact.y);
            part[i]=k;
        }
        std::array<Prediction,limit> candidates{};
        const unsigned n=predict(f,prev,candidates);
        for(unsigned k=0;k<count;++k){
            auto& g=groups[k];
            auto& p=g.contact;
            const auto& lead=f.labels[g.lead];
            p.x=lead.contact.x;
            g.depth=lead.metres;
            g.sight=sight(f,p,g.depth);
            if(!lead.region || !n)continue;
            // Regions can be reused. Require a unique spatial match.
            // A repacked, same-sized row may retain a learned vertical
            // offset, but never the previous pixel correction.
            const float dz=std::clamp(.004f*g.depth,.035f,.16f);
            const float pitch=f.camera.front[1];
            const float pixel=2*g.depth*f.lens.tanY/f.height;
            float fit=0;
            Prediction* chosen=nullptr;
            for(unsigned i=0;i<n;i++){
                auto& b=candidates[i];
                if(b.used)continue;
                const auto& old=*b.previous;
                const bool sameKey=old.region==lead.region;
                if(!sameKey && (!old.sight.goal || old.kind!=lead.kind ||
                   old.right-old.left!=lead.right-lead.left || old.bottom-old.top!=lead.bottom-lead.top))continue;
                const auto& prior=b.previous->sight;
                const float diff=std::abs(b.z-(g.depth+prior.goal*pitch));
                const float off=std::max(std::abs(b.x-p.x),std::abs(b.y-p.y));
                if(off>16 || diff>1.8f)continue;
                const float height=estimate(g.sight,prior,g.depth,pixel);
                // Off-axis raster error also contributes to the axial
                // comparison when two camera poses are far apart.
                const float margin=sameKey ? 2*pixel:0;
                const bool same=prior.goal && diff<2*dz+margin && (off<8 || (sameKey && off<14));
                if(!sameKey && !same)continue;
                if((diff>dz || off>3) && !height && !same)continue;
                if(chosen){chosen=nullptr;break;}
                chosen=&b;fit=height;
            }
            if(!chosen)continue;
            chosen->used=true;
            update(g.sight,chosen->previous->sight,fit,g.depth,p,f,float(f.time-prev->time)*.001f);
            if(chosen->previous->region!=lead.region)continue;
            // Native UI is snapped to the pixel grid. Filter only the
            // residual AFTER projecting the previous point through the
            // new camera. Reduce the correction to zero on real movement.
            const float dx=chosen->x-p.x,dy=chosen->y-p.y;
            const float distance=std::max(std::abs(dx),std::abs(dy));
            const float still=std::clamp((2.5f-distance)/1.75f,0.f,1.f);
            const float weight=still*std::pow(.88f,float(f.time-prev->time)/16.67f);
            p.dx+=dx*weight;p.dy+=dy*weight;
            // Fresh axial depth is precise. Only smooth very small
            // residuals, with no pull toward a moving subject in depth.
            const float diff=chosen->z+g.sight.offset-g.depth;
            g.depth+=diff*weight*std::max(0.f,1-std::abs(diff)/.018f);
        }
        for(unsigned i=0;i<f.nativeLabels;++i){
            const auto& g=groups[part[i]];
            f.labels[i].contact=g.contact;
            f.labels[i].metres=g.depth;
            f.labels[i].sight=g.sight;
        }
    }
};
} // namespace vr
