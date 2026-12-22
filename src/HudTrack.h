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
    // A plate can be printed at a different height from the point
    // tested by the visibility shader. For a candidate difference h the
    // contact in world coordinates is point + h * slope. Both terms are
    // measured from this draw, before any correction for display.
    using Sight=Label::Sight;
    static float right(const good_render::Camera& c,unsigned i) noexcept {
        const unsigned j=(i+1)%3,k=(i+2)%3;
        return c.up[j]*c.front[k]-c.up[k]*c.front[j];
    }
    static Sight sight(const HudFrame& f,const Label::Contact& p,float z) noexcept {
        Sight s{};
        const auto& c=f.camera;
        const float x=(2*p.x/f.width-1)*f.lens.tanX;
        const float y=(1-2*p.y/f.height)*f.lens.tanY;
        for(unsigned i=0;i<3;i++){
            const float ray=c.front[i]+right(c,i)*x+c.up[i]*y;
            s.anchor[i]=s.last.point[i]=c.position[i]+ray*z;
            s.last.slope[i]=ray*c.front[1];
        }
        s.time=f.time;s.mean=s.last;
        return s;
    }
    // This decides only whether a large change in range can be explained
    // by a new line of sight. A single pair never determines a permanent
    // offset or creates a label in a later frame.
    static bool compatible(const Sight& now,const Sight& ref,float z,float pixel) noexcept {
        Sight::Scatter q{};
        for(unsigned i=0;i<3;++i)
            q.add(now.last.point[i]-ref.mean.point[i],now.last.slope[i]-ref.mean.slope[i]);
        if(!(q.bb>.0004f && q.pp>std::max(.0009f,4*pixel*pixel) && q.pb<0))return false;
        const float h=-q.pb/q.bb;
        const float tolerance=std::clamp(6*pixel,.03f,.19f);
        return h>.3f && h<std::min(12.f,z*1.5f) &&
               q.residual(h)<std::min(tolerance*tolerance,.19f*q.pp);
    }
    // Weighted, centred second moments keep the fit independent of the
    // map origin. Distinguish scatter around the contact from motion
    // between successive observations. A long steady run can have high
    // scatter but very small steps. Blending that would drag the label.
    static void measure(Sight& s,const Sight& prior,float dt) noexcept {
        s.weight=1+std::exp(-dt/.32f)*prior.weight;
        const float a=1/s.weight;
        for(unsigned i=0;i<3;i++){
            const float x=s.last.point[i]-prior.mean.point[i];
            const float y=s.last.slope[i]-prior.mean.slope[i];
            s.mean.point[i]=prior.mean.point[i]+a*x;
            s.mean.slope[i]=prior.mean.slope[i]+a*y;
            s.total.add(x,y);
            if(i==1)s.vertical.add(x,y);
            s.step.add(s.last.point[i]-prior.last.point[i],s.last.slope[i]-prior.last.slope[i]);
        }
        s.total.combine(prior.total,1-a,a*(1-a));
        s.vertical.combine(prior.vertical,1-a,a*(1-a));
        s.step.combine(prior.step,1-a,a);
    }
    static float elevation(const Sight& s,float z,float pixel) noexcept {
        // First fit all axes. During independent horizontal travel,
        // use vertical evidence only if it is particularly consistent.
        auto fit=[&](const Sight::Scatter& q,bool vertical){
            if(q.bb<.000065f)return 0.f;
            const float h=-q.pb/q.bb;
            const float err=q.residual(h);
            const float threshold=(vertical?.85f:3.5f)*pixel;
            if(h<.30f || h>std::min(12.f,z*1.5f) ||
               err>threshold*threshold || err>(vertical?.12f:.19f)*q.pp ||
               (vertical && (s.weight<3 || q.pp<pixel*pixel*.5f)))return 0.f;
            return h;
        };
        const float full=fit(s.total,false);
        return full ? full:fit(s.vertical,true);
    }
    static void update(Sight& s,const Sight& prior,float& z,Label::Contact& p,
                       const HudFrame& f,float dt,float pixel) noexcept {
        measure(s,prior,dt);
        const float h=elevation(s,z,pixel);
        s.goal=prior.goal;
        if(h)s.goal=prior.goal ? prior.goal+.25f*(h-prior.goal):h;

        // When only the source view moves, several pixels of range and
        // rounding error can share one direction. Reject an average
        // beyond the smaller of the perspective and step noise limits.
        const float spread=std::sqrt(s.total.residual(s.goal))/pixel;
        const float rmsStep=std::sqrt(s.step.residual(s.goal))/pixel;
        const float budget=std::clamp(1.5f*std::sqrt(s.total.bb)/pixel,.6f,4.6f);
        // In a fitted label the rounded glyph cell and the independent
        // range sample can each move a pixel under perspective. A hard
        // 0.6 px limit switched even a steady target to the raw position.
        const float noise=std::min(budget,std::max(s.goal?1.6f:.6f,rmsStep));
        const float amount=std::clamp((1.5f*noise-spread)/(.5f*noise),0.f,1.f);
        const float retain=std::exp(-std::min(dt,.04f)/.57f);
        const auto& c=f.camera;
        float x=0,y=0,d=0;
        for(unsigned i=0;i<3;i++){
            s.drift[i]=(prior.drift[i]-prior.mean.slope[i]*(s.goal-prior.goal))*retain;
            const float correction=amount*((s.mean.point[i]-s.last.point[i])+
                                           s.goal*(s.mean.slope[i]-s.last.slope[i]));
            s.anchor[i]=s.last.point[i]+s.goal*s.last.slope[i]+correction;
            const float v=s.drift[i]+correction;
            x+=right(c,i)*v;y+=c.up[i]*v;d+=c.front[i]*v;
        }
        const float change=c.front[1]*s.goal+d;
        if(!(z+change>.25f && std::abs(change)<=z*.5f)){s=sight(f,p,z);return;}
        z+=change;
        p.dx=(x*.5f*f.width/f.lens.tanX-(p.x-.5f*f.width)*d)/z;
        p.dy=(-y*.5f*f.height/f.lens.tanY-(p.y-.5f*f.height)*d)/z;
    }
    struct Prediction {float x,y,z;const Label* previous;bool used;};
    static unsigned predict(const HudFrame& f,const HudFrame* prev,
                            std::array<Prediction,limit>& out) noexcept {
        if(!prev || !f.generation || f.generation!=prev->generation ||
           !prev->time || f.time<prev->time || f.time-prev->time>105 ||
           (f.time==prev->time && !(prev->sequence && f.sequence>prev->sequence)) ||
           (f.time>prev->time && prev->sequence && f.sequence && f.sequence<=prev->sequence) ||
           prev->width!=f.width || prev->height!=f.height ||
           !f.lens.valid() || !prev->lens.valid() ||
           prev->nativeLabels>limit || prev->nativeLabels>prev->labels.size())return 0;
        CameraDelta d{};
        if(!relativeCamera(prev->camera,f.camera,d) ||
           std::hypot(d.translation[0],d.translation[1],d.translation[2])>5)return 0;
        unsigned n=0;
        for(unsigned i=0;i<prev->nativeLabels;i++){
            const auto& a=prev->labels[i];
            if(!a.region || !a.contact.present() || a.sight.time!=prev->time)continue;
            const auto& c=f.camera;
            float x=0,y=0,z=0;
            for(unsigned j=0;j<3;j++){
                const float q=a.sight.anchor[j]-c.position[j];
                x+=q*right(c,j);y+=q*c.up[j];z+=q*c.front[j];
            }
            if(!(z>.25f && z<10000.f))continue;
            const float u=(1+x/(f.lens.tanX*z))*.5f*f.width;
            const float v=(1-y/(f.lens.tanY*z))*.5f*f.height;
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
        // GetTickCount64 can repeat even below 80 fps. Use the
        // monotonic source interval for motion, not GPU readback time.
        float dt=n?float(f.time-prev->time)*.001f:0;
        if(n && prev->capturedSeconds>0 && f.capturedSeconds>prev->capturedSeconds)
            dt=std::min(.105f,float(f.capturedSeconds-prev->capturedSeconds));
        // Bound a moving text match by both elapsed time and distance.
        // Generic icon shapes alone never establish a moving identity.
        const float travel=std::min(.75f,dt*9);
        for(unsigned k=0;k<count;++k){
            auto& g=groups[k];
            auto& p=g.contact;
            const auto& lead=f.labels[g.lead];
            p.x=lead.contact.x;
            g.depth=lead.metres;
            g.sight=sight(f,p,g.depth);
            g.sight.below=p.y-lead.contact.y;
            if(!lead.region || !n)continue;
            // Regions can be reused. Require a unique spatial match.
            // A repacked row of the same size must agree in both range
            // and projected position before it can inherit the fit.
            const float dz=std::clamp(.004f*g.depth,.035f,.16f);
            const float pitch=f.camera.front[1];
            const float pixel=2*g.depth*f.lens.tanY/f.height;

            Prediction* chosen=nullptr;
            float chosenY=p.y;
            for(unsigned i=0;i<n;i++){
                auto& b=candidates[i];
                if(b.used)continue;
                const auto& old=*b.previous;
                const bool sameKey=old.region==lead.region;
                if(!sameKey && (!old.sight.goal || old.kind!=lead.kind ||
                   old.right-old.left!=lead.right-lead.left || old.bottom-old.top!=lead.bottom-lead.top))continue;
                const auto& prior=b.previous->sight;
                const float diff=std::abs(b.z-(g.depth+prior.goal*pitch));
                // A bar appearing on hover adds a row below an unmoved
                // name. Preserve the tracked pivot relative to that name.
                // A title swap or a new text size needs fresh geometry.
                float py=p.y;
                if(sameKey && lead.kind==Label::Kind::Text && old.kind==lead.kind &&
                   old.bottom-old.top==lead.bottom-lead.top && old.right-old.left==lead.right-lead.left){
                    const float carried=lead.contact.y+old.sight.below;
                    if(std::abs(carried-p.y)<=.85f*(lead.bottom-lead.top))
                        py=carried;
                }
                const float off=std::max(std::abs(b.x-p.x),std::abs(b.y-py));
                const bool mobile=sameKey && lead.kind==Label::Kind::Text && diff<travel+.08f &&
                    off<std::min(52.f,3+travel/pixel);
                if((off>16 && !mobile) || diff>1.8f)continue;
                // Off-axis raster error also contributes to the axial
                // comparison when two camera poses are far apart.
                const float margin=sameKey ? 2*pixel:0;
                const bool same=prior.goal && diff<2*dz+margin && (off<8 || (sameKey && off<14));
                if(!sameKey && !same)continue;
                if((diff>dz+margin || off>7) && !same && !mobile &&
                   !compatible(g.sight,prior,g.depth,pixel))continue;
                if(chosen){chosen=nullptr;break;}
                chosen=&b;
                chosenY=py;
            }
            if(!chosen)continue;
            chosen->used=true;
            if(chosenY!=p.y){
                p.y=chosenY;
                g.sight=sight(f,p,g.depth);
            }
            update(g.sight,chosen->previous->sight,g.depth,p,f,dt,pixel);
            g.sight.below=p.y-lead.contact.y;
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
