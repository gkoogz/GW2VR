# When a visible desktop window ignores the Depth pointer

## Decision Q-035

Start at G33, 336d965. Earlier use reports establish the symptom but have no trace of rejected presses. The room eye is a separate test variable. HUD-13, DEP-11 and IF-046 describe the pointer, local control and desktop ownership.

The decision is whether to keep the desktop hand available over a live theater independently of the Settings image, and how to recover from a missing half of a game click. Measure the target in the published stereo pair, every physical press, the matching release and the desktop activation request separately. A successful return to the game says nothing about failed attempts to leave it.

* Use a synthetic desktop window above exposed game pixels. Compare a visible Settings menu to a closed one in Depth and Depth Orbit, with a normal and an opaque-only runtime. Check the visible ray and the hit owner together in a simulated headset.
* Replay both input orders and a missing raw or window release. Follow a genuine button-free move with a desktop click. Compare with a real held game drag, a matching ordinary game click and a stale scene. A window should receive one activation and neither stream should leak a click to the game.
* Reject any change that redirects a held drag, makes a hidden surface clickable, clicks through a window, starts desktop capture when disabled or weakens foreground checks. Keep the known G33 installer and preferences available for rollback. Report synthetic and physical evidence separately.

## What failed

1. Settings has a separate image. Its feed drops the cursor outside its own controls. A visible floating window over that region had a valid desktop intersection and still lost permission to take the click. The live theater now supplies its own hand independently in Depth and Depth Orbit. Turning the 3D pointer off still disables access.
2. Raw mouse packets and client messages can arrive in either order. Without one release, the native game screen kept one side marked down after the drag. All eight injected losses in the first comparison let the next click reach the game. Retire both marks only with evidence that the button is up. A held drag stays with its original owner.
3. A missing complete input stream for a game click left the next desktop click inside the 400 ms pairing window. A subsequent unheld move in the missing stream establishes a new gesture. The first attempt also separated a delayed copy of a desktop click, producing two activations. Restrict that recovery to game clicks. No pairing or camera timeouts were shortened.
4. The headset can pull the ring inward to the rim. At a window edge a 0.55 degree correction was visible but previously ignored by hit testing. Reusing the whole correction unconditionally also failed on a large jump to a physical Settings edge. Use the published sight for a stationary hand, the same eye pose and lens limits for an updated physical pixel, and the accumulated movement from the displayed ring for a relative hand.

## Boundaries and evidence

During a short gap the previous sheet can shield a visible window. A pair older than 100 ms cannot authorize a new click. The shield expires at 500 ms and the normal lost-focus rules still apply. There is no deferred click. An active popup, a hidden pointer, a closed target, a genuine drag or switching off interaction can all prevent a click. Moving the hand more than the existing content drag limit still makes it a drag.

Look for `Windows in VR. Content presses` in the local add-on log. Compare changes over one interval or after stopping VR. These are aggregate numbers across the open windows. No window titles, application identifiers, image data, typed text or pointer coordinates are included.

| Counter | Boundary |
| --- | --- |
| Content presses | The headset received a press on application content or a popup. A press on the bar or X is separate. |
| Activation requests | The headset queued an eligible click after a matching release. A drag or view-only window does not generate one. |
| Sent | Windows accepted both input records after placement and a final target check. This cannot prove the application acted on them. |
| Refused | The desktop worker declined or could not complete a request. Check the local message above the window. |
| Sheet stalls | A short interruption prevented using a sheet press or release. This includes map screens. |

The focused suite combines real headset-session code with a simulated runtime, synthetic desktop images, a closed handle and local input sinks. It cannot certify a specific foreground application or physical headset. For a worn check, overlap a harmless window with the edge of Settings. Click the part over the exposed game, return to GW2, drag the camera, release and click the window again. Repeat with Orbit enabled. A single mouse click should engage the intended window exactly once. If it fails, separate entry from return and compare the counter deltas before changing the pointer or focus rules.
