#pragma once
#include "LensBands.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>

namespace vr {
// Trial only. Mask *only* the final display pass, after the new pose is known.
// The worker and its min/max depth tiles must stay complete because
// reprojection may read pixels that were outside the earlier eye's lens.
class WarpCover {
public:
    using Rect=LensBands::Rect;
    static constexpr unsigned count=LensBands::count;
    struct Shape {
        std::array<Rect,count> clips{};
        unsigned rows{};
        unsigned long long pixels{};
    };
    struct Draw {
        ID3D11VertexShader* program{};
        ID3D11Buffer* rectangles{};
        unsigned vertices{};
        explicit operator bool() const noexcept {return program && rectangles && vertices;}
    };
    static bool shape(const LensBands* lens,unsigned width,unsigned height,Shape& out) noexcept {
        out={};
        if(!lens || !lens->active() || !(lens->fraction>=.5f) || width<64 || height<64 ||
           width>16384 || height>16384)return false;
        // A pixel centre lying on the boundary belongs to the lower row.
        const auto first=[height](unsigned i) {return (2*i*height+count-1)/(2*count);};
        const auto x=[width](unsigned i) {return 2.f*float(i)/float(width)-1.f;};
        const auto y=[height](unsigned i) {return 1.f-2.f*float(i)/float(height);};
        float area=0;
        for(unsigned i=0;i<count;++i) {
            const auto& s=lens->rows[i];
            if(s.t!=float(i)/count || s.b!=float(i+1)/count || !(s.l>=0 && s.l<=s.r && s.r<=1))return false;
            if(s.t>=.35f && s.b<=.65f && (s.l>.28f || s.r<.72f))return false;
            area+=s.r-s.l;
            if(s.r==s.l)continue;
            const auto l=unsigned(std::max(0,int(std::floor(s.l*width))-1));
            const auto r=std::min(width,unsigned(std::ceil(s.r*width))+1);
            const auto top=first(i),bottom=first(i+1);
            out.pixels+=(r-l)*(bottom-top);
            if(out.rows) {
                auto& above=out.clips[out.rows-1];
                if(above.l==x(l) && above.r==x(r) && above.b==y(top)) {
                    above.b=y(bottom);
                    continue;
                }
            }
            out.clips[out.rows++]={x(l),y(top),x(r),y(bottom)};
        }
        return area/count==lens->fraction && out.rows && out.pixels>=width*height/2 &&
               100*out.pixels<97ull*width*height;
    }

    // One cache per *output* eye. The shader and buffers live on the
    // display device. A missing shader or a failed allocation just leaves
    // the ordinary fullscreen pass in place.
    bool initialize(ID3D11Device* device) noexcept;
    Draw prepare(ID3D11DeviceContext* c,unsigned index,const LensBands* lens,unsigned w,unsigned h) noexcept {
        if(!program_ || !c || index>=2 || !lens || !lens->active())return {};
        auto& entry=perEye_[index];
        static_assert(sizeof(Rect)==16 && count==64);
        if(w!=entry.width || h!=entry.height || lens->fraction!=entry.previous.fraction ||
           std::memcmp(lens->rows.data(),entry.previous.rows.data(),sizeof(lens->rows))) {
            Shape next;
            if(!shape(lens,w,h,next))return {};
            c->UpdateSubresource(entry.clips.Get(),0,nullptr,next.clips.data(),0,0);
            entry.previous=*lens;entry.width=w;entry.height=h;
            entry.vertices=6*next.rows;
        }
        return {program_.Get(),entry.clips.Get(),entry.vertices};
    }
private:
    Microsoft::WRL::ComPtr<ID3D11VertexShader> program_;
    struct Eye {
        Microsoft::WRL::ComPtr<ID3D11Buffer> clips;
        LensBands previous;
        unsigned width{},height{},vertices{};
    } perEye_[2];
};
} // namespace vr
