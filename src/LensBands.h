#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>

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
    static const char* text(Result r) noexcept {
        constexpr const char* names[]{"not asked yet","not offered by the headset software","could not be read",
            "empty","too large","not usable","covers the full picture","in use"};
        return names[r<=Used?r:0];
    }
};
} // namespace vr
