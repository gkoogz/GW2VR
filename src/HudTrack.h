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
        // A small level number or insignia beside a much wider row.
        const unsigned narrow=std::min(a.right-a.left,b.right-b.left);
        const unsigned large=std::max(a.right-a.left,b.right-b.left);
        const float lateral=std::max(float(a.left)-b.right,float(b.left)-a.right);
        return gap<=-h*.33f && narrow<=1.8f*h && large>=2*narrow &&
               lateral>=-h*.25f && lateral<=.65f*h;
    }
    struct Prediction {float x,y,z;uint64_t key;bool used;};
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
            const float x=(2*(p.x+p.dx)/f.width-1)*prev->lens.tanX*a.metres;
            const float y=(1-2*(p.y+p.dy)/f.height)*prev->lens.tanY*a.metres;
            auto coord=[&](unsigned j) {
                return d.translation[j]+x*d.rotation[j]+y*d.rotation[j+3]+a.metres*d.rotation[j+6];
            };
            const float z=coord(2);
            if(!(z>.25f && z<10000.f))continue;
            const float u=(1+coord(0)/(f.lens.tanX*z))*.5f*f.width;
            const float v=(1-coord(1)/(f.lens.tanY*z))*.5f*f.height;
            if(!std::isfinite(u) || !std::isfinite(v))continue;
            out[n++]={u,v,z,a.region,false};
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
            if(a.right-a.left>lead.right-lead.left)g.lead=i;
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
            if(!lead.region || !n)continue;
            // Atlas regions can be reused. Require a unique spatial
            // match too. Never interpolate between unrelated labels.
            const float dz=std::clamp(.004f*g.depth,.035f,.16f);
            Prediction* chosen=nullptr;
            for(unsigned i=0;i<n;i++){
                auto& b=candidates[i];
                if(b.used || b.key!=lead.region || std::abs(b.z-g.depth)>dz ||
                   std::abs(b.x-p.x)>3 || std::abs(b.y-p.y)>3)continue;
                if(chosen){chosen=nullptr;break;}
                chosen=&b;
            }
            if(!chosen)continue;
            chosen->used=true;
            // Native UI is snapped to the pixel grid. Filter only the
            // residual AFTER projecting the previous point through the
            // new camera. Reduce the correction to zero on real movement.
            const float dx=chosen->x-p.x,dy=chosen->y-p.y;
            const float distance=std::max(std::abs(dx),std::abs(dy));
            const float still=std::clamp((2.5f-distance)/1.75f,0.f,1.f);
            const float weight=still*std::pow(.88f,float(f.time-prev->time)/16.67f);
            p.dx=dx*weight;p.dy=dy*weight;
            // Fresh axial depth is precise. Only smooth very small
            // residuals, with no pull toward a moving subject in depth.
            const float diff=chosen->z-g.depth;
            g.depth+=diff*weight*std::max(0.f,1-std::abs(diff)/.018f);
        }
        for(unsigned i=0;i<f.nativeLabels;++i){
            const auto& g=groups[part[i]];
            f.labels[i].contact=g.contact;
            f.labels[i].metres=g.depth;
        }
    }
};
} // namespace vr
