#pragma once
// Simulator only. A blocking copy of the private reversed depth target.
// Capture immediately after each eye draw, before that target is reused.
#include "View.h"
#include <d3d11.h>
#include <wrl/client.h>
#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <iomanip>
#include <locale>
#include <sstream>
#include <utility>
#include <vector>

namespace vr {
class EyeDepthPair {
    static constexpr float nearM=.08f;
    struct Frame {
        Eye eye{};
        UINT w{},h{};
        std::vector<float> z; // axial metres, zero for clear/invalid
    } frames_[2];
    struct Vec {
        double x,y,z;
        Vec operator+(Vec b) const {return {x+b.x,y+b.y,z+b.z};}
        Vec operator*(double s) const {return {x*s,y*s,z*s};}
        Vec cross(Vec b) const {return {y*b.z-z*b.y,z*b.x-x*b.z,x*b.y-y*b.x};}
    };
    static Vec rotate(const Eye& eye,Vec p,bool inverse=false) {
        const auto* q=eye.orientation;
        const Vec axis{q[0],q[1],q[2]};
        const double w=inverse?-q[3]:q[3];
        const double norm=axis.x*axis.x+axis.y*axis.y+axis.z*axis.z+w*w;
        return p+axis.cross(axis.cross(p)+p*w)*(2/norm);
    }
    static bool valid(const Eye& e) {
        double norm=0;
        for(float q:e.orientation) norm+=q*q;
        for(float p:e.position) if(!std::isfinite(p)) return false;
        return std::abs(norm-1)<.001 && e.left<e.right && e.down<e.up &&
               std::isfinite(e.right-e.left) && std::isfinite(e.up-e.down);
    }
    static unsigned bin(float z) {
        return !(z>=nearM) || !std::isfinite(z) ? 0 : z<2 ? 1 : z<10 ? 2 : z<50 ? 3 : z<250 ? 4 : 5;
    }
    struct Stats {
        std::array<unsigned,6> bins{},overlaps{},matches{},projected{};
        std::array<double,6> disparity{};
        unsigned shared{},covered{},matched{};
    };
    static Stats measure(const Frame& a,const Frame& b,unsigned index) {
        Stats counts;
        const auto& src=a.eye;
        const auto& dst=b.eye;
        const auto* p=src.position;
        const auto* t=dst.position;
        const Vec baseline=rotate(dst,{double(p[0])-t[0],double(p[1])-t[1],double(p[2])-t[2]},true);
        const double fx=b.w/(double(dst.right)-dst.left);
        const double fy=b.h/(double(dst.up)-dst.down);
        for(UINT y=0;y<a.h;++y) for(UINT x=0;x<a.w;++x) {
            const float z=a.z[size_t(y)*a.w+x];
            const unsigned bucket=bin(z);
            ++counts.bins[bucket];
            if(!bucket) continue;
            // Eye positions are metres in the same recentered XR space.
            const Vec local{src.left+(src.right-src.left)*(x+.5)/a.w,
                            src.up-(src.up-src.down)*(y+.5)/a.h,-1};
            const Vec direction=rotate(dst,rotate(src,local),true);
            const Vec other=direction*z+baseline;
            const double axial=-other.z;
            if(axial<nearM) continue;
            const double u=(other.x/axial-dst.left)*fx;
            const double v=(dst.up-other.y/axial)*fy;
            if(!(u>=0 && v>=0 && u<b.w && v<b.h)) continue;
            ++counts.shared;
            ++counts.overlaps[bucket];
            const int i=int(std::floor(u-.5)),j=int(std::floor(v-.5));
            bool present=false,matched=false;
            for(int r=j;r<=j+1;++r) for(int c=i;c<=i+1;++c) {
                if(r<0 || c<0 || r>=int(b.h) || c>=int(b.w)) continue;
                const float test=b.z[size_t(r)*b.w+c];
                if(test<=0) continue;
                present=true;
                if(std::abs(test-axial)<=std::max(.02,.02*axial)) matched=true;
            }
            if(present) ++counts.covered;
            if(!matched) continue;
            ++counts.matched;
            ++counts.matches[bucket];
            // Predicted parallax in destination pixels relative to the same
            // direction at infinity. This removes lens offsets and rotation.
            if(direction.z<-.0001) {
                const double dx=fx*(direction.x/-direction.z-other.x/axial);
                counts.disparity[bucket]+=index?-dx:dx;
                ++counts.projected[bucket];
            }
        }
        return counts;
    }
public:
    bool capture(ID3D11Device* device,ID3D11DeviceContext* ctx,ID3D11ShaderResourceView* depth,
                 unsigned index,const Eye& eye) {
        using Microsoft::WRL::ComPtr;
        if(index>1) return false;
        frames_[index]={};
        if(!device || !ctx || !depth || !valid(eye) ||
           ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE) return false;
        ComPtr<ID3D11Device> a,b;
        ctx->GetDevice(&a);depth->GetDevice(&b);
        if(a.Get()!=device || b.Get()!=device) return false;
        D3D11_SHADER_RESOURCE_VIEW_DESC view{};
        depth->GetDesc(&view);
        if(view.Format!=DXGI_FORMAT_R32_FLOAT || view.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D ||
           view.Texture2D.MostDetailedMip!=0) return false;
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> source,stage;
        depth->GetResource(&resource);
        if(!resource || FAILED(resource.As(&source))) return false;
        D3D11_TEXTURE2D_DESC d{};
        source->GetDesc(&d);
        if(d.ArraySize!=1 || d.SampleDesc.Count!=1 || d.MipLevels!=1 ||
           (d.Format!=DXGI_FORMAT_R32_TYPELESS && d.Format!=DXGI_FORMAT_R32_FLOAT) ||
           !d.Width || !d.Height || d.Width>4096 || d.Height>4096) return false;
        d.BindFlags=d.MiscFlags=0;
        d.Format=DXGI_FORMAT_R32_FLOAT;
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if(FAILED(device->CreateTexture2D(&d,nullptr,&stage))) return false;
        Frame next{eye,d.Width,d.Height,std::vector<float>(size_t(d.Width)*d.Height)};
        ctx->CopyResource(stage.Get(),source.Get());
        D3D11_MAPPED_SUBRESOURCE map{};
        if(FAILED(ctx->Map(stage.Get(),0,D3D11_MAP_READ,0,&map))) return false;
        const bool validPitch=map.RowPitch>=d.Width*sizeof(float);
        if(validPitch) for(UINT y=0;y<d.Height;++y)
            std::memcpy(next.z.data()+size_t(y)*d.Width,static_cast<const BYTE*>(map.pData)+size_t(y)*map.RowPitch,
                        d.Width*sizeof(float));
        ctx->Unmap(stage.Get(),0);
        if(!validPitch) return false;
        for(float& z:next.z) {
            z=z>0 && z<=1 ? nearM/z : 0;
            if(!std::isfinite(z)) z=0;
        }
        frames_[index]=std::move(next);
        return true;
    }
    std::string describe() const {
        if(frames_[0].z.empty() || frames_[1].z.empty()) return "Eye depth | incomplete pair";
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out<<std::fixed<<std::setprecision(3)
           <<"Native eye depth | clear/invalid, [0.08,2), [2,10), [10,50), [50,250), [250,inf) m"
           <<" | shared projection, nonempty 2x2, matched within max(2 cm, 2%)";
        for(unsigned index=0;index<2;++index) {
            const auto counts=measure(frames_[index],frames_[1-index],index);
            out<<(index?"\nR->L":"\nL->R")<<" bins";
            for(auto n:counts.bins) out<<' '<<n;
            out<<" | shared "<<counts.shared<<" | covered "<<counts.covered<<" | matched "<<counts.matched
               <<" | matched/shared per valid bin";
            for(unsigned i=1;i<6;++i) out<<' '<<counts.matches[i]<<'/'<<counts.overlaps[i];
            out<<" | predicted L-R px on matches";
            for(unsigned i=1;i<6;++i) {
                if(counts.projected[i]) out<<' '<<counts.disparity[i]/counts.projected[i];
                else out<<" n/a";
            }
        }
        return out.str();
    }
};
} // namespace vr
