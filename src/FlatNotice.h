#pragma once
#include <windows.h>
#include <atomic>
#include <cstdint>

struct ImDrawData;
namespace vr {
// The card on the monitor while VR runs, in the middle from left to right
// and in the upper third, clear of the game's own boxes. It is drawn into the
// finished picture after the headset has its copy, and is no ImGui window, so
// no window list, capture or HUD pass can pick it up.
//
// The player in VR uses the same mouse, and the cursor crosses the card all
// the time. So the card never takes a message from the game. Its button
// answers only to a press that starts on it and stays there for a second with
// the hand at rest. A click, a camera drag or a chord never stops VR.
class FlatNotice {
public:
    static constexpr uint64_t holdMs=1000;
    static constexpr float above=.30f; // its middle, as a part of the picture's height
    struct Input {
        bool shown{},ready{};  // on the picture, and the game is in front with no add-on window under the cursor
        bool down{},other{};   // the main button, any other button
        bool cursor{};         // Windows shows the cursor
        float x{},y{};         // of the cursor, in client pixels
        uint64_t now{};
    };
    struct Box {
        float l{},t{},r{},b{};
        bool has(float x,float y) const noexcept {return x>=l && x<r && y>=t && y<b;}
    };
    // Once per frame. True once, when the button was held long enough.
    bool step(const Input&) noexcept;
    // Any thread. Raw packets of a real mouse. The game hides and moves the
    // Windows cursor during a drag, so only these show whether the hand moved.
    void message(UINT msg,LPARAM) noexcept;
    void moved(LONG dx,LONG dy) noexcept {x_+=dx;y_+=dy;}
    // Needs a frame of ImGui for its font. Draws nothing on a tiny picture.
    void draw(float width,float height,void (*paint)(void*,const ImDrawData&),void* with);
    const Box& card() const noexcept {return card_;}
    const Box& button() const noexcept {return button_;}
private:
    static constexpr uint64_t settleMs=150; // packets from before the press may still be queued
    static constexpr LONG rest=120;         // raw counts
    Box card_,button_;
    uint64_t since_{};
    float held_{};
    bool was_{true},over_{};
    std::atomic<bool> counting_{},broken_{};
    std::atomic<LONG> x_{},y_{};
};
} // namespace vr
