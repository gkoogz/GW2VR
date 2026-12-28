#pragma once
#include "SharedLight.h"
#include "../src/ShadowDepth.h"
#include "../src/LightMemory.h"
#include "RigCost.h"
#include <algorithm>
#include <cmath>
#include <cstring>
#include <vector>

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
    bool sunless() const noexcept {return !(dot(color,color)>.0001f);}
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
        // Under ground there may be no sun. The lamps and the light from
        // everywhere still count, and no direction has to be right.
        if(sunless()) {
            float everywhere=0;
            for(unsigned i=0;i<3;++i) {
                if(color[i]<0) return false;
                for(float v:ambient[i]) everywhere+=std::abs(v);
            }
            // Neither sun nor any other light: not this kind of record.
            if(!(everywhere>.001f)) return false;
            light={0,0,-1,0};color={};
            right[3]=x;up[3]=y;forward[3]=s[0][0];light[3]=s[0][3];
            return true;
        }
        if(std::abs(dot(light,light)-1)>.003f || std::abs(light[3])>1 ||
           std::abs(dot(s[53],light)-1)>.003f || std::abs(s[53][3])>.001f ||
           !(dot(color,color)<256)) return false;
        for(unsigned i=0;i<3;++i) if(color[i]<0 || std::abs(s[53][i]-light[i])>.002f) return false;
        right[3]=x;up[3]=y;forward[3]=s[0][0];light[3]=s[0][3];
        return true;
    }
};
static_assert(sizeof(LightField)==8*16);

// The game adds up the light of a frame lamp by lamp, each drawn over what it
// can reach. The record of a plain lamp: where it is and how far it reaches,
// in the game's units, its colour, and how fast it falls off towards its
// reach. A negative colour takes light away. A lamp with a cone shines along
// an axis: its light counts saturate(dot(direction,axis)+open).
struct Lamp {
    float position[3]{},reach{};
    float color[3]{},fall{};
    float axis[3]{},open{1};
};
static_assert(sizeof(Lamp)==48);
// Only so many lamps go to the shader. More of them, and the ones whose light
// ends farthest from the camera stay out. No lamp may appear or vanish at that
// limit in one step: over the last three metres before it they fade.
inline void nearestLamps(std::vector<Lamp>& lamps,const float* camera,size_t most,
                         std::vector<LampPattern>* projections=nullptr) {
    if(projections && projections->size()!=lamps.size()) {projections->clear();projections=nullptr;}
    if(lamps.size()<=most) return;
    std::vector<std::pair<float,size_t>> order(lamps.size());
    for(size_t i=0;i<lamps.size();++i) {
        const auto& l=lamps[i];
        const float d[]{l.position[0]-camera[0],l.position[1]-camera[1],l.position[2]-camera[2]};
        order[i]={std::sqrt(d[0]*d[0]+d[1]*d[1]+d[2]*d[2])-l.reach,i};
    }
    std::nth_element(order.begin(),order.begin()+most,order.end());
    const float limit=order[most].first;
    std::vector<Lamp> kept;
    std::vector<LampPattern> keptPatterns;
    if(projections) keptPatterns.reserve(most);
    kept.reserve(most);
    for(size_t i=0;i<most;++i) {
        Lamp l=lamps[order[i].second];
        const float share=std::clamp((limit-order[i].first)/120.f,0.f,1.f);
        for(float& c:l.color) c*=share;
        if(share>0) {
            kept.push_back(l);
            if(projections) keptPatterns.push_back((*projections)[order[i].second]);
        }
    }
    lamps=std::move(kept);
    if(projections) *projections=std::move(keptPatterns);
}
struct NormalTicket {
    std::shared_ptr<LightTicket> image;
    LightField field;
    // Everything needed to work out the same light at places the game's
    // camera does not see. Empty rows: not known for this frame.
    static constexpr unsigned maxLamps=128;    // the shader takes this many
    static constexpr unsigned recordedLamps=512; // of so many the nearest are chosen
    LightField::Source sun{};
    bool sunKnown{},lampsKnown{};
    std::vector<Lamp> lamps;
    std::vector<LampPattern> projections;
    std::shared_ptr<LightTicket> patterns;
    UINT patternHeight{};
    unsigned otherLamps{}; // with a shadow of their own, or a block of baked light
    unsigned drawnLamps{}; // before the choice
    std::shared_ptr<LightTicket> shadow; // the sun's shadow maps, R16
    UINT shadowWidth{},shadowHeight{},nearColumns{};
    bool alignedShadow{};
    SunShadow::Address worldAddress{SunShadow::Address::Missing};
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
    ComPtr<ID3D11Buffer> lampStage_;
    std::array<float,NormalTicket::recordedLamps> sign_{};
    std::array<bool,NormalTicket::recordedLamps> cone_{};
    unsigned lamps_{},others_{};
    bool overflow_{};
    bool wanted_{}; // true-light when this frame began: off, none of this work is done
#ifdef GW2VR_RIG
    rigcost::Producer cost_;
#endif
    static constexpr UINT lampBytes=352,coneBytes=432;
    ComPtr<ID3D11ShaderResourceView> sunView_,farView_;
    SunShadow::Address worldAddress_{SunShadow::Address::Missing};
    SunShadow sunShadow_;
    bool haveProjection_{};
    LightPublisher sunPublisher_;
    LightPatterns patterns_;
    LightPublisher patternPublisher_;
    std::array<UINT,NormalTicket::recordedLamps> patternIndex_{};
    template<class V> static ComPtr<ID3D11Texture2D> texture(V* view) {
        ComPtr<ID3D11Resource> r;
        ComPtr<ID3D11Texture2D> t;
        if(view) view->GetResource(&r);
        if(r) r.As(&t);
        return t;
    }
public:
    void reset() noexcept {destination_.Reset(); input_.Reset(); pending_.reset();sunView_.Reset();farView_.Reset();patterns_.reset();lamps_=others_=0;overflow_=false;}
    ID3D11Texture2D* input() const noexcept {return input_.Get();}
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
        patterns_.reset();
        lamps_=others_=0;overflow_=false;
        wanted_=switches::trueLight.on();
        if(!wanted_) {sunView_.Reset();farView_.Reset();return;}
        c->PSGetShaderResources(11,1,sunView_.ReleaseAndGetAddressOf());
        if(!SunShadow::usable(sunView_.Get())) sunView_.Reset();
        static_assert(sizeof(LightField::Source)==SunShadow::projectorBytes);
        haveProjection_=sunView_ && switches::halfShadow.on() && switches::steadyShadows.on() &&
                        sunShadow_.snapshot(c,cb.Get());
        c->PSGetShaderResources(15,1,farView_.ReleaseAndGetAddressOf());
        if(!SunShadow::usableFar(farView_.Get())) farView_.Reset();
        if(farView_) {
            ComPtr<ID3D11SamplerState> sampler;
            c->PSGetSamplers(15,1,&sampler);
            worldAddress_=SunShadow::address(sampler.Get());
        }
        if(lampStage_) lampStage_->GetDevice(owner.ReleaseAndGetAddressOf());
        if(!lampStage_ || owner!=device) {
            D3D11_BUFFER_DESC l{};
            l.ByteWidth=coneBytes*NormalTicket::recordedLamps;
            l.Usage=D3D11_USAGE_STAGING;l.CPUAccessFlags=D3D11_CPU_ACCESS_READ;
            device->CreateBuffer(&l,nullptr,lampStage_.ReleaseAndGetAddressOf());
        }
    }
    // Every further draw into the light until a material reads it. Only its
    // constants are copied, by the GPU, in the order of the game's own work.
    void lamp(ID3D11DeviceContext* c) {
        if(!destination_ || !lampStage_ || !wanted_) return;
#ifdef GW2VR_RIG
        rigcost::Producer::Timer timer(cost_,rigcost::Producer::Lamps);
#endif
        ComPtr<ID3D11RenderTargetView> rt;
        c->OMGetRenderTargets(1,&rt,nullptr);
        ComPtr<ID3D11Resource> to;
        if(rt) rt->GetResource(&to);
        ComPtr<ID3D11Resource> mine;
        destination_.As(&mine);
        if(to!=mine) return;
        ComPtr<ID3D11BlendState> state;
        FLOAT factor[4];UINT mask{};
        c->OMGetBlendState(&state,factor,&mask);
        D3D11_BLEND_DESC blend{};
        if(state) state->GetDesc(&blend);
        const auto& b=blend.RenderTarget[0];
        // The sun itself is written plainly.
        if(!b.BlendEnable) return;
        ComPtr<ID3D11Buffer> cb;
        c->PSGetConstantBuffers(0,1,&cb);
        D3D11_BUFFER_DESC d{};
        if(cb) cb->GetDesc(&d);
        const bool adds=b.BlendOp==D3D11_BLEND_OP_ADD,takes=b.BlendOp==D3D11_BLEND_OP_REV_SUBTRACT;
        const bool cone=d.ByteWidth==coneBytes;
        if((d.ByteWidth!=lampBytes && !cone) || b.SrcBlend!=D3D11_BLEND_ONE || b.DestBlend!=D3D11_BLEND_ONE || !(adds || takes)) {
            ++others_;
            return;
        }
        if(lamps_>=NormalTicket::recordedLamps) {overflow_=true;return;}
        if(cone) {
            ComPtr<ID3D11ShaderResourceView> image;
            ComPtr<ID3D11SamplerState> sampler;
            c->PSGetShaderResources(2,1,&image);c->PSGetSamplers(2,1,&sampler);
            patternIndex_[lamps_]=patterns_.add(image.Get(),sampler.Get());
        }
        c->CopySubresourceRegion(lampStage_.Get(),0,lamps_*coneBytes,0,0,cb.Get(),0,nullptr);
        cone_[lamps_]=cone;
        sign_[lamps_++]=adds?1.f:-1.f;
    }
    // At the completed world. The atlas still holds this frame's shadows.
    void finish(ID3D11DeviceContext* c,bool complete) noexcept {
#ifdef GW2VR_RIG
        struct Frame {
            rigcost::Producer& cost;ID3D11DeviceContext* c;unsigned lamps;bool count;
            ~Frame() {if(count) {cost.collect(c);cost.frame(lamps);}}
        } frame{cost_,c,lamps_,complete && pending_};
        rigcost::Producer::Timer timer(cost_,rigcost::Producer::Shadow);
#endif
        auto view=std::move(sunView_),distant=std::move(farView_);
        if(complete && pending_ && !overflow_ && patternPublisher_.available()) try {
            if(auto* sheet=patterns_.pack(c)) {
                pending_->patterns=patternPublisher_.publish(c,sheet,DXGI_FORMAT_R8G8B8A8_UNORM);
                if(pending_->patterns) pending_->patternHeight=pending_->patterns->handle->height;
            }
        } catch(...) {pending_->patterns.reset();}
        patterns_.reset();
        if(!complete || !pending_ || (!view && !distant) || !sunPublisher_.available()) return;
        try {
#ifdef GW2VR_RIG
            struct Card {
                ID3D11DeviceContext* c;decltype(cost_.begin(nullptr)) q;
                ~Card() {rigcost::Producer::end(c,q);}
            } card{c,cost_.begin(c)};
#endif
            auto* map=sunShadow_.convert(c,view.Get(),distant.Get(),haveProjection_,&pending_->alignedShadow);
            if(!map) return;
            D3D11_TEXTURE2D_DESC d{};map->GetDesc(&d);
            pending_->shadow=sunPublisher_.publish(c,map,DXGI_FORMAT_R16_UNORM);
            if(!pending_->shadow) return;
            pending_->nearColumns=sunShadow_.nearColumns();
            if(distant) pending_->worldAddress=worldAddress_;
            pending_->shadowWidth=d.Width;pending_->shadowHeight=d.Height;
        } catch(...) {pending_->shadow.reset();}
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
            if(ticket->field.decode(src,width_,height_)) {
                // Move only the private cascade projections. The ticket and
                // any later replay carry a complete map and its own mapping.
                if(ticket->alignedShadow && ticket->shadow && ticket->shadowHeight>SunShadow::farSide) {
                    const UINT w=2*ticket->nearColumns,h=2*(ticket->shadowHeight-SunShadow::farSide);
                    if(w && src[14][1]*h==w && w<=4*h)
                        for(UINT i=0;i<w/h;++i) {
                            auto& u=src[16+4*i][3];
                            auto& v=src[17+4*i][3];
                            u=SunShadow::projectedOffset(u,w);
                            v=SunShadow::projectedOffset(v,h);
                        }
                }
                ticket->sun=src;ticket->sunKnown=true;
                ticket->otherLamps=others_;
                readLamps(c,*ticket);
                return;
            }
        }
        ticket->image.reset();
    }
private:
    void readLamps(ID3D11DeviceContext* c,NormalTicket& ticket) noexcept {
        if(overflow_ || !lampStage_ || !wanted_) return;
#ifdef GW2VR_RIG
        rigcost::Producer::Timer timer(cost_,rigcost::Producer::Read);
#endif
        if(!lamps_) {ticket.lampsKnown=true;return;}
        D3D11_MAPPED_SUBRESOURCE m{};
        if(FAILED(c->Map(lampStage_.Get(),0,D3D11_MAP_READ,D3D11_MAP_FLAG_DO_NOT_WAIT,&m))) return;
        try {
            ticket.lamps.reserve(lamps_);
            if(ticket.patterns) ticket.projections.resize(lamps_);
            bool sound=true;
            for(unsigned i=0;i<lamps_;++i) {
                LightField::Row r[4]{};
                std::memcpy(r,static_cast<const uint8_t*>(m.pData)+i*coneBytes+20*sizeof(LightField::Row),
                            (cone_[i]?4:2)*sizeof(LightField::Row));
                Lamp l;
                for(int k=0;k<3;++k) l.position[k]=r[0][k];
                if(cone_[i]) {
                    // Direction, colour, then the slopes and offsets of the
                    // cone and of the distance. The last three rows aim its
                    // authored mask in world space, even behind an occluder.
                    for(int k=0;k<3;++k) {l.axis[k]=r[1][k]*r[3][0];l.color[k]=sign_[i]*r[2][k];}
                    l.open=r[3][1];l.fall=-r[3][2];
                    l.reach=l.fall>0?r[3][3]/l.fall:0;
                    if(ticket.patterns) {
                        float rows[12]{};
                        std::memcpy(rows,static_cast<const uint8_t*>(m.pData)+size_t(i)*coneBytes+24*sizeof(LightField::Row),sizeof rows);
                        LightPatterns::describe(ticket.projections[i],patternIndex_[i],ticket.patternHeight,rows);
                    }
                } else {
                    for(int k=0;k<3;++k) l.color[k]=sign_[i]*r[1][k];
                    l.reach=r[0][3];l.fall=r[1][3];
                }
                for(float v:{l.position[0],l.position[1],l.position[2],l.color[0],l.color[1],l.color[2],
                             l.axis[0],l.axis[1],l.axis[2],l.open})
                    sound=sound && std::isfinite(v) && std::abs(v)<1e6f;
                sound=sound && l.reach>0 && l.reach<1e5f && l.fall>0 && l.fall<1e3f;
                ticket.lamps.push_back(l);
            }
            ticket.drawnLamps=lamps_;
            if(sound) nearestLamps(ticket.lamps,ticket.sun[13].data(),NormalTicket::maxLamps,&ticket.projections);
            ticket.lampsKnown=sound;
        } catch(...) {}
        if(!ticket.lampsKnown) ticket.lamps.clear();
        c->Unmap(lampStage_.Get(),0);
    }
};
}
