# DEP-01 | When Depth is live, staged or showing a flat picture
> player | depth mode selection stereo projection fallback geometry | DEP-02 DEP-04 DEP-07 LIFE-01 BUS-11 XR-06
@a P src/Addon.cpp 629-634,1892-1914,2204-2229,2458-2473
@b P tests/LabControl.h 169-173,212-247
@c P src/Settings.h 125-133
@d P src/Bridge.cpp 33-34,156-184,299-307,320-349
@e P src/Bridge.cpp 424-458,463-489,539-564
@f P src/Session.cpp 1818-1833,1848-1860,1869-1898,1903-1917
@g P src/Session.cpp 1035-1058,1938-1974,2210-2228
@h P src/Project.cpp 12-17,212-219
@i P tests/ProjectionTests.cpp 125-165
@j P CMakeLists.txt 173-185,1041-1045

## Selecting a different source of stereo

CODE.choose[a,b] Choosing Depth records the mode. When launching or already busy it enables immersive, clears the present budget and close-on-ready latch, calls selectDepth and deselects geometry in Session. A healthy walking capture outside map pause and retry can be parked with scheduling disabled. Other active captures may end. Returning to geometry can unpark or queue a rebuild.

CODE.world[a,c,d] Depth capture is wanted when immersive or when stereo has positive strength. During capture, WORLD_FINISHED must be outside the map with camera, linear depth, context and a positive finite far plane. Bridge copies the bound world target and R32_FLOAT-compatible depth and derives a lens from vertical FOV and aspect. Publication consumes the pending far plane once.

CODE.packet[d,e] The ordinary full stereo packet needs the same device as the saved world. Plane zero carries final game color, one carries world color and two carries depth. Changed extracted HUD can travel separately. A ready unread packet normally blocks another publication. The native-pair camera-only alternative can instead send a small depth tile. That tile cannot stand in for the full Depth input.

CODE.age[d,e,f] Reader receives keepFlat from geometrySelected. A live packet is stale at 1000 ms or a generation mismatch. Leaving a captured world or a publication gap at least 1000 ms advances generation. The static-source exception bypasses time expiry only. A camera-only packet is discarded when geometry is deselected.

## A stereo status bit does not identify a stereo world

CODE.project[f,h] Live immersive Depth outside demo needs a valid anchor, valid lens, positive zFar and all three images. Lens construction admits vertical radians strictly between 0.01 and 3.13 and aspect above 0.05 through 16. Project::draw throws for missing color, world, depth, height or valid lens. Earlier dispatch checks normally prevent that call.

CODE.sheet[f,g] Missing projection input selects theaterScreen for immersive Depth. Stage can retain a pane and request a two-eye projected sheet once entered. renderStage needs two valid eye poses and can fit the theater to the pane. If neither projected nor staged, a separate quad fallback requires no selected geometry, no tracking loss, a valid anchor and frame color.

CODE.status[f,g] Session sets stereo for projected, staged or two composition layers. Stage can therefore be stereo while projected and worldReady are false. Its map, portrait and loading messages use the pane layer kind. A generic immersive waiting message does not identify the missing plane.

CHECK.drop[f,g,i,j] The separate ProjectionTests target builds Session with FakeXR and a resize test definition outside the player target. Its fixture specifies a transition from a stereo source to missing depth with color, then back. Compare projected, stage, worldReady and eye images across that boundary. Expected staged eyes differ even when both view one flat picture. Distinct eye hashes alone cannot certify reconstructed scene disparity.

# DEP-02 | A fixed room surface fitted to both eyes
> player | Depth theater optics aperture lens anchor roll fit scale desk | DEP-01 DEP-03 HUD-06 CTL-08 XR-05 OXR-09 USER-08
@a P src/Session.cpp 87-128,1187-1197,1277-1282,1345-1355
@b P src/Theater.h 10-47,50-85
@c P src/Settings.h 75-81
@d P src/HudPlacement.h 41-76,87-102
@e P src/HudProjection.h 7-36
@f P src/Project.cpp 21-36,220-245
@g P src/VrMenu.cpp 586-615
@h P tests/TheaterRayTests.cpp 126-147

## Establish room coordinates before fitting

CODE.anchor[a] Anchor::place stores local head position and yaw when orientation and position are valid. Anchor::relative removes the saved yaw from each view orientation and rotates relative translation, dividing by worldScale. It stores tangents of the four eye FOV angles. The additional 1.8 m vertical offset belongs to demo. renderViews requires two views with valid orientation and position.

CODE.physical[a,b] Outside inspection and demo, Theater::fit receives both relative eyes, scale and frame width divided by height. It multiplies positions by scale again, preserving physical translation in recentered metres. Center is their midpoint. The fitting coordinate system uses a normalized orientation sum after choosing quaternion signs with a dot product. A nonfinite or near-zero sum fails.

CODE.fit[b] Fit removes the average head orientation from each eye orientation and rotates signed half-baseline into that frame. It tests four boundary plane normals per eye against a hypothetical upright screen 2 m ahead. This uses inter-eye offsets and relative eye rotations. Actual theater eyes still retain the full relative pose for looking at the resulting surface.

MATH.constraint[b] For rotated normal n and offset p, clearance is minus n dot (p.x, p.y, 2 + p.z). Span is twice the sum of absolute n.x times aspect and absolute n.y. Span must exceed 0.0001 and clearance 0.001. Starting at 1.6, the minimum clearance divided by span across both eyes becomes the half-height tangent before a 0.93 margin.

## Settings modify the fit

MATH.example[b,c,d] With symmetric unit tangents, aligned views, 64 mm baseline and aspect 16 by 9, the horizontal constraint contributes (2 minus 0.032) divided by (2 times 16/9), about 0.5535. The tighter horizontal side wins over vertical one. At default size the flat half-height tangent becomes about 0.515. The full screen height at 2 m is about 2.06 m.

CODE.layout[b,c,d,g] Size multiplies the fitted tangent at 70 through 130 percent. The theater uses center tilt limited to plus or minus 60 degrees with zero default and no bottom pin. Curvature, bulge, lift and forward share the HUD shape routine. The margin describes the initial flat fit. Deliberate enlargement, bending or changing position can put edges out of view.

LIMIT.coverage[a,e,f] rotationCoverage tests a 32 by 32 grid in each eye against the rectangular tangent bounds and averages both eyes. It has no eye translation, lift, mesh bow, depth, occlusion or actual pixel readback. A coverage change on turning is compatible with a stationary screen. Agreement with a lit-pixel fraction is approximate.

CHECK.invariant[a,b,h] Use the asymmetric and negated-quaternion cases suggested in TheaterRayTests. Negating one quaternion representation must preserve the fit. Translate both eyes equally. The aperture should remain constant while projected screen position changes. Change worldScale while recomputing relative eyes from the same physical views and compare stored room positions before looking at disparity.

# DEP-03 | Convergence and the meaning of Stereo depth
> player | disparity world scale physical IPD baseline convergence mesh | DEP-02 DEP-04 DEP-05 DEP-06 CTL-08 USER-15 NAT-06
@a P src/Theater.h 12-35,50-58,77-84
@b P src/WorldStereo.h 10-44
@c P src/HudProjection.h 13-35
@d P src/HudDraw.hlsl 59-82,83-118,155-165
@e P src/Project.cpp 96-120,126-145,220-251
@f P src/Session.cpp 1277-1288,1345-1355,1410-1419
@g P src/VrMenu.cpp 530-545
@h P tests/TheaterRayTests.cpp 126-166

## Keep three distances separate

CODE.gain[a,b,f,g] Stereo depth selects a separate percent for Depth and for the two True VR modes. Values from 100 through 120 map to gain from 1 through 1.2. Invalid percentages revert to 100. The theater's sceneScale equals worldScale divided by that gain. The aperture, eye origins and eye midpoint remain in recentered physical metres.

CODE.vectors[c,d,e] In theater placement, the desk matrix uses scale one. theaterEye.xyz stores eye position with Z sign reversed and adjustments for lift and forward. baseline.xyz is that eye minus the shared midpoint with the same Z convention. Its fourth field carries mesh row count. theaterEye.w holds inverse sceneScale. The scalar screen distance is surface.metres plus surface.forward.

MATH.step[d] Let U and V be derivatives of the tilted physical surface with respect to normalized image coordinates and R the ray from eye to surface. For baseline B, stereoStep returns components B dot (V cross R) and B dot (R cross U), both divided by U dot (V cross R). Absolute determinant below 0.00001 returns zero displacement.

CODE.curve[d] The shader differentiates the curved shell using longitude and vertical hyperbolic terms. Bulge couples the vertical derivative into the horizontal one through the slope of the arch. Vertices carry UV and local stereoStep together. Interpolating across the mesh allows disparity to vary across a curved or steeply tilted image.

## Read the sign from the source lookup

MATH.mapping[c,d,e] Write S for screen UV, B for its projected stereoStep, D for scalar screen distance and Z for positive sampled depth in game metres. The theater assigns base equal to S minus B and delta equal to B times D divided by sceneScale. For a stable valid depth, source UV equals S plus B times (D divided by (sceneScale times Z) minus one).

MATH.zero[a,c,e] With a 2 m screen and unit world scale, unboosted Z equal to 2 m produces zero shift. At 120 percent the same depth gives a factor of 0.2 and convergence moves to 2.4 game metres. At world scale two with the same boost, convergence is 1.2 game metres. The far limit tends to minus B in each case.

INFER.lean[a,c,d,e] A common translation cancels from the baseline. The gaze ray and physical projection still change, so leaning can move the image within the eye. The equation supplies binocular disparity from the difference between eyes. It has no independent camera revealing the far side of an object as the viewer moves sideways.

CHECK.separate[d,e,h] Hold room geometry fixed and compare markers at 0.93 m and 12 m plus an interface marker. The centered TheaterRayTests case expects increasing separation of the near and far disparities by roughly 1.18 at 118 percent, within 0.045, and under 0.1 pixel movement in interface disparity. A common movement of all three points suggests a physical geometry change.

# DEP-04 | Solving a depth warp at foreground silhouettes
> player | Project shader depth inverse iteration disocclusion edge fade | DEP-01 DEP-03 DEP-05 DEP-08 SRC-05 NAT-05
@a P src/Project.cpp 38-65,74-80,96-121,123-161
@b P src/Project.cpp 175-193,212-251,252-271
@c P src/HudDraw.hlsl 155-165
@d P src/Bridge.cpp 156-184,435-448,539-562
@e P src/Session.cpp 1408-1428

## One source gives several possible correspondences

CODE.textures[a,b,d] Project binds the captured world at texture zero, normalized linear depth at one and final desktop at two. Color uses linear sampling and depth uses point sampling, both clamped at image boundaries. A positive view depth in metres is recovered by multiplying the depth sample by zFar. Inserting a conventional hardware depth buffer here would break the solver's scale.

CODE.inputs[a,b,c] The theater vertex program sends interpolated surface UV and a displacement vector into the pixel program. A cursor-only pass returns marker ink before reconstruction. In the world pass a theater pixel begins at unit weight. The alternate nonscreen projection uses directional bounds and a 0.036 normalized edge fade instead.

MATH.seed[a] For base and delta as defined by the theater projection, the first estimate takes the minimum normalized depth at base and at offsets of one quarter, one half and all of delta. Initial UV equals base plus delta divided by the larger of 0.08 and that minimum times zFar. This biases the search toward nearer surfaces when several depths share the displaced ray.

MATH.iterate[a] Three fixed iterations sample Z at current UV and compute next UV as base plus delta divided by max(Z, 0.08). Only the last measures the Euclidean UV residual and fetches the candidate depth. If candidate depth is less than 90 percent of current Z and the residual exceeds 0.0005, the code keeps the current UV.

## What fills a hole

CODE.weight[a] The residual is measured before any last-step rejection. Weight multiplies one minus smoothstep between 0.006 and 0.030. Z below 0.08 or Z plus eye origin Z at most 0.01 forces zero weight. Coordinates outside the texture can still sample clamped edge values. The theater omits the additional final UV boundary fade of the nonscreen branch.

MATH.fallback[a,e] Color converts to linear RGB. In theater the unshifted world color at screen UV backs the reconstructed sample. Weight zero returns that backing before optional desktop and pointer blending. At residual 0.018 the smoothstep sits halfway, so a valid sample contributes half. This can produce a soft double edge even when depth values themselves are precise.

LIMIT.missing[a,b,d] The solver has one source color and depth per source coordinate. It can choose a different existing texel or blend with the original, but a strip hidden behind a foreground object can lack any corresponding source color. Increasing disparity can expose larger gaps. More iterations alone cannot supply unseen pixels.

CHECK.step[a,b,e] In a synthetic depth texture put a narrow foreground stripe before a contrasting distant plane and disable HUD and cursor. Compare a uniform-depth control to a ray alternating across the edge. Trace four seed reads, three updates and the candidate read. Verify residual attenuation even when the last candidate is rejected. Repeat at half disparity to distinguish disocclusion from an incorrect constant color transform.

# DEP-05 | Game HUD, floating text and fallback desktop blending
> player | depth overlay theater menu atlas labels alpha desktop split | DEP-03 DEP-04 DEP-06 HUD-01 HUD-04 HUD-05 HUD-07
@a P src/Session.cpp 1175-1178,1277-1289,1410-1431
@b P src/HudDraw.cpp 272-318,321-350,383-417
@c P src/HudDraw.hlsl 111-118,166-195,305-315,320-337
@d P src/Project.cpp 145-160,234-250
@e P src/VrMenu.cpp 556-562,586-617
@f P src/Addon.cpp 160-169,177-201,1897-1902

## The two switches produce four useful cases

CODE.selector[a,b,e,f] Depth uses hud and depthLayout.worldLabels independently. The latter requests extraction. Session attempts a split only for a seated theater with geometry deselected and labels enabled. HudDraw::prepare requires ordinary non-camera-only source, valid theater aperture, full image set, valid lens and matching HUD resources. A nonnull returned image sets split.

CODE.unsplit[a,d,f] With HUD on and labels off, the first projection requests the desktop difference. The same path handles unavailable separation with HUD on. At the original screen UV, the shader takes the maximum absolute RGB channel difference between final and world images. A smoothstep from 0.015 to 0.075 blends the linearized final color into the reconstructed scene.

LIMIT.difference[d] This fallback has no semantic UI mask. Changed pixels from another source can look like HUD. A low-contrast control can contribute little. The final image already includes its backing, so this blend can bring some unshifted world along with translucent text. A faint stationary patch around an icon is consistent with this route.

CODE.separated[a,b] With both options on and extraction usable, the first projection omits desktop blending. HudDraw then draws eligible names and panels in that order. If neither can draw or the overlay becomes invalid, Session repeats projection with desktop blending. Partial success counts as success. Missing names with otherwise valid panels need not cause a second projection.

CODE.hidden[a,b,f] With HUD off, seated rendering requests a separate path even if no extraction was attempted. With labels on a usable split can still draw names. Turning both off leaves the world. Neither hidden-HUD case retries with desktop colors on failure. When the desktop fallback is absent, a menu feed can be composited separately at theater placement and unit scale.

## A word uses one contact

CODE.anchor[b,c] In theater HudDraw creates a symmetric reference eye from the source lens. The relative camera transform must exist and translation stay below 80 m. The shader projects the corrected contact or rectangle center, requiring forward depth above 0.08 and normalized coordinates strictly inside minus 0.5 through 1.5 before accepting the projection.

MATH.inverse[c] theaterContact applies the disparity correction at the original UV, then reevaluates the step at the shifted UV while still adding to the original. Each glyph corner follows the shared anchor plus its own relative offset. Name scaling excludes negative combat layers. Fragments outside the final unit screen are discarded. The theater sets a negative test sentinel and relies on seen ink.

CHECK.routes[a,b,c,d] Hold the same scene and toggle HUD and names independently. In a fixture with a current overlay, remove only the camera transform supporting captions. With panels intact expect one world projection and panels. Remove all panels too while keeping HUD on and split prepared. A failed overlay draw should now trigger a second projection. Compare menu visibility separately.

# DEP-06 | How the theater ray chooses a target depth
> player | depth gold pointer cursor artwork panel world ring targeting | DEP-03 DEP-05 CTL-10 CTL-13 HUD-03 HUD-13
@a P src/Session.cpp 1290-1299,1327-1335,1413-1429,1432-1447
@b P src/TheaterRay.h 8-43
@c P src/Project.cpp 81-157,204-210,273-307,310-331
@d P src/HudDraw.hlsl 111-118,119-154
@e P src/HudFrame.h 147-188
@f P src/GoldRay.hlsli 87-132
@g P tools/BakeHud.cpp 40-53
@h P tests/TheaterRayTests.cpp 94-115,169-207
@i P CMakeLists.txt 1072-1076

## Pick the plane at the original game pixel

CODE.enter[a,b,c,g] The theater gold path needs a valid seated aperture, both cursor switches and initialized ray resources. Initialization attempts the shaders on feature level 11 or above. BakeHud compiles the shared pointer programs with GW2VR_THEATER_RAY. Frame cursor UV can be overridden by the menu pointer. Normalized coordinates must lie in zero inclusive through one exclusive.

CODE.route[b,e] The initial layer is Panel for menu or nonordinary source. For ordinary play a hidden HUD or displayOnly overlay returns World. An unsplit or missing overlay chooses Desktop. With a split, a modal layout or positive HudFrame::over control chooses Panel. A dimensioned layout missing the expected coverage grid falls back to Artwork.

CODE.ink[a,c,d] A failed overlay with desktop fallback can force Desktop for an ordinary nonmenu ray. Desktop tests maximum channel difference of at least 0.045 between final and world, the midpoint of the fallback blend range. Artwork checks alpha above 0.1 in the scaled atlas row and, when eligible, in extra lower-window rows at the same source coordinate.

CODE.depth[d] Depth is point sampled at that coordinate. Validity requires raw greater than zero and at most 1.01, finite converted Z above 0.08 m. Invalid or near-far-plane raw at least 0.998 marks a nonpanel target uncertain. A valid far sample can still receive disparity. Invalid depth retains the screen hit. A panel stays on the sheet.

## Keep origin and contact independent

MATH.contact[b,d,f] The virtual hand apex comes from panel.emitter rotated by the mean head orientation and translated by the eye midpoint. Each eye transforms that shared apex locally. A valid world contact uses theaterContact and multiplies the complete clip vector by Z divided by max(effective convergence depth, 0.001). This preserves the projected pixel while supplying metric range to the beam.

CODE.draw[c,f] drawRay rejects missing resources, nonpositive focal lengths, nonfinite geometry or an emitter at most 0.01 in front. It issues 18 vertices. The contact ring's shader radius clamps 0.0058 times vertical focal length to 3.15 through 12 pixels. The CPU's separate radius parameter clamps 0.053 times that focal length to 16 through 86.

CODE.fallback[a,c] A desktop pane pointer suppresses the theater mark. Otherwise an attempted gold draw that returns false can request the cursor-only projection. Without gold, an unsplit ordinary pass can include the wedge directly. A separate game interface defers its marker until later. Those alternatives can differ visually while agreeing on source coordinates.

CHECK.registration[b,d,e,h,i] TheaterRayTests defines hardware and software cases. It independently measures a reference mark and a rendered ring, requiring centroid error at most 1.15 pixels and ring weight above eight, then checks three vertex texture slots are clear. Include an enclosed inventory gap, detached text, modal backdrop and invalid depths. Changing the layer at fixed UV must leave the hand apex unchanged.

# DEP-07 | The flat-screen hotkey and the older stereo quad route
> player | flat screen fullscreen stereo quad Blit cursor strength focus | DEP-01 DEP-02 DEP-08 HUD-07 XR-06 OXR-11 USER-16
@a P src/Addon.cpp 2204-2229,2346-2364
@b P src/VrMenu.cpp 865-873
@c P src/Settings.h 31-48,130-131
@d P src/Settings.cpp 52-58,168-175,193-198
@e P src/Session.cpp 87-107,1044-1055,1757-1759,1848-1859
@f P src/Session.cpp 1938-1967,1968-2015,2210-2228
@g P src/Blit.cpp 34-60,63-84,132-159
@h P tests/BlitTests.cpp 10-14,91-119,121-136

## Flat does not uniquely identify an XR layer

CODE.toggle[a,b,c] While active, the FullScreen action toggles immersive and configures the renderer. The stored mode stays intact. Choosing a mode while busy puts immersive back on. The Flat game screen group controls screen width, distance, height and cursor marking. Width, distance and height default to 2.8, 2.0 and minus 0.10 m in Settings.

CODE.stage[e,f] With immersive off, geometrySelected is false. In the sheet-hand branch a known game window outside demo with worldCursor or panes requests theaterScreen unless stereo, positive strength and positive zFar all hold. renderStage can then use PanelSurface::flat and submit two projection views. A stationary flat picture can still report stereo this way.

CODE.quad[e,f] Remaining eligible color frames without a projection or stage can use composition quads. Width and height of the swap image are scaled down together for runtime maxima. Quad pose uses anchor yaw, origin, distance and height. Physical width is the configured width and height follows source aspect. One quad is visible to both eyes unless the separate stereo test passes.

CODE.pair[c,d,f] The quad stereo test requires nonimmersive operation, stereo enabled, positive strength, positive zFar and at least two runtime layers. The stereo flag defaults false. The scalar strength and focus settings clamp to zero through one and one through 20 respectively. These are distinct from the theater Stereo depth percentage.

## Where disparity comes from on quads

MATH.blit[g] For valid stereo resources, Blit uses signed horizontal offset equal to 0.0075 times clamped strength. Positive Z yields clamp(focus divided by Z minus one, minus one, one). Otherwise shift is zero. Sampling again at the displaced coordinate tests agreement below 0.08. The larger shift can win on disagreement and a consistent foreground candidate may override it.

CODE.hud[g] Maximum encoded channel difference between world and final controls a smooth transition from displaced world to flat color across one through seven levels out of 255. The cursor ring radius is output height divided by 160 clamped to five through fourteen pixels. Output can convert to linear RGB before writing an sRGB target.

CODE.reuse[f] A changed source sequence, stereo state, cursor toggle, strength or focus asks for new image work. Changing quad position alone can reuse its pixels while updating pose and size for submission. The layer count remains independent of that redraw decision.

CHECK.discriminate[f,g,h] BlitTests supplies 800-wide synthetic planes at one, three and eighteen metres with focus three. Full strength gives up to six horizontal pixels per eye, equal convergence marks and opposite near and far disparities. Verify missing depth or world restores flat color and the HUD stripe stays fixed. This experiment exercises Blit only. It cannot validate immersive Project or stage rendering.

# DEP-08 | What Depth saves and what it still has to render
> player | cost workload performance copies projection adaptive history stereo | DEP-01 DEP-03 DEP-04 DEP-05 DEP-07 EYE-01 TIME-01 NAT-08
@a P src/Bridge.cpp 45-84,156-184,424-444,539-562
@b P src/HudHandoff.h 7-17
@c P src/Session.cpp 712-759,981-1004,1228-1325,1340-1356
@d P src/Session.cpp 1410-1447,1818-1838,1903-1917,2210-2228
@e P src/HudProjection.h 13-34
@f P src/Project.cpp 117-161,212-244,245-268,310-323
@g P src/HeadView.h 219-237
@h P src/Surround.cpp 15-19,163-199,235-247
@i P tests/ProjectionTests.cpp 173-205
@j P CMakeLists.txt 173-186,1041-1045

## Count bytes and draws at the correct boundaries

MATH.transfer[a,b] Assume equally sized single-sample 32-bit final color, world and depth with a changed game frame and no extracted HUD. Three full planes travel through publication and three through the local reader. Add two world-finished capture copies. At 1920 by 1080 this counts eight times 8,294,400 bytes or 66,355,200 bytes of logical copied image payload. It excludes allocation, cache behavior, source reads and rendering.

CODE.additional[a,b] A changed split overlay adds a fourth plane. Its copy covers base HUD rows, optional lower-window area, eligible lettering and a bounded isolated-name region. Reusing a layout can skip that transfer. A camera-only native pair has a different bridge footprint with optional small depth tile and changed HUD. That comparison excludes the separate generation of the eye pair.

MATH.geometry[c,d,e,f] A default flat theater draws six world vertices per eye. A meshed surface uses six times 96 times 64, or 36,864 vertices per eye. A normal theater world pixel has four depth seed samples, three depth updates and one final candidate sample in shader source. Actual texture transactions depend on compilation, coverage and caches. A failed HUD split can repeat projection.

CODE.resolution[c,d] prepareProjection resolves renderScale and eyePixels against eye limits for both targets. Within renderViews the adaptive world buffer needs inspecting, selected geometry, adaptiveWorld and a resolvable material world. A seated Depth pair without selected geometry draws into the projection targets. The geometry-specific reduced world allocation cannot be assumed to reduce this pixel load.

## Disentangle visually similar reprojection paths

CODE.source[c,d,g] On the head-thread geometry path Session presents a world pair. HeadView selects the given eye's color, depth, nearest and optional solid data and can retry a failed warp using drawn position. The ordinary seated Depth path projects both eyes from the same game sample. Removing the separate eye-scene input trades away independent information around occluders.

CODE.history[c,d,h] Seated rendering disables useHistory and resets heading. Surround can initialize for enabled immersive operation outside demo on feature level 11 or above. Its separate nonscreen path keeps at most eight views within a 32-million-pixel accounting budget, expiring entries at 12 s or camera displacement over 25 m. Those cached views cannot fill ordinary seated Depth holes.

LIMIT.fixture[c,i,j] ProjectionTests contains a camera-turn experiment expecting remembered scenes and active heading. That target builds a separate Session with FakeXR. GW2VRCore adds GW2VR_LAB in its renderer function. Applying the nonscreen history expectation directly to a player theater with a valid fit would contradict the seated gate.

CHECK.compare[a,c,d,f,g] For a performance comparison keep game dimensions, submitted eye sizes, headset cadence and scene fixed. Collect distinct source sequences, actual eye submissions, camera-only versus full packets, HUD retries and GPU durations separately. Vary curved mesh and coverage one at a time. A faster capture path can coexist with a more expensive projection pass. Source counts alone cannot rank wall time.

# DEP-09 | Depth Orbit steers the view inside a fixed theater
> mixed | depth orbit head turns fixed theater anchor receipt recovery controller dashboard mode startup | DEP-01 DEP-02 DEP-06 DEP-07 USER-03 USER-08 CTL-21 OXR-05
@a G29 src/PlayMode.h 4-27
@b G29 src/VrMenu.cpp 428-454,539-555,566-608
@c G29 src/Session.cpp 783-800,1288-1301,1509-1515,2265-2281
@d G29 src/Session.cpp 1658-1680,1944-1964,2229-2259
@e G29 src/DepthOrbit.h 9-65
@f G29 src/Addon.cpp 1362-1399,1408-1446,2294-2328,2446-2458
@g G29 tests/PaneSessionTests.cpp 811-877
@h E DO29
@i E DO29V

## What moved

CODE.choice[a,b,f] The fourth controller in G29 uses persisted mode 3. The visible order and cycle are Depth, Depth Orbit, True VR Orbit, True VR Fixed. Retain 0, 1 and 2 for old preferences. Use theaterMode for settings and renderingGeometry for an active world. A positive integer can no longer decide this. A failed geometry request cannot opt anyone into head-driven steering.

CODE.picture[b,c] Theater.fit still receives the regular recentered eyes, world scale, aspect and Depth layout. The two theater modes share size, shape, stereo depth and label preferences. A change in the source camera can change every world pixel inside this surface. A head turn also changes where its edges land in each eye.

CODE.center[c,e] Locate VIEW at the predicted display time. Keep pitch and roll in the original sample, using anchor yaw for the seat. Measure the center pitch of the submitted sheet from its placed midpoint after lift and slide. Send that angle with the receipt. A lowered screen should leave the head resting zone near its center even when the user is facing below the horizon.

## Positive evidence before camera input

CODE.give[c,d,e] Require a seated render, both eyes, the requested controller, an ordinary world panel, usable depth and a current generation after successful submission. A flat card, an ordinary projection or waiting for True VR grants nothing. Refreshing a picture updates submission time while leaving its capture time unchanged.

CODE.time[e,f] In milliseconds, submission and game-world callback age must each be below 150. The source can be at most 250 old. Reject time reversal. A prior valid hand can survive one late frame for less than 300 with the same generation. It cannot authorize a camera step. World, foreground and menu checks can revoke it sooner.

CODE.attention[d,f] In one continuous visible interval, after acquiring XR focus, dropping to visible yields to the dashboard. Hiding completely clears this history. A new visible interval can present without waiting for controller focus. GW2 still needs the foreground, a fresh world and a usable pose. The whole-screen shortcut parks the controller. An explicit stop or a new mode ends it.

## Discriminating observation

MEASURE.pair[g,h] With an identical source and pose, compare the left image across the two modes, then the right image across modes. Both matched under both head-thread settings in the software test. The skill row moved over five pixels when the simulated viewer turned. Equal pictures between modes at one pose alone would also pass for a head-locked screen.

RECORD.package[i] The release candidate passed 68 selected offline checks. Rehearsal in an isolated directory verified all five managed files across an upgrade from .27, a rollback, a second upgrade and removal. The player build excludes the simulator and the deferred Hero diagnostic. Use the installer hash to identify the files. A fixture result cannot establish a live upgrade or a human viewing result.

LIMIT.input[g,h] The software display tests dashboard, hidden return and expired images. It cannot confirm native free-look capture on a particular driver, runtime focus sequence or game preference. Evaluate the actual camera separately from the visibility of the menu. Leave ordinary Depth available as the immediate opt-out.

# DEP-10 | The stationary Depth theater samples a moving game
> mixed | ambient cinema theater colours gradient floor illumination ceiling castle sky sampling pyramid shadows fade room flashing scene G32 | DEP-01 DEP-02 DEP-07 DEP-09 CTL-24 BOOT-10 USER-18 OXR-09
@a G32 src/Addon.cpp 1981-1992,2564-2573
@b G32 src/Bridge.cpp 441-459
@c G32 src/TheaterRoom.cpp 25-65,119-164
@d G32 src/TheaterRoom.hlsl 1-80
@e G32 src/TheaterRoom.hlsl 85-143
@f G32 src/HudDraw.hlsl 178-208
@g G32 src/Session.cpp 866-881,1334-1352,1487-1506
@h G32 src/TheaterRoom.cpp 67-117,166-211
@i G32 src/VrMenu.cpp 582-600
@j G32 tests/TheaterRoomTests.cpp 68-109,119-211,213-284
@k E ROOM32
@l G32 third_party/good_render/good_render.h 115-116,138-139
@m G32 src/Project.cpp 213-247
@n G32 src/Settings.cpp 42-53
@o G32 src/TheaterRoom.h 8-32
@p E PKG32

## A colour source is not the floor

CODE.input[a,b,g,l] The world-finished moment supplies the avatar. Only an ordinary, uncovered, full stereo source packet can carry a valid camera-relative displacement for this feature. The bridge subtracts the pending camera in map axes. A separate validity component prevents missing evidence from turning into an avatar at the camera. The service promises normalized opaque depth with sky at one. The sheet can have a different final UI.

CODE.footprints[c,l] Construct level forward and lateral axes independently of pitch. Place a square with half-width clamp(0.145 × axial distance, 0.90, 2.80) metres at foot height. A second square is 0.48 × rise in half-width at rise clamp(0.85 × distance, 4.5, 24). Transform corners through the captured basis and half-angle tangents. Use a quadrant fallback for a missing avatar or a projected corner outside the safe interior. This estimates what the camera can see. An occluded or off-camera surface has no new texture sample.

CODE.depth[c,d,l] Eight candidate sites share a 1-group dispatch. Each lane checks four depths. Floor confidence uses both expected view Z and physical elevation. Unplaced floor taps need a downward hit. Overhead taps prefer a far sky and can accept high geometry. Reject zero and invalid depth. Dampen intense colours individually. HUD pixels never serve as a fallback. Thin geometry, transparent water and a tinted effect can differ from the opaque depth.

## Keep time separate from orientation

CODE.cadence[c,d,g,o] At most one observation per 200,000,000 ns of predicted display time for both eyes. A repeated generation and sequence can complete a pending fade. A valid trio supplies a component median. Move 0.083 toward it, capped at 0.028 on the largest display-space channel. Interpolate for the next 200 ms. A missing channel holds its old light. Above and below are independent.

CODE.pause[c,d,g,k] The initial draft finished the pending destination after a loading gap. A rewind, generation transition or gap exceeding one second now starts fresh observations at the last visible mix. A long-delayed identical packet cannot advance the mix. A camera-only update can retain light. Map or loading cards can reuse the previous room. The character painting owns its own background.

CODE.output[e,f,g,h,m] Use physical eye translation and recentered orientation. Intersect a cylinder 12 m from the seat and a disk 1.28 m below it. Blend by radial distance from 2 m toward the wall. Interpolate the upper wall toward the zenith with height. Fixed spatial dither has no frame seed. Project the dark rim from the sheet mesh, extend the four corners in its local tangents and draw the opaque game over it. Keep the direct clear for disabled or unavailable lighting and skip background work on a pointer-only draw.

MATH.storage[d,h,o] Two ping-pong images × two columns × four rows × four 32-bit components give 256 bytes of logical history. This excludes allocation granularity, shaders, buffers and driver state. The image-wide background and the thin rim cost two draws per eye. Eight lookups alone do not describe the full cost.

## Verification boundary

MEASURE.software[j,k] With the pre-HUD fixture, a magenta decoy and a 64 mm test separation, 219535 covered sheet pixels matched the original. Thirty rim comparisons were visible, two cropped. The largest sampled ceiling-channel change during the 36-frame reversal was one display code. The same earlier pause test failed before restart-from-visible was added.

RECORD.package[p] The Release player has testing disabled. The checked shader tables matched the release build. Fifty-three distinct selected CTest cases passed. In the isolated installer test a 31 to 32 upgrade, rollback, upgrade and removal preserved the test settings. That rehearsal leaves the actual game untouched. Check the latest local receipt separately before identifying a live session.

CHECK.play[i,j,k,n] In Interface select Depth Mode theater and toggle Match room to the scene. Verify a gentle response from daylight to shade. Turn toward the rear and hold, open a map, then return during a change. Repeat in Orbit, with an absent sky, then in True VR. Keep the optical pose, geometry mode and pre-HUD source separate in any cost comparison. Existing stereo checks cannot predict physical comfort or a device-specific time.

# DEP-11 | The eye below the screen and the camera on the PC
> mixed | passthrough room view eyeball red slash camera missing black OBS spectator Steam Frame theater orbit exterior mirror G33 | DEP-10 OXR-11 HUD-13 HUD-14 CTL-24 OXR-15
@a G33 src/Session.cpp 702-708,1738-1754,1877-1895
@b G33 src/Addon.cpp 1410-1422
@c G33 src/panes/RoomEye.h 5-61
@d G33 src/panes/SurfaceHand.h 25-44,85-119,206-214
@e G33 src/panes/PaneRoom.cpp 94-116,170-180,230-239,387-415
@f G33 src/panes/Types.cpp 38-58
@g G33 src/panes/PaneRoom.h 82-92
@h G33 src/panes/PanePainter.cpp 209-238
@i G33 src/Session.cpp 500-518,541-552,1412-1425,1497-1529
@j G33 src/Project.cpp 213-257
@k G33 src/Session.cpp 1559-1568,1874-1879,2085-2099
@l G33 tests/PaneSessionTests.cpp 812-858
@m G33 tests/PanePlaceTests.cpp 517-571
@n G33 tests/PanePointerTests.cpp 935-975
@o G33 tests/TheaterRoomTests.cpp 219-255
@p G33 tests/FakeXR.cpp 485-499,904-921,970-978
@q W xr.frame
@r E ROOM33
@s E CAM33
@t E PKG33

## A controllable boundary

SPEC.choice[q] OpenXR lets an application enumerate environment blend modes and select one per frame. The runtime supplies the environment. The specification allows synthetic surroundings. Advertising alpha alone cannot establish camera availability, permission, physical imagery or what a separate recording path will include.

CODE.scope[a,b,e,g] In G33 the eye is local to an immersive live Depth or Depth Orbit session. Both cursor settings, presentation, an alpha-capable view and the camera focus gate are required. An initially visible runtime may precede XR focus. Once granted, losing that focus revokes the gate. Leaving Depth clears the choice. A transient missing surface can conceal an existing choice.

CODE.position[c,h,m] At 7.5 percent along the lower edge, cross its local tangent with the vector from the viewer to that point. Step 3.45 degrees outward and face a 4.4 degree disc toward the viewer. Reject an aim through the sheet or outside pointer travel. For steep downward pitch try the left rim at 95, 85 and 70 percent of its height.

CODE.route[b,d,e,f,n] With the eye alone, restrict exits to the lower left 30 percent in each dimension. Accumulate pressure against the edge with 16 pixels of friction. Existing windows and menus take priority. In the local path the eye runs without starting the window picker, global input worker or desktop capture.

CODE.consent[c,e,h] A red slash means off. A gold eye means the request is active. The same control must own press and release. Reject packets older than 500 ms and holds longer than 3000 ms. A window released over the button still owns its release.

## One decision for the pair

CODE.paint[g,i,j] Resolve the hit before preparing the scene palette. While open skip palette updates, clear outside the sheet to transparent black, omit the rim and retain the same game projection. The small keyboard opening has a separate owner.

CODE.pair[a,k,p] Reset the room mask before rendering each pair. Each completed eye contributes its own bit. A projected pair with mask three and alpha support can request source alpha and environment blending. One room eye and one keyboard eye cannot satisfy either condition together.

MEASURE.software[l,m,n,o,p,r] The placement test covered 4860 layouts. Four shape pairs compared 219535 game pixels against the closed sheet. The simulated runtime checked opacity at the centre and alpha at the corner of both eyes. It exercised windows enabled and disabled, a missed release, an opaque runtime, Orbit and pointer removal.

RECORD.delivery[t] The clean G33 installer survived upgrade, downgrade, reinstallation and removal in a fixture. Five managed file digests matched the installed player. This does not establish a session on that build.

## Keep three observations separate

RECORD.camera[s] A connected Steam Frame reported false from IVRTrackedCamera HasCamera with API status zero. The three frame size requests returned zero dimensions and error 100. This observation is scoped to the PC interface and session tested.

CHECK.split[q,r,s] Inspect the open eye in the headset, the application mirror and the spectator output independently. Keep the game centre opaque. Check both Orbit states, a window dragged across the eye, a map transition, dashboard focus loss and re-entry. Record client, runtime, blend support, consent and source. Do not store room video for a capability check.

OPEN.mirror[q,s] If the wearer sees the room but OBS sees black around the game, identify a supported spectator source that includes the final environment. A clearer game mirror or a second rendering of the rim cannot establish that source.
# DEP-12 | True Depth and the independent clocks of one eye
> mixed | G37 hybrid True Depth foreground inside native depth stereo surround periphery aperture disocclusion distortion speed samples camera unwarp mismatch | DEP-04 DEP-08 DEP-09 HUD-23 TIME-01
@a G37 src/PlayMode.h 5-41
@b G37 src/Settings.h 57-71,107-115
@c G37 src/Bridge.cpp 159-193,303-340,367-398,451-494
@d G37 src/TrueDepth.h 7-36
@e G37 src/EyeWarp.cpp 65-113,199-238
@f G37 src/TrueDepth.hlsl 15-102
@g G37 src/TrueDepth.hlsl 103-148
@h G37 src/Session.cpp 969-980,1023-1042,1072-1100,1404-1414
@i G37 tests/TrueDepthTests.cpp 26-71,147-259
@j G37 tests/WorldTransitionTests.cpp 889-926
@k G37 tests/BridgeTests.cpp 126-203
@l E CENTER37
@m G37 docs/SourceProjection.md 1-58
@n G37 src/PerfMonitor.h 9-63
@o G37 tests/CenterProof.h 1-109
@p G37 tools/BenchScore.py 14-39

## Which camera supplies a given sight line?

CODE.choice[a,b] True Depth is primary choice three. Persisted value four selects the geometry path and a normal Orbit boom. The True VR and Depth Orbit preference, vertical offset, tilt and sensitivity are saved. Their optional adjustments are not applied to the shared camera. This avoids gratuitous viewpoint disagreement.

CODE.packet[c,d,k] Capture world color and linear axial depth before UI. Accept identical raster dimensions and a matching projection. Keep the input layout in native window units. A normal geometry pointer tile cannot masquerade as the full depth image. A pair consumes one atomic source in its own generation, with the camera attached to that picture. Reject missing views, transitional panels and future packets. Fade source eligibility between 250 and 500 ms before expiration.

MATH.inverse[d,e,f,h] Place the two current eyes once in the replay source frame. Transform each eye ray into the new GW2 camera. For positive axial depth z, a ray at source slope s with origin o lands at the far UV plus the focal scaling of (o.xy minus s times o.z) divided by z. Iterate locally in source texels. Reject an inconsistent round trip, the wrong side of the image or a neighborhood from another surface. The inverse cannot reconstruct an unseen texel.

CODE.owner[f,g,h] For a supported center the game contributes its current color. Else use the warped stereo geometry. In the overlap, compare reversed eye depths before feathering compatible colors in linear light. Unrelated surfaces choose a winner to avoid transparent doubles. Return visible depth for labels. Keep the visibility exception for transparent material. The direct worker alternative blends over the already drawn geometry. In both paths the HUD is composed once.

LIMIT.visibility[d,f,m] The usable footprint follows the actual GW2 lens and the displaced stereo eye. A turn faster than the game camera can move takes the fresh patch away from gaze. Transparent effects have only one reported axial depth. A perfect seam cannot be inferred from the camera transform alone. A permanent hole in the older scene would expose disocclusions, especially during turns.

MEASURE.control[i,j,k,l] Matched projection fixtures exercise displaced cameras, asymmetric optics, changing actor samples over one surround, a half-occluded plane, glass, missing data and reentry from a loading screen or theater. There were 12,321 matched contacts with at most 0.00059 source pixel error. This synthetic result does not bound errors from moving geometry in GW2.

MEASURE.partial[l,n,p] In the complete B interval on map 350 both eyes received 31.41 distinct source changes per second, with 14.81 scene changes and 83.28 display submissions. Median center age was 16 ms. A gave 15.37 changes of scene and 85.04 submissions per second. The other B was short. The run ended before the final control and stereo pictures. No paired speed or blend verdict.

CHECK.rates[n,o,p,l] Count distinct source changes supplied to both shaders, new replay scenes, game updates and XR submissions independently. Repeated depth images can respond to head motion without advancing the scene. For visual inspection, compare the actual hybrid and the unmodified surround at the same pose. Replacing only the game color with white and black isolates its effective contribution. Never score this readback interval for frame rate.

# DEP-13 | The theater borrows color directly from the screen
> mixed | G37 Depth theater gradient room lighting white sky floor grayscale grey gray black strobe top bottom patch samples canopy snow depth rays | DEP-01 DEP-10 DEP-11 DEP-12 OXR-09
@a G37 src/TheaterRoom.hlsl 1-65
@b G37 src/TheaterRoom.cpp 65-108
@c G37 src/TheaterRoom.hlsl 69-126
@d G37 src/TheaterRoom.h 6-35
@e G37 tests/TheaterRoomTests.cpp 66-176
@f G37 tests/TheaterRoomTests.cpp 177-226
@g G37 src/Session.cpp 1444-1456
@h G37 docs/TheaterRoom.md 1-29
@i E ROOM37
@j G32 src/TheaterRoom.hlsl 1-80

## Which image is the ground truth?

REPORT.gray[h,j] A user could see a colorful game in a predominantly gray room. In G32 a tap needed both a camera-space direction and an acceptable range. A rejected footprint could retain the old lighting. That explains how the system could miss visible color. No per-tap trace proves how often this happened in the user's map.

CODE.bands[a,b,g] In Depth and Depth Orbit, take scenery from the pre-HUD world texture. A missing world, camera-only transfer, map, loading card, portrait or other nonordinary panel is ineligible. A valid color image does not need projected feet, a valid depth texture or a matching sky ray. Turning the headset by itself does not change the sampling coordinates.

MATH.sites[a] The two upper rows are at 0.074 and 0.186 of screen height. The two lower rows are at 0.792 and 0.896. Six columns in each row, four bilinear taps at offsets of 0.012 horizontally and 0.018 vertically, two bands. That is 96 lookups per observation shared across the eyes. The innermost lower taps stay at least 0.078 of the width away from the center. The outermost upper taps stay inside 0.125 and 0.875.

CODE.color[a,c] Bound each vote using brightness and maximum minus minimum channel. A single vibrant point has more influence than a gray point without becoming the sole light source. The short temporal median suppresses an isolated flash. The filtered color advances by 8.3 percent toward its target, capped at 0.028 per channel before interpolation over the following interval. Preserve uniform neutral snow and night.

CODE.clock[a,b,d] At most five fresh observations per second. An interrupted transition restarts at the displayed mix. Prior incomplete readings are discarded on a generation change, rewind or long pause. Only the tiny history textures persist. The existing disk, cylindrical horizon, dark rim and seat tracking keep their previous geometry.

MEASURE.palette[e,f,i] In the controlled render, the HUD and the wrong interior samples were magenta. Green floor and blue ceiling survived a downward-looking camera and a removed depth image. A white flash produced no sustained shift. See the evidence for measured display codes and scope.

LIMIT.scope[a,c,g] This is mood lighting, never a physical reconstruction of the sky above the player's head. A roof or ground seen in the upper band can become the ceiling color. A lasting skill tint can enter the history. Two extra draws per eye and a low-rate dispatch still have a cost. No passthrough change.

CHECK.again[e,f,h,i] Change the HUD color while keeping the same world, then the world while holding the same HUD. Include no-depth, a pause halfway through a blend and a return to a new map. Test persistent casts separately from a one-observation white frame. Never infer physical brightness from a submitted frame count.
# DEP-14 | Orbit or Fixed inside True Depth
> mixed | G38 Orbit checkbox button quick start separate independent sensitivity restore save fixed mode hybrid center feather seam camera | DEP-12 CTL-25 CTL-08 USER-18
@a G38 src/PlayMode.h 5-52
@b G38 src/Settings.cpp 17-25,173-191,219-243
@c G38 src/Settings.h 55-75,110-121
@d G38 src/VrMenu.cpp 197-209,438-486,563-603,1175-1190
@e G38 tests/UxTests.cpp 687-769,921-957
@f G38 tests/EyeResolutionTests.cpp 604-648
@g G38 tests/WorldTransitionTests.cpp 889-940
@h G38 src/TrueDepth.hlsl 29-103
@i G38 tests/TrueDepthTests.cpp 164-220
@j E FIXED38
@k E PKG38
@l G38 tools/BenchPlan.py 65-102
@m G38 tools/BenchReport.py 217-250
@n G38 docs/TrueDepth.md 1-42
@o G38 src/Addon.cpp 732-755
@p E SESSION37

## Two camera choices, one renderer

CODE.choice[a,b,c,d] Start and the quick menu offer three primary choices. ID 4 retains the original True Depth Orbit. ID 5 uses the same center and perimeter with the fixed camera. Switching between 4 and 5 leaves the saved Orbit choice of True VR and Depth alone. Repeated starts do not overwrite it. All three sensitivity settings are separate. Default True Depth sensitivity is 100 percent. Geometry fallback selects ordinary Depth without steering it.

CHECK.save[e,f] Exercise both menus. Save True Depth Fixed after entering from each of the four original choices, reload the profile and cycle the renderers. Verify the saved Fixed choice and distinct gains of 72, 140 and 137 percent. Switch Orbit back on and confirm the 137 percent setting returns.

CODE.pose[c,d,g,n] With Orbit off the user can turn from behind their character. The head turn still steers the source view. A changed origin can invalidate the previous stereo pair for the center until a matching pair arrives. The HUD, input and surrounding geometry use the same camera choice. Height and tilt remain saved for True VR. The regular zoom range is available in Fixed.

MATH.edge[h,i,j] The projected footprint has two bounds. The ray at infinity must reach the game image to start the lookup. The finite hit must also fall inside it. A displaced origin can leave the first boundary well before the second. Use the smaller inset for the color transition. Disagreement of depth still prevents a mixture of unrelated surfaces.

MEASURE.seam[h,i,j] The translated plane fixture moved the source by 0.9 m to each side. The first run found a complete one-pixel color jump on the early exit. After the correction the two sides showed six and seven intermediate values and peak adjacent difference at most 0.195. This covers both hardware and software, both rendering paths, one simple plane and a particular pixel grid.

RECORD.player[k,p] The previous G37 player session reached True Depth. Source and scene counts establish separate clocks. They cannot tell how much of the live center the wearer saw. The G38 rehearsal verifies all five installed files. Keep validation of the two camera origins separate from that installation evidence.

CHECK.next[g,l,m,o] In a new local stationary trial use the same origin for A, B and the untimed visual take. Omit --orbit for Fixed. Verify the requested camera in the game log before combining evidence. Compare the startup pose, slow turn, rapid turns, side visibility, eyes and depth ownership using Q-037. No public captures.
# DEP-15 | One live image inside the game lens
> mixed | G39 True Depth double character shadow silhouette lens feather hole disocclusion color aperture dye clock fallback | DEP-12 DEP-14 DEP-16 EYE-01 HUD-23 CTL-25
@a G38 src/TrueDepth.hlsl 27-102
@b G39 src/TrueDepth.h 8-37
@c G39 src/TrueDepth.hlsl 1-114
@d G39 src/TrueDepth.hlsl 115-156
@e G39 tests/TrueDepthTests.cpp 252-359,397-408
@f G39 tests/CenterProof.h 16-107
@g G39 tools/BenchCenterProof.py 10-98
@h E DYE39
@i E STEREO39
@j E PLAY39
@k E PKG39
@l D39 tools/BenchDepthSeam.py 12-84
@m D39 docs/TrueDepth.md 164-196

## Separate the three failure modes

REPORT.double[a,h,j] An earlier hybrid showed delayed copies even in front. A subsequent build passed source ownership but the wearer still reported severe distortion. Keep temporal mixing, viewpoint disagreement and changes in edge lighting separate. One can exist after either of the others is fixed.

CODE.valid[b,c] A valid packet binds a single pre-interface color and depth pair to the lens, camera and capture time of one game update. Require matching generation, ordinary world, nonzero sequence, valid projection, both resources and age in [0,500) ms. Retire both eyes together. Never combine the view from a later camera-only update with these pixels.

MATH.ownership[c,g] Express a display ray as forward + x right + y up in the game basis using that eye's tangent bounds. Divide the horizontal and vertical components by forward depth. Multiply by 0.5/tanX and -0.5/tanY and add the half-image offset. The sign of forward and the unit rectangle own the sample. HUD size, pointer location, curvature and screen menus have no part in that test.

CODE.hit[c,d] The inverse lookup searches along the ray's projected line. Clamp travel to retain half of the distance to the frame boundary. Seed from nearer depth candidates. Missing Z keeps current color at infinity. In a two-depth cycle retain the far candidate's color and depth together. At an edge sample on the chosen surface instead of filtering across distinct depths. The outside ray keeps its full surround sample. Glass can consult the other depth for labels without importing any older color.

LIMIT.hole[b,c,d] No inverse lookup can supply a surface hidden in the original frame. A distant choice may erase a fine detail. A full-pair fallback to the surround is still possible on tracking loss, packet expiry or excessive travel. These conditions differ from a hole in the center of an otherwise valid pair.

## Repeatable evidence

MEASURE.control[a,e,h] Five 28,800-point inside grids per draw path exposed 76,357 of 144,000 samples using some older color under G38. Coverage alone then missed thin-strip errors across missing depth. An initial 36 of 108 errors and a later 6 of 252 widened edges precede the final G39 worker and direct fixtures with zero of 252. Keep failed cases and their denominators separate.

CHECK.dye[f,g] Use four renders at one pose on the local test host only. Save all replay, composite, then substitution of black and white in the native color input. Subtract the last two in linear codes. Require 255 on all interior channels, zero outside, and at most one code difference from the unchanged surround outside. Count the narrow tolerance band apart. Refuse incomplete, reordered or unmatched eyes.

MEASURE.live[i,k] A single 60 percent, 90 Hz simulated Frame V take in map 350 at eight marks provided 16 pre-HUD images. Across 6,553,600 pixels there were 2,563,406 inside, 3,990,188 outside and six on the tolerance band. No wrong source on either classified side. These 640 square re-evaluations identify input ownership at those samples. They are unsuitable for timing.

MEASURE.contrast[i,l,m] At 23,184 adjacent pixel pairs across the projected edge, mean maximum absolute RGB step was 10.709 codes in replay and 29.430 in the composite. 9,297 steps increased by at least 16, 715 decreased that much. Compute both directions and both eyes. Contrast includes real edges. No perceptual threshold follows from this particular count.

CHECK.next[i,j,l] Replay the receipts before authorizing another session. Check camera origins against the expected lean and baseline under DEP-16. A passing dye test cannot authorize turning off the full surround, a speed claim or any conclusion about a headset's optical quality.
# DEP-16 | The native camera is the common origin
> mixed | G40 True Depth Fixed Mouse alignment tilt desk steering native camera repeated shoulder origin TD-05 TD-06 | DEP-15 DEP-17 DEP-14 CTL-25 CTL-14 EYE-11
@a G40 src/PlayMode.h 8-22
@b G40 src/Addon.cpp 511-522,1425-1436
@c G40 tests/LabHeadInput.h 439-449,509-524,1156-1166
@d G40 tests/WalkAnchor.h 205-245
@e G40 tests/LabEyes.h 1267-1310
@f G40 src/Session.cpp 1010-1067
@g G40 src/HeadView.h 152-210
@h G40 src/PlayerCamera.h 51-82
@i G40 tests/HeadThreadScene.inl 419-517
@j D40 tools/BenchDepthCamera.py 20-115
@k D40 tools/BenchDepthDetail.py 24-141
@l D40 docs/TrueDepth.md 225-324
@m E CAM40
@n E STEREO40
@o E DETAIL40
@p E PLAY40
@q E PKG40
@r E STEREO39
@s G40 tests/HeadHoldTests.cpp 1750-1818

## Who owns the camera

REPORT.intent[b,p] Normal Fixed control leaves the game view pointing ahead until a real camera movement. Turning the physical head looks into either side of the surround. G40 was reported aligned and smooth with an intermittent hitch on right drag. This replaces the earlier Fixed control described in DEP-14. A clean static heading does not exercise a moving boom.

CODE.drive[a,b,c,h,s] ID 5 selects Mouse. Follow the actual native desk heading. Do not let a tracked head initiate a virtual drag. Preserve pose and pointer use. ID 4 selects Head. Its control gain changes the turn requested of the game. Both paths retain optical rotation and physical lean. Other choices use Separate. A handoff must release existing steering ownership and cannot add a second turn from an input preview.

CODE.pose[d,e,f] Choose the actual color and depth packet at preparation and again at display. Convert its camera position into the older replay basis. Mouse uses negative atan2 of front X and front Z except near vertical. Head uses the desk heading because GW2 has already received the head command. Remove the second boom fit and contact correction on this path. Keep the matched lens, pitch and camera for ray lookup. Fit neither eye to a HUD rectangle.

MATH.forward[d,i,j] The observer origin equals the packet position before adding the tracked eye offset. Apply the stereo baseline gain about the physical midpoint, then transform each registered local eye into the replay basis. Project it into the native camera once. Compare with an independently placed eye directly in that camera. The hand midpoint uses the same desk axis and local lean. A change of physical IPD must keep the midpoint invariant.

LIMIT.travel[f,g] Both eyes had to remain within 1.5 m for Mouse or 3 m for Head, measured from the last rendered locations. G40 could restore the entire older origin and lose the new center if either eye crossed its limit. See DEP-17 for the subsequent change. Newly revealed surroundings still depend on supplied meshes and their freshness.

## Distinguish position, detail and contrast

CHECK.trace[j,l,m] Pin the proof manifest and its pose track. Bind each eye to the matching mark and time. Decode the view stored against the preceding headset timing interval. Reject a wrong run, wrong role, damaged input, time mismatch or orphan eye. Apply actual world size and stereo gain. Most of an angular sweep is unsuitable as a stationary origin oracle without accounting for the scripted lean.

MEASURE.neutral[i,m,n,r] G39's largest displacement from the expected neutral camera was 11,192.2184 mm. Replaying the same protocol in G40 gave all eight pairs within 1 mm including the intentional 26.575 mm midpoint travel and 32.020 mm effective baseline at the 36 degree mark. The separate 252-pair calculation exercised both drivers, multiple lean and eye offsets, bad matrices, cuts and wrong generations.

MEASURE.sources[n,r] The G40 visual run classified 2,679,101 interior and 3,873,958 exterior pixels with 541 edge ties. Neither eye used a wrong color source among classified pixels. Across 23,374 crossings, replay-only and hybrid contrast averaged 17.725 and 27.417 codes. The G39 comparison used a different view. Never report the difference of these runs as a controlled improvement in seam brightness.

CHECK.texture[j,k] Match interior patches using normalized cross-correlation. Retain patches with sufficient texture and a unique reciprocal match in the search neighborhood. Exclude support reaching the common exterior and report unresolved counts. Analyze low-texture edge contrast separately. Agreement of many patches cannot resolve hidden or ambiguous detail.

MEASURE.detail[k,o] G40 had 15,438 reciprocal matches of 17,914 textured patches. 15,431 matched the same pixel and seven matched within one pixel on each axis. Medians were zero on both sides. 2,476 textured patches were unresolved. The median absolute step on 1,949 flat edges was 1.51 codes. Only the matched samples support the alignment result.

CHECK.next[m,n,o,p,q] Preserve the angle and position when still. Do not tune a global offset, widen a feather or change resolution to chase a turn-only symptom. For a temporal complaint inspect display-time eligibility, center offers and peripheral translation separately. Distinguish a slow update from a negative step. Use a headset to judge the final motion.
# DEP-17 | Keeping the center on an uninterrupted native turn
> mixed | G41 TD-07 Q-042 turns mouse right drag hitch reverse jump drop center bounded periphery camera boom guard clock discontinuity | DEP-16 DEP-15 EYE-11 CTL-14 BUS-10 TIME-01
@a G40 src/HeadView.h 150-212
@b G40 src/Session.cpp 1027-1050
@c G41 src/Bridge.h 44-75
@d G41 src/Bridge.cpp 305-340,481-507
@e G41 src/CameraTrack.h 259-270,280-325
@f G41 src/DepthTurn.h 9-67
@g G41 src/WorldThread.h 72-89,900-909
@h G41 src/HeadView.h 153-216,266-292
@i G41 src/EyeWarp.cpp 25-58,198-239
@j G41 src/TrueDepth.hlsl 112-142
@k G41 src/Session.cpp 1030-1068,2479-2505
@l G41 src/Addon.cpp 918-930
@m G41 tests/HeadThreadScene.inl 518-594,595-718
@n G41 tests/TrueDepthTests.cpp 168-217
@o G41 docs/TrueDepth.md 333-407
@p E PLAY40
@q E TURN41
@r E PIXEL41
@s E PKG41
@t E WINDOW40
@u D41 tools/BenchDepthTurns.py 1-124
@v E PLAY41
@w E FEEL41

## Mechanism and evidence

REPORT.drag[p] G40 felt aligned when still but hitched during right turns. Of the first 6,717 views, 6,223 had both centers. One 10 s interval with three releases lost 129 of 831. One without releases lost zero of 887.

MATH.arm[a,b] At radius r metres a turn through angle t translates the camera by 2 r sin(abs(t)/2) in a horizontal arc. With r equal to 14 m, only about 6.14 degrees reaches 1.5 m. The worker still has its previous origin while the game is producing fresh images. Refusing a fresh camera because one old eye cannot reach it can reverse yaw until the next completed pair. This needs neither an irregular headset clock nor a late game post.

MEASURE.baseline[m,o,q] The G40 placement path dropped 12,852 of 81,216 valid center offers, with 2,849 steps opposite to the native change. All 13,536 zero-yaw views passed. The same motion matrix on G41 produced zero lost centers or reversals. 5,203 views limited only the old outer lookup. These are synthetic intervals with known packets. The ratio is not a prediction of player frequency.

## Eligibility, exact positioning and bounded translation

CODE.source[c,d,e,g] Publish the existing continuous camera track clock and the originating avatar position with the matched game frame. A missed post never splices new feet into an older image. The worker saves the identity of its prepared origin only when the resulting observer actually matches the requested native camera. A held pair cannot establish a new starting point.

CODE.guard[e,f,h] Require a complete ordinary offer, matching generation and map, same nonzero continuous clock, increasing sequence, capture gap no greater than 250 ms, measured valid orbit arms and room displacement under 0.28 m on each side. At time t in ms the pivot limit is min(3,0.42+0.020t) m and the arm change limit is 0.75+0.004t m. Existing upstream track continuity is an additional constraint. A mode mismatch, cut, new instance or large room move grants no extra travel.

MATH.budget[f,h,i] For measured left and right displacements define m as their mean and h as half their difference. Limit the magnitude of m to B equal to 2.99 m minus norm(h). Below B minus 0.22 m preserve the full displacement. Let x be distance beyond that join. Subtract x squared divided by x plus 0.22 from the length along m. The resulting curve has unit initial derivative and tends to B. One translation for both older lookups leaves the binocular difference unchanged. The triangle inequality bounds each eye and the original strict travel check is applied again.

CODE.pixels[h,i,j,k] The real display eyes still drive both center projections, pose, controls and label directions. For the older transparent depth test inside the center, express the negative sampling shift in the older eye basis and add it back to the bounded origin. The outer color and depth remain together. The fallback never mixes replay into a valid central aperture.

MEASURE.image[n,r] Compare a changing spatial pattern at the origin and after a 5.8 m lateral move in both directions, both eyes. The image includes glass that would wrongly affect label depth from the limited viewpoint. Test interior color and missing-glass occlusion. Keep this check separate from the existing 144,000-point ownership and 252-strip silhouette cases.

## What to count next

MEASURE.windows[t,u] G40 missed 1,865 of 20,491 offers in 24 windows with completed right drags and 59 of 7,589 in nine without completions. G40 had no reason counters. A release does not measure hold time.

CHECK.account[k,l,s,u] Match the counters by session and report tick. Both supplied plus no source plus seat plus placement plus binding equals projected True Depth views. Kept is a successful center beyond the prior allowance. Bounded counts successful pairs whose old lookup shifted. They overlap and neither adds frames to the denominator. Do not subtract across a stopped session, a log reset or a changed camera choice.

MEASURE.play[v,k,l,u,w] G41 felt better but still hitched. In Fixed at 3036 square per eye, 12,444 of 12,769 views had both eyes, including 1,098 over the old limit. Two missed a source. Placement lost 321 of 11,430 in 13 full intervals with 25 right releases and two of 877 without a release. The failing guard is unknown. Movement was unmatched across versions.

LIMIT.scope[f,i,o,q,r,k,l,m,p] The outer view can trail and the center can still fail. Split placement by guard before changing limits. If both eyes keep the center, check timing and the outer view. Preserve cut rejection, Fixed controls and center ownership.

# DEP-18 | A long turn can have good intermediate poses
> mixed | G42 TD-08 Q-044 True Depth fixed orbit fast mouse right drag hitch clock radial arm lag slow game posts NativeSweep pivot age room controller | DEP-17 DEP-16 CTL-14 TIME-01 LIFE-01 EYE-11
@a E FEEL41
@b E PLAY41
@c E SWEEP42
@d B42 tests/HeadThreadScene.inl 722-785
@e G42 src/Bridge.cpp 305-341
@f G42 src/Bridge.h 62-76,176-187
@g G42 src/NativeSweep.h 12-70
@h G42 src/DepthTurn.h 8-86
@i G42 src/TrueDepth.h 11-34
@j G42 src/Session.cpp 1038-1056,2487-2509
@k G42 src/Addon.cpp 918-944
@l G42 tests/HeadThreadScene.inl 722-796,797-918
@m V42 docs/PanelContinuity.md 35-49,110-133
@n E PKG42

## Scope and discriminators

REPORT.problem[a,b] G41 reduced the user's right-turn disruption. Some hitches remained. Across 12,769 views of the first measured G41 interval, placement rejected 323. A group containing a recorded right release need not be actively turning on each view. Preserve this difference when interpreting a rate.

MEASURE.break[c,d,l,m] The regular 81,216 views still have no center loss on either build. Independent rows of 7,668 views vary camera arm, game callback cadence, age of the surround or their combination. The extra fixed control also stays clean. The other four lose 2,907, 1,793, 2,711 and 6,625 placements on the G41 logic. The combined row alone has 5,200 clock, 135 age and 1,290 endpoint rejections. Recording the first rejection cannot identify every simultaneous failure.

CODE.observer[e,f,g] When a native camera is matched to a valid avatar pivot, store the camera track clock, high precision observation time, world generation, current run identity, sample order, arm and forward axis. This measurement can happen between two submitted pictures. Keep it in the packet with the source camera. Never substitute the most recent observation from a different frame.

MATH.path[g] A finite positive clock, a reach over 0.05 m and an axis length within 0.01 of one are necessary. A break starts a new run. For elapsed milliseconds d, require 0 < d <= 100, same world, forward chord below 0.54, foot and radial changes each below 0.42 + 0.020d m and transverse change below 0.75 + 0.004d m. The intentionally separate radial and transverse tests allow ordinary zoom on a rotating camera.

CODE.endpoints[g,h] A later camera vote must have the recorded clock, arm error below 0.75 m and forward chord below 0.30. Require nonzero indices, one run identity and matching start time, increasing sample index and measured time. Both the integer capture span and measured span must be below 500 ms. The spans differ by less than 20 ms and measured duration cannot exceed 100 ms times the number of steps.

CODE.order[g,h,i,j] Check ordinary camera-only True Depth source, increasing sequence, valid map and matching source generation. The existing placement path remains first. Both room displacements must be smaller than 0.28 m. Total feet displacement must stay below min(3, 0.42 + 0.020d) m. No trajectory can waive those tests. The additional witness applies to the clock, arm or gap test alone.

CODE.eyes[h,i,j] The native image still supplies one opaque center to both eyes. One shared bounded translation adjusts the old peripheral lookup. A newly accepted center does not authorize a stale depth lookup, a new head rotation in the game, a synthesized player pose or different ownership in each eye.

MEASURE.replay[c,l,m] Across the 38,340 expanded placements, the prior logic lost 14,036 centers and reversed 1,377 times. The added witness retained every tested center with zero reversals, including a repeat after the HUD changes. The mixed row still limits 6,890 outer lookups. A bounded sample is a different event from a missing source.

CHECK.telemetry[j,k] Difference consecutive True Depth totals, turns and path reports in the same uninterrupted mode, orbit, resolution and generation. Check that views minus both-eye deliveries matches missing source plus seat, placement and binding. The path histogram refines placement. Kept counts are charged only after both eyes accept a formerly disallowed path. They cannot measure motion-to-photon time.

LIMIT.delivery[a,c,n] Synthetic continuity does not prove the cause of a given physical hitch. A delivered center can repeat an old game image on many consecutive headset views. Retain the distinct-source, headset submission and presentation timing questions independently. The package record here is staged. Do not treat the installed G41 session as G42 data.

CHECK.next[b,g,l,n] On a real G42 turn compare the failure histogram with unique source cadence and the reported sensation. If the center remains current but a hitch persists, trace outer sampling and delivery time before relaxing more gates. Preserve the current negative cases, especially single-eye room jumps, changed generation, a wide gap and mismatched camera votes.
