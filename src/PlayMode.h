#pragma once
#include <array>

namespace vr {
// Persisted numbers, independent of the order of the buttons.
enum class Mode : unsigned { Depth=0, Orbit=1, Fixed=2, DepthOrbit=3 };
inline constexpr std::array playModes{Mode::Depth,Mode::DepthOrbit,Mode::Orbit,Mode::Fixed};
constexpr bool theaterMode(Mode m) noexcept {
    return m==Mode::Depth || m==Mode::DepthOrbit;
}
constexpr bool renderingGeometry(int index) noexcept {
    return index==int(Mode::Orbit) || index==int(Mode::Fixed);
}
constexpr Mode validMode(unsigned value) noexcept {
    for(auto m:playModes) if(value==unsigned(m))return m;
    return Mode::Fixed;
}
constexpr Mode nextMode(unsigned value) noexcept {
    for(unsigned i=0;i<playModes.size();++i)
        if(unsigned(playModes[i])==value)return playModes[(i+1)%playModes.size()];
    return Mode::Fixed;
}
constexpr Mode runningMode(unsigned selected,bool geometry,unsigned origin) noexcept {
    // Failure to start True VR must never silently enable camera control.
    if(geometry)return origin==2 ? Mode::Orbit:Mode::Fixed;
    return selected==unsigned(Mode::DepthOrbit) ? Mode::DepthOrbit:Mode::Depth;
}
} // namespace vr
