# HUD-01 | Which interface is missing and which clock owns it?
> player | HUD overlay UI extraction handoff generation stale frame | HUD-02 HUD-03 HUD-07 CTL-11 DEP-01 LIFE-01 SRC-09
@a P src/Addon.cpp 160-169,177-202,1897-1915,2475-2500
@b P src/HudExtract.cpp 198-242,252-271,340-362,365-408
@c P src/HudExtract.h 95-106
@d P src/HudFrame.h 100-115,189-199
@e P src/Bridge.cpp 321-335,348-390,424-460,463-498
@f P src/HudHandoff.h 7-34
@g P src/HudDraw.cpp 272-318
@h P src/HudDraw.h 60-80
@i P src/Addon.cpp 1463-1485

## Separate the three image sources

CODE.route[a,g] True VR asks for extraction when either gameHud or worldLabels is enabled and a current walking pair exists. Without requested geometry, immersive Depth uses its own worldLabels flag to request separation. A complete game picture can still contain controls when no extraction runs. Demo and nonimmersive settings drop out of wantsHud.

CODE.menus[a] The add-on Settings surface follows showMenus and MenuCapture. It can exist without a game HUD layout. On the ordinary live path the add-on submits menus before publishing the bridge packet. On a nonordinary panel it withholds the ordinary HUD source. Identify the missing surface before diagnosing a shared texture.

CODE.moments[b,c] WORLD_FINISHED closes prior native collection and starts eligible name observation. BEFORE_WINDOWS copies the intermediate color. UI_FINISHED submits the final target with any usable mask. The post callback also ends the transient capture. Finish clears transient flags and the view ticket. Reset can discard the extractor itself, including the last layout.

CODE.decode[b] Collection tries three pending slots newest first. A nonwaiting grid read can still be busy. Decoding quads can also defer the slot. The accepted layout receives decodedMs and stays paired with its own color. A separation rejection clears the latest result and retires older candidates. A busy read and a rejected image therefore have different persistence.

## Keep packet and layout time distinct

MATH.age[d] A matching nonzero generation, timestamp, dimensions and valid lens are mandatory. Before decode the age limit is 180 ms. Decoding itself must finish within 180 ms of capture. Afterward either capture age at most 180 ms or decode age at most 140 ms suffices. A layout decoded at 170 ms could still qualify at 310 ms.

CODE.transfer[e,f] A camera-only packet can carry a pointer depth tile on plane zero and changed interface color on plane one. Ordinary stereo uses plane three for changed HUD. Pending replacement requires a newer eligible layout and matching resources. When both packets are ready the reader tries the newer first. Successful fallback leaves the newer candidate pending.

CODE.stall[g,h] A stale but coherent layout can be drawn once after a simultaneous stall. Conditions include a preceding fresh pair within 400 ms, source capture at least 180 ms old, valid decode before or at capture, layout age at most 400 ms and consistent dimensions, generation and sequence. The result is displayOnly. The control test refuses it.

CHECK.localize[b,e,g,i] Compare HUD and UI callbacks, submitted, ready, rejected, expired and bridge fallback counts across two qualifying reports. Then simulate a stopped game producer versus a fresh game with missing UI. Only the simultaneous stall can use the one-pair exception. Repeated interaction with an expired layout would violate the control boundary.

# HUD-02 | Reconstructing transparent UI from several pictures
> player | alpha opacity masking compute HUD atlas world before after | HUD-01 HUD-03 HUD-04 HUD-06 DEP-05 OS-12 SRC-09
@a P CMakeLists.txt 36-45,57-69,181-188,1170-1183
@b P src/HudExtract.cpp 21-58,81-112,114-151,410-461
@c P src/HudExtract.cpp 462-510
@d P src/HudExtract.hlsl 1-18,38-55,93-122,129-175
@e P src/HudExtract.hlsl 184-218,224-294,312-358,360-391
@f P src/HudExtract.hlsl 392-414,428-486,494-547
@g P src/Bridge.cpp 45-68

## Rebuild the input set

CODE.program[a] BakeHud generates programs used by the shared video library. The player links that library. The separately compiled MotionHost definitions for the blank-tile trial and accelerated HUD scan are poor evidence for a change to the installed player. Check the target that owns the translation unit and shader.

CODE.inputs[b,c,d] The extractor needs a pending world, final output, depth and valid lens. It can add pre-window color, color snapshots around two name intervals, a lettering texture and prior tile evidence. A supplied surface mask is dropped if ownership, texture view, mip, supported format or dimensions relative to depth fail. The remaining extraction can continue.

CODE.bounds[b] Input color accepts recognized RGBA8 or BGRA8 variants with a single slice, mip and sample. Resize requires each dimension from 64 through 8192 and at most 12 times 1,048,576 pixels. The output reserves a base image, full or roughly one-third additional window rows and, when space permits, separate name and 256-row lettering regions.

CODE.dispatch[b,c,e] Each 16 by 16 compute group covers 64 by 64 output pixels, with a two-cell evidence rim. The shader synchronizes shared data before rejecting out-of-bounds work. A cleared RGBA8 output receives extracted color. A separate R32_UINT grid carries measurements to CPU staging. Only after dispatch does the producer mark the slot pending.

## Understand what opacity means here

MATH.floor[d,f] For normalized final channel A and background B, a brightening needs at least (A minus B) divided by one minus B in alpha. A darkening needs at least (B minus A) divided by B. Denominators have a 0.004 floor. The largest channel bound is saturated. Recovered premultiplied color clamps A minus the transmitted background between zero and alpha.

CODE.fit[d,e] Equal resolution uses direct background loads with a change floor of 1.5/255. Resampling uses 4.5/255. Each four-by-four tile contributes variation, cross terms and faint-pixel evidence. A wider weighted neighborhood estimates transmission and residual error. Fallback and dimming tests reduce reliance on that estimate when the background provides little contrast.

CODE.history[c,e] A previous proof texture can be bound for less than 500 ms. Fully covered cells can reuse evidence with a nominal retention factor of 0.875. Inconsistent residuals or excess motion can discard it. An untouched tile clears proof. This history is separate from the layout freshness test.

CODE.layers[d,f,g] Name changes above 0.5/255 can replace the underlying comparison color to avoid extracting the letters a second time. Changes above 2/255 between intermediate and final output identify windows. The bridge copies the base plus applicable window bounds, lettering width and expanded isolated-name bounds.

CHECK.falsify[d,e,f] Composite a known translucent rectangle first over a uniform field, then a patterned field, using identical alpha. Compare recovered premultiplied color, coverage and residual against both backgrounds. Repeat at unequal resolutions. Equal final RGB can correspond to multiple alpha and foreground combinations, so the first image alone cannot certify faithful reconstruction.

# HUD-03 | Minimap, skill row and who owns a transparent gap
> player | compass minimap map HUD skills panel modal click hit test | HUD-01 HUD-02 HUD-04 CTL-05 CTL-11 LIFE-01 SRC-09
@a P src/HudQuads.cpp 138-193
@b P src/HudExtract.cpp 295-298,462-473
@c P src/HudExtract.hlsl 22-34,474-493,523-547
@d P src/HudLabels.cpp 60-135,990-1031,1043-1095
@e P src/HudFrame.h 84-99,148-188
@f P src/DragAxis.h 406-414,453-474
@g P src/Addon.cpp 1465-1476

## The compass is a specific draw classification

CODE.signature[a,b] HudQuads looks for an 80-byte vertex stride, 64-byte pixel constants, 240-byte vertex constants and triangle-list topology. Its compass candidate also needs BGRA8 UNORM or sRGB in texture slot zero and BC3 UNORM in slots one and two. It copies the transform once. Returning false from that branch does not mean capture of the constants failed.

CODE.rectangle[c] The shader requires the compass flag and a tile on the right half. It validates nearly equal axis scales from 0.35 to 4, negligible cross terms, anchoring near the right edge and proximity to the top or bottom. Extent must exceed 64 pixels on both axes and remain below 48 percent of width and 70 percent of height.

CODE.opaque[b,c,d] A complete four-by-four tile inside a two-pixel inset uses the final picture at full opacity and removes competing window ink there. Count 17 marks a tile with peak channel above 0.04. Count 18 marks the darker case. The CPU treats either as map coverage. A frame counts as dark source when at least 95 percent of its detected compass tiles are dark.

LIMIT.cause[a,b,c,g] Zero compass frames points toward draw recognition, transform rejection or upstream layout failure. A growing dark-source count indicates that qualifying tiles were already dark at extraction. It cannot by itself identify the game setting, missing asset or later blend responsible for the headset appearance.

## Classify a location within the sheet

CODE.skills[d,e] Fallback centers the skill band with half-width equal to the smaller of 29 percent of width and 33 percent of height. Initial top is 83 percent of height. Detection searches for nearly continuous bottom rows, then symmetric spans around center. At least three candidate spans can replace the fallback extent. A docked right-hand area constrains paint expansion.

CODE.modal[d] Changes above 57 percent of total pixels require broadInterface evidence. Separated windows with limited underlying and late coverage can pass directly. The alternate dimmer test requires a concentration of related codes, evidence in all quadrants and enough dense inner cells. Only that latter success sets modal. Failure rejects the layout.

CODE.gaps[d,e,f] A valid modal layout owns even blank interior pixels. Otherwise bit 0x40 indicates direct panel ownership. A gap also qualifies if each cardinal direction meets two consecutive marked cells within the search reach, clamped to five through 24 cells. This enclosure test runs before the 0x80 detached-name exclusion.

CODE.density[e,f] Remaining points require at least six coverage units in the center cell or an average of six across the clipped three-by-three neighborhood. The skills rectangle then distinguishes Skills from Panel. The mouse dispatcher treats both as interface points. This classification operates on normalized hand coordinates.

CHECK.probe[c,d,e] Hold hand position over a zero-coverage inventory slot, remove one side of its two-cell enclosure and repeat. Also test an isolated detached label and a dark detected compass tile. The empty slot should lose panel status when the enclosure fails and ordinary density stays low. Darkness alone should leave the compass interactive.

# HUD-04 | How a draw becomes a moving name or combat number
> player | nameplate label quad tracking lag combat numbers glyph | HUD-01 HUD-02 HUD-03 HUD-05 CTL-11 CAP-03
@a P src/HudQuads.h 20-26,55-61,68-91
@b P src/HudQuads.cpp 14-46,48-99,138-165
@c P src/HudQuads.cpp 194-248,250-299
@d P src/HudFrame.h 12-21,127-140
@e P src/HudLabels.cpp 904-960,1096-1145,1146-1188
@f P src/HudTrack.h 23-39,147-175,329-386
@g P src/HudTrack.h 421-475,476-528
@h P src/Addon.cpp 1463-1485

## Recognize the drawing contract

CODE.shape[a,b,c] HudQuads observes the active context at first index zero and nonnegative base. A miss can close the isolated run. Ordinary candidates need four in-bounds vertices, stride 32, 56 or 80 bytes, triangle list and pixel constants of 96 bytes. Vertex constants occupy 176 bytes or 208 at stride 80. Compass and combat have separate signatures.

CODE.storage[a,b,c] Up to 192 records retain geometry and constant buffers in 624 bytes apiece, with vertex and pixel constants at offsets 320 and 528. The staging read uses DO_NOT_WAIT. Stride 32 can carry text, 56 art, 80 a fill. After isolation, combat uses 48-byte pixel constants, BGRA8 digits at stride 56 and up to two pending BC3 accents.

MATH.range[b] Noncombat requires reciprocal target size, compatible scale, near to far ratio and agreement of ps[7] times 0.0254 divided by farMetres with one within 0.0001. Metres equal (ps[k] + ps[k+1]) times farMetres divided by ps[7], with k equal to 21 for fill and 20 otherwise. The band must lie in 0 through 256 before conversion. Depth must exceed 0.25 m and stay below farMetres.

CODE.bounds[b,c,d] Boxes must intersect, span at least three pixels per dimension and fit 60% width and 16% height limits. A fill must paint at least half a pixel in width. Text keeps a packed UV region and bottom-center contact. Isolated white text can index a 256-pixel sheet when the far UV edges agree with its dimensions within 0.01 pixel. Individual recovery also requires opacity and atlas containment.

## Resolve duplicates and temporal matches

CODE.filter[d,e] An isolated name with fewer than four printed units survives only under eyeAllSubmitted with individual recovery. Visible isolated text at identical pixel bounds collapses to the nearer candidate. At more than 128 native entries unseen candidates are pruned farthest first until exhausted or back to 128. Native stabilization precedes a modal or full-list early return.

CODE.numbers[b,e] Combat starts with screen origin and glyph shape checks, including digit width strictly between 0.32 and 0.85 times height. The later combatText path groups consecutive same-origin digits and an associated accent. Fixed controls, skills, compass, detached cells or unsplit windows can block the group. Absence of numbers alone need not implicate native range decoding.

CODE.identity[f,g] Companions require range agreement within 0.0025 m and a vertical gap at most three quarters of the taller height, plus horizontal tests. Text takes lead over art, then wider over narrower. Lead X and bottommost contact Y define the group. Historical matching considers region, projected contact and depth. Two plausible matches cancel the choice.

CODE.time[f,g] Prediction requires matching generation and dimensions, valid lenses, orderly time and sequence, elapsed time at most 105 ms and camera translation at most 5 m. Known views under 90 ms apart can supply a timing estimate with at least three witnesses. When lagBase exceeds 600 the correction updates textLag within zero through 1.2 frames.

CHECK.reacquire[e,f,g,h] Use a synthetic pair of visible isolated words at identical bounds but different depths. Expect one duplicate and the nearer depth. Advance 106 ms and present a fresh valid quad. Fresh decoding may succeed while historical prediction must vanish. Compare Nameplates and Label detail counters against hidden, duplicate and tracking decisions separately.

# HUD-05 | Per-eye occlusion and the limits of ink recovery
> player | names depth mask overlap atlas billboard eye visible words | HUD-02 HUD-04 DEP-05 EYE-03 EYE-11 CASE-09
@a P src/HudDraw.h 34-54,85-88
@b P src/HudDraw.cpp 46-70,75-103,168-239,242-252
@c P src/HudDraw.cpp 321-348,350-381,383-417
@d P src/HudFrame.h 12-21,136-139
@e P src/HudDraw.hlsl 36-57,199-222,238-274,275-289
@f P src/HudDraw.hlsl 295-316,320-336
@g P src/HeadView.h 228-255
@h P src/HudLabels.cpp 1096-1114

## Separate ownership, placement and obstruction

CODE.ownership[a,b] Partition admits in-bounds positive boxes between 0.1 and 10,000 m exclusive. If the list exceeds 192, combat numbers win priority, then nearer entries. Nonisolated runs supply panel cut lines. A visible individually addressable word can own an overlap according to location and draw order. Ordered isolated pieces covered by multiple foreign words can be dropped as crowded.

CODE.order[b,c] Pieces sort stably by descending layer within class, with negative ink combat numbers drawn after other captions. The draw emits the captions before the panels without a depth stencil view bound. The supplied scene image enters the shader as a resource. A missing piece can originate in partition before depth is consulted.

CODE.observer[c,e] Labels require a relative camera transform, translation below 80 m and a usable point matrix. In the world path, removing signed half IPD along eye right supplies a shared observer for orientation. Contact plus correction and range establish a pivot. The cross of world up and viewing direction gives the horizontal billboard axis, with a fallback for near degeneracy.

MATH.scale[e] Glyph offsets from contact in normalized image coordinates multiply twice the lens tangents, with vertical sign inverted, then observer range. This keeps the nominal angular size tied to the source image. Name scale multiplies those offsets except on the negative combat layer. Projection still uses the individual eye.

## Which pixels may come back

CODE.cover[c,d,g] The non-theater path enables cover for a nonzero mode, Texture2D depth and a successful projection into the covering eye. HeadView records reached depth and the actual successful eye, including after a retry at the drawn position. Only the matching eye index receives that texture. Its complete flag comes from that eye in the seat.

CODE.contamination[e] A 32 by 8 sample grid compares the page with existing print. Foreign classification requires at least six bright page samples, print on at least half, and anomalous tint on at least three quarters of printed samples. This changes available glyph color before visibility. Reads clamp to the piece, with extra filtering for larger footprints.

MATH.unknown[f,g] sightline gathers four depth samples and weights them by bilinear coverage. Positive values are known. Zero is known only for a complete scene. The free test is sampled depth times test.x times spot.z at most 0.08. Behind-eye and outside-image positions contribute wholly unknown coverage. A disabled test returns seen ink.

CODE.modes[d,e,f,h] gameMask uses original visibility. bothMasks can further suppress it. With an eligible sheet, eyeVisibleWords, the default, uses whole glyph times free coverage plus seen ink times unknown coverage for visible words. eyeAllSubmitted can also recover individually eligible unseen words. Otherwise seen ink multiplies the sum of free and unknown weights.

CHECK.hole[d,f,g,h] Give a partially printed word a valid sheet, positive test, in-bounds projection and four zero depths. Toggle completeness. In default mode previously blank letters should stay blank for unknown coverage and can return for known free space. Remove all printed evidence and repeat. Default admission then rejects the word before the shader can restore it.

# HUD-06 | Resizing the game versus bending its HUD
> player | aspect ratio resize windowed match game curvature tilt bulge | HUD-01 HUD-03 HUD-07 DEP-02 CTL-10 IO-12 IO-13 USER-08
@a P src/VrMenu.cpp 556-617
@b P src/Addon.cpp 2292-2299,2318-2320
@c P src/ClientAspect.h 8-42
@d P src/AspectWindow.h 77-117,119-149,178-201,272-323
@e P src/Settings.h 64-71
@f P src/HudDraw.cpp 272-290,308-318
@g P src/HudPlacement.h 11-76,78-102,157-180
@h P src/HudProjection.h 7-35
@i P src/HudDraw.hlsl 59-82,222-229

## Upstream layout can change the pixels GW2 produces

CODE.scope[a,b] True VR exposes a game aspect ratio independently of the show-HUD switch. The add-on feeds the choice to AspectWindow when active, immersive, outside Depth and not stopping, provided the window procedure callbacks exist. Otherwise the update in that block uses choice zero. Its width and height inputs come from the swap description.

MATH.square[c] The six explicit choices run from 16 by 9 through square. Ordinary fit rounds the target width or height using integer arithmetic and centers the largest fitting rectangle. Native square with both dimensions above two uses height equal to the smaller of monitor height and monitor width minus two, then adds two to that height for width. On 1920 by 1080 this means 1082 by 1080 at X 419.

CODE.window[d] Installation must run on the owning thread with an eligible nonminimized window. It saves original bounds, style and placement, rejects boxes smaller than 800 by 600, moves the frame and checks both client size and client origin on screen. A failed install invokes restore. A client that already fits can report Applied even where resizing is unavailable.

CODE.convergence[a,d] A pending command times out at 2500 ms. Applied normally displays as Waiting until the presented size and client both agree with expected pixels. A sustained mismatch over 1800 ms requests restoration and marks failure. Losing focus or minimizing clears the mismatch timer. Refusal for the same choice and window suppresses retries. Match game clears the choice before a fresh attempt.

## Downstream geometry changes where the pixels appear

CODE.inputs[a,e,f,g] HudDraw fits the True VR panel to decoded HUD width divided by height. Supported fit aspect is 0.25 through 6. Size clamps to 70 through 130 percent. Tilt clamps to zero through 88 degrees down. The default drop is 51.5 degrees and default curvature 40 percent. Reset HUD position also resets True VR aspect. Depth has separate geometry.

MATH.pitch[g] The base vertical half tangent is tan(35.75 degrees) times size fraction, capped at 2.30 divided by aspect. With zero curve the tilt of the center equals requested drop minus arctangent of that half tangent. At default size and ordinary widescreen aspect this gives 15.75 degrees down for a flat panel. Curvature recomputes extent before pinning the bottom.

MATH.surface[g,h,i] Curvature below 0.5 percent selects a flat base. A curved point uses longitude for horizontal direction and hyperbolic tangent for vertical position. At normalized column x from minus one to one, bulge stretches vertical displacement by one plus bulge fraction times (1 minus x squared). Shader longitude interpolates between boundaries of 96 columns. The pointer uses local differences at UV offsets of 0.001.

CODE.shift[a,g] Height translates vertically up to 1.25 m either way. Forward shifts along the floor from minus 0.6 through 2 m around the nominal 2.2 m surface. The near-edge estimate can increase that shift to maintain 0.06 m clearance.

CHECK.localize[c,d,g,i] Change only bulge on an established layout. Both sides retain their vertical scale while the center changes. A simultaneous client resize calls for inspecting the aspect choice, particularly after Reset. Compare client and presented dimensions before attributing a displaced minimap to curvature.

# HUD-07 | Settings can share the camera without sharing a drag
> player | Settings menu ImGui overlay controls ownership click capture | HUD-01 HUD-06 HUD-08 CTL-03 CTL-05 USER-08 IO-14
@a P src/Addon.cpp 177-226,1349-1388,1845-1854,2120-2131
@b P src/MenuCapture.h 19-24
@c P src/MenuCapture.cpp 119-175,275-292
@d P src/MenuFeed.cpp 38-67,74-115
@e P src/Session.cpp 783-806
@f P src/DragAxis.h 530-549,2416-2431,2660-2680
@g P src/host/MenuInput.h 12-56
@h P src/host/Window.cpp 206-265,286-307,347-348
@i P src/Addon.cpp 2060-2108,2133-2169

## Publishing Settings, the icon and other add-on windows

CODE.paint[i] paint admits the icon and quick controls only with positive display dimensions and outside Starting, also suppressing them in Loading unless counting down. A visible main Settings window is handled separately. MenuWish routes changed settings, mode selection, start, stop, recenter and panel requests back to the add-on. Opening the windows row closes Settings.

CODE.route[a] showMenus uses a separate menu picture for live immersive operation outside demo. Geometry requires walking with a current pair. Depth requires world labels enabled or HUD disabled. Outside these cases it stops this feed. The pointer prefers the ImGui position under panel camera, else a visible foreground client cursor. Theater limits the latter to menu boxes or a captured left or right drag.

CODE.capture[b,c] The producer examines draw data at 24 ms intervals, computing clipped bounds with one pixel of margin. The digest includes dimensions, geometry, indices, texture identity and command details. An unchanged picture can be skipped until the 400 ms refresh. The renderer skips user callbacks, empty commands, missing textures and empty clips. Changes inside a reused texture need not change the digest.

CODE.transfer[c,d,e] The shared target and reader each try key zero with zero timeout. A missed writer acquisition is retryable immediately. Pointer coordinates travel independently. A reader can see new coordinates before copying a new image. The foreground sheet has opacity one minus stage.pane and uses HUD placement. Enabling worldCursor suppresses this sheet's own cursor.

LIMIT.counter[a,c] The producer clears before attempting upload and ends the feed even if upload returns false. A nonzero updates count and the one-time menu log establish neither nontransparent pixels nor successful consumption by both eyes.

## Which device events can reach the game

CODE.concurrent[a,f] Concurrent Settings needs an active axis window, a visible menu, projected current pair, auto aim, immersive operation, no demo, no sheet input and no text request. settingsCamera also checks the widget callback, target, message path and a retained hand. Failure leaves the visible menu exclusive for steering. Hover alone is passed as state.

CODE.patch[a] A camera patch under Settings probes the back buffer and records offset, frame number, window and clearance. The concurrent branch accepts that result only on the same ImGui frame and window. A successful patch can trigger another steering decision. Ordinarily a hidden cursor and right alone can dismiss Settings in active walking play outside menu capture and Orbit.

CODE.pairing[f,g,h] The host tracks menu and game buttons independently. A menu-owned down reserves its release. A game-owned button prevents a new widget grab. The queue path can replace consumed widget messages with WM_NULL. In eligible foreground panel input the raw path updates hand travel and strips motion and button data from owned packets, retaining expected releases across hover exit.

CHECK.drag[a,f,g,h] Exercise a left press on a slider, move off, then release in a queue fixture. Verify the host mask and pending raw release both clear and the game receives no unmatched up. Reverse the starting location with a game button held. Widget capture must stay out of that drag. Repeat with text requested to isolate loss of concurrent steering.

# HUD-08 | Lost focus, headset prompts and the monitor exit card
> player | foreground minimized focus return notice exit hold monitor | HUD-07 HUD-11 HUD-12 LIFE-01 XR-04 IO-14 OXR-05 USER-08
@a P src/FocusNotice.cpp 9-23,179-195,229-239
@b P src/FocusWatch.h 9-49
@c P src/Session.cpp 1626-1635,1758-1779,1862-1880
@d P src/FocusNotice.h 18-35,47-73,77-106,109-123
@e P src/FocusReport.h 13-31,36-52
@f P src/Addon.cpp 233-281,865-888
@g P src/FlatNotice.h 17-30,33-50
@h P src/FlatNotice.cpp 7-37
@i P src/VrMenu.cpp 619-623

## Three tests answer different questions

CODE.front[a,b,c,f] Foreground::read asks which process owns the foreground window, whether the game root is iconic and, while another process is in front, whether the cursor points at the nonminimized game root. A foreground window in the game process counts as ours. Session separately tracks XR_SESSION_STATE_FOCUSED. The monitor button checks exact foreground identity.

CODE.loss[b,c,f] With a known game window, another foreground process immediately establishes loss. No identifiable foreground window preserves the prior state through 1000 ms, then asserts loss. An unknown game window resets the watch. A new loss increments an eight-bit episode counter, skipping zero on wrap. Minimization sticks in wasMinimised for the episode. lostMs updates during loss.

CODE.presentation[a,c,d] Session feeds desktop loss into pane handling, VrStage, backgroundGame and the headset notice. Pane handling can amend the wording request. The notice requires enabled, eligible, lost and either quick mode or 900 ms elapsed. Wording distinguishes a competing window, Windows refusing focus and an elevated foreground. A changing click hint can take 500 ms to settle.

MATH.opacity[d] Fade-in and fade-out integrate toward one and zero over nominal 350 and 180 ms with at most 34 ms credited per step. A long pause cannot complete a fade in one call. Changing between hung and following placement first drains existing opacity. Following starts gliding past 12 degrees and stops below two, with a 0.25 s easing time.

LIMIT.log[b,e,f] Focus returned reports game posts counted by FocusReport, maximum interval between its samples, delta of lab::shown and the watch's last loss duration. The completion post is counted and the interval can include a gap from before the episode. A paused producer may miss the start. These quantities cannot recover a trace of all headset frames.

## A local exit action

CODE.card[f,i] The monitor card requires flatNotice, XR running, no stop pending and a presentation. Overlapping Settings can suppress it. It draws onto the swap back buffer. Arming needs a cursor query converted to client coordinates, foreground output window and no ImGui mouse capture. Primary and secondary respect swapped mouse buttons.

CODE.hold[f,g,h] The card demands a fresh primary press inside its button and 1000 ms of sustained hold. Other button, lost readiness or release cancels. Initial samples under 150 ms reset accumulated relative movement and break flags. After settling, over 120 net counts on either axis or extra raw button flags can cancel. A visible cursor must remain on the card. Success calls stopVr.

CHECK.clocks[a,b,c,d,f,h] Feed an initially focused fixture 1000 ms with no foreground, then one more millisecond. Expect the loss edge only on the latter sample, followed by the notice delay unless quick. Repeat with a valid other-process foreground to remove the grace period. Keep the XR state constant. A monitor hold must remain disarmed while that process stays in front.

# HUD-09 | Desktop pictures, stale previews and transfer limits
> player | panes windows desktop capture popup memory budget thumbnail | HUD-10 HUD-11 HUD-12 TIME-01 OS-07 USER-10
@a P src/Addon.cpp 507-520,2287-2289
@b P src/VrMenu.cpp 624-653
@c P src/panes/PaneRoom.cpp 94-127,173-193,402-432,499-547
@d P src/panes/WindowList.cpp 72-78,150-196
@e P src/panes/WindowCapture.cpp 688-731,740-769,803-840
@f P src/panes/WindowCapture.cpp 239-250,349-393,394-433,478-549
@g P src/panes/WindowCapture.h 17-27,38-52,56-85
@h P src/panes/WindowCapture.cpp 105-117,1014-1062,1090-1135
@i P src/Session.cpp 1758-1776

## Three gates before the first frame

CODE.access[a,b,c,i] In the distribution renderer the effective panes switch combines the saved preference with windowsAllowed access. Settings describes it as Pro Forever and requires the 3D pointer for use. The heartbeat distinguishes wanted from able to show. It starts input and desktop helpers after prior workers drain. Opening the row requests capture, provided no focus loss, notice or pending row interferes.

CODE.list[d,e] The window list drops game-process, invisible, shell, cloaked, untitled and recognized SteamVR entries. An explicit app window passes the remaining style test. Otherwise the window must be unowned without tool-window or no-activate flags. Description records title, elevation, display affinity, aspect and logical width at 96 DPI. Later identity tests compare handle, process and thread.

CODE.image[e,f] A protected display affinity marks a guarded source. Checks at roughly 100 ms intervals can close its session and return NoPicture. Ordinary windows use CreateForWindow, a free-threaded frame pool and requests to omit cursor and border when supported. newest drains up to eight frames, retaining the last surface with content size and system-relative time.

LIMIT.popup[e,f] Popup IDs on the piece path use CreateForMonitor on the nearest monitor. Only afterward does the worker intersect window frame bounds with monitor bounds and crop the delivered texture. A popup spanning monitors can be truncated. Other visible pixels within the rectangle could enter the crop. A window-only source assumption would miss that boundary.

## Why some windows move more slowly

CODE.requests[c,f,g] A pointed or actively used open pane requests 60 frames per second, another visible pane 30, an off-view pane two. Popups request 30, chosen thumbnails ten. Other thumbnails request a single picture with a 400 ms timeout. These are scheduling inputs. Age above 40 ms can trigger early repoll. A low-rate pane with a picture can park after ten seconds.

MATH.memory[f,g] The desktop estimate defaults to 400 MiB. For a nonthumbnail session let F equal width times height times four bytes. S is F or one quarter of F for half dimensions. The estimate adds four thirds of S, twice S and, when open, twice F. It can park slow sessions, try half dimensions then refuse with Memory. This accounting excludes thumbnails and cannot bound total device use.

CODE.reduction[f] Repeated halving targets at most 640 by 400 for thumbnails or the pixel count of 3840 by 2160 for windows, limited to six reductions. Dimensions under 32 pixels before reduction fail. Pool resize waits 150 ms after change. A changed sent extent introduces a further pacing wait of 100 ms.

MATH.budget[g,h] Reader updates bank five million pixels or half under easing, capped at eight million. Lowest rank wins, then least recently served. If the winner exceeds current credit up to that cap, selection stops. A larger offer can run at full credit and incur debt. A 3840 by 2160 offer costs 8,294,400 pixels.

CHECK.preview[c,f,h] Supply a thumbnail then delay the main stream. Reader::window may return the thumbnail while stale remains true. Resume the main stream, then minimize and wait for state refresh. A retained picture can go stale again. Record view existence, stale, refusal and priority separately to distinguish missing capture from a delayed transfer.

# HUD-10 | Choosing, arranging and closing desktop panes
> player | switcher row shelf tile pin drag resize double click windows | HUD-06 HUD-09 HUD-11 HUD-12 HUD-13 USER-10
@a P src/panes/PaneRoom.cpp 10-27,186-247,249-275,295-325
@b P src/panes/Switcher.h 12-47,52-69,98-125
@c P src/panes/Types.h 8-20
@d P src/panes/Shelf.h 10-45,71-115,116-149,159-164
@e P src/panes/Shelf.h 180-183,210-224,227-240,243-261
@f P src/panes/Place.h 32-39,44-56
@g P src/panes/Place.cpp 104-117,203-216,231-236

## The row is a chooser with its own timeline

CODE.open[a] panelAsked toggles a pinned row. Opening saves the existing list and asks for a refresh. A fresh list can open immediately. The previous list suffices after 120 ms. After 1500 ms even no list produces a row. Steps and an early selection can accumulate while waiting. Focus loss shuts the row.

CODE.select[a,b] Row passes gameFirst false, so index zero identifies the first desktop entry. Steps wrap in either direction. Wheel input accumulates complete WHEEL_DELTA units with positive wheel stepping backward. A tile press records its ID and release must match. A Choose event instead resolves the current selection. It can finish an opening that has yet to become visible.

CODE.animation[b,c] A pinned row can start appearing immediately. An unpinned one waits 150 ms from the request. Nominal fade-in is 120 ms and fade-out 140 ms, integrating up to 100 ms per tick with smoothstep output. The list can be larger than the displayed set of at most twelve in-view tiles and a backing panel. Closing leaves fading tiles inert.

## A chosen entry joins the shelf

CODE.reopen[a,c,d] Up to six panes can be open. A matching window and process reuse an ID, update the entry, request restoration if iconic, move to front and pulse for 600 ms. A visibility estimate below 0.6 also triggers repositioning. The shelf key omits the thread ID used later for capture. A Gone result closes the corresponding pane.

MATH.size[e,f,g] Opening width in the pane's angular units starts at 0.05 times logical width clamped to 36 through 72 and capped at 45 times aspect. Reading width starts at the larger of 1.35 times opening width and ten times logical width divided by twelve times pixels per degree. Both pass width and aspect-dependent height limits. A 1280 logical pixel widescreen window at 20 pixels per degree gives 64 and 86.4.

CODE.place[d,e] Placement starts ahead with the lower center aimed eight degrees down, trying alternating four-degree horizontal offsets before falling back to straight ahead. Offset candidates need at least 0.6 visibility and the overlap score must be at most 0.25. Nominal distance is HUD near distance minus 0.20 m constrained to 0.8 through 1.90 m. Deeper target distances separate by at least 0.02 m.

CODE.drag[d,e] Grabbing the bar permits wheel distance changes of 0.1 m per wheel unit before clamping. The corner also supports grabbing. Two presses on the same bar within 450 ms toggle reading or opening size around the 90 percent reading-width threshold. Size and position glide for 0.3 s. A matching close release removes the shelf item, requesting Forget for a restored window.

CHECK.use[a,d,e,f] Compare a matching content press and release with input enabled at angular travel 0.15 and 0.16 degrees near level pitch. Use is requested only up to 3.1 times 0.05 degrees. Confirm the request carries window identity and release UV. Repeat with input disabled. A pane on the shelf is insufficient evidence of desktop control.

# HUD-11 | Alt+Tab, pinned rows and the key that brings GW2 back
> player | AltTab hook keyboard ownership shortcuts raw input pinned | HUD-08 HUD-10 HUD-12 LIFE-01 IO-16 IO-18 USER-10
@a P src/panes/InputThread.h 10-26,41-58,76-88
@b P src/panes/InputThread.cpp 25-29,54-99,103-145,187-241
@c P src/panes/InputThread.cpp 257-301,303-327,333-355
@d P src/panes/KeyGate.h 10-31,35-77,80-108,109-138
@e P src/panes/Board.h 96-117,120-146
@f P src/panes/PaneRoom.cpp 116-127,208-232,249-275
@g P src/VrMenu.cpp 630-653

## Admission depends on the input path

CODE.deaf[a,b,c,g] HookKeeper checks registered raw input about once per second when wanted. Enumeration failure with its 64-entry buffer, a qualifying generic-desktop keyboard or keypad registration, or page-only registration can force GameReads and removal. This status can indicate failed inspection. It does not establish that the game actually consumed a particular keystroke.

CODE.ready[a,b,c] The low-level keyboard hook starts Waiting. A heard key down promotes Ready. Hook installation retries are spaced by about a second and limited to three until reset. A foreground transition can reset attempts. An Alt down seen by the window more than 200 ms after installation and 50 ms after last hearing can flag a missed hook for renewal.

CODE.lease[a,b,e] Fresh play requires a nonzero headset heartbeat within 300 ms and game heartbeat within 2000 ms. The hook requires enabled and awake, the actual game in front, Alt+Tab enabled, keys primed and no probe to open a new row. The window path can operate a pinned panel with play freshness and Settings closed. It cannot open via Alt+Tab.

## Follow one chord to release

CODE.chord[b,d,f] Ctrl or Windows modifiers block a new takeover. Plain Alt+Tab opens with index zero because PaneRoom keeps only negative initial steps. Shift starts one backward. Later Tab steps in the appropriate direction. Left and right also step. Enter and Space choose. Escape closes. While active, Up, Down and F4 can be consumed by the panel key set without generating navigation.

CODE.pair[d,f] The gate records passed, owned or muted keys. A release is consumed for an owned key. Repeats step no faster than every 120 ms. Releasing the last Alt before 150 ms without stepping emits Tap. A later release emits Choose. Both select the current entry. A polling tick detecting Alt gone instead closes. A selection can be pending before list delivery.

CODE.orphan[b,c,d] Matching character messages are withheld using scan position until release or focus loss. Previously passed repeats retain their routing. Silence of 2500 ms allows a fresh classification for a key with a prior event timestamp. An unpinned panel with no open gate is closed after 300 ms. These controls cover distinct missing-message paths.

CODE.home[a,b,c,e] Away from GW2 in Using, Alt+Tab can instead issue a home shortcut with a fresh 300 ms headset and 500 ms desktop lease. The separate registered return chord maps the configured scan using the foreground layout with fallback. Mouse and modifier keys fail. F1 through F24 may stand alone. Others require Ctrl or Alt. Registration uses MOD_NOREPEAT.

CHECK.split[a,b,d,f] In a timed event fixture compare Alt release at 149 and 150 ms, then simulate an undelivered release followed by a poll. Expect Tap, Choose and Close respectively. With Ctrl held from the start, Tab must pass. Repeat while Using with a fresh desktop lease. A plain home chord should issue a return request without cycling the row.

# HUD-12 | A desktop click can move a real window and transfer focus
> player | windows elevation keyboard mouse return covered click focus | HUD-08 HUD-09 HUD-10 HUD-11 HUD-13 IO-14 IO-17 IO-18
@a P src/panes/DeskWorker.cpp 8-29,51-91,92-126,131-165
@b P src/panes/DeskWorker.cpp 166-220,221-236,238-299,300-350
@c P src/panes/InputThread.cpp 149-185,397-413
@d P src/panes/Board.h 96-118,140-147
@e P src/panes/MouseGate.h 21-71,87-105,107-144
@f P src/panes/Types.h 8-17
@g P src/Session.cpp 1624-1635
@h P src/Addon.cpp 874-883

## Transferring control out of the game

CODE.admit[a,b,c] DeskWorker checks the requested handle, thread and process. Input disabled or swapped primary buttons produce NoInput. A higher integrity target, denied process query or unreadable integrity level can produce Elevated. Hung targets are rejected. An iconic target first needs restoration. Entering publishes a new focus serial. The worker requires mouse hook arming within a nominal 100 ms and requests key settling.

CODE.front[a,b] A visible last active popup can be the foreground target. A matching root owner or process qualifies as belonging. bring checks for up to 60 ms then makes up to two more attempts with 150 ms waits. Its helper can briefly place an eight-pixel square layered tool window under the cursor and issue a tagged click when the helper is underneath.

CODE.target[a,b] The requested UV clamps to zero through 0.9999 relative to extended frame bounds with a window-rectangle fallback. An off-monitor point can trigger an asynchronous window move toward the nearest work area. A covered target gets 120 ms to clear, then a possible temporary topmost promotion and 300 ms more. An already topmost covered target fails directly.

LIMIT.inject[a,b] The accepted path sets cursor position, publishes bounds and popup rectangles, enters Using, then requests a tagged left down and up. The click helper ignores the SendInput return count. A successful request status cannot certify receipt or which control acted. leave removes temporary topmost status. There is no matching rollback of the off-monitor reposition in that routine.

## Who owns the next movement

CODE.real[a,c,d,e,f] The mouse hook distinguishes its own tag. Active interception uses the desktop lease plus real bounds fresh within 500 ms. While Using, the real pane and up to three qualifying popups can keep normal mouse delivery. A real drag stays real even beyond bounds. Without a held real button, crossing out can initialize a free virtual hand from the clamped edge and overshoot.

CODE.return[b,d,e] Outside content, a left or right miss can reserve Home for release under the same Using serial. Closed-pane requests are also serial checked. A click additionally requires continuing ownership of the foreground. Loss to an unrelated foreground for more than 250 ms ends use. A disappearing, minimized or hidden target instead initiates home.

CODE.path[a,b] Home intersects the hand ray with the game sheet, constraining each UV to 0.02 through 0.98 or defaulting to center. Click return tries direct foreground acquisition with 500 ms wait on acceptance and 120 ms otherwise. Shortcut return can use bring. A successful return from use places the cursor in the game client. Failure can report ElevatedFront or KeptFocus.

CHECK.race[b,d,g,h] In a mock desktop begin a home click, then advance the focus serial to a different pane before release. No direct-return count should accrue. Repeat with a stable serial. Correlate successful click return with any subsequent focused-to-visible XR event within 600 ms. The counter establishes timing association only.

# HUD-13 | Crossing between the game pointer and a desktop pane
> player | SurfaceHand free ring pane spill raw message drag wheel pointer | CTL-10 CTL-13 HUD-06 HUD-07 HUD-10 HUD-12 IO-13
@a P src/panes/SurfaceHand.h 21-30,44-119,125-170
@b P src/panes/SurfaceHand.h 183-214,222-245,258-317
@c P src/panes/SurfaceHand.h 319-357,359-399
@d P src/panes/Types.cpp 5-25,34-52,53-81
@e P src/panes/Types.h 19-20,63-68
@f P src/panes/Place.cpp 50-55,135-174
@g P src/panes/Place.h 32-39
@h P src/panes/Ring.h 12-42
@i P src/panes/PaneRoom.cpp 335-379

## Which surface does the ray actually hit?

CODE.snapshot[b,d,i] PaneRoom publishes the game sheet, row, shelf, any recent menu boxes, ring state and optional gold sight. SurfaceHand needs a foreground pointer, a pointer-enabled scene, live items and a scene at most 100 ms old. goldSight can carry the displayed angular offset from a previous game-sheet point to the current point when that offset exceeds one degree.

MATH.intersect[d,e,f] Pane::meets transforms the ray into local shape space. Flat intersection needs forward component at least 0.05 and positive travel. Curvature invokes a sphere intersection with inverse longitude and inverse hyperbolic tangent. The inverse divides vertical displacement by the bulge stretch. Meeting the extended surface alone does not establish content. The unit box includes zero and excludes one.

CODE.priority[d,e,i] hit checks noncontent items such as row tiles first, then content in published order. Within a content item the corner precedes close, bar, popup and image. Menu boxes are consulted last. A menu-only hit sets the menu flag but evaluates false as a pane hit because its part remains None. Nearest geometric distance alone cannot predict the owner.

## Leaving, steering and returning

CODE.cross[a,b] Eligible relative motion onto a pane immediately changes to Free and gives back the old game UV. At an edge without a direct hit, spill accumulates per axis until magnitude 16. Opposite direction or an interval over 250 ms can clear that accumulation. At threshold, the free hand receives only excess motion. A game button, grip or outstanding withheld press blocks this departure path.

MATH.motion[d,f,g,h] A new serial resets ring origin and integrated travel. Gain is 0.05 degrees per unit. Horizontal change divides by cosine of pitch floored at 0.5. Pitch decreases with positive Y and clamps to plus or minus 80 degrees. The displayed point can be rim constrained. Missing the game sheet drives red toward one over 120 ms.

CODE.pairing[a,b,c] Left-down ownership is shared between raw and window streams through up to four press records with 400 ms pairing. An already held game button or grip favors the game. A free miss or quiet interval can withhold without awarding a pane. A repeated down on one stream can cancel the unfinished press. Only the first completion emits the owned release or cancellation.

CODE.home[b,c] Homeward waits through a grip, outstanding press or unseen stationary ring. It needs a sheet hit free of pane hits. If the pointer has yet to go outside, UV must clear a 0.002 rim. A stale free scene freezes motion, then a gap over 500 ms can cancel and return to game with 250 ms of settling. Lost reachability can cancel immediately.

CHECK.duplicate[a,b,c] Deliver a raw left down over a tile, matching window down 10 ms later, then reverse the stream order for releases. Expect one Press and one Release. Repeat while replacing the scene with an expired snapshot and a gap over 500 ms before release. Expect cancellation without a later game click from the withheld pair.

# HUD-14 | A keyboard opening requires two successful eye draws
> player | keyboard camera passthrough alpha aperture depth headset | HUD-06 HUD-09 HUD-15 DEP-01 XR-06 OXR-11 USER-10
@a P src/Session.cpp 239-248,485-500,630-648,1001-1012
@b P src/Session.cpp 1123-1137,1394-1406,1408-1459
@c P src/Session.cpp 1757-1758,1784-1787,1807-1814,1947-1962
@d P src/DeskWindow.h 24-50,52-87,88-109,121-153
@e P src/Settings.h 89-92
@f P src/Settings.cpp 52-55,219-224
@g P src/panes/PaneRoom.h 74-75
@h P src/panes/PaneRoom.cpp 335-345,377-400
@i P src/VrMenu.cpp 655-698

## What the camera option controls

CODE.capability[a,c,e,i] The keyboard switch defaults off. Session marks passthrough available if primary stereo environment blend enumeration succeeds and includes ALPHA_BLEND in its eight-entry buffer. A valid anchor allows KeyboardSearch to step, gated by the switch, immersive setting and that capability. Rendering has further gates. The player code here generates an opening. It receives no keyboard camera pixels in these functions.

MATH.place[d,f] The opening lies on a horizontal plane with center (right, minus down, minus forward) relative to the seat. The nominal position is centered, 0.42 m ahead and 0.42 m down. Width defaults to 0.56 m. A stored depth of zero means 0.42 times current width, giving 0.2352 m initially. Explicit nonzero depth is normalized into 0.10 through 0.60 m for ordinary finite settings.

CODE.ray[d] DeskWindow validates quaternion squared length within 0.01 of one, ordered eye tangents and width greater than 0.05 m. Eye position scales with worldScale. Each ray needs vertical component below minus 0.05 and eye height over 0.02 m above the plane. Intersection is rotated into keyboard axes and tested against a rounded rectangle with 0.03 m corners and a 0.018 m inner fade.

CODE.visibility[a,c,d] The first eligible openDesk call tests a 32 by 32 grid of sample centers. A positive opening must intersect a tangent radius below 0.73 to start, or 0.90 to stay visible. Subsequent calls that frame share the shown decision. Each eye still computes its own constants. A narrow visible sliver may miss the coarse grid.

## Follow the alpha all the way to submission

MATH.blend[a,c,d] The shader returns black and alpha one minus the opening fraction. The blend multiplies existing RGB by that alpha and overwrites destination alpha. The frame starts opaque with opening count zero. Exactly two successful draws in a projected or staged submission enable source texture alpha and ALPHA_BLEND. Draw success counts issued work, independent of the number of open pixels.

CODE.order[a,b] drawRoom calls foreground before openDesk, then notice, desktop windows, panel and pointer. The True VR and stage paths also have branches calling openDesk without drawing a desktop room. Later drawing can occupy pixels within the opening. A visible pane overlapping the desk is compatible with successful alpha preparation.

INFER.depth[b,c,g,h] On the ordinary seated Depth projection branch, drawRoom is conditional on paneRoom.drawn(). The alternative calls depthPoint alone. PaneRoom bases shown on scene items or its pointer. With neither present, this branch appears unable to increment openings even with blend capability and keyboard enabled. The separate stage path has its own call.

CHECK.matrix[a,b,c,d] Hold pose and blend support constant. In a renderer fixture compare ordinary Depth with no panes, Depth with a displayed row, a staged panel and a True VR pair. Record eligibility, wanted, opening count and layer flags. A blank image with two openings needs inspection of actual ray intersection and later compositing before questioning capability.

# HUD-15 | Finding the keyboard from controllers or typing
> player | hand tracking grips controllers keyboard fitting scan codes | HUD-14 HUD-11 XR-09 OXR-13 USER-10
@a P src/Session.cpp 579-602,635-637,1614-1615,1807-1814
@b P src/KeyboardSearch.h 31-67,69-105,136-188
@c P src/KeyboardSearch.h 193-245,248-276,278-317
@d P src/RestingPair.h 8-51
@e P src/KeyPresses.h 10-43
@f P src/KeyFinder.h 30-48,55-91,94-114,127-141
@g P src/KeyFinder.h 145-176,179-202,203-247,248-266
@h P src/Addon.cpp 80-90,890-912
@i P src/VrMenu.cpp 655-698

## Two endpoints for a manual fit

CODE.optional[a,b,c] Hand tracking, hand data source selection, performance-counter conversion and the Valve Frame controller profile are optional at instance creation. Failure with extras can retry without them. Controller search first tries synchronized left and right grip spaces with tracked positions. Its fallback tries both palms with valid positions, requesting controller data when that source selector is available.

CODE.hold[c,d,i] A changed nonzero lay request starts a search. The menu advises resting both controllers for two seconds. The solver requires 1.5 s of plausible samples with neither controller straying more than 8 mm from its initial point. It expires after more than 120 s. A missing or implausible pair breaks the rest interval.

MATH.pose[c,d,h] Horizontal separation must be strictly between 0.2 and 0.8 m, height difference below 0.06 m, midpoint below the head by more than 0.15 and less than 1.1 m and within 1.1 m horizontally. The averaged midpoint drops 0.02 m. Horizontal span gains 0.06 m. Turn resolves toward the facing direction. The add-on copies five clamped fields on a new laid count and reconfigures.

## What a typing fit can infer

CODE.samples[c,e,h] The listener transiently queues physical scan positions and high-resolution timestamps in 32 slots. It filters repeated and extended downs and recognized injected input. Message delay below 250 ms adjusts the timestamp. Taking a slot clears it. Up to two samples are consumed each step and those older than half a second are skipped for fitting. The diagnostic line reports aggregate counts and movement.

CODE.hands[b,c,f] Joint location tries converted press time when possible, retrying at display time when no tips were obtained. The model assumes a 19.05 mm pitch and enumerated staggered scan ranges. Keys over 40 mm left of center exclude right-hand candidates. At most ten finite tips per press, six samples per scan and 40 presses are retained in the fitter.

MATH.solver[f,g] A solve requires 16 samples and four distinct keys. Positive nearest-tip weight uses horizontal radius 25 mm and vertical radius 30 mm. With sufficient spread, seven initial turn offsets span roughly plus or minus 30 degrees. Up to twelve hypotheses undergo weighted refinement. A rival above 85 percent score separated at the mean key by over 13 mm horizontally rejects the winner.

CODE.accept[f,g] At least four distinct inlier keys, 60 percent inliers and certainty at least one are required. Searching needs three fresh samples between attempts at least a second apart. Tracking needs six fresh samples and ten or sixty seconds depending on fit count. Nine misses in the last twelve trigger reacquisition. The existing found flag can persist while searching again.

CODE.motion[a,c,h] A new typing fit displaces the resting controller solution. The target for typing sits 8 mm below the fit. Displayed placement eases with a 0.35 s time constant, taking at most 100 ms per step. Reference-space change calls roomChanged to forget learned placement. The saved controller update follows the separate laid counter.

CHECK.separation[c,d,f,g,h] Feed two controllers 0.40 m apart at plausible height, restart the hold with a 9 mm displacement, then sustain rest. Expect 0.46 m width. Independently feed a hundred repeats of one scan with valid tips. Heard may increase, but neither the distinct-key nor sample-count requirement for a fresh typing fit can pass.

# HUD-16 | Where a menu ends and another layer begins
> player | tooltip right click inventory portrait dropdown action submenu confirmation dimmer popup rows border late map travel | HUD-02 HUD-07 HUD-17 HUD-18 FAST-07 OS-15

@a Z src/PanelLocator.h 46-113,184-228,229-294
@b Z src/PanelLocator.h 116-181
@c Z src/HudWindows.cpp 155-189,190-247
@d Z src/HudLabels.cpp 979-1044,1054-1062,1095-1107
@e Z src/HudModalBounds.h 8-70
@f Z src/PopupGuard.h 82-158,159-208
@g Z src/Addon.cpp 1409-1424
@h Z tests/HeadHoldTests.cpp 1156-1243
@i Z tests/HudWindowTests.cpp 216-280,345-403
@j E POP01
@k E POP02
@l E POP05
@m E PKG27

## Recover shape without guessing text

CODE.rows[a,c] First map the draw into the client plane. A direct or swapped axis mapping is possible. A plain backing rectangle alone is weak evidence. For a context list require the frame and a first row strip using the 256 by 32 image at stride 80. Check the left, right and top against the body at the current scale. A parent that continues to paint can turn a candidate into a field. Reject a later covering frame. Inventory windows, submenu panels and their labels can overlap.

CODE.votes[a,c] Resolve only within the late pixels retained for this picture. Reject a body extending above the stored strip even when its lower half looks strong. Require current ink in four quadrants, then the sum test. With window statistics the inequality is 5 times counted pixels at least 16 times the number of cells. On the older cell grid require at least half the cells. A six-draw, one-tip interval without matrices has a special bounds fallback. It does not authorize lifting the bounding union of two windows.

CODE.decision[b,c,d,e] A modal claims the interaction layer first. Remove lower relief. The tile detector can supply a measured body on the selected page. For a dark late dialog, resolve against the separately captured window page, full-view veil, matching framed body with a control and current ink. A veil can still suppress an underlying interactive list even if no raised decision passes these filters. Never give the dimmed background the decision's depth.

## What protects a context list while tracking

CODE.entry[f,g,h] A click may land before the first HUD. On entry or focus return observe up to two distinct fresh pictures before steering. The second observation requires a newer capture time when both have a time, otherwise a larger sequence. Inherit only an anchored positive shortcut region with current generation and valid bounds. The first clear picture does not stall tracking while waiting for the second. A fresh tooltip cannot adopt input ownership.

CODE.hold[f,h] A positive action-row sighting renews the 450 ms hold. Two subsequent absent pictures at least 120 ms beyond the last positive observation can close it. A new physical press limits its outstanding interval to 250 ms. Uncertain coverage alone can protect for 4 seconds. The initial 15 second end is not a lease for a continuously refreshed row. Separate the physical button state, the content clock and the steering callback count.

MEASURE.list[j,k,l] In the first live comparison two clicks were watched with zero opens identified. In the second, one watched list opened and closed. A list remained detectable in 52 successive samples over 13.563 seconds. Largest interval 281 ms. One earlier press at entry still failed. The two-picture entry rule came later. Do not credit it with this live result.

MEASURE.prompt[k,l] In the later offline review a decision occupied samples 42 through 76 of the second interval of POP02. No D classification appeared in the other 437 observations across four streams. The original POP02 binary did not raise that dark prompt. Later classification of the shape does not time-travel into a submitted eye.

OPEN.families[h,i,l,m] Confirm the installed Z build from a headset with a skill hover, a context menu and a cancelable prompt. Keep a normal inventory panel and a tooltip near a list as negative controls for action ownership. Portrait, travel and match prompts remain separate coverage questions. Avoid clicking a live match or consuming items to exercise the classifier.

# HUD-17 | Stereo relief and the contact point on its actual triangle
> player | popup relief ray menu hover click gold ring diagonal curved edge stereo disparity panel lean color gamma | HUD-13 HUD-16 HUD-18 DEP-01

@a Z src/HudRelief.h 9-50,53-90,91-148
@b Z src/HudWindows.cpp 225-258
@c Z src/HudDraw.hlsl 228-251,345-388
@d Z src/HudFrame.h 179-228
@e Z src/HudDraw.h 62-84
@f Z src/TheaterRay.h 10-47
@g Z src/Project.cpp 266-291
@h Z src/Session.cpp 1457-1473
@i Z tests/HudWindowTests.cpp 303-344
@j E POP03
@k E PKG27

## Native interaction pixels and scene metres

CODE.ranges[a,b] Store up to four half-open rectangles on the completed HUD. The sign selects the page. For an ordinary window request 0.030 of the seat range. Overlapping earlier accepted bodies can add 0.010 per level. An identical repaint does not increase the level. Stop at 0.045, also the request for a decision. Suppress essentially full-view bodies. Invalid bounds, absent strips and unknown ownership cannot create a floating full-screen wall.

MATH.depth[a,b] On the central ray at 2.2 m the requested reductions are 66 mm for a menu, 88 mm for a second level and 99 mm for a modal. These are illustrative displacements before clearance limits. An off-axis ray changes multiple coordinates. A distance setting, a seated lean, IPD and headset projection all change the perceived result.

CODE.clearance[a,i] Evaluate the local sheet derivatives and reciprocal-range gradients around each region. The 0.36 m seat allowance reduces a steep shoulder on a small, strongly curved near panel. Use the same placement for both eyes. A clamp driven by each current eye independently could make the menu breathe under head rotation.

MATH.triangle[a,c] With distance fraction q = 1 minus lift r, project q times the placed point about the seat. Divide the homogeneous result by q. The added origin coefficient is k = r divided by (1 minus r). Its maximum over the contributing patches sets the vertex offset. The smooth shoulder reaches zero at 1.25 cells outside a bound on the 96 by 64 grid. This keeps one continuous piece of artwork.

CODE.tip[a,d,e,f,g,h] Page selection and control routing precede the tip displacement. Locate the clipped horizontal cell and the integer band row used for that draw. Split across the top-right to bottom-left diagonal. Interpolate vertex k values with the same weights, then use 1 divided by (1 plus interpolated k). Preserve desktop coordinates. Re-evaluating a continuous wall at the cursor or blending range instead gives a different point on a bend. Theater projection uses its contact value too. The desktop pane and display-only fallback retain their own placement.

CODE.color[c] A translucent late page should not drag an imprint of the compass. Recover the background sample at the unraised position for an opaque compass. Rebuild source-over there in display RGB, then decode. On unknown backing fit transmission from the decoded black and white endpoints. This is an approximation for intermediate colors. A bright or shifted edge can therefore be a blending error even with exact geometry.

MEASURE.fixture[i,j] At a 64 mm simulated separation the flat parent, menu and decision disparities were 37.310, 38.354 and 38.997 pixels. Full curve gave 37.215, 38.407 and 39.002. The isolated map contact residual after correction was 0.048 px. The separate 344-eye-image sweep reached 0.353 px maximum. Keep the comparison tied to that sampling layout and camera.

CHECK.wearer[d,e,f,j,k] For Z compare the ring first with a centered head, then while leaning toward each side. Hover near a bevel, across the diagonal and over a translucent control crossing the map. Separate movement of the image, the gold tip and the actually highlighted native item. A small fixture residual cannot establish that a physical mouse click reached GW2 at the correct time.

# HUD-18 | When a menu stays flat despite a correct detector
> mixed | Map WAS_STILL_DRAWING 887A000A Radeon pending transform busy tiles staging slot deferral retry supersede | HUD-16 HUD-17 HUD-04 OS-15 FAST-07

@a W ms.map
@b Z src/HudWindows.h 9-35
@c Z src/HudWindows.cpp 53-104,113-157
@d Z src/HudExtract.cpp 235-280,287-316
@e Z src/Addon.cpp 1502-1513
@f Z tests/HudWindowTests.cpp 109-130,181-216,455-469
@g Z CMakeLists.txt 1081-1084
@h E POP04
@i E PKG27
@j F src/HudWindows.cpp 135-173

## The readiness boundary

SPEC.busy[a] Direct3D permits a nonblocking map to report DXGI_ERROR_WAS_STILL_DRAWING while work is outstanding. This result is scoped to the attempted read. Success on another resource does not establish this one is available.

CODE.resources[c,d] A HUD slot joins a grid of statistics, label inputs and an optional window transform list. Up to 768 draws and 128 matrices with 512 byte spacing. The latter is 65,536 bytes of staging per allocated list. The full transform is copied at its own draw. The texture statistics are mapped separately. The same owner, slot and generation have to survive to resolution.

MEASURE.discovery[h,j] The candidate at F had already passed software checks. A Radeon run missed the expected dialog depth. A separate probe encountered status 0x887A000A with 23, 1 and 30 transforms. Successful reads followed at probe ordinals 2, 3 and 2. An immediate retry was useful to identify the transient result in the fixture. It would make a poor production wait policy.

CODE.state[b,c,d] Submission moves complete work to pending. If the window staging read is still busy, leave the entire HUD slot pending, unmap the grid by scope exit and continue. No counts or labels from that slot have been committed yet. Poll each pending resource at most once per collection. Once ready, do not map the same window list again if caption decoding is delayed. Resolve consumes readiness exactly once. On a permanent read error allow the base and other eligible artwork through without the failed window list.

CODE.discard[b,d] A slot can become too old or be superseded by a newer layout. Both conditions precede collection. Do not revive a discarded tooltip with a delayed valid matrix. No cached bounds from an earlier slot can prove a visible list in the later picture. Preserving an old image until a better one is ready has a separate lifetime policy.

## Regression boundaries

MEASURE.control[f,g,h,i] The focused software run and six hardware repetitions succeeded after the change. Two real deferrals recovered in these repetitions. A deterministic fixture exercises busy, second-buffer delay, replacement, permanent error and consume once, even if the driver reports no actual deferrals in a future run. Z passed 52 selected tests including the two menu device paths. A returned hardware skip code 77 on a different machine does not imply a pass.

CHECK.triage[c,d,e,h] Read the HUD depth line for menus, confirmations, maximum count, target changes and deferred reads. A deferral count measures failed opportunities, not missing windows or unique frames. Test a known positive control and a plain panel over the same pixels. Distinguish absent observation, owner conflict, readiness, rejected geometry, failed current ink, wrong tip range and missed presentation before changing a threshold.

OPEN.pressure[a,b,i] A busy slot can age out under sustained pressure. Quantify replacement and lifetime in the same run before considering another in-flight allocation. Protect label age, the camera and fresh scene cadence as well as panel lift. Nothing in the player installation receipt establishes responsiveness on a headset under load.

# HUD-19 | A dark tooltip sinks onto a dark map
> mixed | black flat stencil depth jumps tooltip dark HUD matching color rim quadrant tile WARP shape motion no hysteresis | HUD-20 HUD-16 HUD-17 HUD-18 FAST-07

@a Z src/HudExtract.hlsl 480-495,538-558
@b Z src/HudWindows.cpp 183-244
@c D2 tests/HudTests.cpp 3604-3644,3672-3728,3769-3803
@d D2 src/HudWindows.cpp 15-48,224-294
@e D2 tests/HudWindowTests.cpp 404-447
@f E POP06
@g Z src/PanelLocator.h 195-261,267-292
@h D2 docs/WindowStudy.md 131-157

## Cause and discriminating evidence

CODE.ink[a,b] The change test compares pre-window and final RGB in one game picture. A maximum channel change greater than 2/255 contributes one pixel. A matching opaque backing can therefore be visually present and add zero to this counter. Z requires all quadrants and, for the per-pixel grid, a fifth of the area in fully contained tiles.

MATH.black[c,h] For a 128 × 112 body, a two pixel perimeter occupies 944 pixels. Two disjoint 80 × 3 strokes and a 16 × 16 mark supply 736. Together these are 1,680 / 14,336 or 11.72 percent, short of 20 percent. Turning a black background bright changes the outcome with no change to either the transforms or the artwork.

MEASURE.control[c,e,f] A software rendering check passed against a striped map and failed at the depth assertion against a matching black map. A first attempt admitted the aligned frame but failed when translated from row 452 to 453. Its first whole tile no longer included the upper stroke.

## D2 candidate only

CODE.outline[d] The sparse alternative is eligible only after all-quadrant evidence, in a nonmodal window with the full count grid and an actual transformed frame. Its perimeter uses tiles touching the bounds. Eight tiles per axis are required. Excluding corners, at least three quarters of tiles along each side must contain three or more changed pixels. Ignore impossible counts above sixteen.

CODE.inset[d] Skip two tiles on each side for the interior proof. With W by H interior tiles, count pixels only in tiles with at least three. Require two distinct rows each contributing at least W and a total at least WH/2. This is a 1/32 pixel fraction. The scan stops as soon as sufficient proof exists. Occlusion, atlas ownership, contact and the maximum stack still apply. There is no carried state.

MEASURE.independence[c,e,f] Mode one horizontal stereo disparity of the raised red mark measured 38.397 px in both fixtures. The map mark stayed at 37.246 and 37.241 px. A second test shifted a list and tooltip through all sixteen 4 by 4 phases. All 32 placements and eight negatives passed. This is software evidence for a candidate after the Z player.

LIMIT.alias[d,g,h] A frame matching a decorative subpanel painted as the last object in a regular window can be indistinguishable by shape. Per-tile counts alone cannot attribute pigment to different windows painted over the same cells. Do not inherit a previous tooltip by matching its last rectangle. Reopening an ordinary panel at the same place defeats that assumption.

CHECK.next[a,c,e,f] If a real transition fails, separate loss of current draws, transform deferral and a changing ink count. Use matching and contrasting backings, the same coordinates and a second regular foreground window. Resolve the first divergent stage. Passing the recorded shape reader cannot resolve a pixel issue.

# HUD-20 | Fractional menu bounds and the unproven black veil
> mixed | missing small tooltip short label half pixel four sides dark world dimmer veil modal ordered draws dialog button | HUD-19 HUD-18 HUD-16 FAST-07

@a D2 src/HudWindows.cpp 15-49,243-278
@b D3 src/HudWindows.cpp 15-53,193-220,261-288
@c D3 tests/HudWindowTests.cpp 404-462,463-510
@d E POP07
@e E POP08
@f Z src/HudLabels.cpp 1006-1041
@g Z src/PanelLocator.h 116-184
@h Z src/HudWindows.cpp 154-183
@i E PKG27
@j E POP06

## A position-dependent veto in candidate D2

LIMIT.missed[a,j] D2 solved the striped-versus-black comparison and integer grid translations for the first controls. Its unconditional quadrant check still considered only wholly enclosed cells. A narrow border along the opposite side from a short left caption can fall solely in excluded cells. The separate sparse proof never runs then.

MEASURE.frac[c,d] Reproduced with a direct call to the extracted production test and packed counts. Five dimensions including 92 × 28.5 pixels, 64 half-pixel translations, three stroke widths and two label lengths give 1,920 synthetic placements. The D2 conditions accepted 1,514. D3 accepted all. Both produced zero lifts over 1,600 negative controls. A control using a thick border can cross the independent dense threshold on a small rectangle. The negative sweep uses a one-pixel line.

CODE.independent[b,c] D3 asks the quadrant question only of the area proof. A separate four-sided proof admits short text at either end. Count interior tiles containing three to sixteen changed pixels. Require at least floor(interior tile count / 10) clamped to two through eight. Count two distinct rows and two distinct columns. Outer edges can touch partial tiles. Do not inspect a halo of neighbors outside that support.

LIMIT.candidate[b,d,i] This is a candidate after Z. No timed hold, changes to the shader grid or broader modal authority. WARP tests cover stereo mark independence, integer placements and single-row and single-column clutter. The rendered controls and the direct half-pixel population are different fixtures. Neither reports live frequency.

## One confirmation across 35 sampled pictures

MEASURE.sequence[e,g] An independent count across seven earlier numeric files found 743 samples, 645 with interface draws. A 32-byte stride indexed quad of six with a 4 × 4 resource, then the panel and nine frame pieces, occurred 35 times in one contiguous interval of one take. Samples 42 through 76 represent a single Log Out dialog opening. The other 610 painted samples had no such marker. This exploratory scope includes files that do not qualify for the full acceptance analysis. Recount POP08 with the dedicated veil reader only.

LIMIT.coverage[e,f,h] A fullscreen viewport is compatible with a tiny quad. Its actual corners and alpha were not established. Darkening black can leave RGB unchanged, defeating the pixel evidence for a veil. A true modal can then lack visual depth. The generic drawing sequence alone does not prove a dimmer or authorize taking control away from the world.

PROPOSE.appearance[e,f,g,h] To discriminate the missing case, independently check a proven preceding quad's geometry and visible opacity, the complete decision frame and live ink on its buttons. Check a scene fade and an ordinary small plain rectangle as negatives. Keep appearance independent of input and measure incremental copies and time before considering this observation on a busy client.

OPEN.other[e,g,i] No second family of prompt, no black-background headset verdict and no causal explanation for any separate loss of focus follow from this test. A map prompt or match offer needs independent evidence. Cancel or decline explicitly and only with permission. Never accept a real match or spend currency to prove appearance.

# HUD-21 | What can prove depth in the Hero equipment window
> mixed | H Hero panel Equipment preview model depth stereo rotation ready deferred trace | LIFE-05 HUD-16 HUD-17 HUD-18 HUD-20 DEP-06 CTL-21
@a H28 docs/HeroPreview.md 7-54,57-98
@b H28 CMakeLists.txt 952-969
@c H28 tests/HeroStudy.h 1-49,54-91
@d H28 tests/HeroTrace.h 12-50,100-130,160-197
@e H28 tools/ReadHero.py 80-124,125-167,168-212
@f G29 tools/MeasureMenus.py 57-103,168-221
@g G29 src/HudFrame.h 239-289
@h G29 tests/TheaterRayTests.cpp 151-199
@i E MENU27
@j Z src/HudExtract.cpp 305-315,388-393

## Separate observations

RECORD.baseline[f,i] One ordinary .27 session crossed two log files. It provided 211 paired reports and 14 distinct groups. In one group the counters reached 903 menu frames, 154 modal detections, 145 raised dialog frames and a stack of three. Another reached 1207 menu frames, three levels and zero modal detections. The latter alone would have missed evidence from earlier in the launch. Never equate frames or interval endpoints with a count of user actions.

MEASURE.period[f,i,j] Of 195 adjacent reporting periods that passed the interval checks, only two gained modal frames. One added 10 detections and 9 raises over 10250 ms. The other added 154 detections and 145 raises over 10022 ms. Z counts prepared layouts on the same decode path. These periods locate the differences without establishing whether the missed frames clustered at an edge or flickered in the middle.

LIMIT.model[a,f,i] These counters give neither model depth nor button visibility. The player used regular Depth and True VR Fixed. No observation in this launch can establish that Depth Orbit worked. No evidence here identifies a texture slot or lens for the preview. The two intervals contain ten unmatched layouts. The counts do not tell us which reached the headset.

CODE.surface[g,h] A supported menu can supply a contact across a join while leaving a nearby button boundary strict. Test blank underlying coverage, the contact inside a proven list and the action test at the seam. Agreement on the parent layer and its aiming coordinates alone says nothing about a 3D figure rendered behind the menu.

## An unrun study

CODE.scope[b,c,d] The stand-alone diagnostic target is excluded from the default build. A dedicated request file, configured data root, valid storage budget, owner thread and exclusive output are separate requirements. The diagnostic ends on an XR session, unavailable context, overflow and other interruptions. It samples up to 32 records at intervals of at least 1250 ms. The product does not arm this probe.

CHECK.separate[a,d,e] Only when requested, compare closed, open Equipment, rotation, closed in one in-world session. Distinguish local depth-tested geometry on a target later sampled into the panel from a small viewport in a client-sized target. Record unresolved copy paths and cached art. A bound resource offers a candidate dependency. The binding does not prove the shader sampled it. A token has only frame-local meaning.

OPEN.accept[a,e] With no unambiguous producer or final composite path, preserve the native panel. Before replacing it, require two depths within the character to give different stereo offsets in both centered and leaned views. Check partial coverage, weapons, hair, transparency and immediate close. Preserve hit coordinates and higher popups. A single card lifted forward cannot establish model relief. This question remains open pending a separate decision to resume.

# HUD-22 | A visible desktop window ignores the Depth ray
> mixed | Depth Orbit multitask Alt Tab pane Settings ray click missed paired input rim screen edge activation button up stalled windows | HUD-12 HUD-13 CTL-23 CTL-24 DEP-11 IO-14
@a G34 src/Session.cpp 465-532
@b G34 src/panes/PaneRoom.cpp 94-142,234-288,345-361,369-439
@c G34 src/panes/Types.cpp 34-105
@d G34 src/panes/SurfaceHand.h 43-95,128-172,197-278,309-399
@e G34 src/DragAxis.h 261-277,2283-2320,2580-2611,2819-2869
@f G34 src/panes/Shelf.h 71-110,152-161,206-217
@g G34 src/panes/DeskWorker.cpp 72-96,150-227
@h G34 src/panes/DeskWorker.h 9-30
@i G34 src/Addon.cpp 373-405,911-927,1410-1451
@j G34 tests/PanePointerTests.cpp 967-1099,1117-1179
@k G34 tests/PanePlaceTests.cpp 481-558
@l G34 tests/PaneSessionTests.cpp 734-742,816-873
@m G34 tests/PaneKeysTests.cpp 18-43,532-558
@n E PANE34
@o E PKG34
@p G33 src/panes/PaneRoom.cpp 384-426
@q G33 src/panes/Types.cpp 59-75
@r G34 docs/DepthWindowInput.md 1-34

## From pixels to permission

CODE.authority[a,b,i,p] Start with an actual live theater and 3D pointer. A menu supplies an absolute pixel only while the hand is on it. On exposed game pixels the live theater supplies the fallback. G33 could publish the window and a good sight while denying interaction because Settings was open. G34 accepts the live theater hand there. A free hand has a different route. No desktop permission follows from enabling the eye below the theater.

CODE.sight[b,c,q] The initial sight originates at the binocular viewpoint. When the pixel is unchanged, return the stored sight including any lens correction. A new absolute mouse pixel uses the same current sheet, origin and lens limits. A menu without a rim continues without that limit. Relative travel starts at the rendered ring, carrying its angular correction. Content in front of the sheet gets priority over a menu. An off-sheet room control is considered only on the free ray.

MEASURE.edge[j,k,n] With the visible contact shifted by 0.55 degrees, ignoring a shift under one degree put an edge click outside the pane. Always carrying the offset across an absolute jump also failed. In the positive Settings edge case the intended yaw was 41.5185 degrees and the displaced hand entered at 42.1439. Separating absolute and relative paths passed the edge cases and 2520 native pixel comparisons across four aspects, three curves, five head directions, two clipping states and 21 updated pixels.

## Who owns the click

CODE.pair[d,e] The first raw packet or window message decides the gesture owner. In the native sheet path a release with both physical and queued state up retires both game observations. An untagged unheld movement can recover a missing release. A completed game click whose entire second stream was missing can retire when that stream next moves unheld. A withheld click retains its pairing guard even across cursor parking. A legitimate game drag stays with GW2.

MEASURE.recovery[j,n] Eight scripted single-release losses reproduced leakage to GW2. A follow-up with one entirely absent stream failed eight out of sixteen rapid handoffs before recovery. A candidate that also split completed pane clicks duplicated activation in two delayed replay cases. The final set covers 28 recovery paths, 16 quick switches, four delayed copies and eight interruption cases. Test order and injected failures deliberately oversample edge conditions. Do not infer the frequency of misses in gameplay.

CODE.stall[d,e,j] After 100 ms without a fresh pair, the short-gap safeguard may withhold a click over a previously visible desktop target on a native sheet. The shield is bounded to 500 ms. Uncovered gameplay remains native. A stalled or invisible free hand cannot authorize a new click. A pending native sheet release can cancel. No stale click waits for a later frame. Breaking focus and restoring it are separate events.

## Window acceptance and delivery

CODE.request[b,d,f] A content press is followed by a release on the same ID and part. Use must be enabled. Travel must stay within 3.1 pointer pixels in angular space. Moving the bar, closing, resizing and clicking through a genuine drag are different routes. The headset queue and desktop worker run independently. A full queue can reject a request before the worker sees it.

CODE.delivery[g,h,m] Check window identity, input permission, integrity, responsiveness and foreground. After waiting for ownership, recompute the pixel from the current bounds. Confirm the actual cursor pixel, application and target before inserting one marked pair. An insertion count of one permits only release cleanup. A failed placement, changed target or incomplete pair must not count as a successful entry.

CHECK.observe[b,i,n,r] Compare successive aggregate reports within the same VR session. Content presses with no requests can mean view-only mode, excessive travel or a changed target. A queued request with a refusal reached the desktop worker. A sent count confirms insertion only. Compare the actual application action separately. The stall counter includes other native game sheets. Counters can cross report boundaries. Return-to-game counts and headset focus loss are separate observations.

LIMIT.limits[a,l,m,n,o] Depth and Depth Orbit were exercised with two synthetic runtime configurations. Those configurations also differ in thread scheduling. They establish neither a controlled timing comparison nor a physical success rate. Tests include a view-only window, invalid handle, cursor placement failure, changed owner, partial insertion and an in-memory success sink. An OpenXR trigger over an external window is blocked to prevent a game click underneath. This path is mouse-operated.

OPEN.worn[a,n,o,r] Wear the headset with a harmless application crossing the Settings edge. Test both sides, release a game drag and click once. Check the foreground owner and a harmless app response, then return to the game and repeat in Orbit. If it fails, record the active device and the first missing boundary. A successful first click does not demonstrate subsequent app input. Preserve settings when reverting to the prior installer.
# HUD-23 | Separating name motion from camera registration
> mixed | G37 True Depth True VR PvP names whole bar label vibrating jitter static target camera evidence held missed late updates health player | HUD-04 HUD-05 TIME-01 DEP-12
@a G37 src/HudTrack.h 9-68,437-478
@b G37 src/HudTrack.h 342-435
@c G37 src/HudFrame.h 106-134
@d G37 src/HudExtract.cpp 281-333
@e G37 src/DrawCamera.h 10-56
@f G37 tests/RigidScene.h 620-664
@g G37 tests/HudTests.cpp 1024-1112
@h E TRACK37
@i G37 src/SceneEvidence.h 44-65
@j G37 tests/HudTests.cpp 1946-1987

## Separate the contact, the drawing and its clock

CODE.contact[a,j] Keep a name and its companion parts on one billboard. Require compatible rows and essentially identical native range before sharing the contact. A nearby overlapping label a millimeter behind another can be a second actor. Pick a text anchor so changing bar width cannot move the whole stack. This step cannot conjure clipped source glyphs.

CODE.clock[a,b,c,d] Use monotonic time from the source, independent of when a GPU read finishes. A late layout and the body it describes can disagree by a fraction of a frame even when both are projected with the correct lens. Learn that fraction from compatible groups against adjacent known views. Limit the interpolation to the observed camera path. Account for skipped sequence numbers before applying a previous estimate.

CODE.camera[d,e,f,i] Distinguish a measured unchanged camera, a measured correction and an unavailable camera. The aligned branch needs calibrated direct evidence, at least twelve inliers and no conflicting correction. A zero adjustment alone is insufficient. A registration ticket belongs to its game draw, never a different packet merely because it arrived later.

CODE.recovery[a,b] With a missing view, use the common residual of several groups at successively tighter tolerances. Limit accumulation of rounding errors. With an established view, the observed motion of a crowd does not independently authorize a new camera. Track identity through current artwork and motion, never redraw a disappeared player from stored text.

## Read jitter separately from drift

MATH.grid[g,h] Four rates × four delays × five observation patterns × two amplitudes × two source-skipping choices give 320 synthetic cases with 18 labels. One third of the crowd moves. For fixed labels compute angular error relative to the true contact, then the RMS change of that error between observations. Report this separately from absolute position error. The case percentiles are unweighted across scripts.

MEASURE.step[g,h] Across the matched G36 control and G37 candidate grids the median angular step fell from 0.0374 to 0.0071 degrees. The 90th percentile fell from 0.2600 to 0.0361. The worst case fell from 1.0880 to 0.0852. This is a renderer-input fixture. It does not measure the Steam Frame panel or prove that PvP jitter disappeared.

LIMIT.outage[b,g,h] Three cases worsened by more than 0.01 degrees. All lost draw confirmations after startup, large motion and quarter-step text delay, at 60 or 90 Hz. With no trusted world reference, a steady label can still drift. Do not use lower jitter alone to accept a persistent offset.

CHECK.relative[b,g,h] Retain the same control and scripted errors when changing confidence. For a physical check observe a stationary name against its target during head turns, then a moving target, then a lost and recovered camera. Record relative error, cumulative drift, visibility interruptions and loss of actual glyphs separately. A headset submission counter cannot answer any of these by itself.
# HUD-24 | A pinned video stalls when GW2 gets focus
> mixed | G39 PW-01 pinned Chromium Chrome YouTube Windows Graphics Capture occlusion stalls desktop video paused placeholder black WGC complex region restoration | HUD-22 IO-14 IO-18 USER-18
@a W chromium.hide
@b W chromium.region
@c W win.region
@d G39 src/panes/WindowCapture.cpp 363-387,826-844,1131-1151
@e G39 src/panes/PaneRoom.cpp 139-149,323-356
@f G39 src/Addon.cpp 82-95,937-946,2503-2518,2980-2983
@g G39 src/panes/BrowserCover.h 7-66,68-135
@h G39 docs/PinnedPlayback.md 3-39,42-101
@i E VIDEO39
@j E PLAY39

## The symptom has two clocks

SPEC.cover[a,b] Chromium checks whether a native window is completely hidden. The Windows implementation checks the covering region and excludes complex regions. This is an observed implementation detail. No Windows API promises continued video decoding, browser priority or future support for this classification.

MEASURE.pixels[h,i] A separate local Chromium profile with a silent changing picture and the production reader gave 69 fresh presentation timestamps in 2,300 ms even when the picture changed zero times under a representative cover. A less representative covering popup previously left the picture moving. Retain this negative control. A changing timestamp or a playing flag alone cannot identify which pixels the headset received.

CODE.eligible[d,e,f] Treat an open supported Chromium stream in a visible pane differently from a switcher tile. Require a live window identity, overlap and usable capture state. A first frame may never come if the window was already covered. Do not require that first image as proof of demand. Carry this interest to Present for a bounded interval. Stop the lease when the pane parks, goes away or loses eligibility.

CODE.region[f,g] Use a private posted request on the game window's own thread. Refuse windows with an existing region, other processes and child windows. The rectangular game extent survives. An extra one-pixel cell immediately below it makes the requested region complex. Clear only a matching region that this path installed. Discard stale identities on destruction. Resize and display changes invalidate the stored dimensions.

SPEC.lifetime[c,g] A successful SetWindowRgn transfers the supplied region to Windows. Dispose of a failed candidate locally. Construct fresh comparison regions for removal. Do not reuse or delete a successfully transferred handle. Nested window-position messages require a reentrancy guard.

MEASURE.recovery[h,i] Applying the treatment while covered yielded 36 changes over 69 timestamps. Returning focus to the covering test game gave 55 changes over 70 timestamps. Removal restored the original shape. Playback continued in this last interval, which prevents a claim of immediate reversible stalling. The local clip was silent.

REPORT.play[j] The player confirmed continued YouTube picture movement after returning to GW2. The add-on reported the lease active and later released. Neither source establishes audio behavior. A minimized browser, hidden tab, protected video, deliberately paused session, other covering app and a parked pane can produce different results.

LIMIT.cost[d,e,h] Keeping more of the desktop repainting consumes resources. This test establishes availability of changing pictures, without a benchmark of GPU savings or battery cost. Keep the local picture fixture separate from personal browser sessions.

CHECK.next[h,i,j] On recurrence record the active lease, camera mode, pane visibility and whether an eligible stream is delivering changing pixels. Compare a visibly moving test clip under a game-sized cover and restoration before changing the reader. Never alter browser flags, focus ownership or media permissions to reproduce this result.

# HUD-25 | Hero controls painted after the UI notification
> mixed | G42 UI-43 Q-043 H missing tabs icons strip equipment Hero wardrobe build headset 3D names split final player HUD PreRender display window monitor inventory | HUD-01 HUD-02 HUD-16 HUD-26 HUD-27 HUD-28 SRC-09 BOOT-10 LIFE-01
@a E TAB42
@b E RAISE42
@c G41 src/HudExtract.cpp 423-482
@d G42 src/Addon.cpp 170-181,2682-2705
@e G42 src/HudExtract.cpp 442-529,570-602
@f G42 src/HudWindows.cpp 235-275,319-345
@g G42 src/HudQuads.h 70-111
@h G42 src/HudLabels.cpp 1061-1109
@i G42 src/HudDraw.cpp 303-348
@j G42 src/Session.cpp 1288-1302,1394-1412
@k E42 tools/ReadPanelMap.py 1-76
@l V42 tests/HudTests.cpp 3211-3322,4337-4348
@m V42 docs/PanelContinuity.md 3-34,50-78
@n E PKG42

## Identify the first picture with missing content

REPORT.user[a,c] The whole left rail disappeared only in the headset. The monitor retained it. In Depth Mode the rail returned with separate names and damage numbers disabled. That switch changed which source supplied the UI. It did not prove that a caption detector had erased seven icons.

MEASURE.source[a,k,m] The later temporary game session used True Depth Fixed. Retain its different mode. The local record contains 49 samples in 24,469 ms, using a 2560 by 1440 HUD and a 2880 by 1620 world. Each 16 by 16 block holds coarse byte counts. Every count saturates at 255. These data permit comparing boundaries without a saved screenshot or text.

MEASURE.delta[a,k] In ten samples a 48 by 416 diagnostic strip had 4,355 to 4,964 changed pixel votes between UI finish and the final game paint. The reconstruction differed from the early source by zero votes but from the final game by 3,818 to 4,282. The collector had seen 14 window transforms and the early strip contained at most one bright vote. In seven bright examples at the same location the later change and both mismatch counts were zero. The selected region and sample criteria preclude a general loss rate.

INFER.order[a,c,m] The extracted HUD was faithful to an incomplete image. Expanding a mask or redrawing a tab from a previous frame cannot recover its current hover, selection or scroll state. This establishes a drawing-order failure for the recorded case. It does not describe every GW2 panel or every label problem.

CODE.clock[d,e,g] Preserve the same world and pre-window images. Close a pending label run at the notification. Defer only when the host has a later game-only boundary, live window drawing has started, the context matches, the map is absent and the bridge still owns that world. Keep collecting only this window period. The ordinary path completes without waiting.

CODE.final[d,e,f] At the final game image before add-on UI, take swap-chain buffer zero temporarily. Check device, format, dimensions, generation, pending world, nondecreasing time and age at most 250 ms. Submit at most once. Teardown, missing output, expiry and inconsistency clear the pending period. The optional transform proof additionally needs one matching target owner. A failed transform list can leave intact, unraised art.

CODE.flat[d,e,h,i,j] In Depth Mode the HUD can now use the extracted source even with 3D names off. Stop caption separation before detaching a single flat glyph. Preserve desktop coverage, skills and later windows. Reject a stale source built under the opposite text policy. Repeating the user's earlier switch on G42 is a different experiment from the original G41 A/B.

MEASURE.eyes[b,l] Run HudTests --late-controls. The fixture paints the rail, fires the early signal, supplies seven icons, closes the game picture and then paints conflicting host content. Each of the two eye targets retained seven distinct bright runs in the shared immersive path and the two theater lettering policies. The same test rejects a missing output, expiry, explicitly abandoned state and a second close.

LIMIT.identity[a,b,n] Neither the transform record nor the software eye fixture proves that the selected character in the actual headset has all icons. Keep Q-025, the independent question about real volume in the Hero preview model, separate. This work adds local surface depth to controls. It does not replay the model.

CHECK.recurrence[d,e,l,n] Verify the loaded version and actual mode before comparing results. With 3D labels enabled, change H tabs, scroll a bag and close it. If a strip goes missing, compare complete and missed window counters, shader inputs and sparse coverage in that order. Recording another game session requires a new disparity between observations and a specific missing boundary.

# HUD-26 | Local depth for a control on a moving sheet
> mixed | G42 UI-43 Q-045 Hero active inventory slots bags equipment minimap symbols compass central red health globe ring laser raised desk Depth True VR True Depth flat names | HUD-25 HUD-03 HUD-16 HUD-17 HUD-20 CTL-05 HUD-29 HUD-30
@a G42 src/HudGlobe.h 7-41
@b G42 src/HudQuads.cpp 138-182,275-338
@c G42 src/HudCompass.h 6-79
@d G42 src/HudExtract.hlsl 388-399,482-511,555-568
@e G42 src/HudExtract.cpp 44-67,273-345
@f G42 src/HudWindows.cpp 128-145,164-228,239-275,321-341
@g G42 src/PanelControls.h 9-136
@h G42 src/HudDetail.h 8-95
@i G42 src/HudFrame.h 133-154,195-229
@j G42 src/HudDraw.cpp 46-73,294-302,361-384,445-469
@k G42 src/HudDraw.hlsl 386-456
@l G42 src/TheaterRay.h 16-45
@m G42 src/Session.cpp 1583-1611
@n G42 tests/HudControlTests.cpp 12-130
@o V42 tests/HudTests.cpp 1646-1788,3141-3211
@p E RAISE42
@q E TAB42
@r E PKG42

## Where the depth comes from

CODE.window[f,g] The window owner records at most 3,072 draws and 1,024 transforms. Preserve the actual viewport and clipping rectangle separately. A scissor is not a placement transform. Reject incomplete lists, absent late ink, failed clipping proof, modal ownership or a later cover. A selection needs a wide tooth against a rail edge and a centered glyph accompanied by another aligned row. Raise only the chosen glyph area.

CODE.squares[f,g] Repeated textures of side 64, 128 or 256 can contribute to a slot. Merge nearly concentric border, image and shine. Require comparable adjacent sizes and pitch on a shared axis. Accept grid corners or a layered slot with a neighbor. Keep the latest contributor's draw order and require visible core ink. Avoid shifting clipped icons just because the rest of a row is regular.

CODE.globe[a,b,e] Use the same asynchronous transfer as the label quads, with up to 48 separate 512-byte slots for transforms of 128-square art on stride 80 before late windows. Require repeated concentric squares, an outer size 1.11 to 1.20 times the inner, near the bottom center. This does not need a red pixel, a full health value or knowledge of the profession.

CODE.compass[c,d,e] Confirm the rectangle from the opaque compass tile count. On that map alone, reserve the low spare flags in the upper occupancy sentinel for saturation, dark edge and white. Connect eight-neighbor seeds. Reject torn input, a seed fraction above one third, thin runs, elongated structures, broad regions and missing dark sides. Limit to 128 components. A symbol can be missed or misclassified. A map overlapping the bounding rectangle of a later window stays flat even if the overlap is small.

## Visual surface and contact

MATH.field[h,i,j,k] Let h be fractional approach along the original seated ray. Maximum h before size limits is 0.018 for the disk, 0.0085 for a marker, 0.0165 for a tab and 0.012 for a slot. In metric terms 0.012 at 1.5 m gives 18 mm. Apply one smooth shoulder back to zero. Primary and later pages have distinct channels. A higher parent menu wins. Never stack depth offsets blindly.

CODE.transfer[h,j] Allocate a two-byte R8G8 field at one sample per four source pixels along each axis, capped at 1024 by 640. At 2560 by 1440 this is 460,800 bytes per active layout, excluding pitch. Reuse the resource for equal dimensions and the partition for a retained frame. On a changed layout upload the field once before drawing either eye. No extra full-color page is required. The cost includes raster queries, staging, decoding, CPU field construction, upload and shader samples.

MATH.inverse[h,i,j,k,l,m] A local height is represented in homogeneous eye projection as h divided by one minus h. The derivatives of UV over W, one over W and existing displacement over W invert the parent triangle for a given height. A second evaluation refines the shoulder. Fail back to the original UV on a singular determinant. The ring samples the same bilinear field at the native client coordinate. The game continues to receive its original target.

MEASURE.geometry[n,o,p,q] The 49 reduced live samples contained sufficient geometry for a globe in every frame. Two archived inventory sequences supplied 79 complete visible cells in each of 124 and 118 frames. The survey feeds known geometry with the ink test provided. It cannot validate real final pixels or infer which slots are occupied. A separate transfer fixture reports one disk, one marker, one chosen tab and twelve slots under both text policies.

MEASURE.disparity[o,p] Compare a known colored mark at its calculated location in each eye under two curve settings and two eye baselines. Among the 16 comparisons the largest absolute difference of the printed three-decimal measurements was 0.099 px. Control positions are synthetic. Test the ring under motion and exercise dense inventories independently of this centered marker test.

LIMIT.user[c,e,g,j,p,r] A window bounding rectangle can span unrelated points. A late overlay can suppress multiple unobstructed accents. Thin details or a heavily clipped row can stay at parent depth. The contact calculation assumes the detail texture upload succeeds. The stage record cannot establish runtime speed, selected-state legibility or comfort for a physical headset.

CHECK.next[c,e,g,p,r] Distinguish missing ordinary artwork from absent control depth. For a flat symbol check the rectangle, palette, connected size and actual overlying window ink first. For missing item depth compare viewport, clipped core and final order. For any offset click compare raw game UV with contact and both eye images. Keep opaque map reconstruction and the original cursor address ahead of optional relief.

# HUD-27 | All HUD layers disappear while the world keeps moving
> history | UI-44 G42 Q-046 all missing gone hidden lost interface no skills labels health map blank True Depth Fixed rollback | HUD-01 HUD-02 HUD-25 HUD-28 LIFE-01 FAST-09
@a E LOSS42
@b E PKG42
@c E TAB42
@d E RED43
@e G42 src/HudExtract.cpp 444-535,542-562,662-672
@f G42 src/HudWindows.cpp 233-271
@g G41 src/HudExtract.cpp 423-490
@h G43 tools/HudDelivery.py 1-105
@i G43 tools/TestHudDelivery.py 1-61
@j G43 docs/PanelContinuity.md 135-186
@k G42 src/Addon.cpp 1595-1613,2683-2705,2997-3004
@l G43 src/Addon.cpp 127-145,1604-1633

## Supersession and signatures

RECORD.rollout[a,b,j] PKG42 described a stage. The five installed files subsequently matched the staged build and the player entered two sessions. LOSS42 supersedes any recommendation to use G42. The verified G41 installer and its matching player files provided recovery. Keep the earlier TAB42 observation of missing artwork separate from the new full loss.

REPORT.loss[a,c] The user reported the disappearance of the whole interface on G42. In the earlier G41 symptom only the Hero strip was absent with separated names. The earlier toggle can bypass one drawing route in Depth. It is an inadequate remedy for failed submission of the whole interface.

MEASURE.sessions[a,e,k] True Depth Fixed, last matched reports in the two G42 sessions. UI 2874 and 526. Submitted 7 and 21. Ready 6 and 13. Rejected 0 and 0. Late completed 0 and 0. Late missed 2867 and 505. Across the first six samples of session one, 2371 intervals had arrived with zero dispatches. The counters describe the producer at discrete checkpoints, not all pictures until exit.

MEASURE.recovery[a,g,h] On G41 the first comparable ten-second period reached 402 of 402 submitted. At the later reference point there were 8142 of 8142 submitted, 7355 ready, zero rejected and 18 advancing intervals. A newer asynchronous packet can replace an unread older one. Ready need not equal submitted.

CODE.path[e,f,k] G42 admitted even a single ordinary tracked drawing operation on the full-size window target. Arriving at UI_FINISHED could then return before acquiring a usable HUD slot. At the pre-render callback a size, format, device, world, time or submit failure incremented one common miss count and ended the interval. The only candidate could disappear without ever reaching the interface decoder.

INFER.local[a,d,e] The combination of zero late completions and a small number of ordinary submissions is consistent with the observed sparse ready stream. There were no reported decoder rejections. The counters narrow the failure to the deferred handoff, but cannot determine which predicate failed. A successful same-allocation test did not exercise separate image representations.

## How to distinguish faults

MEASURE.counterexamples[d,e,j] The earlier extraction code survived a distinct same-format target. RGBA to BGRA and four invalid presentations independently yielded zero submitted in 36 attempts each. An incidental draw also armed completion. These are sufficient software reproducers, not observed device formats.

CHECK.reader[h,i,k,l] Run python -B tools/HudDelivery.py with the add-on directory. It reads the last launch across rotations. Inspect activeWindows, stalled and lateLoss. Increments in a handful of direct frames can hide a dead optional route. Never sum legacy reports with the independent current reports. Ignore reset intervals. No samples or a single startup sample cannot establish continuity.

CHECK.route[a,h,l] Start from a stable in-world interval with the intended HUD enabled. If there are no UI callbacks, check phase, capture ownership and toggles. Increasing UI with no submissions calls for checking the producer. Submitted with no ready calls for examining readback and rejection. Ready with missing art calls for aligning the source, atlas, selected mode and both eyes. Record the actual display result separately.

LIMIT.scope[a,c,h] G42 lacked a separate code for each rejection guard. Logs cannot infer whether an individual user turned the HUD off. Advancing counts cannot certify that the player sees a tab, that a click reached GW2 or that a delayed draw felt smooth.

# HUD-28 | Optional window completion over a saved current HUD
> mixed | UI-44 G43 Q-043 Q-045 Q-046 Direct compared original late game windows checked fallback t11 BGRA RGBA Hero H buttons inventory minimap slot | HUD-02 HUD-16 HUD-25 HUD-26 HUD-27 SRC-09 BOOT-10
@a G43 src/HudExtract.cpp 444-515,559-626
@b G43 src/HudExtract.cpp 26-45,68-108,517-557,628-717
@c G43 src/HudExtract.h 13-42,69-137
@d G43 src/HudWindows.cpp 233-285
@e G43 src/HudQuads.h 70-117
@f G43 src/Addon.cpp 123-145,2698-2740,3015-3027
@g G43 src/HudExtract.hlsl 1-68,250-303,386-426,464-486
@h G43 tools/BakeHud.cpp 15-58
@i G43 src/ComputeBindings.h 6-51
@j G43 tests/HudTests.cpp 3140-3225,3226-3336,3337-3408,4420-4444
@k E TAB42
@l E RED43
@m E HAND43
@n E PKG43
@o G43 docs/PanelContinuity.md 135-232
@p G43 src/HudFrame.h 105-118,329-333
@q G43 CMakeLists.txt 1143-1177

## Producer order

CODE.early[a,b,c,d,e] At the end of ordinary UI the producer validates the scene and depth, collects completed packets, reserves a free slot and copies the current source. Camera, lens, text mode, region boundaries, letter pages and sequence belong to this interval. A fullscreen draw alone cannot request a later finish. Direct frames execute immediately. A known control transform on the matching surface can request a second sample if the optional program exists.

CODE.owner[d,e,j] Before UI_FINISHED, two competing full-size targets invalidate uncertain transform ownership. After that point the identified surface is pinned as an equality token. A resolve on another target cannot erase the list or append controls to it. The owner never authorizes reading through a retained game pointer. Real transforms still require local ink, ordering and coverage before an item moves forward.

CODE.last[b,c,f,p] Pre-render supplies an optional game presentation before host windows. A host omitting this boundary can submit the saved HUD in post-render, with no access to the later host image. A changed generation, lost world, changed world or depth resource and expired source invalidate the reservation. An undecoded HUD must be current within 180 ms. Do not hold an old menu across a loading screen.

CODE.channels[a,b,g] A presentation can be a different allocation or channel order. Copy each to its own typed storage, interpreting supported RGBA8 and BGRA8 variants via separate shader views. Check original name artwork against the original target. Do not byte-copy incompatible formats, change the name-pass test to match the monitor, sample add-on menus or bind a borrowed back buffer to the stereo consumer.

## Color and delivery evidence

CODE.guard[b,g,h,i] Each participating group evaluates the same 8 by 8 grid of client-space centers on both inputs. Disagreement above 3/255 on more than 16 probes, or no candidate probe brighter than 3/255, chooses the original. Every group takes the same whole-image decision. The earlier sample occupies t11 only on this route. Restore the game's compute state. Ordinary frames use the initial program. Neither route adds another CPU image readback or a second HUD dispatch.

MEASURE.corpus[k,l,o] A nonzero difference in a 16-pixel evidence block is an upper bound for its sampled point. The 49 saved frames had at most 11 potentially differing probes. All ten affected frames had at most six. Before adding content validation, both the unrelated and the cleared presentation passed resource checks for all 36 attempts each and had zero ready. Before pinning, a second fullscreen target removed all twelve item depths and the active tab in both text modes.

MATH.storage[a,b,g] For width W and height H the additional reusable color copy needs 4WH bytes before alignment or driver costs. At 2560 by 1440 this is 14.0625 MiB. The optional grid reads up to 128 color samples per 64 by 64 group. Do not infer time from these counts. The extra surface may stay allocated after a panel closes until reset.

MEASURE.coverage[j,m,q] The sustained software test observes both eyes, the seven test rows, red-channel identity, fallback to this interval despite an overwrite, and restore of the game's t11. The separate resolve fixture also validates counts and contact for a selected tab, twelve items, globe and map marker with each label policy. HAND43 contains per-route attempts. Three intentional stale sources are excluded per case.

RECORD.scope[m,n] G43 is a clean standalone player candidate. Its regular shader bytes and reversible setup are independently verified. PKG43 describes staging only. Keep the working G41 route available until a player check. The known-bad G42 is excluded from rollback.

CHECK.counters[b,f,m] Direct bypasses late sampling. Compared counts GPU evaluations, not accepted substitutions. Original counts metadata or acquisition failures recovered before the shader. Missed includes expired or discarded intervals. Neither compared nor original alone counts the GPU choice. Check increments, settings, UI flow and the actual visible control before interpreting a counter.

OPEN.margin[g,k,m,n] A localized unrelated overlay may evade a sparse grid. A genuine transition covering much of the panel can conservatively return the earlier image. An icon missing from both cannot be reconstructed. Exercise real H tab changes, inventory, map, settings, labels and cursor contact on the next eligible launch before promotion.

# HUD-29 | World map pins vanish into a scaled painting
> mixed | UI-45 Q-047 M waypoint pins flat map marker 9/8 supersample render sampling BGRA compass area partial transfer | HUD-01 HUD-14 HUD-26 HUD-28 HUD-30 NAT-04 SRC-09
@a G44 src/PanelCapture.h 36-90,94-167,231-267,281-315
@b G44 src/MapTransfer.h 7-74,75-125
@c G44 src/PanelSurface.h 9-61
@d G44 tests/StageTests.cpp 416-488,496-649,1090-1107
@e G44 tests/MapStudy.h 1-52,57-125
@f G44 tools/ReadMapStudy.py 1-76
@g G44 docs/MapControlDepth.md 1-89
@h E MAP44
@i E STEREO44
@j G44 src/Session.cpp 613-644,906-930

## Which image disappeared

REPORT.origin[g,h] The owner reported a working HUD and a flat world map after recovery from G42. Pressing M changes the panel path. The minimap stays in the gameplay HUD. Its marker detector cannot repair a missing full map atlas.

MEASURE.paint[e,g,h] The prior route posted 1116 map images with no complete stack and drew 1064 single-plane pictures in each simulated eye. Native tiles and labels shared a 2880 x 1620 surface. A six-index transfer read it into the 2560 x 1440 client. The simulator used 1821 by 1821 per eye. Waiting for tiles at client dimensions lost the painting.

CODE.proof[a,b] Keep a tile candidate from stride 72 and six indices. Before the first stride 32 ink on that resource, save the unmarked surface. Require that same resource at input zero of a full-client draw. The normal equal-size route keeps its original copy. Clear evidence each Present. A reused allocation is never proof of content.

CODE.transfer[a,b] Copy the live destination into the private first row to retain the blend background. Replay one native indexed composite with the pre-ink texture, original shader and sampler. Restore bindings before GW2 draws normally. Sample that result for the next row before the menu. Reject multiple outputs, writes through UAVs, predication, stream output, active depth or stencil and unsupported view or viewport. Use current flat color on uncertainty.

MATH.bounds[a,b] Either dimension may scale from half to double, with aspect rounding up to eight pixels. The two rows and scratch together may use at most 48 Mi texels. At these dimensions the logical storage is 45.92 MiB. Actual allocations can be larger. Exit from the map or a device or size change resets the scratch.

## Read three clocks

MEASURE.delivery[e,f,h,j] For the scaled candidate, 680 of 844 source posts completed. The receiver stored 460 of 460 offered stacks. Each eye drew 462 layered and 153 single-plane images. During 3500 consecutive milliseconds with complete source posts each eye drew 280 layered images and none flat. Incomplete bins coincide with opening and closing. Source, receiver and display counts cannot be subtracted to obtain dropped frames.

MEASURE.optics[c,d,i] Separate fixture eyes saw 0.464 and 0.947 pixels of added disparity at 1821 and 3036 eye pixels for the pin. Menu values were 1.627 and 2.824. Tile residual was at most 0.001. This verifies projection. Live icon recognition needs a separate check.

CHECK.stop[a,f,h] If a settled map has a complete stack, inspect actual ink and binocular contact. If posts advance without rows, test resource identity, size, views and state first. Never promote a run without a map opening, replace absent rows with earlier images or increase gain to compensate for absent input.

# HUD-30 | How far should a small active control rise
> mixed | G44 UI-45 Q-043 Q-045 Q-046 minimap icons depth markers red health globe active tab equipment inventory slots item compass ray hit tip zero IPD relief | HUD-16 HUD-17 HUD-25 HUD-26 HUD-28 HUD-29 IO-14
@a G44 src/HudDetail.h 10-101
@b G44 src/HudCompass.h 12-87
@c G44 src/HudExtract.cpp 307-360
@d G44 src/HudFrame.h 180-228
@e G44 src/HudDraw.cpp 357-391
@f G44 src/HudDraw.hlsl 385-450
@g G44 tests/HudTests.cpp 1647-1794,1797-1898
@h G44 docs/MapControlDepth.md 62-129
@i E MAP44
@j E STEREO44
@k E PKG44
@l G44 tests/MapStudy.h 12-25,98-127

## Detect and bound

REPORT.request[h,i] The owner wanted an understated lift on individual controls. They reported recovery of the missing HUD in G43. The remaining full map issue has a different cause from weak local depth. See HUD-29 before changing both paths.

CODE.units[a,d] G44 stores 8-bit amplitudes in two channels for desk and window. One unit is 1/8000 of the local range. Globe, compass, active tab and slot maxima are 224, 160, 200 and 176 units. These correspond to 2.8, 2.0, 2.5 and 2.2 percent. A small radius reduces the peak before sampling. The grid stays within 1024 by 640 entries.

CODE.cover[b,c] If a lower window overlaps a corner of the minimap, check each identified symbol against the expanded window bounds. Omit the whole symbol under the contact guard. Do not flatten all exposed markers because one edge overlaps. A bounding box can still reject valid controls in a gap between unrelated panels.

CODE.priority[a,d,e,f] The ray uses the nearer of the parent and active detail. Window and popup protection clears covered local ranges. Both stereo shader and contact attenuate narrow placements. The native window coordinates still decide actions. Decorative lift has no authority to remap a slot or pick a different item.

## Compare pixels with a neutral control

MEASURE.failure[e,g,j] The initial Radeon HUD test changed an original sample at zero interocular distance. The software run passed. Skip the optional texture displacement when the projected seat origin has zero x, y and w. This case has no parallax. Keep byte identity at neutral translation and the previous nonzero-eye tolerances.

MEASURE.stereo[g,j] At 1821 per eye, globe, symbol, tab and slot gained 0.451, 0.192, 0.392 and 0.391 px of disparity over flat in the Radeon world fixture. In theater the values were 0.606, 0.250, 0.444 and 0.434 px. The worst absolute centroid to contact difference across both placements at 1821 and 3036 was 0.115 px.

MEASURE.routes[i,l] One stationary 60 percent game probe counted 2477 submissions with tab detail and 2644 with slot detail in each eye. The final map probe counted 13485 submissions with globe and minimap in each eye. The counters observe a nonempty field on submitted frames. Repeated frames count again. They cannot identify an individual icon under a tooltip.

RECORD.release[k] The G44 installer passed an isolated upgrade, downgrade, reinstall and uninstall. Five installed files were verified and preferences preserved. G43 is the working recovery choice for this update. G42 remains withdrawn.

OPEN.contact[d,h,j] Check physical hover while leaning, partial rows, tabs and occlusion with real controls and the user's preferred interface size. A missing candidate, an occluded region and a correct but weak binocular shift require different tests. Preserve the working action over an uncertain accent.
