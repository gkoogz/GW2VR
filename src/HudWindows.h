#pragma once
#include <cstdint>
#include <memory>
#include <d3d11.h>

namespace vr {
struct HudFrame;
// Result of the late window pass only. A raised surface from the tile
// pass can survive any of the refusals below. Neither pass reads this
// result to make a later placement or input decision.
enum class WindowResult : uint8_t { MissingList, WrongPage, NoShape, Bounds, NoInk, Placed };
// Independent of the dimmer, tile and bounds checks. This is evidence
// about the current list only, never a reason to change drawing or input.
enum class DecisionShape : uint8_t { NoList, Other, Matched };

struct DialogEvidence {
    unsigned byShape{},byTiles{},primary{},missing{},page{},shape{},bounds{},ink{};
    unsigned dropped{},oneFrame{};
    unsigned listed{},dimmedShape{},plainShape{},flatEntry{},flatUnknown{};
    // Count regions that reached the common profile, before any particular
    // viewer's placement or motion. No evidence of presentation is implied.
    unsigned record(const HudFrame&,WindowResult,DecisionShape) noexcept;
    void observe(uint64_t generation,uint64_t sequence,bool modal,bool late,
                 bool raised,WindowResult result,DecisionShape source=DecisionShape::NoList) noexcept {
        listed+=source!=DecisionShape::NoList;
        if(source==DecisionShape::Matched)++(modal?dimmedShape:plainShape);
        const bool next=generation && generation==generation_ && last_ &&
                        sequence && sequence-1==last_;
        const bool preceded=next && modal_;
        generation_=generation;last_=sequence;modal_=modal;
        if(!modal){up_=loss_=false;return;}
        if(!raised){
            flatEntry+=next && !preceded;
            flatUnknown+=!next;
        }
        // Only consecutive source pictures from the same generation can
        // establish a dip. A skipped read, map change or nonmodal breaks it.
        const bool loss=preceded && up_ && !raised;
        dropped+=loss;
        oneFrame+=preceded && loss_ && raised;
        up_=raised;loss_=loss;
        if(raised){++(result==WindowResult::Placed?byShape:byTiles);return;}
        if(!late){++primary;return;} // the earlier page has no late decision draws
        switch(result){
        case WindowResult::MissingList: ++missing;break;
        case WindowResult::WrongPage: ++page;break;
        case WindowResult::NoShape: ++shape;break;
        case WindowResult::Bounds: ++bounds;break;
        case WindowResult::NoInk: ++ink;break;
        case WindowResult::Placed: break; // invariant: a placed dialog has relief
        }
    }
private:
    uint64_t generation_{},last_{};
    bool modal_{},up_{},loss_{};
};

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
    bool pinned_{};
    WindowReadback readback_;
public:
    static constexpr unsigned drawLimit=3072;
    void begin(unsigned w,unsigned h) noexcept;
    void draw(ID3D11DeviceContext*,unsigned n,bool quad) noexcept;
    // Only real UI transforms on the owning surface justify a later look.
    bool pinControls(uintptr_t owner) noexcept;
    void stopOn(uintptr_t owner) noexcept;
    void stop(ID3D11Texture2D* final) noexcept {
        stopOn(reinterpret_cast<uintptr_t>(static_cast<ID3D11Resource*>(final)));
    }
    void clear() noexcept;
    void transfer(HudWindows& to) noexcept;
    // False leaves the entire slot pending until a later collection.
    bool prepare(ID3D11DeviceContext*) noexcept;
    WindowResult resolve(HudFrame&,const uint32_t* cells,unsigned pitch,
                 const uint32_t* windowStats=nullptr,DecisionShape* evidence=nullptr) noexcept;
    bool observing() const noexcept {return width_!=0;}
};
} // namespace vr
