#pragma once
#include "WindowList.h"

// The open windows: place, order, drag, resize, notes. Headset thread.
// Package D.
namespace vr::pane {
class Shelf{
public:
    struct Open{Id id{};Entry entry;Pane place{};bool restored{},iconic{},pulse{};Refusal note{};uint64_t noteUntil{};};
    struct Opened{Id id{};bool known{};};                    // id 0: full
    Opened open(const Entry&,const View&,float /*curve*/,float /*hudNear*/,uint64_t /*now*/) {return {};}
    void close(Id,uint64_t /*now*/) noexcept {}
    void front(Id) noexcept {}
    void note(Id,Refusal,uint64_t /*now*/) noexcept {}
    void shape(Id,float /*aspect*/,float /*logicalWidth*/) noexcept {}   // the real window changed
    void input(const Event&,bool /*use*/,uint64_t /*now*/) noexcept {}   // use: a click on content asks for Request::Use
    void tick(const Sight& /*pointer*/,const View&,float /*curve*/,float /*hudNear*/,uint64_t /*now*/,float /*dt*/) noexcept {}
    bool dragging() const noexcept {return false;}
    bool take(Request&) noexcept {return false;}
    const std::vector<Open>& all() const noexcept {return all_;}         // front to back
private:
    std::vector<Open> all_;
};
} // namespace vr::pane
