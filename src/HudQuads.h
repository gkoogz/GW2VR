#pragma once
#include "HudFrame.h"
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Read the geometry and two transforms of a possible range-tested UI
// quad. No glyph atlas, text, entity pointer or game shader is retained.
struct HudQuadData {
    float vertex[4][8],vs[44],ps[24];
    bool decode(unsigned w,unsigned h,float farMetres,WorldCaption& out,
                WorldCaption::Kind kind=WorldCaption::Kind::Text) const noexcept;
};
static_assert(sizeof(HudQuadData)==400);

struct HudQuadBatch {
    static constexpr unsigned limit=192;
    Microsoft::WRL::ComPtr<ID3D11Buffer> read;
    unsigned count{},isolated{};
    bool tiles{};
    struct Layout {unsigned stride;WorldCaption::Kind kind;};
    Layout draws[limit]{};
    float farMetres{};
    bool decode(ID3D11DeviceContext*,unsigned w,unsigned h,std::vector<WorldCaption>&) const;
};

// Only the game thread inside the world -> HUD interval can enqueue a
// sample. The stereo consumer and secondary/deferred contexts are ignored.
class HudQuads {
    inline static thread_local HudQuads* active_{};
    ID3D11DeviceContext* context_{};
    HudQuadBatch batch_{};
    using Edge=bool(*)(void*,ID3D11DeviceContext*,bool) noexcept;
    Edge edge_{};
    using Stamp=bool(*)(void*,ID3D11UnorderedAccessView*,unsigned,unsigned) noexcept;
    Stamp stamp_{};
    Microsoft::WRL::ComPtr<ID3D11Buffer> upload_;
    Microsoft::WRL::ComPtr<ID3D11UnorderedAccessView> raw_;
    bool pending_{},useRaw_{};
    void painted() noexcept {
        if(!pending_)return;
        pending_=false;
        const unsigned k=batch_.count-1;
        if(!stamp_(owner_,raw_.Get(),k,batch_.draws[k].stride))stamp_=nullptr;
    }
    void* owner_{};
    bool inside_{},combat_{};
    unsigned pendingIcons_{};
    bool capture(INT base) noexcept;
    void close() noexcept {
        if(inside_ && edge_ && edge_(owner_,context_,false)){
            batch_.isolated=batch_.count;
            batch_.tiles=stamp_ && useRaw_;
            combat_=true;
        }
        inside_=false;edge_=nullptr;
    }
public:
    ~HudQuads(){stop();}
    void begin(ID3D11DeviceContext* c,void* owner=nullptr,Edge edge=nullptr,Stamp stamp=nullptr) noexcept {
        clear();
        if(c){context_=c;active_=this;owner_=owner;edge_=edge;stamp_=stamp;}
    }
    void stop() noexcept {if(active_==this)active_=nullptr;}
    void clear() noexcept {
        stop();context_=nullptr;owner_=nullptr;edge_=nullptr;inside_=false;
        batch_.count=batch_.isolated=pendingIcons_=0;
        combat_=pending_=useRaw_=batch_.tiles=false;
        stamp_=nullptr;
    }
    // The first different draw is the last safe point to copy the
    // finished name pass. Never read a context from clear()/destruction.
    static void boundary(ID3D11DeviceContext* c) noexcept {
        auto* current=active_;
        if(current && current->context_==c){
            current->painted();
            if(current->inside_)current->close();
            current->combat_=false;
        }
    }
    void transfer(ID3D11DeviceContext*,float farMetres,HudQuadBatch&) noexcept;
    static void observe(ID3D11DeviceContext* c,UINT first,INT base) noexcept {
        auto* current=active_;
        if(!current || current->context_!=c)return;
        current->painted();
        if(!first && base>=0 && current->batch_.count<HudQuadBatch::limit && current->capture(base))return;
        boundary(c);
    }
};
} // namespace vr
