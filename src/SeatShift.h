#pragma once
#include <algorithm>
#include <cmath>

namespace vr {
// The player's own correction of the seat in the game world, in metres of
// the game. Right, up and forward follow the level heading of the view.
struct SeatShift {
    static constexpr float limit=3.f;
    float right{},up{},forward{};
    explicit operator bool() const noexcept {return right!=0 || up!=0 || forward!=0;}
    bool operator==(const SeatShift& b) const noexcept {return right==b.right && up==b.up && forward==b.forward;}
    // A lowered seat stops just above the character's feet, but never higher
    // than the seat would be without the correction.
    float height(float plain,float feet) const noexcept {
        return up<0 ? std::max(plain+up,std::min(plain,feet+.2f)) : plain+up;
    }
    // The level part. x and z are the level forward direction in game axes.
    void along(float x,float z,float& dx,float& dz) const noexcept {
        dx=x*forward+z*right;
        dz=z*forward-x*right;
    }
};
} // namespace vr
