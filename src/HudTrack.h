#pragma once
#include "HudFrame.h"
#include "Observer.h"
#include <array>
#include <cmath>
#include <limits>

namespace vr {
// Keep a native name, its decorations and auxiliary lines on the same
// billboard. All bounds still address the unmodified, current artwork.
// No characters, text or images are stored between updates.
class HudTrack {
    static constexpr unsigned limit=192;
    using Label=WorldCaption;
    // A missing motion sample is different from a stationary camera.
    static constexpr float noTrail=(std::numeric_limits<float>::max)();
    struct Group {
        unsigned lead{};
        Label::Contact contact{};
        float depth{};
        Label::Sight sight{};
        float unrest{},trail[2]{noTrail,noTrail},layer{};
    };
    // Adjacent rows alone are not evidence. Separate native components
    // must also share essentially the exact range supplied by the game.
    static bool companion(const Label& a,const Label& b) noexcept {
        // A bar, its name and its title reuse one depth. Two independent
        // actors a millimetre apart in Z can cross while their names overlap.
        // Allow a few floating-point rounding steps, not a physical slab.
        const float rounding=4*std::numeric_limits<float>::epsilon()*std::max(a.metres,b.metres);
        if(std::abs(a.metres-b.metres)>std::min(.0025f,rounding))return false;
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
    static bool follows(const HudFrame& f,const HudFrame& prev) noexcept {
        if(!f.generation || f.generation!=prev.generation || !prev.time ||
           f.time<prev.time || f.time-prev.time>105 ||
           prev.width!=f.width || prev.height!=f.height ||
           !f.lens.valid() || !prev.lens.valid() ||
           prev.nativeLabels>limit || prev.nativeLabels>prev.labels.size())return false;
        if(prev.capturedSeconds || f.capturedSeconds){
            const double dt=f.capturedSeconds-prev.capturedSeconds;
            if(!(prev.capturedSeconds>0 && dt>0 && dt<=.105))return false;
        }
        // An absent counter on both layouts permits time-only tracking.
        // Reset, wrap or a repeated capture starts a fresh history.
        if(prev.sequence || f.sequence)return prev.sequence && f.sequence>prev.sequence;
        return f.time>prev.time;
    }
    static unsigned predict(const HudFrame& f,const HudFrame* prev,
                            std::array<Prediction,limit>& out) noexcept {
        if(!prev)return 0;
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
    // The camera GW2 reports can be a tick away from the one that placed
    // the names, and the names themselves can trail the picture. While the
    // headset turns, every label then moves together by some pixels: the
    // shake a wearer sees. Fixed names are the best evidence of the camera
    // that drew them. Solve for the small rotation and shift most of them
    // agree on, and let the few that really walk disagree.
    struct Witness {float u,v,z,du,dv,trust;unsigned group,source;};
    static bool solve(const Witness* w,unsigned n,const good_render::Camera& c,
                      float unit,float tolerance,float* x) noexcept {
        // Yaw about the world's vertical, pitch, then metres right, up and
        // forward. GW2's camera never rolls.
        const float level=c.up[1],lean=c.front[1];
        constexpr float turn=.07f,shift=.45f;
        const float expect[5]{turn,turn,shift,shift,shift};
        const auto row=[level,lean](const Witness& a,int axis,float* j) {
            const float q=1/a.z;
            if(!axis){j[0]=-level*(1+a.u*a.u)+lean*a.v;j[1]=-a.u*a.v;j[2]=-q;j[3]=0;j[4]=a.u*q;}
            else {j[0]=-level*a.u*a.v-lean*a.u;j[1]=-(1+a.v*a.v);j[2]=0;j[3]=-q;j[4]=a.v*q;}
        };
        // Start from the middle vote, not from the mean. A crowd running
        // past must not define the camera.
        std::array<float,limit> yaw,pitch;
        for(unsigned i=0;i<n;++i){yaw[i]=-w[i].du/(1+w[i].u*w[i].u);pitch[i]=-w[i].dv/(1+w[i].v*w[i].v);}
        const auto middle=[n](std::array<float,limit>& a){
            std::nth_element(a.begin(),a.begin()+n/2,a.begin()+n);return a[n/2];
        };
        for(int i=0;i<5;++i)x[i]=0;
        x[0]=std::clamp(middle(yaw),-3*turn,3*turn);x[1]=std::clamp(middle(pitch),-3*turn,3*turn);
        for(int pass=0;pass<7;++pass) {
            const float loose=unit*tolerance*(pass<2?5.f:pass<4?2.2f:1.1f);
            float a[5][6]{};
            for(int i=0;i<5;++i)a[i][i]=.5f*unit*unit/(expect[i]*expect[i]);
            for(unsigned i=0;i<n;++i) {
                float j[2][5],r[2]{w[i].du,w[i].dv};
                for(int k=0;k<2;++k){row(w[i],k,j[k]);for(int m=0;m<5;++m)r[k]-=j[k][m]*x[m];}
                const float g=w[i].trust/(1+(r[0]*r[0]+r[1]*r[1])/(loose*loose));
                for(int k=0;k<2;++k)for(int m=0;m<5;++m) {
                    const float d=k?w[i].dv:w[i].du;
                    a[m][5]+=g*j[k][m]*d;
                    for(int q=0;q<5;++q)a[m][q]+=g*j[k][m]*j[k][q];
                }
            }
            for(int i=0;i<5;++i) {
                if(!(a[i][i]>1.e-12f))return false;
                for(int k=i+1;k<5;++k) {
                    const float s=a[k][i]/a[i][i];
                    for(int q=i;q<6;++q)a[k][q]-=s*a[i][q];
                }
            }
            for(int i=4;i>=0;--i) {
                float s=a[i][5];
                for(int q=i+1;q<5;++q)s-=a[i][q]*x[q];
                x[i]=s/a[i][i];
            }
        }
        float agreed=0,voices=0;
        for(unsigned i=0;i<n;++i) {
            float j[5],r=0;
            for(int k=0;k<2;++k) {
                row(w[i],k,j);
                float e=k?w[i].dv:w[i].du;
                for(int m=0;m<5;++m)e-=j[m]*x[m];
                r=std::max(r,std::abs(e));
            }
            voices+=w[i].trust;
            if(r<tolerance*unit)agreed+=w[i].trust;
        }
        return agreed>=2.2f && agreed*2>voices && std::abs(x[0])<.12f && std::abs(x[1])<.12f &&
               std::hypot(x[2],x[3],x[4])<1.2f;
    }
    static void rebase(good_render::Camera& c,const float* x) noexcept {
        float side[3],front[3],up[3];
        for(unsigned i=0;i<3;++i)side[i]=right(c,i);
        for(unsigned i=0;i<3;++i) {
            c.position[i]+=x[2]*side[i]+x[3]*c.up[i]+x[4]*c.front[i];
            front[i]=c.front[i]+x[0]*c.up[1]*side[i]+x[1]*c.up[i];
            up[i]=i==1?1.f:0.f;
        }
        const float a=1/std::hypot(front[0],front[1],front[2]);
        for(auto& v:front)v*=a;
        const float along=up[0]*front[0]+up[1]*front[1]+up[2]*front[2];
        for(unsigned i=0;i<3;++i)up[i]-=along*front[i];
        const float b=1/std::hypot(up[0],up[1],up[2]);
        for(unsigned i=0;i<3;++i){c.front[i]=front[i];c.up[i]=up[i]*b;}
    }
    static unsigned witnesses(const HudFrame& f,Group* groups,unsigned count,
                              const std::array<Prediction,limit>& old,unsigned n,
                              std::array<Witness,limit>& seen) noexcept {
        const float unit=2*f.lens.tanX/f.width;
        unsigned m=0;
        for(unsigned k=0;k<count;++k) {
            const auto& a=f.labels[groups[k].lead];
            if(!a.region || a.kind!=Label::Kind::Text)continue;
            const Prediction* match=nullptr;
            for(unsigned i=0;i<n;++i) {
                const auto& b=*old[i].previous;
                if(b.region!=a.region || b.kind!=a.kind || b.right-b.left!=a.right-a.left ||
                   b.bottom-b.top!=a.bottom-a.top)continue;
                if(match){match=nullptr;break;}
                match=&old[i];
            }
            if(!match)continue;
            const float x=a.contact.x,y=a.contact.y+match->previous->sight.below;
            if(std::max(std::abs(match->x-x),std::abs(match->y-y))>.09f*f.width)continue;
            seen[m++]={(2*match->x/f.width-1)*f.lens.tanX,(1-2*match->y/f.height)*f.lens.tanY,match->z,
                       (x-match->x)*unit,(match->y-y)*2*f.lens.tanY/f.height,0,k,unsigned(match-old.data())};
            groups[k].unrest=match->previous->sight.unrest;
            // A name that walked a moment ago is a poor witness now.
            const float rest=match->previous->sight.unrest/1.6f;
            seen[m-1].trust=1/(1+rest*rest*rest*rest);
        }
        return m;
    }
    // Middle disagreement of the names worth listening to, in pixels.
    static float discord(const Witness* w,unsigned n,float unit) noexcept {
        std::array<float,limit> r;
        unsigned k=0;
        for(unsigned i=0;i<n;++i)if(w[i].trust>.3f)r[k++]=std::max(std::abs(w[i].du),std::abs(w[i].dv))/unit;
        if(!k)return 1.e6f;
        std::nth_element(r.begin(),r.begin()+k/2,r.begin()+k);
        return r[k/2];
    }
    static good_render::Camera between(const good_render::Camera& a,const good_render::Camera& b,float t) noexcept {
        auto c=a;
        float n=0;
        for(int i=0;i<3;++i) {
            c.position[i]+=t*(b.position[i]-a.position[i]);
            c.front[i]+=t*(b.front[i]-a.front[i]);
            n+=c.front[i]*c.front[i];
        }
        if(!(n>.5f))return a;
        n=1/std::sqrt(n);
        for(auto& v:c.front)v*=n;
        const float flat=std::hypot(c.front[0],c.front[2]);
        if(!(flat>.01f))return a;
        c.up[0]=-c.front[0]*c.front[1]/flat;c.up[1]=flat;c.up[2]=-c.front[2]*c.front[1]/flat;
        return c;
    }
    static bool pixel(const HudFrame& f,const good_render::Camera& c,const float* anchor,float* out) noexcept {
        float x=0,y=0,z=0;
        for(unsigned i=0;i<3;++i) {
            const float q=anchor[i]-c.position[i];
            x+=q*right(c,i);y+=q*c.up[i];z+=q*c.front[i];
        }
        if(!(z>.5f))return false;
        out[0]=.5f*f.width*x/(f.lens.tanX*z);out[1]=-.5f*f.height*y/(f.lens.tanY*z);
        return true;
    }
    // If the game places its text from a slightly older camera than the
    // picture, every name swims against a turning head by the same share of
    // one frame. Correlate their misses with exactly that motion. The share
    // is a property of the game, so learn it slowly and keep it.
    static void timing(HudFrame& f,const HudFrame& prev,Group* groups,const Witness* w,unsigned n,
                       const std::array<Prediction,limit>& old) noexcept {
        constexpr float evidence=80.f; // integrated change in pixel velocity, squared
        float top=0,base=0;
        const float unit=2*f.lens.tanX/f.width;
        for(unsigned i=0;i<n;++i) {
            const auto& sight=old[w[i].source].previous->sight;
            float a[2],b[2];
            if(!pixel(f,f.drawn,sight.anchor,a) || !pixel(f,prev.drawn,sight.anchor,b))continue;
            auto& g=groups[w[i].group];
            const float miss[2]{w[i].du/unit,-w[i].dv/unit};
            const float size=std::hypot(miss[0],miss[1]);
            // Before the first estimate, common camera lag can make even
            // stationary actors look mobile. Retain the residual bound.
            const float weight=(prev.lagBase<evidence?1.f:w[i].trust)/(1+size*size/64);
            for(int k=0;k<2;++k) {
                g.trail[k]=b[k]-a[k];
                // After a gap, prime the first exact step before learning
                // from a change in speed between two consecutive steps.
                if(sight.trail[k]==noTrail)continue;
                const float h=g.trail[k]-sight.trail[k];
                if(std::abs(h)<60) {top+=weight*miss[k]*h;base+=weight*h*h;}
            }
        }
        if(!(base>0))return;
        f.lagTop=.985f*prev.lagTop+top;f.lagBase=.985f*prev.lagBase+base;
        if(f.lagBase>evidence) {
            f.textLag=std::clamp(prev.textLag+.08f*f.lagTop/f.lagBase,0.f,1.2f);
            // The old misses were made with the old share.
            f.lagTop-=(f.textLag-prev.textLag)*f.lagBase;
        }
    }
    static unsigned refine(HudFrame& f,const HudFrame* prev,Group* groups,unsigned count,
                           std::array<Prediction,limit>& old,unsigned n,float dt) noexcept {
        if(!prev)return n;
        f.textLag=prev->textLag;f.lagTop=prev->lagTop;f.lagBase=prev->lagBase;
        if(!n || !(f.camera.up[1]>.15f) || std::abs(right(f.camera,1))>.002f)return n;
        // A moving group can agree on a false pan. When both draws have
        // independent cameras, apply only the measured delay along their
        // actual path. Two witnesses can still use a previously learned delay.
        // HudExtract numbers captures before asynchronous readback. If
        // intermediate captures were superseded, estimate one step along
        // the observed path. Only adjacent captures give an exact step.
        const auto span=f.viewKnown && prev->sequence && dt>0 && dt<.09f ?
            f.sequence-prev->sequence:0;
        if(span && prev->textLag>0 && (prev->viewKnown || prev->registered)) {
            // The recovered pose already refers to the older text. Its
            // interval back from this draw is longer by the learned delay.
            const float elapsed=float(span)+(prev->viewKnown?0.f:prev->textLag);
            f.camera=between(f.drawn,prev->viewKnown?prev->drawn:prev->camera,prev->textLag/elapsed);
            n=predict(f,prev,old);
        }
        if(n<3 || count<3)return n;
        const float unit=2*f.lens.tanX/f.width;
        std::array<Witness,limit> seen;
        if(!f.viewKnown) {
            // Without a confirmed view a missed tick can be several
            // degrees and half a metre. Recover it in coarse to fine steps.
            const auto reported=f.camera;
            constexpr float tolerance[]{30.f,8.f,3.f,1.8f};
            float before=0;
            bool consistent=false;
            for(int round=0;round<4;++round) {
                float x[5]{};
                const unsigned m=witnesses(f,groups,count,old,n,seen);
                // After consecutive missing samples don't integrate the
                // rounding noise of already aligned integer glyph positions.
                if(!round && !prev->viewKnown && m>=3 && discord(seen.data(),m,unit)<.8f) {
                    consistent=true;
                    break;
                }
                if(m<3 || !solve(seen.data(),m,f.camera,unit,tolerance[round],x)) {
                    // Keep a clear improvement even if a moving crowd
                    // makes the last pixel uncertain.
                    if(round && m>=3 && discord(seen.data(),m,unit)<std::min(4.f,.4f*before))break;
                    f.camera=reported;
                    return predict(f,prev,old);
                }
                if(!round)before=discord(seen.data(),m,unit);
                rebase(f.camera,x);
                n=predict(f,prev,old);
            }
            f.registered=!consistent;
        }
        const unsigned m=witnesses(f,groups,count,old,n,seen);
        if(span==1 && prev->viewKnown && m>=3)timing(f,*prev,groups,seen.data(),m,old);
        for(unsigned i=0;i<m;++i) {
            const auto& w=seen[i];
            const float r=std::min(9.f,std::hypot(w.du,w.dv)/unit);
            groups[w.group].unrest+=.25f*(r-groups[w.group].unrest);
        }
        return n;
    }
public:
    static void stabilize(HudFrame& f,const HudFrame* prev) noexcept {
        f.drawn=f.camera;
        f.registered=false;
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
        if(prev && !follows(f,*prev))prev=nullptr;
        unsigned n=predict(f,prev,candidates);
        // GetTickCount64 can repeat even below 80 fps. Use the
        // monotonic source interval for motion, not GPU readback time.
        float dt=n?float(f.time-prev->time)*.001f:0;
        if(n && prev->capturedSeconds>0)dt=float(f.capturedSeconds-prev->capturedSeconds);
        n=refine(f,prev,groups.data(),count,candidates,n,dt);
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
            // Two players shoulder to shoulder must not trade places in the
            // stack every time their ranges round differently.
            const float was=chosen->previous->sight.layer;
            g.layer=was>0 && std::abs(g.depth-was)<.05f*was ? was+(1-std::exp(-dt/.8f))*(g.depth-was):g.depth;
        }
        for(unsigned i=0;i<f.nativeLabels;++i){
            const auto& g=groups[part[i]];
            auto& a=f.labels[i];
            // Preserve the original quad's rounding error before replacing
            // its centre and bottom with the shared name and bar pivot.
            if(a.isolated && !a.edges){
                const float dx=.5f*(a.left+a.right)-a.contact.x;
                const float dy=float(a.bottom)-a.contact.y;
                if(std::abs(dx)<=.5f && std::abs(dy)<=.5f){a.rasterX=dx;a.rasterY=dy;}
            }
            a.metres=g.depth;
            a.sight=g.sight;
            // A surviving row can become the lead when a title vanishes.
            // Keep its own distance to the common pivot for that handoff.
            a.sight.below=g.contact.y-a.contact.y;
            a.contact=g.contact;
            a.sight.unrest=g.unrest;
            a.sight.layer=g.layer?g.layer:g.depth;
            a.sight.trail[0]=g.trail[0];a.sight.trail[1]=g.trail[1];
        }
    }
};
} // namespace vr
