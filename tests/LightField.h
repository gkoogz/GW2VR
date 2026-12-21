#pragma once
#include "SharedLight.h"
#include <cmath>
#include <cstring>

namespace vr {
// Per-packet evidence for separating the view-dependent part of the
// opaque light. All three axes must come from the inverse that was used
// to shade these pixels. An adjacent camera in the same buffer can be
// several degrees older during a turn.
struct LightField {
    using Row=std::array<float,4>;
    using Source=std::array<Row,56>;
    Row right{},up{},forward{}; // unit vectors. w contains the source lens and scale
    Row light{},color{};
    Row ambient[3]{};
    static float dot(const Row& a,const Row& b) noexcept {
        return a[0]*b[0]+a[1]*b[1]+a[2]*b[2];
    }
    bool fits(float x,float y) const noexcept {
        return x>0 && y>0 && std::abs(right[3]-x)<.003f*x && std::abs(up[3]-y)<.003f*y;
    }
    bool decode(const Source& s,UINT w,UINT h) noexcept {
        // Validate the projection, screen scale and directional basis,
        // independent of the shader, equipment, material and map IDs.
        for(unsigned i:{0u,7u,8u,9u,10u,11u,13u,50u,51u,52u,53u,54u,55u})
            for(auto v:s[i]) if(!std::isfinite(v)) return false;
        if(std::abs(s[7][0]*w-1)>.0001f || std::abs(s[7][1]*h-1)>.0001f ||
           s[0][0]<.03f || s[0][0]>1 || std::abs(s[0][0]*s[0][1]-1)>.0001f ||
           s[0][3]<1 || s[0][3]>1024 || s[11][3]<=0 || s[11][2]>=0 ||
           std::abs(s[11][0])+std::abs(s[11][1])>.00001f ||
           std::abs(s[11][2]+s[11][3])>.05f*s[11][3]) return false;
        for(int i=0;i<3;++i) {
            right[i]=s[8+i][0];up[i]=s[8+i][1];
            forward[i]=s[8+i][3]-s[11][3]*s[13][i];
            if(std::abs(s[8+i][2]-s[11][2]*s[13][i])>.015f) return false;
            ambient[i]=s[50+i];
            for(float v:ambient[i]) if(std::abs(v)>8) return false;
        }
        const float x=std::sqrt(dot(right,right)),y=std::sqrt(dot(up,up));
        if(!(x>.05f && x<10 && y>.05f && y<5) || std::abs(x*h-y*w)>.01f*x*h) return false;
        for(int i=0;i<3;++i) {right[i]/=x;up[i]/=y;}
        if(std::abs(dot(forward,forward)-1)>.015f || std::abs(dot(right,up))>.001f ||
           std::abs(dot(right,forward))>.008f || std::abs(dot(up,forward))>.008f) return false;
        light=s[55];color=s[54];
        if(std::abs(dot(light,light)-1)>.003f || std::abs(light[3])>1 ||
           std::abs(dot(s[53],light)-1)>.003f || std::abs(s[53][3])>.001f ||
           !(dot(color,color)>.0001f && dot(color,color)<256)) return false;
        for(unsigned i=0;i<3;++i) if(color[i]<0 || std::abs(s[53][i]-light[i])>.002f) return false;
        right[3]=x;up[3]=y;forward[3]=s[0][0];light[3]=s[0][3];
        return true;
    }
};
static_assert(sizeof(LightField)==8*16);

struct NormalTicket {
    std::shared_ptr<LightTicket> image;
    LightField field;
};

// A screen triangle immediately after linear depth writes the light
// subsequently bound to opaque materials. Observe only its inputs. Do
// not change the game's device state, camera or target contents.
class NormalCapture {
    ComPtr<ID3D11Texture2D> destination_,input_;
    ComPtr<ID3D11Buffer> staging_;
    LightPublisher publisher_;
    std::shared_ptr<NormalTicket> pending_;
    UINT width_{},height_{};
    template<class V> static ComPtr<ID3D11Texture2D> texture(V* view) {
        ComPtr<ID3D11Resource> r;
        ComPtr<ID3D11Texture2D> t;
        if(view) view->GetResource(&r);
        if(r) r.As(&t);
        return t;
    }
public:
    void reset() noexcept {destination_.Reset(); input_.Reset(); pending_.reset();}
    void observe(ID3D11DeviceContext* c,UINT w,UINT h) {
        if(!c || destination_ || pending_ || !w || !h) return;
        ComPtr<ID3D11Buffer> cb;
        c->PSGetConstantBuffers(0,1,&cb);
        if(!cb) return;
        D3D11_BUFFER_DESC b{};cb->GetDesc(&b);
        if(b.ByteWidth!=sizeof(LightField::Source) || b.BindFlags!=D3D11_BIND_CONSTANT_BUFFER) return;
        ComPtr<ID3D11RenderTargetView> rt;
        c->OMGetRenderTargets(1,&rt,nullptr);
        ComPtr<ID3D11ShaderResourceView> normal,z;
        c->PSGetShaderResources(0,1,&normal);c->PSGetShaderResources(1,1,&z);
        if(!rt || !normal || !z) return;
        D3D11_RENDER_TARGET_VIEW_DESC r{};rt->GetDesc(&r);
        D3D11_SHADER_RESOURCE_VIEW_DESC s{},d{};normal->GetDesc(&s);z->GetDesc(&d);
        if(r.ViewDimension!=D3D11_RTV_DIMENSION_TEXTURE2D || r.Texture2D.MipSlice ||
           s.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || s.Texture2D.MostDetailedMip ||
           d.ViewDimension!=D3D11_SRV_DIMENSION_TEXTURE2D || d.Texture2D.MostDetailedMip ||
           (d.Format!=DXGI_FORMAT_R24_UNORM_X8_TYPELESS && d.Format!=DXGI_FORMAT_R32_FLOAT)) return;
        auto source=texture(normal.Get()),depth=texture(z.Get()),dst=texture(rt.Get());
        if(!source || !depth || !dst || source==dst) return;
        D3D11_TEXTURE2D_DESC a{},bgr{},raw{};
        source->GetDesc(&a);dst->GetDesc(&bgr);depth->GetDesc(&raw);
        if(a.Width!=w || a.Height!=h || bgr.Width!=w || bgr.Height!=h || raw.Width!=w ||
           raw.Height!=h || !LightPublisher::viewImage(s.Format,a) ||
           !LightPublisher::viewImage(r.Format,bgr)) return;
        ComPtr<ID3D11Device> device,owner;
        c->GetDevice(&device);
        if(staging_) staging_->GetDevice(&owner);
        if(owner!=device) {
            b.BindFlags=b.MiscFlags=b.StructureByteStride=0;
            b.Usage=D3D11_USAGE_STAGING;b.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            if(FAILED(device->CreateBuffer(&b,nullptr,staging_.ReleaseAndGetAddressOf()))) return;
        }
        c->CopyResource(staging_.Get(),cb.Get());
        width_=w;height_=h;
        destination_=std::move(dst);input_=std::move(source);
    }
    std::shared_ptr<NormalTicket> match(ID3D11DeviceContext* c,ID3D11Texture2D* t) {
        if(!input_ || !t || t!=destination_.Get()) return {};
        auto ticket=std::make_shared<NormalTicket>();
        ticket->image=publisher_.publish(c,input_.Get());
        input_.Reset();destination_.Reset();
        if(!ticket->image) return {};
        pending_=ticket;
        return ticket;
    }
    void resolve(ID3D11DeviceContext* c) noexcept {
        destination_.Reset();input_.Reset();
        auto ticket=std::move(pending_);
        if(!ticket) return;
        D3D11_MAPPED_SUBRESOURCE m{};
        if(SUCCEEDED(c->Map(staging_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))) {
            LightField::Source src{};
            if(m.pData) std::memcpy(&src,m.pData,sizeof(src));
            c->Unmap(staging_.Get(),0);
            if(ticket->field.decode(src,width_,height_)) return;
        }
        ticket->image.reset();
    }
};
}
