#pragma once
#include <array>

namespace vr {
// Persisted numbers, independent of the order of the buttons.
enum class Mode : unsigned { Depth=0, Orbit=1, Fixed=2, DepthOrbit=3 };
inline constexpr std::array playModes{Mode::Depth,Mode::DepthOrbit,Mode::Orbit,Mode::Fixed};
constexpr bool theaterMode(Mode m) noexcept {
    return m==Mode::Depth || m==Mode::DepthOrbit;
}
// One saved ID remains the source of truth for both controls. In
// particular, a fallback to ordinary Depth never inherits free look.
constexpr bool orbits(Mode m) noexcept {
    return m==Mode::Orbit || m==Mode::DepthOrbit;
}
constexpr Mode playMode(bool theater,bool orbit) noexcept {
    return theater ? (orbit?Mode::DepthOrbit:Mode::Depth) : (orbit?Mode::Orbit:Mode::Fixed);
}
constexpr bool renderingGeometry(int index) noexcept {
    return index==int(Mode::Orbit) || index==int(Mode::Fixed);
}
constexpr Mode validMode(unsigned value) noexcept {
    for(auto m:playModes) if(value==unsigned(m))return m;
    return Mode::Fixed;
}
constexpr Mode nextMode(unsigned value) noexcept {
    const auto m=validMode(value);
    return unsigned(m)==value?playMode(!theaterMode(m),orbits(m)):Mode::Fixed;
}
constexpr Mode runningMode(unsigned selected,bool geometry,unsigned origin) noexcept {
    // Failure to start True VR must never silently enable camera control.
    if(geometry)return origin==2 ? Mode::Orbit:Mode::Fixed;
    return selected==unsigned(Mode::DepthOrbit) ? Mode::DepthOrbit:Mode::Depth;
}
} // namespace vr
