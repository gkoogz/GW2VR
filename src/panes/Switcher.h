#pragma once
#include "WindowList.h"

// Selection, spring, fades and tile places of the panel. No graphics.
// Package B.
namespace vr::pane {
class Switcher{
public:
    void open(const std::vector<Entry>&,bool /*gameFirst*/,const View&,uint64_t /*now*/,bool /*pinned*/) {}
    void step(int /*by*/) noexcept {}
    void select(unsigned /*index*/) noexcept {}
    void close(uint64_t /*now*/) noexcept {}
    void tick(const View&,uint64_t /*now*/,float /*dt*/) noexcept {} // dt from the display time
    int selected() const noexcept {return -1;}               // -1: none. With gameFirst 0 is the game
    bool active() const noexcept {return false;}             // takes input
    bool visible() const noexcept {return false;}
    unsigned items(Item (&)[maxTiles+1],float /*curve*/,float /*distance*/) const noexcept {return 0;} // tiles, then the panel
};
} // namespace vr::pane
