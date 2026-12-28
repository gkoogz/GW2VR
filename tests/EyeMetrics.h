#pragma once

// One-shot private-device diagnostic. Blocking GPU readback belongs outside
// the headset frame loop. Pixels stay in memory for paired comparisons.
#include <d3d11.h>
#ifdef GW2VR_SIM_EYE_PAIRS
#include <fstream>
#include "CaptureStorage.h"
#endif
#include <wrl/client.h>
#include <bitset>
#include <cstdint>
#include <iomanip>
#include <locale>
#include <sstream>
#include <stdexcept>
#include <string>
#include <utility>
#include <vector>

namespace vr {
class EyeMetrics {
#ifdef GW2VR_SIM_MIRROR
    friend class SimMirror;
#endif
    struct RGB {
        uint8_t r,g,b;
        bool lit() const { return r>8 || g>8 || b>8; }
        unsigned bin() const { return ((r>>3)<<10) | ((g>>3)<<5) | (b>>3); }
    };
    struct Frame {
        unsigned width=0,height=0;
        std::vector<RGB> rgb;
        size_t nonzero=0,lit=0,colors=0;
    };
    Frame eyes_[2];

    static unsigned delta(unsigned a,unsigned b) { return a>b ? a-b : b-a; }
    static void compare(std::ostream& out,const char* name,const Frame& a,const Frame& b) {
        out << '\n' << name;
        if (a.rgb.empty() || b.rgb.empty()) { out << " | missing eye"; return; }
        if (a.width!=b.width || a.height!=b.height) { out << " | different dimensions"; return; }
        size_t exact=0,changed=0,overlap=0,bothChanged=0;
        uint64_t error=0,bothError=0;
        for (size_t i=0;i<a.rgb.size();++i) {
            const auto p=a.rgb[i],q=b.rgb[i];
            const auto r=delta(p.r,q.r),g=delta(p.g,q.g),blue=delta(p.b,q.b);
            const bool different=r>8 || g>8 || blue>8;
            const auto sum=r+g+blue;
            exact+=sum!=0;
            changed+=different;
            error+=sum;
            if (p.lit() && q.lit()) {
                ++overlap;
                bothChanged+=different;
                bothError+=sum;
            }
        }
        out << " | unequal " << exact << " | changed " << changed << '/' << a.rgb.size()
            << " (" << 100.*changed/a.rgb.size() << "%) | RGB MAE " << error/(3.*a.rgb.size())
            << " | lit overlap " << overlap << " | changed on overlap " << bothChanged
            << " | overlap MAE ";
        if (overlap) out << bothError/(3.*overlap);
        else out << "n/a";
    }

public:
    // Read the complete subresource addressed by the RTV, including its mip
    // and (for array swapchains) its eye slice. Ignore alpha and row padding.
    void read(ID3D11DeviceContext* ctx,ID3D11RenderTargetView* view,unsigned eye) {
        using Microsoft::WRL::ComPtr;
        if (!ctx || !view || eye>1 || ctx->GetType()!=D3D11_DEVICE_CONTEXT_IMMEDIATE)
            throw std::runtime_error("Invalid eye metrics input");
        D3D11_RENDER_TARGET_VIEW_DESC rt{};
        view->GetDesc(&rt);
        const bool bgra=rt.Format==DXGI_FORMAT_B8G8R8A8_UNORM_SRGB;
        if (!bgra && rt.Format!=DXGI_FORMAT_R8G8B8A8_UNORM_SRGB)
            throw std::runtime_error("Eye metrics require an RGBA8 or BGRA8 sRGB view");
        UINT mip=0,slice=0;
        if (rt.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2D) {
            mip=rt.Texture2D.MipSlice;
        } else if (rt.ViewDimension==D3D11_RTV_DIMENSION_TEXTURE2DARRAY && rt.Texture2DArray.ArraySize==1) {
            mip=rt.Texture2DArray.MipSlice;
            slice=rt.Texture2DArray.FirstArraySlice;
        } else throw std::runtime_error("Eye metrics require one single-sample 2D slice");

        ComPtr<ID3D11Device> device,owner;
        ctx->GetDevice(&device);
        view->GetDevice(&owner);
        if (!device || device.Get()!=owner.Get()) throw std::runtime_error("Wrong eye metrics device");
        ComPtr<ID3D11Resource> resource;
        ComPtr<ID3D11Texture2D> source,staging;
        view->GetResource(&resource);
        if (!resource || FAILED(resource.As(&source))) throw std::runtime_error("Missing eye texture");
        D3D11_TEXTURE2D_DESC src{};
        source->GetDesc(&src);
        if (mip>=src.MipLevels || slice>=src.ArraySize || mip>=32 || src.SampleDesc.Count!=1)
            throw std::runtime_error("Invalid eye subresource");
        D3D11_TEXTURE2D_DESC d{};
        d.Width=(src.Width>>mip) ? src.Width>>mip : 1;
        d.Height=(src.Height>>mip) ? src.Height>>mip : 1;
        d.MipLevels=d.ArraySize=d.SampleDesc.Count=1;
        d.Format=rt.Format;
        d.Usage=D3D11_USAGE_STAGING;
        d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
        if (FAILED(device->CreateTexture2D(&d,nullptr,&staging)))
            throw std::runtime_error("Eye staging allocation failed");
        Frame frame;
        frame.width=d.Width;
        frame.height=d.Height;
        frame.rgb.resize(size_t(d.Width)*d.Height);
        std::bitset<32768> bins;
        ctx->CopySubresourceRegion(staging.Get(),0,0,0,0,source.Get(),
                                   D3D11CalcSubresource(mip,slice,src.MipLevels),nullptr);
        D3D11_MAPPED_SUBRESOURCE data{};
        if (FAILED(ctx->Map(staging.Get(),0,D3D11_MAP_READ,0,&data)))
            throw std::runtime_error("Eye readback failed");
        for (UINT y=0;y<d.Height;++y) {
            const auto* row=static_cast<const uint8_t*>(data.pData)+size_t(y)*data.RowPitch;
            RGB* dest=frame.rgb.data()+size_t(y)*d.Width;
            for (UINT x=0;x<d.Width;++x) {
                const auto* p=row+4*x;
                const RGB color{p[bgra?2:0],p[1],p[bgra?0:2]};
                dest[x]=color;
                frame.nonzero+=bool(color.r || color.g || color.b);
                if (color.lit()) {
                    ++frame.lit;
                    bins[color.bin()]=true;
                }
            }
        }
        ctx->Unmap(staging.Get(),0);
        frame.colors=bins.count();
        eyes_[eye]=std::move(frame);
    }

#ifdef GW2VR_SIM_EYE_PAIRS
    void record(int pose,unsigned eye) const {
        const auto& f=eyes_[eye];
        if(f.rgb.empty()) return;
        static_assert(sizeof(RGB)==3);
        if(!audit::storage::reserve(4096+f.rgb.size()*3)) return;
        const auto path=std::string(GW2VR_SIM_EYE_PAIRS)+"pose"+std::to_string(pose)+(eye?"-R.ppm":"-L.ppm");
        std::ofstream file(path,std::ios::binary|std::ios::trunc);
        file<<"P6\n"<<f.width<<" "<<f.height<<"\n255\n";
        file.write(reinterpret_cast<const char*>(f.rgb.data()),std::streamsize(f.rgb.size()*3));
    }
#endif
    std::string summary(const EyeMetrics* control=nullptr) const {
        std::ostringstream out;
        out.imbue(std::locale::classic());
        out << std::fixed << std::setprecision(3)
            << "Full eye images | sRGB bytes, alpha ignored | lit and changed thresholds >8 in any channel"
            << "\nDistinct lit RGB uses floor(channel / 8). MAE is mean absolute channel error on 0-255.";
        for (unsigned eye=0;eye<2;++eye) {
            const auto& f=eyes_[eye];
            out << (eye ? "\nRight" : "\nLeft");
            if (f.rgb.empty()) { out << " | unavailable"; continue; }
            out << " " << f.width << 'x' << f.height << " | non-black " << f.nonzero << '/' << f.rgb.size()
                << " | lit " << f.lit << " | distinct lit RGB " << f.colors;
        }
        compare(out,"L/R",eyes_[0],eyes_[1]);
        if (control) {
            compare(out,"Left vs control",eyes_[0],control->eyes_[0]);
            compare(out,"Right vs control",eyes_[1],control->eyes_[1]);
        }
        out << "\nSame pixel coordinates, no lens or pose compensation. Differences alone do not establish stereo accuracy.";
        return out.str();
    }
};
} // namespace vr

