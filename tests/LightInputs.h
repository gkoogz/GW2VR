#pragma once
#include "CaptureStorage.h"
// Test targets only. Keep the live light model and the two immutable
// observations that a single eye can actually consult. No process addresses,
// UI, uninitialised lamp slots or row padding are serialized. Includes
// in-game light masks. Captures are for local tests only.
#include "LightingHistory.h"
#include "LightField.h"
#include <fstream>
#include <type_traits>

namespace vr::audit {
class LightInputs {
    using Transform=LightingHistory::Transform;
    using View=ID3D11ShaderResourceView;
    static constexpr uint32_t signature=0x31494c56; // VLI1
    struct Record {
        uint32_t version{signature},width{},height{},flags{};
        uint64_t scene{},time{};
        uint32_t shadowWidth{},shadowHeight{},lampCount{},nearColumns{};
        LightField field{};
        LightField::Row center{};
        LightField::Source sun{};
        Transform past[2]{};
        Lamp lamps[NormalTicket::maxLamps]{};
    } r_{};
    static_assert(std::is_trivially_copyable_v<Record> && sizeof(Record)==7360);
    enum : unsigned { Lit=1, Distant=2, Glass=4, Wrap=8, Clamp=16, Masked=32, Calibrated=64 };
    enum : unsigned { Light,Shadow,Previous,ZPrevious,Older,ZOlder,Patterns,Planes };
    UINT patternHeight_{};
    LampPattern projections_[NormalTicket::maxLamps]{};
    bool lit() const {return r_.flags&Lit;}
    bool active(unsigned i) const {
        if(i==Light) return lit();
        if(i==Shadow) return lit() && r_.shadowWidth!=0;
        if(i==Patterns) return (r_.flags&Masked)!=0;
        return r_.past[(i-Previous)/2].projection[3]==1.f;
    }
    UINT width(unsigned i) const {return i==Patterns?LightPatterns::width:i==Shadow?r_.shadowWidth:r_.width;}
    UINT height(unsigned i) const {return i==Patterns?patternHeight_:i==Shadow?r_.shadowHeight:r_.height;}
    UINT pitch(unsigned i) const {return width(i)*(i==Shadow?2:4);}
    static DXGI_FORMAT format(unsigned i) {
        if(i==Light) return DXGI_FORMAT_B8G8R8A8_UNORM;
        if(i==Shadow) return DXGI_FORMAT_R16_UNORM;
        return i==ZPrevious || i==ZOlder?DXGI_FORMAT_R32_FLOAT:DXGI_FORMAT_R8G8B8A8_UNORM;
    }
    bool bounded() const {
        if(r_.width<1 || r_.width>8192 || r_.height<1 || r_.height>8192 ||
           r_.shadowWidth>8192 || r_.shadowHeight>9216 || (!r_.shadowWidth)!=(!r_.shadowHeight) ||
           r_.nearColumns>r_.shadowWidth || (r_.flags&Wrap && r_.flags&Clamp) ||
           ((r_.flags&Distant) && (r_.shadowHeight<SunShadow::farSide || r_.shadowWidth<2*SunShadow::farSide))) return false;
        uint64_t bytes=0;
        for(unsigned i=0;i<Planes;++i) if(active(i)) bytes+=uint64_t(pitch(i))*height(i);
        return bytes<=(192ull<<20);
    }
#ifdef GW2VR_FRAME_AUDIT
    ComPtr<ID3D11Texture2D> pending_[Planes];
    ComPtr<ID3D11Buffer> clear_;
    std::string path_;
public:
    template<class Input>
    bool capture(ID3D11DeviceContext* ctx,const Sample& frame,const Input& input,bool illuminated,
                 View* haze,const LightingHistory& history,bool glass,const std::string& path) {
        if(!path_.empty() || !ctx) return false;
        auto& f=frame.info;
        r_.width=f.width;r_.height=f.height;r_.scene=f.sequence;r_.time=f.capturedMs;
        r_.flags=glass?Glass:0u;
        ComPtr<ID3D11Device> dev;
        ctx->GetDevice(&dev);
        View* views[Planes]{};
        if(illuminated) {
            if(!input.lamps || !haze) return false;
            const auto& l=*input.lamps;
            if(l.lamps.size()>NormalTicket::maxLamps) return false;
            r_.flags|=Lit|Calibrated;
            r_.field=input.field;r_.center=input.center;r_.sun=l.sun;
            r_.lampCount=UINT(l.lamps.size());
            std::copy(l.lamps.begin(),l.lamps.end(),r_.lamps);
            views[Light]=input.light;
            if(input.patterns && l.projections.size()==l.lamps.size() &&
               LightPatterns::dimensions(LightPatterns::width,l.patternHeight)) {
                r_.flags|=Masked;
                patternHeight_=l.patternHeight;
                std::copy(l.projections.begin(),l.projections.end(),projections_);
                views[Patterns]=input.patterns;
            }
            if(input.shadow) {
                r_.shadowWidth=l.shadowWidth;r_.shadowHeight=l.shadowHeight;
                r_.nearColumns=l.nearColumns;
                if(l.worldAddress!=SunShadow::Address::Missing) r_.flags|=Distant;
                if(l.worldAddress==SunShadow::Address::Wrap) r_.flags|=Wrap;
                if(l.worldAddress==SunShadow::Address::Clamp) r_.flags|=Clamp;
                views[Shadow]=input.shadow;
            }
            ComPtr<ID3D11Resource> src;
            ComPtr<ID3D11Buffer> buffer;
            haze->GetResource(&src);
            if(!src || FAILED(src.As(&buffer))) return false;
            D3D11_BUFFER_DESC b{};
            buffer->GetDesc(&b);
            if(b.ByteWidth!=48*sizeof(float)) return false;
            b.Usage=D3D11_USAGE_STAGING;b.BindFlags=b.MiscFlags=b.StructureByteStride=0;
            b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(dev->CreateBuffer(&b,nullptr,&clear_))) return false;
            ctx->CopyResource(clear_.Get(),buffer.Get());
        }
        // Preparing on a copy leaves the actual eye's history untouched.
        auto copy=history;
        View* prior[4]{};
        copy.prepare(frame,r_.past,prior);
        std::copy_n(prior,4,views+Previous);
        if(!bounded()) return false;
        for(unsigned i=0;i<Planes;++i) if(active(i)) {
            if(!views[i]) return false;
            ComPtr<ID3D11Resource> src;
            ComPtr<ID3D11Texture2D> tex;
            views[i]->GetResource(&src);
            if(!src || FAILED(src.As(&tex))) return false;
            D3D11_TEXTURE2D_DESC d{};
            tex->GetDesc(&d);
            D3D11_SHADER_RESOURCE_VIEW_DESC v{};
            views[i]->GetDesc(&v);
            if(d.Width!=width(i) || d.Height!=height(i) || v.Format!=format(i) ||
               d.MipLevels!=1 || d.SampleDesc.Count!=1 || d.ArraySize!=1) return false;
            d.Usage=D3D11_USAGE_STAGING;d.BindFlags=d.MiscFlags=0;d.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(dev->CreateTexture2D(&d,nullptr,&pending_[i]))) return false;
            ctx->CopyResource(pending_[i].Get(),tex.Get());
        }
        path_=path;
        return true;
    }
    bool save(ID3D11DeviceContext* ctx) const {
        if(path_.empty()) return true;
        uint64_t bytes=4096+sizeof r_+48*sizeof(float);
        for(unsigned i=0;i<Planes;++i) if(active(i)) {
            bytes+=uint64_t(pitch(i))*height(i);
            if(i==Patterns) bytes+=sizeof(patternHeight_)+r_.lampCount*sizeof(LampPattern);
        }
        if(!vr::audit::storage::reserve(bytes)) return false;
        std::ofstream out(path_,std::ios::binary);
        out.write(reinterpret_cast<const char*>(&r_),sizeof r_);
        auto rows=[&](ID3D11Resource* src,UINT stride,UINT count) {
            D3D11_MAPPED_SUBRESOURCE m{};
            if(!src || FAILED(ctx->Map(src,0,D3D11_MAP_READ,0,&m))) return false;
            for(UINT j=0;j<count && out;++j)
                out.write(static_cast<const char*>(m.pData)+size_t(j)*m.RowPitch,stride);
            ctx->Unmap(src,0);
            return bool(out);
        };
        if(lit() && !rows(clear_.Get(),48*sizeof(float),1)) return false;
        for(unsigned i=0;i<Planes;++i) if(active(i)) {
            if(i==Patterns) {
                out.write(reinterpret_cast<const char*>(&patternHeight_),sizeof patternHeight_);
                out.write(reinterpret_cast<const char*>(projections_),r_.lampCount*sizeof(LampPattern));
            }
            if(!rows(pending_[i].Get(),pitch(i),height(i))) return false;
        }
        out.close();
        return bool(out);
    }
#endif
#ifdef GW2VR_TEST_MIRROR_INPUTS
private:
    ComPtr<View> views_[Planes],sourceNormals_;
    float clear_[48]{};
    bool ready_{},liveHistory_{},refit_{};
    template<class T> static bool finite(const T& a) {
        static_assert(std::is_trivially_copyable_v<T> && sizeof(T)%sizeof(float)==0);
        float values[sizeof(T)/sizeof(float)];
        std::memcpy(values,&a,sizeof a);
        for(float v:values) if(!std::isfinite(v)) return false;
        return true;
    }
public:
    template<class Input>
    bool load(ID3D11Device* dev,const FrameInfo& f,const std::string& path,Input& input,
              const std::string& directions={}) {
        if(ready_ || !dev) return false;
        std::ifstream in(path,std::ios::binary);
        if(!in.read(reinterpret_cast<char*>(&r_),sizeof r_) || r_.version!=signature ||
           r_.scene!=f.sequence || r_.time!=f.capturedMs || r_.width!=f.width || r_.height!=f.height ||
            (r_.flags&~unsigned(Lit|Distant|Glass|Wrap|Clamp|Masked|Calibrated)) ||
            ((r_.flags&(Masked|Calibrated)) && !lit()) ||
           ((r_.flags&(Wrap|Clamp)) && !(r_.flags&Distant)) ||
           (r_.shadowWidth && !lit()) || r_.lampCount>NormalTicket::maxLamps || !bounded() ||
           !finite(r_.field) || !finite(r_.center) || !finite(r_.lamps) || !finite(r_.sun) ||
           !finite(r_.past)) return false;
        for(const auto& camera:r_.past) {
            const auto& p=camera.projection;
            if(p[3]!=0 && !(p[3]==1 && p[0]>0 && p[1]<0 && p[2]>0)) return false;
        }
        const auto bytes=r_.flags&Calibrated ? sizeof clear_ : sizeof clear_/2;
        if(lit() && (!in.read(reinterpret_cast<char*>(clear_),bytes) || !finite(clear_))) return false;
        for(unsigned i=0;i<Planes;++i) if(active(i)) {
            if(i==Patterns) {
                if(!in.read(reinterpret_cast<char*>(&patternHeight_),sizeof patternHeight_) ||
                   !LightPatterns::dimensions(LightPatterns::width,patternHeight_) || !bounded() ||
                   !in.read(reinterpret_cast<char*>(projections_),r_.lampCount*sizeof(LampPattern)) ||
                   !finite(projections_)) return false;
            }
            std::vector<char> data(size_t(pitch(i))*height(i));
            if(!in.read(data.data(),data.size())) return false;
            D3D11_TEXTURE2D_DESC d{};
            d.Width=width(i);d.Height=height(i);d.Format=format(i);
            d.MipLevels=d.SampleDesc.Count=d.ArraySize=1;d.Usage=D3D11_USAGE_IMMUTABLE;
            d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
            D3D11_SUBRESOURCE_DATA init{data.data(),pitch(i),0};
            ComPtr<ID3D11Texture2D> t;
            if(FAILED(dev->CreateTexture2D(&d,&init,&t)) ||
               FAILED(dev->CreateShaderResourceView(t.Get(),nullptr,views_[i].ReleaseAndGetAddressOf()))) return false;
        }
        if(in.peek()!=std::char_traits<char>::eof()) return false;
        if(lit()) {
            auto l=std::make_shared<NormalTicket>();
            l->lamps.assign(r_.lamps,r_.lamps+r_.lampCount);
            if(r_.flags&Masked) {
                l->projections.assign(projections_,projections_+r_.lampCount);
                l->patternHeight=patternHeight_;
                input.patterns=views_[Patterns].Get();
            }
            l->sunKnown=l->lampsKnown=true;l->sun=r_.sun;
            l->shadowWidth=r_.shadowWidth;l->shadowHeight=r_.shadowHeight;l->nearColumns=r_.nearColumns;
            if(r_.flags&Distant) l->worldAddress=r_.flags&Wrap?SunShadow::Address::Wrap:
                r_.flags&Clamp?SunShadow::Address::Clamp:SunShadow::Address::LitOutside;
            input.field=r_.field;input.center=r_.center;
            input.light=views_[Light].Get();input.shadow=views_[Shadow].Get();input.lamps=std::move(l);
            // Keep the source normals for gain measurements. The saved
            // world is already separated and corrected. Mark it as such
            // at the call site before submitting a second measurement.
            if(!directions.empty()) {
                std::ifstream normals(directions,std::ios::binary);
                std::vector<char> data(size_t(pitch(Light))*height(Light));
                if(!normals.read(data.data(),data.size()) ||
                   normals.peek()!=std::char_traits<char>::eof()) return false;
                D3D11_TEXTURE2D_DESC d{};
                d.Width=r_.width;d.Height=r_.height;d.Format=DXGI_FORMAT_B8G8R8A8_UNORM;
                d.MipLevels=d.SampleDesc.Count=d.ArraySize=1;
                d.Usage=D3D11_USAGE_IMMUTABLE;d.BindFlags=D3D11_BIND_SHADER_RESOURCE;
                D3D11_SUBRESOURCE_DATA init{data.data(),pitch(Light),0};
                ComPtr<ID3D11Texture2D> t;
                if(FAILED(dev->CreateTexture2D(&d,&init,&t)) ||
                   FAILED(dev->CreateShaderResourceView(t.Get(),nullptr,sourceNormals_.ReleaseAndGetAddressOf())))
                    return false;
                input.normals=sourceNormals_.Get();
            }
        }
        ready_=true;
        return true;
    }
    bool glass() const {return (r_.flags&Glass)!=0;}
    bool restoreHaze(ID3D11DeviceContext* ctx,View* view) const {
        // Older captures had only the amount of haze. Refit from the
        // original samples when the exposure coefficients are absent.
        if(!ready_ || !lit() || refit_ || !(r_.flags&Calibrated)) return false;
        ComPtr<ID3D11Resource> dest;
        view->GetResource(&dest);
        ctx->UpdateSubresource(dest.Get(),0,nullptr,clear_,0,0);
        return true;
    }
    // A counterfactual sequence reuses its fixed physical lights but
    // accumulates history from its own camera observations.
    void useLiveHistory(bool refit=false) {liveHistory_=true;refit_=refit;}
    void restore(Transform (&poses)[2],View* (&prior)[4]) const {
        if(!ready_ || liveHistory_) return;
        std::copy_n(r_.past,2,poses);
        for(unsigned i=0;i<4;++i) prior[i]=views_[Previous+i].Get();
    }
#endif
};
}
