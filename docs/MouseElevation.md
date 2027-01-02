# Vertical camera drags · G45

## Decision before testing

Q-048 extends Q-008 and IF-013. G44 is the installed control, from 0b7f4c4. The implementation starts at 43d01ff with the optional overlay study excluded from the player. DEP-16, CTL-03, CTL-08 and CTL-25 describe the measured game camera, the shared left drag, right steering and independent orientation. Q-041 and Q-044 already test placement during horizontal motion. They do not establish vertical mouse control.

Disabling the G44 physical Y filter alone leaves three problems. A split right drag consumes both axes and retains X only. A shared left drag loses its head contribution without the level filter. The native camera origin is available to True Depth but the neutral eye frame is leveled. Letting the game pitch independently can carry the visible world out of the headset view.

Use synthetic raw input and camera pairs first. Test both buttons, both signs, a stationary press, the same stroke split over several posts, release, saturation, stale input, focus changes, switching Orbit and a map interruption. Compare both eyes, the neutral pointer angle and the direction requested for visibility against known pitch. Reject a change that consumes a tagged headset packet as mouse travel, changes a tap, leaves a pending turn across a boundary, doubles head motion or changes the theater. Run existing movement, turn, menu and pointer fixtures before packing a clean build. Stop on a test error and resolve it before installation. No game actions, images, new GPU workload or browser activity are needed for the input decision. The existing G44 player installer and original settings are the recovery path. Physical drag feel and e.g. a user-selected inverted game camera require a separate worn check.
