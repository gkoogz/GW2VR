# Stereo depth

In **Picture → World**, **Stereo depth** controls how far apart the game cameras are. Leave it at **100%** for the spacing reported by your headset. To try stronger depth, move it a few points at a time while looking past a nearby character at a distant building. Return to 100% if the scene starts to feel miniature or uncomfortable. The setting is independent of **World size**, which also changes how far a physical lean moves the observer in the game.

Fixed and Orbit share one value. Depth Mode remembers another. Each runs from 100% to 120% in steps of one percentage point. Existing profiles start at 100% in both modes. Changing this preference leaves the headset calibration, SteamVR settings, zoom, resolution, menus and the special depth effects on the character, loading and map screens alone.

## What follows the setting

| Element | True VR | Depth Mode |
| --- | --- | --- |
| Scene | Two virtual cameras around the current head midpoint | Stereo reconstructed inside the theater using GW2 depth |
| Nameplates and gold ring on terrain | Follow the virtual world | Use the same depth conversion as the world pixel |
| HUD, window controls, pointer handle | Physical eye positions | Physical eye positions |

**True VR.** [WorldStereo](../src/WorldStereo.h) multiplies the vector between the two views by the selected percentage. Each camera takes half the extra distance. At nominal world size a 64 mm headset pair therefore gives 75.52 mm at 118%. The axis follows yaw and roll. The predicted world and the late correction both use the same percentage, including during a setting change while an older pair is on display. The per-eye field of view, pose submitted to OpenXR and input mapping stay physical.

**Depth Mode.** [Theater](../src/Theater.h) keeps the screen and eye poses in physical space. If the selected factor is `g`, scene depth is converted with `worldScale / g`. That scales the inverse-depth part of the disparity. An infinitely distant point keeps its direction. The surface, name and ray shaders use the same conversion. GW2 supplies a single view in this mode, so extra depth can reveal more missing detail along foreground edges.

## Checking a change

- **Stage** checks the camera midpoint across 1,080 poses, simulated spacings from 52 to 76 mm, the full slider range and asymmetric optics. It also checks character lighting against a known occlusion.
- **HeadThreadSoftware** measures the positions of 15 colored boundaries on a 2.8 m panel in both submitted eye images. It derives the separation from the panel width and shift after accounting for the different lens angles. It checks 100% and 118%, including the separate world thread at 118%.
- **WalkAnchor** checks the Orbit pivot and baseline through rapid rotation and varied display rates. **HudSoftware** and **HudHardware** check the offsets of skills and two names at different depths. **TheaterRaySoftware** and **TheaterRayHardware** compare the gold ring with the rendered target across flat and curved layouts.
- **Ux** and **EyeResolution** check the menu, per-mode storage, and older profiles.

These are repeatable renderer checks. Evaluate visual comfort in the actual headset. For the separate character-select lighting pass, see [map travel and character select](MapTravel.md).
