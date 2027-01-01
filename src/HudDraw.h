#pragma once
#include "Bridge.h"
#include "HudPlacement.h"
#include "HudProjection.h"
#include "Theater.h"
#include "Settings.h"
#include <array>
#include <atomic>

namespace vr {
// A single snapshot and rectangle partition for both eyes. Submit after
// world post-processing, before the stereoscopic pointer.
class HudDraw {
    struct Rect {
        float u0,v0,u1,v1,z,clipTop,clipBottom;
        float contactX{},contactY{},dx{},dy{},ink{};
        float sheetX{},sheetY{},opacity{};
        float band=-1,height{},unseen{};    // the game's own test, see WorldCaption
        float overX{},overY{},overOpacity{}; // text painted on top of a bar
    };
    using Params=HudProjection;
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11VertexShader> vs_;
    ComPtr<ID3D11PixelShader> ps_;
    ComPtr<ID3D11InputLayout> layout_;
    ComPtr<ID3D11Buffer> rectangles_,params_;
    ComPtr<ID3D11Texture2D> detail_;
    ComPtr<ID3D11ShaderResourceView> detailView_;
    bool accented_{};
    bool upload(ID3D11DeviceContext*,const HudDetail&) noexcept;
    ComPtr<ID3D11BlendState> blend_;
    ComPtr<ID3D11SamplerState> sampler_;
    ComPtr<ID3D11RasterizerState> raster_;
    std::shared_ptr<const HudFrame> frame_;
    uint64_t lastFreshPair_{};
    // One strip per band. Shorter spans need fewer vertices. Keep the
    // window overlay last in the largest group.
    static constexpr std::array<unsigned,4> columns{12,32,64,HudProjection::columns};
    std::array<unsigned,columns.size()> bands_{};
    unsigned capacity_{},panels_{},words_{};
    bool ready_{},curved_{};
    float panelArea_{};
    bool init(ID3D11Device*);
    bool partition(ID3D11DeviceContext*,const std::shared_ptr<const HudFrame>&,bool curved);
public:
    // Refreshes that wanted the interface and had no current layout.
    inline static std::atomic<unsigned> without{};
    static constexpr unsigned mostLabels=192;
    struct Pair {
        const Sample* image{};
        HudPlacement panel{};
        float scale{};
        bool hud{},names{};
        float nameScale=1;
        bool displayOnly{};
        HudPlacement::Point emitter=HudPlacement::neutralEmitter;
        const Theater* theater{}; // only for the duration of the current stereo pair
        unsigned nameMask=lab::nameCover.load(std::memory_order_relaxed); // shared by the eyes
        void aim(const FrameInfo& f,const Eye& left,const Eye& right) noexcept {
            emitter=f.grid ? panel.emitter(f.grid.x,f.grid.y,left,right) : HudPlacement::neutralEmitter;
        }
        // Match mapHover. The grid always holds the original physical
        // hand sample, even after locating a newer 3D world ray.
        const HudPlacement* control(const FrameInfo& f) const noexcept {
            // A world ray can be clamped to the bottom of the desktop
            // as the player looks up. That is not a visit to the XP bar.
            if(!f.mapped || !f.grid || !(f.cursorX>=0 && f.cursorY>=0) || displayOnly)return nullptr;
            // The game thread may have tested a newer inventory or a
            // pressed control. Never reclassify that same physical
            // pixel using coverage from a different stereo transfer.
            if(f.grid.route==PointerRoute::Panel)return panel.halfWidth>0 ? &panel:nullptr;
            if(f.grid.route==PointerRoute::World)return nullptr;
            return over(f.grid.x,f.grid.y);
        }
        // Only the visible end of the ray follows relief. Game input,
        // the emitter and the world pick keep the registered client UV.
        const HudPlacement* contact(const FrameInfo& f,bool shown,HudPlacement& local) const noexcept {
            const auto* result=control(f);
            if(!result || !shown || !hud || !image || !image->hud ||
               !image->hud->raised() || displayOnly)return result;
            const float ratio=image->hud->contactScale(f.grid.x,f.grid.y,result);
            if(ratio>=1.f)return result;
            local=result->atRange(ratio);
            return &local;
        }
        bool onControl(FrameInfo& f) const noexcept {
            if(!control(f))return false;
            f.cursorX=f.grid.x;
            f.cursorY=f.grid.y;
            return true;
        }
        const HudPlacement* over(float x,float y) const noexcept {
            if(displayOnly || !hud || !image || !image->hud)return nullptr;
            return image->hud->over(x,y)==HudPlane::None ? nullptr:&panel;
        }
    };
    // What this eye has in front of it: .08 / metres, 0 where nothing was
    // drawn, and the eye it was drawn for, in the frame of `world` below.
    // Without water and glass, as in the depth the game tests names against.
    struct Scene {
        ID3D11ShaderResourceView* depth{};
        Eye eye{};
        bool complete{}; // nothing drawn means sky, not a missing surface
    };
    // Submitted area of the HUD mesh relative to one native layer.
    float panelArea() const noexcept {return panelArea_;}
    void interrupt() noexcept {lastFreshPair_=0;}
    Pair prepare(ID3D11DeviceContext*,const Sample&,const Settings&,uint64_t now,
                 const Theater* theater=nullptr) noexcept;
    bool draw(ID3D11DeviceContext*,ID3D11RenderTargetView*,unsigned w,unsigned h,
              const Eye& desk,const Eye& world,const good_render::Camera& source,const Pair&,
              float signedHalfIpd=0,const Scene* scene=nullptr) const noexcept;
};
} // namespace vr
