#pragma once
#include "CardTime.h"
#include "LiveSwitch.h"
#include <d3d11.h>
#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>

namespace vr {
// When the headset's picture is taken for an eye.
// Old order: taken first, then the whole eye is recorded.
// New order: the world is recorded into the add-on's own picture and handed to
// the card, and only then the headset's picture is taken, for the last pass.
// The suspicion behind it (25 December): Windows may hold back all commands that
// come after the headset's picture was taken until the headset software has let
// go of it. In the old order that is the whole eye, and our own time stamps wait
// with it and show nothing. The picture is the same in both.
//
// One version-specific request enables timed order changes for one
// session of at most 16 foreground minutes. Keep the usual order until
// real headset times are available (tools/measure/headset/order.py).
// Rig cadence alone cannot establish the cost of headset acquisition.
//
// Dynamic resolution goes by how long a pair spans the card. In the new order the
// game's work gets in between the pieces of a pair, which then spans 4 ms more at
// the same cost of its own (rig, 25 December). So while the orders alternate, the
// size is held in the new blocks at what the old block before had left, and with a
// fixed order the old one stays wherever dynamic resolution is on.
// If a new block makes the eyes clearly slower it ends at once, and the rest of its
// round of four keeps the old order.
namespace switches {
// Which order holds while nothing alternates. On: the new one.
inline LiveSwitch lateImage{"late-image",false};
// Off: the order is fixed by late-image. A test rig measures one order at a time.
inline LiveSwitch lateAlternate{"late-alternate",false};
}
class LateImage {
public:
    static constexpr double blockMs=60000;
    // Old, new, new, old: does not fall in step with something that itself
    // changes every minute or two, and a slow drift hits both alike.
    static constexpr bool pattern[4]{false,true,true,false};
    struct Window {
        unsigned oldPairs{},newPairs{};
        unsigned changes{};       // of the order inside this window: leave it out
        unsigned block{};         // counts the minutes, from 0
        bool alternates{},failed{},background{};
        unsigned ended{};         // new blocks broken off so far, because they were slower
        unsigned width{};         // of the world, 0 if it changed within the window
        bool sizes{};
        // The chain of the left eye: how many pictures it has, how often each
        // was taken, and how many pictures lay between two uses of the same one
        // at least. With three, the one taken was last shown two pictures ago.
        static constexpr unsigned most=6;
        unsigned images{},apart{};
        unsigned taken[most]{};
        const char* order() const noexcept {
            return oldPairs && newPairs?"mixed":newPairs?"new":oldPairs?"old":"none";
        }
    };
private:
    // For the rest of the program's life, also after VR was started again.
    inline static std::atomic<bool> failed_{},late_{},trial_{};
    bool alternating() const noexcept {
        return switches::lateAlternate.on() || (block_<16 && trial_.load(std::memory_order_relaxed));
    }
    double last_{},spent_{};
    unsigned block_{},turn_{},used_[Window::most]{};
    bool any_{},now_{};
    Window window_;
    // Pairs in each whole second of shown world. The last 20 of an old block are
    // what a new one is measured against.
    static constexpr unsigned kept=20;
    std::array<unsigned short,kept> second_{};
    unsigned seconds_{},pairs_{},ended_{},broken_{~0u};
    double slice_{};
    float usual_{};
    float rate(unsigned n) const noexcept {
        unsigned sum=0;
        for(unsigned i=0;i<n;++i) sum+=second_[(seconds_-1-i)%kept];
        return float(sum)/float(n);
    }
    void restart() noexcept {seconds_=pairs_=0;slice_=0;}
    // Whether the running new block has to end. Two sizes of fault: a few seconds
    // far below the usual rate, or somewhat more of them clearly below it.
    bool slower() const noexcept {
        return usual_>0 && ((seconds_>=3 && rate(3)<.70f*usual_) || (seconds_>=6 && rate(5)<.85f*usual_));
    }
public:
    static void fail() noexcept {failed_=true;}
    static bool failed() noexcept {return failed_;}
    // The order of the pair being drawn, for whoever measures it.
    static bool late() noexcept {return late_;}
    // Armed by an explicit local request, consumed once per headset session.
    static void trial(bool on) noexcept {trial_.store(on,std::memory_order_relaxed);}
    // A pair that keeps the old order whatever the minute says.
    static bool usual() noexcept {late_=false;return false;}
#ifdef GW2VR_TEST_HANDOFF
    static void forget() noexcept {failed_=false;}
    // Completed handovers, as opposed to the order requested by next().
    inline static std::atomic<unsigned> testEarlyPairs{},testLatePairs{};
#endif
    // Before each pair of eyes that shows the world. Never inside one. Time in
    // which no world is shown does not count.
    // dynamic: the resolution follows the load.
    bool next(double ms,bool dynamic=false,bool foreground=true) noexcept {
        const bool alternates=alternating();
        // Other windows can stall both the game and xrEndFrame. Neither
        // count those pairs toward the minute nor let them trip the guard
        // against a slower order. Resume on a fresh interval after focus.
        if(alternates && !foreground) {
            last_=0;
            window_.background=true;
            return usual();
        }
        if(std::isfinite(ms)) {
            if(last_>0 && ms>last_ && ms-last_<500) {
                spent_+=ms-last_;slice_+=ms-last_;++pairs_;
                if(slice_>=1000) {
                    second_[seconds_++%kept]=(unsigned short)(std::min(1000.*pairs_/slice_+.5,60000.));
                    pairs_=0;slice_=0;
                }
            }
            last_=ms;
        }
        if(alternates) while(spent_>=blockMs) {
            spent_-=blockMs;++block_;
            if(!now_) usual_=seconds_>=10?rate(std::min(seconds_,kept)):0;
        }
        else spent_=0;
        if(alternates && now_ && slower()) {++ended_;broken_=block_/4;}
        // Without a usual rate there is nothing to protect him by: keep the old.
        const bool want=!failed_ && (alternates?pattern[block_%4] && broken_!=block_/4 && usual_>0:switches::lateImage.on() && !dynamic);
        if(any_ && want!=now_) {++window_.changes;restart();}
        any_=true;
        late_=want;
        return now_=want;
    }
#ifdef GW2VR_RIG
    unsigned rigBlock() const noexcept {return block_;}
    double rigElapsed() const noexcept {return spent_;}
#endif
    // The size of the world stays while the new order is on trial.
    bool holdsSize() const noexcept {return now_ && alternating();}
    void size(unsigned width) noexcept {
        if(window_.width && window_.width!=width) window_.sizes=true;
        window_.width=width;
    }
    // After the pair: did both eyes really take their picture late?
    void image(unsigned index,unsigned images) noexcept {
        ++turn_;
        window_.images=images;
        if(index>=Window::most) return;
        ++window_.taken[index];
        if(used_[index]) {
            const unsigned gap=turn_-used_[index];
            window_.apart=window_.apart?std::min(window_.apart,gap):gap;
        }
        used_[index]=turn_;
    }
    void drawn(bool late) noexcept {
        ++(late?window_.newPairs:window_.oldPairs);
#ifdef GW2VR_TEST_HANDOFF
        ++(late?testLatePairs:testEarlyPairs);
#endif
    }
    Window take() noexcept {
        auto out=window_;
        if(out.sizes) out.width=0;
        out.ended=ended_;
        out.block=block_;out.alternates=alternating();out.failed=failed_;
        window_={};
        return out;
    }
    // The world goes to the card before the picture is asked for. Without this
    // the new order gains nothing: the driver keeps commands until told.
    template<class Take> static auto handOver(ID3D11DeviceContext* world,Take&& take) {
        world->OMSetRenderTargets(0,nullptr,nullptr);
        CardStamps::beforeImage(); // still the world's, so it goes with the flush
        world->Flush();
        CardStamps::handed();
        auto got=take();
        CardStamps::afterImage();
        return got;
    }
};
} // namespace vr
