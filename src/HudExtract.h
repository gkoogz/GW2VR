#pragma once
#include "Bridge.h"
#include "HudQuads.h"
#include <array>
#include <d3d11_1.h>

namespace vr {
// Game-thread only. The current world, interface and linear depth must
// come from the same Good Render interval. Nothing here owns a swapchain
// buffer or a borrowed game SRV after a callback returns.
class HudExtract {
public:
    // Local, aggregate diagnostics. No strings, cursor samples or images.
    struct Counts {
        unsigned hud{},ui{},submitted{},masks{},ready{},rejected{},withLabels{},mostLabels{};
        unsigned quads{},nativeLabels{},namePasses{},isolated{},tracked{},groups{};
        unsigned tall{},strips{},neighbours{},underlays{},maxHeight{},maxWidth{};
        unsigned pieces{},sheets{},bars{},attached{},digits{},numbers{},placedDigits{};
    };
private:
    Counts counts_{};
    HudQuads native_;
    using Texture=ComPtr<ID3D11Texture2D>;
    using View=ComPtr<ID3D11ShaderResourceView>;
    struct Image {
        Texture texture;
        View view;
        bool copy(ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D*);
        bool bind(ID3D11Device*,ID3D11Texture2D*);
    };
    struct Sheet {
        Texture image;
        ComPtr<ID3D11UnorderedAccessView> pixels;
        bool prepare(ID3D11Device*,unsigned,unsigned,DXGI_FORMAT);
    };
    struct Slot {
        Texture color,read;
        Sheet tiles;
        ComPtr<ID3D11UnorderedAccessView> output;
        std::shared_ptr<HudFrame> layout;
        HudQuadBatch quads;
        bool pending{};
    };
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext1> ctx_;
    ComPtr<ID3DDeviceContextState> state_;
    ComPtr<ID3D11ComputeShader> extract_;
    ComPtr<ID3D11SamplerState> linear_;
    ComPtr<ID3D11Buffer> constants_;
    Image world_,final_,depth_,panels_,startInk_,endInk_;
    // Current colour target is read only during the native label passes.
    // No borrowed resource survives it. The rolling comparison and
    // packed artwork live entirely on the game device.
    View currentTarget_;
    Sheet previousPixels_,tiles_;
    ComPtr<ID3D11ComputeShader> stamp_;
    unsigned sheetWidth_{},sheetHeight_{};
    bool beginTiles(ID3D11Texture2D*,const D3D11_TEXTURE2D_DESC&) noexcept;
    static bool stamp(void*,ID3D11UnorderedAccessView*,unsigned,unsigned) noexcept;
    // Compare the same target on both sides of the name pass. Its
    // address is a transient equality token, never a borrowed reference.
    uintptr_t target_{};
    bool namePass_{};
    static bool nameEdge(void*,ID3D11DeviceContext*,bool beginning) noexcept;
    unsigned nameRows_{};
    Texture grid_;
    ComPtr<ID3D11UnorderedAccessView> gridOut_;
    std::array<Slot,3> slots_{};
    unsigned width_{},height_{};
    uint64_t generation_{},sequence_{};
    bool valid_{},beforeWindows_{};
    bool initialize(ID3D11DeviceContext*);
    bool resize(unsigned w,unsigned h);
    void collect(uint64_t now);
    HudSource latest_{};
public:
    void observe(const good_render::Moment& m,const Bridge&,uint64_t now) noexcept;
    bool submit(ID3D11DeviceContext*,ID3D11Texture2D* final,ID3D11ShaderResourceView* mask,
                const Bridge&,uint64_t now) noexcept;
    Counts counts() const noexcept {return counts_;}
    // The post-render callback also closes a partial interval if GW2
    // omitted a HUD or UI moment during a map or focus transition.
    void finish() noexcept {native_.clear();currentTarget_.Reset();beforeWindows_=namePass_=false;target_=0;}
    void reset() noexcept { finish();if(device_ || ctx_ || counts_.hud || counts_.ui)*this={};}
    HudSource current(uint64_t now,uint64_t generation) const noexcept {
        if(!latest_.layout || !latest_.layout->current(now,generation))return {};
        return latest_;
    }
};
} // namespace vr
