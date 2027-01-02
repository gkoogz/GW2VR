#pragma once
#include "CurvedScreen.h"
#include <atomic>
#include <cstdint>
#include <memory>
#include <mutex>

namespace vr {
// Carries the add-on overlay (Nexus, its menus and other add-on windows)
// from the game's graphics device to the headset. It is separate from the
// game HUD, which is measured before the overlay exists. One producer and
// one reader. A resize may keep one previous generation until the reader
// drops its snapshot. The producer owns destruction of all game objects.
class MenuFeed {
    friend struct MenuFeedOwnerTest;
    struct Shared;
public:
    // Producer, on the game's render thread. begin() returns a target of
    // the requested size, already owned, or null when the headset is
    // reading. Every successful begin() must be followed by end().
    ID3D11RenderTargetView* begin(ID3D11Device*,unsigned width,unsigned height) noexcept;
    void end(ID3D11DeviceContext*,const float bounds[4]) noexcept;
    void hide() noexcept;               // no window is open
    void pointer(float x,float y) noexcept; // negative when outside a window
    void reset() noexcept;

    // Consumer, on the headset thread.
    class Reader {
    public:
        void update(MenuFeed&,ID3D11Device*,ID3D11DeviceContext*) noexcept;
        // Fills everything except the placement. False when there is
        // nothing to draw.
        bool sheet(CurvedScreen::Sheet&) const noexcept;
        // Consumer-side receipt. Never infer image delivery from a producer tick.
        uint64_t revision() const noexcept {return visible_ && image_ ? sequence_ : 0;}
        // The same physical hand that ImGui accepted. Never reuse a
        // hidden sheet's last pixel as a live pointer on another window.
        bool pointer(float& u,float& v) const noexcept {
            if(!visible_ || !image_ || !sequence_ || !(cursorX_>=0 && cursorX_<1 && cursorY_>=0 && cursorY_<1))
                return false;
            u=cursorX_;v=cursorY_;
            return true;
        }
        void reset() noexcept {*this={};}
    private:
        std::weak_ptr<Shared> source_;
        Microsoft::WRL::ComPtr<ID3D11Texture2D> input_;
        Microsoft::WRL::ComPtr<IDXGIKeyedMutex> gate_;
        ScreenImage image_;
        uint64_t sequence_{};
        float bounds_[4]{};
        float cursorX_=-1,cursorY_=-1;
        bool visible_{};
    };
private:
    std::mutex lock_;
    std::shared_ptr<Shared> shared_;
    std::shared_ptr<Shared> retired_; // producer only
    void reap() noexcept;
    uint64_t sequence_{};
    float bounds_[4]{};
    bool visible_{};
    std::atomic<uint64_t> pointer_{outside()};
    static uint64_t outside() noexcept;
};
} // namespace vr
