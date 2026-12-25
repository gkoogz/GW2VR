#pragma once
#include "CardTime.h"
#include "LiveSwitch.h"
#include <d3d11.h>
#include <algorithm>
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
// VERSION 0.9.51.6 ONLY: the order changes by itself, with the owner's consent,
// so that one session compares both. The next version has ONE order, decided by
// that log (scratch/outline-evidence/order.py). Then `alternates` goes, and this
// class with it.
namespace switches {
// Which order holds while nothing alternates. On: the new one.
inline LiveSwitch lateImage{"late-image",false};
// Off: the order is fixed by late-image. A test rig measures one order at a time.
#ifdef GW2VR_RIG
inline LiveSwitch lateAlternate{"late-alternate",false};
#else
inline LiveSwitch lateAlternate{"late-alternate",true};
#endif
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
        bool alternates{},failed{};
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
    inline static std::atomic<bool> failed_{},late_{};
    double last_{},spent_{};
    unsigned block_{},turn_{},used_[Window::most]{};
    bool any_{},now_{};
    Window window_;
public:
    static void fail() noexcept {failed_=true;}
    static bool failed() noexcept {return failed_;}
    // The order of the pair being drawn, for whoever measures it.
    static bool late() noexcept {return late_;}
#ifdef GW2VR_TEST_HANDOFF
    static void forget() noexcept {failed_=false;}
#endif
    // Before each pair of eyes that shows the world. Never inside one. Time in
    // which no world is shown does not count.
    bool next(double ms) noexcept {
        const bool alternates=switches::lateAlternate.on();
        if(std::isfinite(ms)) {
            if(last_>0 && ms>last_ && ms-last_<500) spent_+=ms-last_;
            last_=ms;
        }
        if(alternates) while(spent_>=blockMs) {spent_-=blockMs;++block_;}
        else spent_=0;
        const bool want=!failed_ && (alternates?pattern[block_%4]:switches::lateImage.on());
        if(any_ && want!=now_) ++window_.changes;
        any_=true;
        late_=want;
        return now_=want;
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
    void drawn(bool late) noexcept {++(late?window_.newPairs:window_.oldPairs);}
    Window take() noexcept {
        auto out=window_;
        out.block=block_;out.alternates=switches::lateAlternate.on();out.failed=failed_;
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
