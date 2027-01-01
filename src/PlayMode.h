#pragma once
#include <array>

namespace vr {
// Persisted numbers, independent of the order of the buttons.
enum class Mode : unsigned { Depth=0, Orbit=1, Fixed=2, DepthOrbit=3, TrueDepth=4, TrueDepthFixed=5 };
inline constexpr std::array playModes{Mode::Depth,Mode::DepthOrbit,Mode::Orbit,Mode::Fixed,Mode::TrueDepth,Mode::TrueDepthFixed};
constexpr bool theaterMode(Mode m) noexcept {
    return m==Mode::Depth || m==Mode::DepthOrbit;
}
constexpr bool hybridMode(Mode m) noexcept {
    return m==Mode::TrueDepth || m==Mode::TrueDepthFixed;
}
// Separate selects the existing theater or geometry path. True Depth
// always follows the game image. The choice is who turns that camera.
enum class DepthDrive : unsigned char { Separate, Mouse, Head };
constexpr DepthDrive depthDrive(Mode m) noexcept {
    return m==Mode::TrueDepthFixed ? DepthDrive::Mouse :
           m==Mode::TrueDepth ? DepthDrive::Head : DepthDrive::Separate;
}
constexpr bool orbits(Mode m) noexcept {
    return m==Mode::Orbit || m==Mode::DepthOrbit || m==Mode::TrueDepth;
}
constexpr Mode playMode(bool theater,bool orbit) noexcept {
    return theater ? (orbit?Mode::DepthOrbit:Mode::Depth) : (orbit?Mode::Orbit:Mode::Fixed);
}
// G37 stored True Depth's original orbit as ID 4. Preserve all prior IDs.
// Changing a camera never changes which renderer owns the view.
constexpr Mode hybridCamera(bool orbit) noexcept {
    return orbit ? Mode::TrueDepth : Mode::TrueDepthFixed;
}
constexpr Mode withOrbit(Mode m,bool orbit) noexcept {
    return hybridMode(m)?hybridCamera(orbit):playMode(theaterMode(m),orbit);
}
constexpr auto primaryModes(Mode current,bool orbitBeforeTrueDepth,bool trueDepthOrbit=true) noexcept {
    const bool orbit=hybridMode(current) ? orbitBeforeTrueDepth:orbits(current);
    return std::array{playMode(false,orbit),playMode(true,orbit),
                      hybridMode(current)?current:hybridCamera(trueDepthOrbit)};
}
constexpr bool renderingGeometry(int index) noexcept {
    return index==int(Mode::Orbit) || index==int(Mode::Fixed) || index==int(Mode::TrueDepth) || index==int(Mode::TrueDepthFixed);
}
constexpr Mode validMode(unsigned value) noexcept {
    for(auto m:playModes) if(value==unsigned(m))return m;
    return Mode::Fixed;
}
constexpr Mode nextMode(unsigned value,bool orbitBeforeTrueDepth=false,bool trueDepthOrbit=true) noexcept {
    const auto choices=primaryModes(validMode(value),orbitBeforeTrueDepth,trueDepthOrbit);
    for(unsigned i=0;i<choices.size();++i)
        if(unsigned(choices[i])==value)return choices[(i+1)%choices.size()];
    return Mode::Fixed;
}
constexpr Mode runningMode(unsigned selected,bool geometry,unsigned origin) noexcept {
    // Failure to start geometry must never silently enable camera control.
    if(geometry && hybridMode(validMode(selected)))return hybridCamera(origin==2);
    if(geometry)return origin==2 ? Mode::Orbit:Mode::Fixed;
    return selected==unsigned(Mode::DepthOrbit) ? Mode::DepthOrbit:Mode::Depth;
}
} // namespace vr
