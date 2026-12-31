# Q-032 · How much distance should the gold contact show?

G31 (ba2eb22) uses a single radius for every contact at fixed optics.
See CTL-13/size and IF-014. Q-009 and Q-029 concern accepted casts and
controller handoff. A visual cue cannot decide either question.

## Decision before testing

Give the contact a gentle size cue after the two existing renderers have
resolved the hit. Keep the neutral angular size around six metres. Limit
the change to about one fifth, with a visible minimum on small targets.
Use physical range from the midpoint of the eyes so turning the head
does not pump the radius. Compare panel, ground, far surface, missing
depth and alternate desktop panes. Verify in both eyes using rendered
pixels. Require decreasing radius, the same surface and unchanged stereo
centre. Keep the existing beam fade, emitter, route, client coordinates
and game input. Stop and investigate any change in aim, a split between
eyes or a jump at an ordinary distance. Existing pointer parity, tilted
panel, scale, late contact and submenu checks remain mandatory.
Rollback is the G31 player package. No game session or private captures
are required to measure the projected radius.

## G32 implementation and result

GoldRay.hlsli sizes only the six contact vertices. With squared range d²
in physical metres, the scale is 0.78 + 0.44 × 36 / (36 + d²). Apply this
after the original focal clamp, then retain at least 2.6 px of radius.
No extra draw, texture read, CPU readback, animation, click delay or
per-eye history is needed. The wedge and beam still use their original
size. The dot and two gaps on an out-of-bounds contact scale with the rim.

In True VR, reconstruct the view ray using the eye's own optical centre
and tangent scale. Convert game-space distance to physical distance, add
back the signed eye displacement and undo a floating pane's local scaling.
A held hit uses the same selected depth as the emitter. In Depth, use the
unshifted theatre ray from the physical head midpoint. The native contact
still receives the full per-eye shift. A panel uses the physical display
range even if there is distant scenery behind its original pixel. Missing
depth gets the far visual cue, with the same fallback location as G31.

At a vertical focal length of 1000 pixels, the R8G8B8A8 software target
with a 64 mm baseline showed these mean radii, in pixels, independently
for both eyes. The two renderers use different fallback positions on an
empty ray, so subpixel sampling differs slightly there.

| Renderer | Menu at 2.2 m | Ground at 6 m | Hit at 24 m | Empty |
| --- | ---: | ---: | ---: | ---: |
| True VR | 6.80 | 5.82 | 4.70 | 4.57 |
| Depth | 6.80 | 5.82 | 4.70 | 4.55 |

The weighted red rim centre stayed within 0.27 pixels of the analytic
projection for those sixteen samples. PointerStereoSoftware also checks
identical physical appearance at 0.5×, 1× and 2×, zero travel in its
stationary registered-hand case and pane contacts at three headings.
TheaterRaySoftware compares against rendered blue marks and separated
panels. These are software D3D11 checks. Hardware comfort, real controller
handoff and a moving instant cast remain separate acceptance questions.

An additional eye crop at a 53.13° yaw put the same six-metre contact
only 3.6 m in front of the eye along its new forward axis. Depth, native
True VR and the floating desktop pane all kept the expected radius within
0.22 pixels. The test would fail if only camera-forward Z sized the ring.
