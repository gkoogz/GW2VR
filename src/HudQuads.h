#pragma once
#include "HudFrame.h"
#include <array>
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Read the geometry and two transforms of a possible range-tested UI
// quad. A visible aligned run may also address a private GPU copy of
// the current frame's lettering. There is no text or entity lookup.
enum class HudReject { None,Faded,Layout,Range,Shape,Size,Glyph,Count };
struct HudQuadData {
    float vertex[4][8],vs[44],ps[24];
    bool decode(unsigned w,unsigned h,float farMetres,WorldCaption& out,
                WorldCaption::Kind kind=WorldCaption::Kind::Text,HudReject* why=nullptr) const noexcept;
};
static_assert(sizeof(HudQuadData)==400);

struct HudQuadBatch {
    static constexpr unsigned limit=192;
    Microsoft::WRL::ComPtr<ID3D11Buffer> read;
    unsigned count{},isolated{};
    unsigned over{},late{}; // draws beyond the limit, and names after both runs
    using Rejects=std::array<unsigned,size_t(HudReject::Count)>;
    struct Layout {unsigned stride;WorldCaption::Kind kind;unsigned page;};
    Layout draws[limit]{};
    float farMetres{};
    bool decode(ID3D11DeviceContext*,unsigned w,unsigned h,std::vector<WorldCaption>&,Rejects* rejects=nullptr) const;
};

// Only the game thread inside the world -> HUD interval can enqueue a
// sample. The stereo consumer and secondary/deferred contexts are ignored.
class HudQuads {
    inline static thread_local HudQuads* active_{};
    ID3D11DeviceContext* context_{};
    HudQuadBatch batch_{};
    // Open/close a bounded run of related name draws. The last flag
    // marks a single continuation past an unrelated batch.
    using Edge=bool(*)(void*,ID3D11DeviceContext*,bool,bool) noexcept;
    Edge edge_{};
    void* owner_{};
    // GW2's compass is already composited from a view of the live map.
    // Its own transform identifies the footprint independently of UI size.
    Microsoft::WRL::ComPtr<ID3D11Buffer> compass_;
    bool inside_{},haveCompass_{};
    unsigned pendingIcons_{};
    Microsoft::WRL::ComPtr<ID3D11Texture2D> letters_;
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sheet_;
    // Hold an identity reference until the last observed draw so a
    // released address cannot be reused for a different page.
    Microsoft::WRL::ComPtr<ID3D11ShaderResourceView> sources_[12]{};
    unsigned used_{};
    unsigned remember(ID3D11ShaderResourceView* ink) noexcept;
    bool capture(INT base) noexcept;
    void close() noexcept {
        const bool resumed=batch_.isolated!=0;
        if(inside_ && edge_ && edge_(owner_,context_,false,resumed))
            batch_.isolated=batch_.count;
        else edge_=nullptr;
        if(resumed || !batch_.isolated)edge_=nullptr;
        inside_=false;
    }
public:
    ID3D11Buffer* compass() const noexcept {return haveCompass_?compass_.Get():nullptr;}
    unsigned pages() const noexcept {return used_;}
    ID3D11ShaderResourceView* sheet() const noexcept {return used_?sheet_.Get():nullptr;}
    ~HudQuads(){stop();}
    void begin(ID3D11DeviceContext* c,void* owner=nullptr,Edge edge=nullptr) noexcept {
        clear();
        if(c){context_=c;active_=this;owner_=owner;edge_=edge;}
    }
    void stop() noexcept {
        if(active_==this)active_=nullptr;
        for(unsigned j=0;j<used_;++j)sources_[j].Reset();
    }
    void clear() noexcept {
        stop();context_=nullptr;owner_=nullptr;edge_=nullptr;inside_=haveCompass_=false;
        batch_.count=batch_.isolated=batch_.over=batch_.late=pendingIcons_=used_=0;
    }
    // The first different draw is the last safe point to copy the
    // finished name pass. Never read a context from clear()/destruction.
    static void boundary(ID3D11DeviceContext* c) noexcept {
        auto* current=active_;
        if(current && current->context_==c && current->inside_)current->close();
    }
    void transfer(ID3D11DeviceContext*,float farMetres,HudQuadBatch&) noexcept;
    static void observe(ID3D11DeviceContext* c,UINT first,INT base) noexcept {
        auto* current=active_;
        if(!current || current->context_!=c)return;
        if(!first && base>=0 && current->capture(base))return;
        boundary(c);
    }
};
} // namespace vr
