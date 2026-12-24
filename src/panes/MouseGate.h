#pragma once
#include "Types.h"

// Which mouse event goes where while a window is used. No Windows calls.
// Package C, milestone 2.
namespace vr::pane {
struct MouseIn{enum class From:uint8_t{Player,Camera,Own} from{};
               UINT message{};POINT to{},now{};int wheel{};uint64_t time{};};
struct MouseContext{const Scene& scene;const Real& real;const Focus& focus;bool lease{};uint64_t now{};};
struct MouseOut{bool swallow{},place{};POINT at{};};         // place: set the cursor after the callback
// None: a press may pass. Otherwise step() swallows the pair and tells the
// headset with Event::Kind::Cancel and this reason.
inline Refusal blocked(const MouseContext&,POINT) noexcept {return Refusal::NoInput;}
class MouseGate{
public:
    void seed(uint8_t /*buttonsDown*/) noexcept {}
    MouseOut step(const MouseIn&,const MouseContext&,Event& /*out*/) noexcept {return {};}
    bool owns() const noexcept {return false;}               // a pressed button is ours
    const Hand& hand() const noexcept {return hand_;}
private:
    Hand hand_{};
};
} // namespace vr::pane
