#pragma once
#include "HudPlacement.h"
#include "TravelScreen.h"

namespace vr {
// The game owns a single client rectangle and all mouse hit testing.
// The planes are similar surfaces about the seated eye, not identical
// rectangles translated along Z. They therefore share *exactly* the same
// neutral sightline at every client coordinate, including on bowed HUDs.
struct PanelSurface {
    // The explicit virtual screen uses the old OpenXR quad's dimensions.
    static HudPlacement flat(float aspect,float width,float distance,float height) noexcept {
        if(!(aspect>0 && width>0 && distance>0))return {};
        HudPlacement panel{};
        panel.metres=distance;
        panel.cosine=1;
        panel.halfWidth=width/(2*distance);
        panel.halfHeight=panel.halfWidth/aspect;
        panel.lift=height;
        return panel;
    }
    static constexpr unsigned passes(PanelLayers layers) noexcept {
        switch(layers) {
        case PanelLayers::Map:return 3;       // tiles, pins & labels, windows
        case PanelLayers::Loading:return 2;   // painting, typography & spinner
        case PanelLayers::StereoPortrait:
        case PanelLayers::Portrait:return 5;  // three banks of art, actor, UI
        default:return 1;
        }
    }
    // Painted layers and controls only. PortraitStereo handles the live model.
    // World stereo, HUD placement and tracked eye positions stay physical.
    static constexpr float depthGain=2.f;

    // Metres at the middle of the sheet. Keep the relief of location-
    // specific pins small even when the user leans away from the seat.
    static constexpr float offset(PanelLayers layers,unsigned pass) noexcept {
        switch(layers) {
        case PanelLayers::Loading:return pass?depthGain*-.071f:0.f;
        case PanelLayers::Map:return depthGain*(pass==2?-.078f:(pass?-.024f:0.f));
        case PanelLayers::StereoPortrait:
        case PanelLayers::Portrait:
            return depthGain*(pass==0?.145f:pass==1?.098f:pass==2?.052f:pass==3?0.f:-.092f);
        default:return 0.f;
        }
    }
    static float ratio(const HudPlacement& hud,PanelLayers layers,unsigned pass) noexcept {
        const float depth=std::hypot(hud.metres*hud.cosine+hud.forward,hud.lift-hud.metres*hud.sine);
        return depth>.05f?1+offset(layers,pass)/std::max(depth,1.45f):1.f;
    }
    static HudPlacement plane(HudPlacement hud,PanelLayers layers,unsigned pass) noexcept {
        const float k=ratio(hud,layers,pass);
        hud.metres*=k;hud.lift*=k;hud.forward*=k;
        return hud;
    }
    static HudPlacement hand(HudPlacement hud,PanelLayers layers,bool menu) noexcept {
        const auto pass=(layers==PanelLayers::Map && !menu)?1:passes(layers)-1;
        return plane(hud,layers,pass);
    }
};
} // namespace vr
