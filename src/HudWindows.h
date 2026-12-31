#pragma once
#include <cstdint>
#include <memory>
#include <d3d11.h>

namespace vr {
struct HudFrame;
namespace panels {
// Validate the current picture only. Coordinates are clipped, half-open
// client pixels. Pitch is measured in 32-bit words in the 4x4 grid.
bool painted(const HudFrame&,const uint32_t* votes,unsigned pitch,bool detailed,
             unsigned l,unsigned t,unsigned r,unsigned b,bool measured) noexcept;
}

// A slot has its own late-window transform buffer. A successful read of
// the HUD tiles does not guarantee a successful read of this buffer.
class WindowReadback {
    enum class State : uint8_t { Empty, Pending, Ready };
    State state_{};
public:
    void submit(bool complete) noexcept {state_=complete?State::Pending:State::Empty;}
    bool pending() const noexcept {return state_==State::Pending;}
    template<class Read>
    bool prepare(Read&& read) noexcept {
        if(!pending())return true;
        const HRESULT hr=read();
        if(hr==DXGI_ERROR_WAS_STILL_DRAWING)return false;
        // A permanent error cannot hold up labels or the base HUD.
        state_=SUCCEEDED(hr)?State::Ready:State::Empty;
        return true;
    }
    bool consume() noexcept {
        if(state_!=State::Ready)return false;
        state_=State::Empty;
        return true;
    }
};

// The very same late draws which produced a frame's window strip. The
// in-flight list moves with the HUD readback slot. No window can be reused
// on another picture, including when the game skips a callback or a read.
class HudWindows {
    struct List;
    std::shared_ptr<List> list_;
    unsigned width_{},height_{};
    WindowReadback readback_;
public:
    void begin(unsigned w,unsigned h) noexcept;
    void draw(ID3D11DeviceContext*,unsigned n,bool quad) noexcept;
    void stop(ID3D11Texture2D* final) noexcept;
    void clear() noexcept;
    void transfer(HudWindows& to) noexcept;
    // False leaves the entire slot pending until a later collection.
    bool prepare(ID3D11DeviceContext*) noexcept;
    void resolve(HudFrame&,const uint32_t* cells,unsigned pitch,
                 const uint32_t* windowStats=nullptr) noexcept;
    bool observing() const noexcept {return width_!=0;}
};
} // namespace vr
