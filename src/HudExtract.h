#pragma once
#include "Bridge.h"
#include "DrawCamera.h"
#include "HudQuads.h"
#include "HudCompass.h"
#include <array>
#include <d3d11_1.h>
#ifdef GW2VR_TEST_HUD_SCAN
#include "../tests/HudAhead.h"
#endif
#ifdef GW2VR_TEST_HUD_BLANK
#include "../tests/HudProof.h"
#endif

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
        unsigned bars{},attached{},digits{},numbers{},placedDigits{},resumed{};
        unsigned tall{},strips{},neighbours{},underlays{},maxHeight{},maxWidth{};
        unsigned matchedViews{},correctedViews{},registeredViews{},textLagPercent{},compasses{},darkCompasses{};
        DrawCamera::Coverage camera{};
        unsigned lettering{},textRuns{},modals{},maxDecode{};
        unsigned raisedMenus{},raisedDialogs{},maxStack{},noOwner{},windowBusy{};
        unsigned lateWindows{},lostWindows{},accent[HudDetail::Kinds]{};
        DialogEvidence dialogs{};
        // What the headset does not get to show, and why.
        unsigned hiddenText{},coveredText{},duplicates{},unpaged{},looseInk{};
        unsigned border[4]{}; // left, top, right, bottom
        unsigned overLimit{},lateNames{},replaced{},expired{};
        HudQuadBatch::Rejects rejects{};
    };
private:
    Counts counts_{};
    HudQuads native_;
    HudCompass compass_;
    using Texture=ComPtr<ID3D11Texture2D>;
    using View=ComPtr<ID3D11ShaderResourceView>;
    struct Image {
        Texture texture;
        View view;
        bool copy(ID3D11Device*,ID3D11DeviceContext*,ID3D11Texture2D*);
        bool bind(ID3D11Device*,ID3D11Texture2D*);
    };
    struct Slot {
        Texture color,read;
        ComPtr<ID3D11UnorderedAccessView> output;
        std::shared_ptr<HudFrame> layout;
        HudQuadBatch quads;
        DrawCamera::Ticket view;
        bool pending{},unconfirmed{};
#if defined(GW2VR_TEST_COPY_TIME) && defined(GW2VR_TEST_HUD_BLANK)
        unsigned jobRun{},jobId{};
#endif
    };
    ComPtr<ID3D11Device> device_;
    ComPtr<ID3D11DeviceContext1> ctx_;
    ComPtr<ID3D11ComputeShader> extract_;
#ifdef GW2VR_TEST_HUD_BLANK
    ComPtr<ID3D11ComputeShader> blank_,witness_;
    audit::HudProof hudProof_;
#endif
    ComPtr<ID3D11SamplerState> linear_;
    ComPtr<ID3D11Buffer> constants_;
    Image world_,final_,depth_,panels_,startInk_,endInk_;
    // Allocate these only on the first split name pass. Never sample
    // the game target while a native draw is in progress.
    Image resumedStart_,resumedEnd_;
    // Compare the same target on both sides of the name pass. Its
    // address is a transient equality token, never a borrowed reference.
    uintptr_t target_{},firstWindowTarget_{};
    DrawCamera::Ticket worldView_;
    bool namePass_{},resumed_{};
    static bool nameEdge(void*,ID3D11DeviceContext*,bool beginning,bool resumed) noexcept;
    unsigned nameRows_{},extraRows_{},letterRows_{};
    Texture grid_;
    ComPtr<ID3D11UnorderedAccessView> gridOut_;
    // What earlier frames proved about the opacity of each block of fixed
    // artwork. One is read while the other is written.
    struct Memory {Texture texture;View view;ComPtr<ID3D11UnorderedAccessView> out;};
    std::array<Memory,2> proven_{};
    unsigned provenAt_{};
    uint64_t provenTime_{};
    bool provenValid_{};
    std::array<Slot,3> slots_{};
    unsigned width_{},height_{};
    uint64_t generation_{},sequence_{};
    bool valid_{},beforeWindows_{},flatText_{};
    struct EndGame {
        uint64_t generation{},began{};
        unsigned width{},height{};
        DXGI_FORMAT format{};
        View mask;
    } tail_;
    bool initialize(ID3D11DeviceContext*);
    bool resize(unsigned w,unsigned h);
    void collect(uint64_t now);
    HudSource latest_{};
#ifdef GW2VR_TEST_HUD_SCAN
    std::unique_ptr<hud::Ahead> ahead_;
    void prepareLayout(uint64_t now,uint64_t generation) noexcept;
#endif
public:
    void observe(const good_render::Moment& m,const Bridge&,uint64_t now,
                 const DrawCamera::Ticket& view={},bool beforeHost=false,bool flatText=false) noexcept;
    bool awaitingGame() const noexcept {return tail_.generation!=0;}
    bool endGame(ID3D11Texture2D* output,const Bridge&,uint64_t now) noexcept;
    bool submit(ID3D11DeviceContext*,ID3D11Texture2D* final,ID3D11ShaderResourceView* mask,
                const Bridge&,uint64_t now) noexcept;
    Counts counts() const noexcept {return counts_;}
    // The post-render callback also closes a partial interval if GW2
    // omitted a HUD or UI moment during a map or focus transition.
    void finish() noexcept {
        native_.clear();worldView_.reset();tail_={};
        flatText_=beforeWindows_=namePass_=resumed_=false;target_=firstWindowTarget_=0;
    }
    void reset() noexcept { finish();if(device_ || ctx_ || counts_.hud || counts_.ui)*this={};}
    HudSource current(uint64_t now,uint64_t generation) const noexcept {
        if(!latest_.layout || !latest_.layout->current(now,generation))return {};
        return latest_;
    }
};
} // namespace vr
