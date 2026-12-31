# Q-029 · Trigger and mouse in one continuous sequence

The G31 candidate ba2eb22 already has separate simulated OpenXR, ray,
ownership and window checks. [HAND](../reference/schematics/controls.psv),
[CTL-23](../reference/chapters/CTL.md#ctl-23--from-hand-aim-to-an-accepted-game-or-interface-click)
and PAD31 distinguish these from physical use. The remaining software
gap is the join between the action state, a successfully submitted
pair, the accepted pointer and the game window handling the next input.

Keep the player unchanged. Use synthetic OpenXR functions with a scoped
hidden client and simulated raw movement. Require the visible emitter
to match the accepted hand in physical metres at multiple world scales.
One trigger must produce one down edge and one release at the same
point even when the mouse interrupts it. Withhold an unsubmitted press,
refuse a held trigger on focus recovery and verify left and right
selection. Stop on any leaked desktop input, stuck or duplicate press,
lost release, wrong-hand emitter or activation from a stationary hand.
Use the existing ControllerRay target. Revert the fixture alone if the
test cannot be isolated. No images or changes to the live game are
needed. A passing sequence cannot establish a physical skill hit.

## Result on 31 December 2026

The six sequences passed on G31 with the test changes in this commit.
The simulated controller moved from rest and claimed a flat sheet. The
test compared the accepted hand to the physical origin of the beam at
0.5×, 1× and 2× world size for left and right. A simulated raw mouse packet
interrupted the held trigger after the hand had moved.
The release matched the press pixel each time. Focus recovery with the
trigger held sent no new press. A subsequent eligible trigger was
discarded when its pair failed to submit.

The first attempt stopped on the mock runtime's duplicate-profile
assertion. It had retained the preceding instance's suggestions. Clearing
the mock profile set at the start of the independent case resolved that
failure. The final run also forces increasing sample times through the
mouse guard and requires an eligible press before dropping the last pair.
The XML digest for the final ControllerRay result is
`0ab5e18d353191586664cc08d79f65c3e0129f7a37043e534726686e1e877bc2`.

This fixture uses an identity seated anchor with conversion to game
units and a hidden client in the test process. It does not start the
game, drive a desktop mouse, access a real headset, run the compositor
or prove controller alignment on a live target. For a physical check,
keep the acceptance criteria in Q-029. No player source was changed.
