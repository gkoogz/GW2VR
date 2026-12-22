#pragma once
#include "HudFrame.h"
#include <d3d11.h>
#include <wrl/client.h>

namespace vr {
// Read the geometry and two transforms of a possible range-tested UI
// quad. No glyph atlas, text, entity pointer or game shader is retained.
struct HudQuadData {
    float vertex[4][8],vs[44],ps[24];
    bool decode(unsigned w,unsigned h,float farMetres,WorldCaption& out) const noexcept;
};
static_assert(sizeof(HudQuadData)==400);

struct HudQuadBatch {
    static constexpr unsigned limit=192;
    Microsoft::WRL::ComPtr<ID3D11Buffer> read;
    unsigned count{};
    float farMetres{};
    std::vector<WorldCaption> decode(ID3D11DeviceContext*,unsigned w,unsigned h) const;
};

// Only the game thread inside the world -> HUD interval can enqueue a
// sample. The stereo consumer and secondary/deferred contexts are ignored.
class HudQuads {
    inline static thread_local HudQuads* active_{};
    ID3D11DeviceContext* context_{};
    HudQuadBatch batch_{};
    void capture(INT base) noexcept;
public:
    ~HudQuads(){stop();}
    void begin(ID3D11DeviceContext* c) noexcept {
        clear();
        if(c){context_=c;active_=this;}
    }
    void stop() noexcept {if(active_==this)active_=nullptr;}
    void clear() noexcept {stop();context_=nullptr;batch_.count=0;}
    void transfer(ID3D11DeviceContext*,float farMetres,HudQuadBatch&) noexcept;
    static void observe(ID3D11DeviceContext* c,UINT first,INT base) noexcept {
        auto* current=active_;
        if(current && current->context_==c && !first && base>=0 && current->batch_.count<HudQuadBatch::limit)
            current->capture(base);
    }
};
} // namespace vr
