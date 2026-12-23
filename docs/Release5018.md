# 0.9.50.18 · Ground targeting from the gold ring

Keep your normal skill bindings and targeting mode. In **True VR Mode**, place the ring on open ground in range, then press your ground-targeted skill. With instant casting you do not need an extra click. You can keep the independent right grip held while strafing. The grip now retains the hand position where the turn started. Mouse movement during that grip steers the character. Release right to move the hand again.

This preview changes the input GW2 receives. The game still resolves skill placement. The [GW2 targeting guide](https://wiki.guildwars2.com/wiki/Ground-targeted) describes instant casting and snapping to the selected target. The add-on leaves those options and your bindings alone. Check on bare ground within range before testing behind a target, through transparent art or at the edge of a ledge.

## Why a skill could disagree with the ring

The desktop camera and headset can see the same point at different pixels. The wedge follows a hand on the curved HUD. The world ring uses an estimated intersection projected into GW2's camera. A camera drag can have a third, temporary start point.

0.9.50.17 handled a physical mouse tap but had no equivalent sequence for a keyboard action. A key could reach GW2 during the add-on’s camera drag, with an old hover or with a different cursor position available to the client. A late cursor reset could then become the new hand even with a stationary mouse. A button-only measurement could miss all of this.

* [PointerHand](../src/PointerHand.h) retains the physical hand through a keyboard action. A real movement since the last render prevents an old render from reclaiming the mouse. The independent right grip remembers its origin even if it starts before the first usable frame.
* [The game input path](../src/DragAxis.h) releases only its own camera capture, gives GW2 a fresh hover when needed and then returns the original key. It orders a queued release and the next physical events behind the press. It does not issue skill commands. The physical mouse button coordinates still belong to GW2 for normal clicks and drag detection.
* [PointerAction](../src/PointerAction.h) makes a direct cursor query by GW2 agree with that aim during the handoff. The hook checks the caller, active game window, world and tracking identity, camera mode, travel and expiry. It leaves Windows and other callers alone. A game render can retire a delivered target after 10 ms. It expires at 40 ms even without a render. Real movement, a mouse press or loss of scene validity can end it earlier.
* [The head controller](../tests/LabHeadInput.h) distinguishes the temporary camera release from a lost game window. It preserves the right grip and desk heading as it reacquires the camera.
* [The surface estimate](../src/PointerProjection.h) uses the depth patch already returned by the GPU. A planar patch has a linear change in reciprocal depth across the source image. The add-on checks 81 samples for consistency and transforms the normal into the current camera. A small mouse move arriving between renders can use that slope while the new projection stays inside the supported region. The estimate does not change the aim of a stationary hand. No new GPU readback or wait is needed.

The add-on cannot identify which skill a key invokes. During gameplay, eligible actions include letters other than WASD, number keys, function keys F1–F12, keypad numbers and operators, and common punctuation. This includes some shortcuts unrelated to skills. System shortcuts, text entry, real mouse drags and the world map are excluded. The **Pointer actions** line in the Nexus log counts accepted actions, camera releases, refreshes, missing registrations, hand guards, delivered edges, mismatches and direct game cursor polls. These are aggregate input measurements. They contain no key values, pointer coordinates, text, skill IDs or impact locations. The stereo press checks now include eligible keyboard presses.

## What the tests establish

[ActionAimTests](../tests/ActionAimTests.cpp) uses the real Windows message queue on a hidden test window. Mouse, capture, foreground and host reads are simulated. Each case forces a displaced cursor and a late restore. Half use a stale hover, half use right grip. The fixture includes camera release already in flight and key-up waiting behind key-down.

| Deliberate test condition across 256 E presses | Previous input path | New input path |
| --- | ---: | ---: |
| Camera still held at key delivery | 64 | 0 |
| Wrong last free hover | 128 | 0 |
| Simulated game cursor query disagreed | 256 | 0 |
| Hand displaced after forced restore | 256 | 0 |
| Key order errors | 0 | 0 |

These are constructed failure cases. They do not measure the percentage of attacks that missed in the live game. The tests also cover movement between key-down and release, unrelated callers, invalid targeting contexts, control pixels, alternate bindings, repeat events and real movement after a forced displacement.

[StrafeTests](../tests/StrafeTests.cpp) exercised 42 simulated instant casts while panning with right held, alternating A/D and moving the headset at 30, 60 and 80 game updates per second. The mock game received the expected target and kept the grip. The longest restart of the private game camera was 34 ms. This measures reacquisition in the simulator, separate from network and skill latency.

[GroundAim](../tests/GroundAim.inl) intersects native pixels with an independent analytic floor at three inclines. It uses a 2560 × 1440 client, a Fixed Mode seat 9.538 m back and 8.348 m high, and one frame of depth delay. In 1,440 cases with 24 pixels of extra vertical motion between render and key, mean error fell from **30.5 cm to 1.5 cm**, and maximum error fell from **71.2 cm to 5.7 cm**. The ordinary moving-ray check measured **1.75 cm** mean error. The fixture rejects a sampled ledge, sky and a plane at a conflicting range.

[ReplayPress](../tools/ReplayPress.cpp) with `--sweep` also applied 24-pixel moves in four directions to three previously recorded game scenes. Of 896,700 trials the correction changed 23,402 projected pixels. The full current depth image supported a comparison for 22,248 of those changes. Mean error in that subset fell from 1.906 to 0.526 depth texels. 20,797 improved and 1,451 worsened. 2,551 improved by more than three texels and 19 worsened by more than three. No case crossed the 15-texel threshold in either direction. The ordinary sweep remained unchanged, including 7,175 of 166,074 supported samples beyond 15 texels. Coverage gaps, intervening objects and a fast move to another surface remain limitations.

## In-game verification

1. With no target selected, point at an unmistakable spot of level, reachable ground. Keep the mouse still and cast once. Compare the ring with the center of the effect and check that the wedge stays in place.
2. Repeat while turning the head, and then while holding right and strafing. Check that the turn resumes and the hand returns to the same place after release.
3. Move between two nearby ground marks, pressing the skill just as the ring crosses each mark. Check a normal inventory click afterward.

The automated checks compare input, geometry and rendered pixels. Only a live skill effect can establish where GW2 accepted the cast.
