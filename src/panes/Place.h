#pragma once
#include "../HudPlacement.h"
#include "../View.h"
#include <cstdint>

// One geometry for drawing, pointing, dragging and tests. No Windows calls,
// no graphics.
namespace vr::pane {
// Seat space in metres: right, up, forward. Angles are radians, right and up
// are positive. 1 du is one degree of view at the middle of a pane.
using Point=HudPlacement::Point;

struct Sight{Point from{};float yaw{},pitch{};};   // a ray, usually from the seat origin
Point along(const Sight&,float range) noexcept;

// Both eyes as one head in the seat, and what the lenses show.
struct View{
    float q[4]{0,0,0,1};
    Point at{};
    float left{},right{},up{},down{};              // tangents, all positive, of what both eyes see
    float pixelsPerDegree{};                       // middle of the eye image
    bool valid() const noexcept {return left>0 && right>0 && up>0 && down>0;}
    static View from(const Eye& leftEye,const Eye& rightEye,float worldScale,unsigned eyeWidth) noexcept;
    float yaw() const noexcept;
    float pitch() const noexcept;
    // Inside the lenses by this share of their half width and height.
    bool sees(float yaw,float pitch,float share=1.f) const noexcept;
    // Pulls a direction to the rim of the lenses. True when it had to.
    bool rim(float& yaw,float& pitch,float share=.97f) const noexcept;
};

struct Limits{
    static constexpr float narrow=16,wide=110,low=9,high=80;         // du
    static constexpr float skirt=3.f;                                // du below the edge that hold the controls
    static constexpr float highest=60,topEdge=78,lowestControl=-72;  // degrees
    static constexpr float zenith=88;                                // of an upper corner, seen from the side
    static constexpr float reach=80;                                 // of the pointer, up and down
    static constexpr float perPixel=.05f;                            // degrees of pointer travel
    static float width(float wanted,float aspect) noexcept;          // where both apply, the height wins, but never beyond the widest
};

// A pane is a HudPlacement that was turned and moved. The HUD itself is the
// pane with yaw 0 at the HUD's own distance.
struct Pane{
    HudPlacement shape{};
    float yaw{},distance=HudPlacement::distance;

    static Pane window(float yaw,float pitch,float distance,float width,float aspect,float curve) noexcept;
    static Pane hud(const HudPlacement&,float distance=HudPlacement::distance) noexcept; // keeps the slide and the angular size
    static Pane spot(const Sight&,float range) noexcept;             // tiny and flat, for the pointer
    bool valid() const noexcept {return shape.halfWidth>0 && shape.halfHeight>0 && distance>0;}
    float width() const noexcept {return shape.halfWidth*114.591559f;}   // du, for window()
    float height() const noexcept {return shape.halfHeight*114.591559f;}
    float aspect() const noexcept {return shape.halfHeight>0?shape.halfWidth/shape.halfHeight:0.f;}
    float pitch() const noexcept;

    Point point(float u,float v) const noexcept;
    // u and v may leave 0..1: the controls live below the window.
    bool meets(const Sight&,float& u,float& v,float& range) const noexcept;
    void eye(const Eye& in,float worldScale,Eye& out,float& scale) const noexcept; // then shape.matrix(out,scale,m)

    Pane moved(float yaw,float pitch) const noexcept;
    Pane sized(float width,float aspect) const noexcept;             // same centre, within Limits
    Pane settled() const noexcept;                                   // after every change: controls stay reachable
    float inView(const View&) const noexcept;                        // share of the pane that the lenses show
};

struct Sizes{float opening{},reading{};};                            // du
Sizes sizes(float logicalWidth,float aspect,float pixelsPerDegree) noexcept;

void direction(Point,float& yaw,float& pitch) noexcept;
void steer(float& yaw,float& pitch,double dx,double dy) noexcept;    // pixels, right and down positive

// Moving by the bar and resizing by the corner. to() may be called any
// number of times and always starts from the pane at begin().
class Grab{
public:
    void bar(const Pane&,float u,float v) noexcept;
    void corner(const Pane&,float u=1,float v=1) noexcept;           // where the handle was taken
    Pane to(float yaw,float pitch) const noexcept;                   // settled
    explicit operator bool() const noexcept {return kind_!=0;}
    void end() noexcept {kind_=0;}
private:
    Pane start_{};
    float u_{},v_{};                                                 // bar: the grabbed point. corner: du beyond the edges
    float topYaw_{},topPitch_{};
    uint8_t kind_{};
};
} // namespace vr::pane
