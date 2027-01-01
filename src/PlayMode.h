#pragma once
#include <array>

namespace vr {
// Persisted numbers, independent of the order of the buttons.
enum class Mode : unsigned { Depth=0, Orbit=1, Fixed=2, DepthOrbit=3, TrueDepth=4 };
inline constexpr std::array playModes{Mode::Depth,Mode::DepthOrbit,Mode::Orbit,Mode::Fixed,Mode::TrueDepth};
constexpr bool theaterMode(Mode m) noexcept {
    return m==Mode::Depth || m==Mode::DepthOrbit;
}
// True Depth must follow the game's orbit. Its required camera does
// not change the player's shared Orbit setting for the other two views.
constexpr bool orbits(Mode m) noexcept {
    return m==Mode::Orbit || m==Mode::DepthOrbit || m==Mode::TrueDepth;
}
constexpr Mode playMode(bool theater,bool orbit) noexcept {
    return theater ? (orbit?Mode::DepthOrbit:Mode::Depth) : (orbit?Mode::Orbit:Mode::Fixed);
}
constexpr auto primaryModes(Mode current,bool orbitBeforeTrueDepth) noexcept {
    const bool orbit=current==Mode::TrueDepth ? orbitBeforeTrueDepth:orbits(current);
    return std::array{playMode(false,orbit),playMode(true,orbit),Mode::TrueDepth};
}
constexpr bool renderingGeometry(int index) noexcept {
    return index==int(Mode::Orbit) || index==int(Mode::Fixed) || index==int(Mode::TrueDepth);
}
constexpr Mode validMode(unsigned value) noexcept {
    for(auto m:playModes) if(value==unsigned(m))return m;
    return Mode::Fixed;
}
constexpr Mode nextMode(unsigned value,bool orbitBeforeTrueDepth=false) noexcept {
    const auto choices=primaryModes(validMode(value),orbitBeforeTrueDepth);
    for(unsigned i=0;i<choices.size();++i)
        if(unsigned(choices[i])==value)return choices[(i+1)%choices.size()];
    return Mode::Fixed;
}
constexpr Mode runningMode(unsigned selected,bool geometry,unsigned origin) noexcept {
    // Failure to start geometry must never silently enable camera control.
    if(geometry && origin==2 && selected==unsigned(Mode::TrueDepth))return Mode::TrueDepth;
    if(geometry)return origin==2 ? Mode::Orbit:Mode::Fixed;
    return selected==unsigned(Mode::DepthOrbit) ? Mode::DepthOrbit:Mode::Depth;
}
} // namespace vr
