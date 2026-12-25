#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <utility>

namespace vr {
// A conservative cover of the runtime's visible triangle mesh. Keep
// the full span of every row, even across holes between triangles.
// The padded raster extends beyond all visible samples for neighbouring
// lighting taps, final reconstruction and modest edge distortion.
struct LensBands {
    static constexpr unsigned count=64;
    struct Rect {float l,t,r,b;};
    std::array<Rect,count> rows{};
    float fraction=1;
    float measured=0; // also for a mask that was not used, 0 for a bad mesh
    bool active() const noexcept {return fraction>0 && fraction<.98f;}

    template<class Point>
    static LensBands project(const Point* points,unsigned vertices,
                             const uint32_t* indices,unsigned size,
                             float left,float right,float down,float up) noexcept {
        if(!points || !indices || vertices<3 || vertices>8192 || !size || size%3 || size>49152 ||
           !(right>left && up>down && std::isfinite(right-left) && std::isfinite(up-down)))return {};
        LensBands mask;
        unsigned i=0;
        for(auto& row:mask.rows){
            row={1,float(i)/count,0,float(i+1)/count};
            ++i;
        }
        constexpr float guard=.025f;
        for(unsigned k=0;k<size;k+=3) {
            float x[3],y[3];
            for(unsigned j=0;j<3;j++){
                const unsigned id=indices[k+j];
                if(id>=vertices)return {};
                x[j]=(points[id].x-left)/(right-left);
                y[j]=(up-points[id].y)/(up-down);
                // Includes NaNs and unexpected coordinate spaces.
                if(!(std::abs(x[j]-.5f)<4 && std::abs(y[j]-.5f)<4))return {};
            }
            const float lo=std::min({y[0],y[1],y[2]})-guard;
            const float hi=std::max({y[0],y[1],y[2]})+guard;
            if(hi<0 || lo>1)continue;
            const unsigned first=unsigned(std::max(0.f,lo*count));
            const unsigned last=unsigned(std::min(float(count-1),hi*count));
            for(unsigned line=first;line<=last;line++){
                auto& row=mask.rows[line];
                const float top=row.t-guard,bottom=row.b+guard;
                auto include=[&](float side){
                    row.l=std::min(row.l,std::max(0.f,side-guard));
                    row.r=std::max(row.r,std::min(1.f,side+guard));
                };
                // Clipped triangle extrema are endpoints or edge crossings.
                for(unsigned a=0;a<3;a++){
                    const unsigned b=(a+1)%3;
                    if(y[a]>=top && y[a]<=bottom)include(x[a]);
                    const float dy=y[b]-y[a];
                    if(!dy)continue;
                    for(float edge:{top,bottom}){
                        const float t=(edge-y[a])/dy;
                        if(t>=0 && t<=1)include(x[a]+t*(x[b]-x[a]));
                    }
                }
            }
        }
        return finished(mask);
    }
    // The same cover from the runtime's HIDDEN triangle mesh, for headset
    // software that gives only that form. A row keeps everything from the
    // first point the hidden triangles do not cover, counted from each side
    // of the picture, on any of nine lines through the row and its guard:
    // hidden ground that does not hang on the left or right border stays
    // visible, so the cover can only be too large, never too small.
    static constexpr unsigned hiddenLimit=512;
    template<class Point>
    static LensBands projectHidden(const Point* points,unsigned vertices,
                                   const uint32_t* indices,unsigned size,
                                   float left,float right,float down,float up) noexcept {
        // At most hiddenLimit triangles: the cover is worked out on the headset
        // thread (session start, a changed mask or field of view). 400
        // triangles take 2 to 4 ms on a Ryzen 7 5800X when they are thin
        // corner pieces and 6 ms when every one crosses every line; the
        // limit about 8 ms at worst (2048 took 50). The hidden corners of a
        // lens are a few dozen triangles. A larger mesh is refused at once,
        // not half used.
        if(!points || !indices || vertices<3 || vertices>8192 || !size || size%3 || size>3*hiddenLimit ||
           !(right>left && up>down && std::isfinite(right-left) && std::isfinite(up-down)))return {};
        for(unsigned k=0;k<size;k++) {
            if(indices[k]>=vertices)return {};
            const float x=(points[indices[k]].x-left)/(right-left),y=(up-points[indices[k]].y)/(up-down);
            if(!(std::abs(x-.5f)<4 && std::abs(y-.5f)<4))return {};
        }
        LensBands mask;
        constexpr float guard=.025f,join=1e-4f;
        constexpr unsigned lines=8;
        std::array<std::pair<float,float>,hiddenLimit> span;
        unsigned i=0;
        for(auto& row:mask.rows){
            row={1,float(i)/count,0,float(i+1)/count};
            ++i;
            for(unsigned s=0;s<=lines;s++) {
                const float y=std::clamp(row.t-guard+s*(row.b-row.t+2*guard)/lines,0.f,1.f);
                // Where the hidden triangles stop covering this line, from each
                // side. Each triangle's stretch of the line is taken once, then
                // the stretches are joined in order: the same answer as asking
                // every triangle again until nothing grows, for any number of
                // triangles and in one pass.
                unsigned spans=0;
                for(unsigned k=0;k<size;k+=3) {
                    float x0=8,x1=-8;
                    for(unsigned a=0;a<3;a++) {
                        const auto& p=points[indices[k+a]];
                        const auto& q=points[indices[k+(a+1)%3]];
                        const float ya=(up-p.y)/(up-down),yb=(up-q.y)/(up-down);
                        if((ya<y && yb<y) || (ya>y && yb>y))continue;
                        const float xa=(p.x-left)/(right-left),xb=(q.x-left)/(right-left);
                        if(ya==yb){x0=std::min({x0,xa,xb});x1=std::max({x1,xa,xb});continue;}
                        const float x=xa+(y-ya)/(yb-ya)*(xb-xa);
                        x0=std::min(x0,x);x1=std::max(x1,x);
                    }
                    if(x0<=x1)span[spans++]={x0,x1};
                }
                float lo=0,hi=1;
                std::sort(span.begin(),span.begin()+spans);
                for(unsigned k=0;k<spans && span[k].first<=lo+join;k++) lo=std::max(lo,span[k].second);
                std::sort(span.begin(),span.begin()+spans,[](const auto& a,const auto& b){return a.second>b.second;});
                for(unsigned k=0;k<spans && span[k].second>=hi-join;k++) hi=std::min(hi,span[k].first);
                if(lo>=hi)continue; // this line is hidden from side to side
                row.l=std::min(row.l,std::max(0.f,lo-guard));
                row.r=std::max(row.r,std::min(1.f,hi+guard));
            }
        }
        return finished(mask);
    }
private:
    static LensBands finished(LensBands mask) noexcept {
        float sum=0;
        for(auto& row:mask.rows) {
            if(row.l>=row.r){row.l=0;row.r=0;}
            sum+=row.r-row.l;
        }
        mask.fraction=mask.measured=sum/count;
        bool usable=mask.fraction>=.50f && mask.active();
        for(const auto& row:mask.rows)
            if(row.t>=.35f && row.b<=.65f && (row.l>.28f || row.r<.72f))usable=false;
        if(usable)return mask;
        LensBands unused;
        unused.measured=mask.measured;
        return unused;
    }
};
// Why an eye is or is not trimmed to its lens. Logged once per session.
struct LensReport {
    enum Result:uint8_t {Waiting,NoExtension,Failed,Empty,TooLarge,Unusable,Full,Used};
    Result result=Waiting;
    float share=0;
    // Which form of the answer the cover was made from, and how many points
    // the headset software gave for each form (visible mesh, outline, hidden
    // mesh). notAsked: the visible mesh was there, the others were not needed.
    enum Kind:uint8_t {Visible,Outline,Hidden};
    static constexpr uint16_t notAsked=0xffff;
    Kind kind=Visible;
    uint16_t given[3]{notAsked,notAsked,notAsked};
    static const char* from(Kind k) noexcept {
        constexpr const char* names[]{"visible mesh","outline","hidden mesh"};
        return names[k<=Hidden?k:0];
    }
    static const char* text(Result r) noexcept {
        constexpr const char* names[]{"not asked yet","not offered by the headset software","could not be read",
            "empty","too large","not usable","covers the full picture","in use"};
        return names[r<=Used?r:0];
    }
};
} // namespace vr
