# CASE-01 | A rear gate disappears above a road with valid depth
> history | LionsArch gate road purple plane rear culling coverage native depth sweep | CASE-02 CASE-03 CAP-01 EYE-03 HIST-04 HIST-19 LIT-05
@a P docs/RearVisibility.md 3-16
@b P docs/RearVisibility.md 18-28
@c P docs/Visibility.md 1-21
@d P docs/Visibility.md 23-40
@e P docs/Visibility.md 42-56

## The wrong surface still counted as covered

REPORT.walk[a] The early Lion’s Arch walk lost an arched gateway and part of the uphill road behind the character. An unidentified purple surface appeared in the road region. The game camera orbits the character while the simulated headset can pivot in place. Matching screen coordinates across those views would confuse the two positions.

MEASURE.rear[a] After a 17.48 metre walk, the rear view at 180 degrees had zero native depth across the first 500 rows of both 1120 by 1000 eyes in four configurations. In rows 500 through 749 only 1685 of 560000 samples were nearer than 50 metres from the original observer. Adding 602 retained draws changed neither count.

MEASURE.offset[a] Moving eight metres closer raised that near count to 142836, again unchanged by the retained draws. A previously cited 99.81 percent coverage figure used the bottom quarter across twelve directions from the closer position. It could not measure this missing arch.

REPORT.fill[b] The subsequent synthetic floor experiment restored color over an 80 metre background from a measured floor near 3.58 metres. The report explicitly separates that color change from native depth. The earlier live walk did not exercise the revised fill.

## Trace a draw before blaming the eye

MEASURE.trace[c] The follow-up kept the character still, sampled four directions and returned within .21 degree of the initial heading. Game-camera positions differed by about 29.7 metres. Across seven traced immediate-context windows the two key mesh families appeared in the 182.56 and 98.18 degree views and in none of four forward windows, even before eligibility filtering.

MEASURE.result[d] Replaying 2518 draws instead of 879 from the same backward-looking observer raised native depth in the gate rectangle from zero to 240000 of 240000 samples across both eyes. Road coverage rose from 188104 to 198400. Its count under 50 metres rose from zero to 151624. All previously covered road pixels moved more than two percent closer.

LIMIT.identity[c,d] Only 94.72 percent of the whole pair had usable draw attribution. A changed instance placement can reuse buffers. Alternative meshes can change signatures. The pattern localizes the observed loss upstream of filtering for those families but cannot identify an engine visibility rule, another context or indirect submission.

CHECK.repeat[b,c,d,e] On recurrence, hold the rear observer fixed and compare current-only, earlier-source and combined geometry with color fill disabled. Record prefilter presence, staging, per-eye labels and axial depth. A newly present forward draw that fails staging contradicts the earlier localization and justifies tracing capture filters.

OPEN.transfer[d,e] Front refresh retained additional frozen draws in the simulator. A changing rear scene while walking remains a different claim. Recheck only with matched camera displacement, age, clear silhouettes and both eyes, including whether stale props outlive their removal.

# CASE-02 | Gaps on a fast turn despite recent scenery
> history | turns lag tower gap yaw coverage retained angles pressure 512 768 MiB | CASE-01 CASE-03 HIST-05 HIST-10 CTL-01 LAB-01
@a P docs/TurnEvidence51.md 1-18,20-33
@b P docs/TurnEvidence51.md 48-50,54-73,75-81
@c P docs/TurnEvidence51.md 83-96
@d P docs/TurnEvidence51.md 117-142
@e P docs/TurnEvidence51.md 144-165

## Isolate direction choice from camera delay

REPORT.tower[a] During a fast seated turn in Lion’s Arch a tower disappeared at the outer edge of the right eye. It returned at rest at the same heading. Game-camera lag was about 41 degrees. Two retained directions gave poor coverage for that eye while the primary and rolling charges already totaled about 502 MiB.

MEASURE.reference[a] The 90 Hz simulator requested 1822 square eyes with ordinary rolling history. A 224 by 24 grid per eye in the middle of the image used independent slow worlds and neighboring columns to identify previously occupied locations. A slow control averaged .07 percent empty area. Fast turns peaked near 340 degrees per second.

MEASURE.match[a,b] Experiment 14 compared the original policy with revised charging and view selection. On the short arc, matching heading, turn direction and resolution reduced the weighted share of poses over one percent gaps from 14.03 to 6.68 percent. Adding signed-lag matching gave 11.86 to 6.49 percent. On the long arc the latter comparison gave 7.43 to 4.33.

LIMIT.weight[a,b] The balanced result includes low-lag poses excluded by the raw two-degree cutoff. Common-bin weight counts comparable observations. Consecutive observations are correlated. Transparent loss, wrong lighting and a solid but incorrect surface evade this depth-gap measure.

REPORT.counter[b,c] A placement page reduced uploads but added inconsistent coverage benefit beyond selection. Releasing light slots also gave no consistent gain. A second capture lane delivered more distinct worlds while increasing age. The separately sampled short-arc gap share rose from 17.52 to 26.35 percent, largely disappearing as a difference at similar signed lag.

## Distinguish affordable views from useful views

MEASURE.offer[d] In recordings made at 512 MiB, 704 single rejected offers among 2440 observed scene changes could individually fit at 768. The stronger return test found 4003 previously solid samples among 4577 confirmed empty ones in 148 matched pairs. None exceeded one percent previously solid loss in both eyes with space throughout. Ignoring later limits produced four larger examples.

MEASURE.control[e] A different replay used recorded transforms and charges with 72 generated panels and no sharing between views. Mean missing wall area fell from 3.45 to 1.63 to 1.34 percent at 512, 768 and 1024 MiB. Two left-eye wide-turn comparisons worsened at the highest limit. This controls content and loses the game's true sharing and visibility distribution.

CHECK.rerun[a,b,d,e] Repeat a return only when the earlier panel was actually visible and a budget refusal, poor selected direction or camera lag is recorded. Match signed lag and dimensions separately. A retained version with identical direction and depth that still vanishes shifts attention to identity, expiry or rejection.

OPEN.game[d,e] The single-offer calculation and panel control cannot give a live map recovery rate. That requires observations at the actual alternative allowance with later evictions included, plus an independent no-recording timing comparison.

# CASE-03 | A roof behind a wall is mistaken for a removed prop
> history | Amnoon palm emblem ceiling hidden-scenery occlusion still retirement pop | CASE-01 CASE-02 CASE-04 HIST-07 HIST-09 HIST-11
@a P docs/handover/FINDINGS.md 3-3,21-29
@b P tests/StillSceneryTests.cpp 334-337,345-380
@c P tests/StillScenery.h 107-141,155-194,204-217
@d P tests/NativeStereo.h 2960-2963,2990-2995,3133-3142
@e P docs/TurnEvidence51.md 130-142

## Establish that the same object disappeared

REPORT.loss[a] A simulated-headset survey near a gateway reported intermittent loss of a distant roof, tower and palm and a much nearer ceiling section. Some losses appeared near the middle of the view. Sky also appeared through an emblem. A moving frustum boundary alone was an insufficient description of the symptom.

MEASURE.count[a] One hundred pairs contained three roof transitions and one tower transition in one run. A separate log across 401 windows with missing still surfaces recorded 28 percent redrawn. This latter denominator included objects behind the viewer. It cannot be read as a fraction of visible landmarks preserved.

REPORT.setting[a] The investigators established that separate long-lived still storage was off in the affected configuration. Other retained views remained available. The records could not distinguish repeated-shape ambiguity, instance eligibility or exhaustion of the narrow draw allowance for the individual objects.

MEASURE.negative[a] A later night comparison enabled still retention. Of 392 admitted surfaces, 295 were retired as gone and 60 for space. The second comparison produced matching pictures, but none of the four runs reproduced the disappearing roof and palm. The first comparison also contained a world shift. This is weak evidence about visible benefit.

## A controlled difference between hidden and gone

INFER.cause[a,c,d] A center inside the desktop projection can lie behind a foreground occluder. Retiring on geometric exposure can therefore lose a surface that a displaced eye still sees. The historical proposal and the pinned exposure and inPicture branches describe a plausible mechanism. A counter naming retirement alone cannot identify the lost landmark.

CODE.fixture[b] behindWall establishes a yellow post, then omits it from incoming geometry while adding a nearer wall. The artificial side eye moves three metres. It also renders forward, then removes both objects. The comparison runs with hidden-scenery disabled and enabled, refreshing the source reference before each measured eye.

CHECK.oracle[b] The side view must first see more than twenty post pixels. Under occlusion the enabled case expects the initial count within three pixels and the disabled case expects none. Looking forward must reveal none through the wall. After actual removal, the side view must also lose the post. These are executable expectations.

CHECK.field[a,b,e] Revisit a reproducible disappearance with an earlier solid witness, matching eye poses and object labels before and after occlusion. Separate the uncovered eye from the source camera. A missing earlier copy falsifies premature retirement for that instance. A visible post through the wall falsifies the proposed depth protection.

OPEN.scope[a,b,c] General recovery for the reported roof, palm and ceiling remains unmeasured by this fixture. A useful rerun needs the original failure in its control and a real occluder versus an actual removal, with new-scene and repeated-pair results separated.

# CASE-04 | A stationary headset sees the whole world jump
> history | registration long-way wallTurn camera conflict projected world jump step feet | CASE-03 CASE-05 HIST-01 HIST-02 HIST-06 EYE-11
@a P docs/handover/FINDINGS.md 3-13
@b P docs/handover/finder.md 3-14,19-19
@c P docs/Quality51.md 1-3,32-41
@d P tests/RegistrationTests.cpp 1079-1109,1111-1127,1166-1208

## Locate the discontinuity in time and space

REPORT.event[a] The simulated gateway investigation found apparent movement of the entire scene during a turn, followed by a return toward its original place. The large events coincided with new game images and substantial movement of the game camera. Several runs contained none. The depth fit for the largest estimated displacement was poorly conditioned.

MEASURE.agreement[a] In one better constrained event the scene's own draw fit had 91 matches and measured .307 metre and .549 degree. An independent depth fit found .309 metre and .54 degree. The renderer reported refusal 3 and conflict. The game camera had moved 1.54 metres. Within a repeated game image the survey reported at most .001 metre of world movement.

INFER.cause[a,d] Agreement between depth and draw estimates supports a camera mismatch at the source boundary. A specific short-segment limit was the investigator's hypothesis. A refusal value and that distance alone do not establish which of several motion witnesses could have admitted the correct transform.

LIMIT.labels[c] Earlier recordings wrote the last completed ID during left-eye work. The quality review recovered the actual ID from a following consecutive record where possible. Across 27 archived clips and 1137 pairs all 321 observable camera changes agreed with the recovered boundary. Missing frames, terminal samples and long pauses remain ambiguous.

## Keep two repairs distinct

MEASURE.step[b] A separate investigation associated short report intervals with false leap classification and 17 to 23 centimetres of scene displacement. New worlds displaced over five centimetres went from 21 of 49, 11 of 47 and 21 of 39 to zero of 47, 46 and 40 respectively. That branch report describes focused checks and records no clear gain from the corresponding pose variant.

CODE.fixture[c,d] wallTurn reconstructs a stationary-player turn with 91 inliers. It expects the older rule to refuse without a step and the extended rule to accept a displacement between .30 and .31 metre. The original camera must remain intact and the player pivot unchanged. Companion tests vary support, roll, scale, displacement and position along the prior path.

CHECK.static[a,c,d] Establish landmarks at different depths away from characters. At fixed headset pose compare the last repeated pair, first new scene and next repeated pair. A common rigid offset with an independently measured camera disagreement supports registration. Movement on an unchanged world with stable source geometry instead warrants inspecting the eye placement and display path.

OPEN.boundary[a,b,c,d] The field comparisons and reconstructed wall case support different conditions. Neither establishes all large-turn cases resolved. Reopen when a verified scene boundary, actual camera movement, fit inliers and refusal are available together, or when the symptom persists inside a single world.

# CASE-05 | The runner jumps while the buildings stay steady
> history | player hop stride seat phase pose age lateral movement depth matched body | CASE-04 CASE-06 HIST-02 HIST-12 HIST-16 HIST-17
@a P docs/handover/FINDINGS.md 59-65
@b P docs/Quality51.md 1-3,28-41,49-56
@c P docs/Quality51.md 58-76
@d P docs/Quality51.md 78-91,153-156
@e P tests/PoseBlendTests.cpp 795-838,889-914

## Earlier attempts improved the wrong measurement

REPORT.motion[a] The early investigation separated uneven position reports from a body that continued moving on intervening game pictures. At a run the report could repeat, advance normally, then cover roughly two steps together. An apparent seat error measured from clothing could also reflect cloth movement.

MEASURE.reject[a] The camera-based experiment reduced large deviations in its source estimate from 64 to two percent, yet observed image scatter rose from 14.6 to 15.4 and 13.5 to 14.1 centimetres. Counts above ten centimetres went from eleven to ten and twelve to four. The required halving in both comparisons failed. The intervention was removed according to the handover.

MEASURE.control[a,b] Even unchanged controls produced counts from eleven to 29. Later, one joint-only trial reduced matched large shifts from 21 of 169 to four of 164. Visible depth changes fell from eighteen to ten, still short of halving. Separate smoothing reduced large changes at the cost of increasing mean pose age from about 30 to 51 ms in that comparison.

## Compare a local motion correction against actual eye depth

REPORT.method[b,c] The later quality review compared common displacement in several identified body draws with a separate visible-depth test across waist, chest and head. The rig also checked movement of the game camera from its matrices. Earlier settings-panel trials lacked concurrent native steering and cannot establish that interaction.

MEASURE.forward[c] During separate forward runs with a simulated head sweep, large matched draw shifts went from 37 of 157 to two of 162. Left-eye depth events went from 28 of 237 to one of 225. Mean pose age changed from 23.2 to 23.8 ms. The second run covered a different stretch of road with nearby players.

MEASURE.pan[d] During an additional simulated pan, forward large draw shifts went from 29 of 154 to zero of 169. Depth events went from 37 of 226 to zero of 215. The strafe contrast reversed direction and cannot serve as a same-direction pair. The injected pan bypassed physical grip interaction.

CODE.delay[c,e] A later revision addressed a 79.4 centimetre report following an earlier lead. strideLimits distinguishes repayment with corroboration from an identical large correction without a prior lead or with only one accessory. The quality review places that revision after its original live table.

CHECK.rerun[a,b,d,e] Alternate repeated runs at fixed travel direction and speed, including a stop. Measure the static world first. Compare fresh and carried body rows with independently visible torso depth, retained equipment, age and missing matches. Improved row timing with unchanged silhouette motion repeats the earlier negative result.

OPEN.absolute[c,d] Change counts cannot detect a constant offset. A physical headset comparison including simultaneous mouse steering and verified game-camera motion would address a different question from those simulated sweeps.

# CASE-06 | The headset updates while the player stands still
> history | character freeze hold pose timestamp completePlayer crowd PoseTwin joint certificate | CASE-05 CASE-07 HIST-13 HIST-14 HIST-15 HIST-16 HIST-17
@a P docs/Release5011.md 34-48
@b P docs/Release5012.md 1-13,15-36
@c P docs/Release5012.md 38-56,60-70
@d P docs/Animation.md 46-56,68-80
@e P docs/SceneIntake.md 589-619,628-665
@f P docs/SceneIntake.md 676-726

## Decide which clock stopped

REPORT.stall[a,b] The earlier symptom was a moving headset view with a player waiting for scenery. At 3036 square per eye the 0.9.50.6 headset record covered fifty movement windows. The medians were 24.70 stereo pairs and 10.16 observed character changes per second. The slowest window contained 38 withheld pose packets. It lacked individual hold duration.

REPORT.boundary[a,d] The historical review isolated opportunities at scene start, while unrelated resources were pending and at adoption. A protected pose copy, verified early group and link confirmation at handoff address different losses. A repeatedly bound fresh packet can have exactly the previous timestamp. Without a qualified group, the player's rate is unknown.

MEASURE.model[b] The 0.9.50.12 comparison used 268 by 240 software-rendered eyes with synthetic parts, simulated OpenXR and injected scene and pose delays. For eleven parts at 68 and 31 ms, observed changes rose from 5.08 to 20.30 per second against 0.9.50.6. Across measured scenarios holds reaching 200 ms fell from 250 to zero after warmup. Forty-one still reached 100 ms.

MEASURE.trade[b,c] In the crowded 400 and 60 ms stress case pose changes rose from 1.95 to 18.84 per second while pairs fell from 26.14 to 21.48. Six new-build warmup holds crossed 200 ms. Capping the game loop at ten Hz produced three measured holds reaching that threshold. Skipping older queued readbacks gave no consistent throughput benefit.

## A continuing pose clock can still lose interpolation

MEASURE.joint[e,f] In a separate hall test, two histories consumed matching inputs but only one rendered. The on-demand joint comparison reduced content-time steps differing by over 20 ms from 276 to 139 across 3216 matched pairs. Average lag behind the newest pose rose from 26.099 to 28.128 ms. New part arrivals coincided with three single-pair losses of smoothing.

LIMIT.control[e,f] Another run contained no relevant immutable rejection. Both histories stopped forty times. A later run reused 85 masks while workloads differed. Neither result estimates headset motion, visual accuracy or an isolated gain from mask reuse.

CHECK.rerun[c,d,e] Identify the longest individual hold as well as the slowest window. For that interval compare scene ID, grouped timestamps, submitted both-eye coverage, visible torso edges and delivery gaps. A changing coherent group with stationary pixels calls for a composition check. No new game posts points to supply.

OPEN.live[a,b,c,f] The injected delays combined independent observations. A fresh busy-map comparison needs actual per-packet timings, startup separated from steady motion and visible evidence from the same interval. A lower stop count alone cannot settle whether player motion improved.

# CASE-07 | A second body, separated clothing or a dashed outline
> history | duplicate avatar ghost gear spear dashes old pose cleanEdges attachment | CASE-05 CASE-06 CASE-09 CASE-11 HIST-13 HIST-18 LIT-06
@a P docs/Review49.md 330-342,346-354,356-366
@b P docs/Animation.md 46-56,58-66
@c P tests/PoseRecoveryTests.inl 298-344
@d P docs/handover/FINDINGS.md 3-3,36-45
@e P docs/LeafOcclusion.md 35-42,66-71

## Determine where the extra image first appears

MEASURE.parts[a] In a stationary simulated-headset capture, 263 scene samples each had seven nearby joint-driven draws sharing a source texture with three rewritten meshes. In 949 of 959 corresponding pairs a joint-driven piece used a pose sample. Its newest timestamp was typically 47 ms ahead of the scene. The rewritten pieces lacked that update path.

REPORT.identity[a,b] Private copies of one original texture view could differ in identity. A match against those copies could leave an attachment behind. The documented correction grouped original views within the scene and checked geometry. A nearby object can still qualify. A shared texture is insufficient evidence of a particular person's identity.

MEASURE.join[a] In the small synthetic hardware capture the original recorded zero joined groups in 254 pairs. The repeat recognized both pieces in 258 of 259. One pair remained unverified. These tests followed capture and submission. They did not test every source of a double image.

MEASURE.repair[a,b] Extending a separate synthetic test beyond mesh rendering reproduced insertion of the earlier body during gap recovery. Across sixteen 1973-square Radeon eye images old samples fell from 1277991 to zero. Overwritten current samples fell from 541094 to zero while all 99248 samples of a separate foreground object survived.

CODE.control[c] The mixed-resolution test reads native depth before and after repair and checks old color outside the mesh. Its control depends on cleanEdges. When that earlier protection already removes the ghost, disabling pose coverage alone need not reproduce it. The fixture also requires unchanged foreground and current counts.

## A dashed silhouette can have correct ground depth

MEASURE.fringe[d] The field survey found bright specks near the old outline at 2.3 percent against .3 percent elsewhere in two turns. One source frame with 4808 outlines showed a median six percent foreground color in the first ground pixel and one percent in the second. This provides a plausible mechanism for bright dashes even with correct background depth.

MEASURE.night[d,e] A night comparison in Lion’s Arch measured excess specks near the border above an adjacent strip. The two control rounds had .9 and 1.3 percentage points. With the edge change these became zero and .3. Faint remnants remained. Narrow real shadows and contaminated earlier observations warrant independent controls.

CHECK.localize[a,b,c,d] First inspect native depth and garment positions. Then compare output after repair and after lighting on the same pair. Separation already present before lighting implicates correspondence. A new old-depth body implicates recovery. Bright marks at unchanged ground depth call for source-mixture analysis.

OPEN.surface[d,e] The night comparison cannot establish daytime behavior on bright ground or dense foliage. Reopen with the same pair before and after each pass, including both renewed and cached light, if the silhouette persists despite coherent submitted groups.

# CASE-08 | Missing leaves behind the desktop character
> history | canopy forest cutout layout vertex field t3 transparent texels placement | CASE-01 CASE-09 CASE-10 CAP-01 EYE-04 FX-09
@a P docs/Review49.md 299-316,318-328
@b P docs/Review49.md 251-265
@c P docs/Review49.md 155-162
@d P tests/CanopyTests.inl 26-55,57-73,140-164,226-244

## A silhouette can originate before any lighting

REPORT.aperture[a] In Fixed Mode the eye can see a patch of tree hidden from the game camera by the character. The desktop depth for that ray belongs to the character. Moving the eye behind the obstruction requires another observation or the actual foliage geometry. Repainting the desktop color cannot reveal an unseen cutout.

MEASURE.layout[a] The earlier forest recording had 1036320 calls rejected at layout validation over 4292 captures. Three vertex and pixel shader pairs represented 900891 of them. The same families also reached the eyes through instancing. Counting by program alone cannot say which placements were missing.

REPORT.inputs[a,b] The review distinguishes one placement beside an ordinary draw, a varying second vertex stream and a texture read in the vertex stage. The last two can move geometry. Losing a varying second stream collapsed a panel to zero width in a controlled test. A valid diffuse image would not repair its placement.

## Preserve real openings and real foreground

CODE.fixture[d] CanopyTests constructs an artificial occluder and two panels whose shader reads an offset from a field at t3. The leaf texture includes transparent texels with nonzero color. Its pixel shader discards alpha below .5. One case removes the panels. Other cases restore them with instance data or a varying second stream.

MEASURE.result[a,b] Across 24 tilted eye images the omission control lost all 41035 newly exposed leaf samples. Both supported layouts retained them in the later controlled comparison. The earlier report also counted 263273 visible leaf samples retained outside the silhouette and 80070 true openings left clear. Software and Radeon counts agreed in that comparison.

LIMIT.exposure[a,b,c] Two initial simulator windows stopped before the forest. In a subsequent forest session the layout check rejected zero of 1048225 depth-tested world draws. Those programs reached both eyes through placement. The varying second stream did not appear. A texture-reading vertex program still had zero stereo submissions over 88592 opportunities in that sample.

REPORT.field[c] A separate hardware experiment reproduced 64 versions of an input byte for byte. A stereo test changed the field between draws and measured position and disparity. That exercise validates the proposed diagnostic distinction without identifying a particular live tree.

CHECK.retest[a,b,d] Use matched draws and poses. Omit and restore the candidate geometry before color fill. Compare both eyes' submission counts, native depth, newly exposed leaves, true sky gaps and existing foreground. Correct color over unchanged wrong depth fails the canopy test. A panel absent before layout inspection belongs in the source-visibility investigation.

OPEN.location[a,b,c] A useful field repeat requires positive evidence that the suspected input actually appears during the failure. Check a stationary tilt and a new scene with a changed field. Unchanged-program counts cannot distinguish stale deformation from an unsupported draw.

# CASE-09 | A palm leaves an inverted edge or cuts a word twice
> history | palm LeafOcclusion lettering shadow authored directions neutral fringe masks MixedPixels | CASE-07 CASE-08 CASE-10 EYE-09 FX-09 LIT-03 LIT-06
@a P docs/LeafOcclusion.md 3-14,16-48
@b P docs/LeafOcclusion.md 50-71
@c P docs/LeafOcclusion.md 73-102
@d P docs/LeafOcclusion.md 104-129
@e P docs/LeafOcclusion.md 131-162,164-175,184-190
@f P docs/RendererAudit5126.md 27-30

## Hold the leaf still and move the observer

REPORT.parallax[a] A palm between the game camera and player produced a useful occlusion test. Two simulated 1821-square eyes swept ten degrees of yaw and seven of pitch. In one Fixed view the eye center lay about six metres from the game camera. Orbit reduced the observed separation to about fourteen centimetres. Both could see different background patches through the leaves.

MEASURE.text[a,b] A name clipped once in the source could be clipped again by the eye. Moving only the original mask changed 9752 samples in the failing label test and zero under the revised choice. In 434 individual Fixed eye checks, passing label samples increased from 10666883 to 11222469. This aggregate does not count correctly placed glyphs.

MEASURE.normal[a,b,d] In one tilted view zero of 160203 confirmed palm samples had authored surface direction. In a later capture all 160130 did. Another loss appeared under full texture-page pressure. In three night runs the revised transfer path met 37920 distinct scene requests through reuse or transfer with peak transfer 3.48 MiB.

LIMIT.resources[d,f] These samples cover one place and different times. A separate integration report describes temporary busy constant buffers dropping authored normals. A missing direction can result from matching, readback or transfer even when depth and diffuse texture look right.

## Test mixed background color separately

MEASURE.wall[b,c] The synthetic wall has one-, two- and three-pixel leaf gaps. Changing just the rejected foreground fringe in the previous observation once shifted the wall by up to 72 channel levels. The revised check allows two. In the six-view recovered-map replay strong adjacent contrasts of at least 45 levels fell from 2058 to 764 among 74206 comparable pairs.

MEASURE.motion[c] That static comparison concealed a negative result. Without the extra maps, severe changes on newly exposed surfaces rose from 2760 to 2839. With the maps the corresponding count fell from 1988 to 1833. The two rows use different recordings. Only comparisons within one row hold the source inputs fixed.

REPORT.cost[e] Wider coverage weighting removed additional strong edges but increased measured two-eye lighting time. A narrower alternative left the same seven large night changes among 7297 newly exposed samples. Neither variant was retained in that report.

CHECK.repeat[a,b,d,e] At the same gap inspect the frond, a continuous wall behind it and an independently rendered name. Vary only prior fringe color. A wall change with stable eye depth implicates historical lighting. A word changing only with source masking isolates another route. A real blocker must still win.

OPEN.hardware[e,f] Recheck on a headset if the specific frond and target word are visible in both poses. Pre-HUD captures alone cannot validate lettering. Log direction availability and texture pressure alongside fresh versus reused lighting.

# CASE-10 | Grass flashes while the camera is stationary
> history | grass flicker blade contours slope wind reversal edge smoothing Fixed Orbit | CASE-08 CASE-09 CASE-11 FX-09 LIT-04 LIT-05 LIT-06 EYE-09
@a P docs/GlowAndGrass.md 1-7,19-27
@b P docs/GlowAndGrass.md 43-52
@c P docs/GlowAndGrass.md 54-67,69-82
@d P tests/LitStereoTests.cpp 5131-5153,5157-5175,5176-5212
@e P docs/Review49.md 742-744

## Measure a lighting change before temporal flicker

REPORT.origin[a,e] A Gendarran Fields comparison separated stationary grass flashes from glow near a wing and companion. Earlier grass studies had traded fewer large disagreements for more moderate ones. A one-pixel blade can cover a desktop sample while missing the eye sample, allowing repair to add a second blade over terrain.

REPORT.mechanisms[a] The review describes three independent interventions. Native coverage evidence protects thin edges, consistent gradients distinguish a slope from a peak, and optional smoothing shares a little light across a depth step followed by its reverse. The filter uses current-eye depth. A temporal comparison can change even without temporal filtering.

MEASURE.stable[b] Two moments about seven seconds apart shared 331761 Fixed samples with eye depth within .1 millimetre and unlit color within one code. Differences over 30 levels in any channel fell from 8487 to 4752 before filtering. The corresponding filtered counts fell from 8524 to 4044. In Orbit the filtered counts fell from 1813 to 318 on 58623 stable samples.

LIMIT.sample[a,b,c] Stable samples exclude some genuine motion. Including the entire Fixed patch changed the filtered comparison to 27486 versus 18513. Two observations cannot estimate flash frequency. The live comparison used 0.9.51.14 and an early 0.9.51.15 at 60 percent simulator scale. Final slope and dim-light refinements used replay.

## Require a reversal over new scenes

MEASURE.reversal[c] The live metric required opposite changes each over 28 green levels across three consecutive new scenes, still camera and 25 to 90 ms intervals. In Fixed the earlier 691 of 435420 reversals became 295 of 318816 and 325 of 262728. The corresponding Orbit rates were .122, .078 and .080 percent.

LIMIT.motion[c] Some packets were lost, the wind and light differed and an animated wing crossed a smaller crop. A separate replay found fewer severe errors adjacent to silhouettes, but exact silhouette errors in the development set rose from 87 to 93 on 20486 common samples. A better average can coexist with a worse tip.

CODE.fixture[d] contourCoverage sets separate reference and eye depths. It expects an existing displaced blade to remain single, a missing wire to return, a genuine empty pixel to fill and a two metre blocker to survive. Diagonal strands provide controls against only recognizing axis-aligned shapes.

CHECK.repeat[b,c,d] Separate new-scene reversals from same-scene pairs at unchanged eye pose. Compare raw material, native depth, repaired depth, unfiltered lighting and final edge smoothing. If the blade has already moved in raw data, do not assign that motion to repair. If terrain depth turns into a second blade, test the contour branch first.

OPEN.detail[b,c] A useful headset repeat must inspect high-contrast tips and blade softness as well as the count of reversals. Include matching clean scenery before and after a map transition and exclude the moving accessory from the crop.

# CASE-11 | A bright wing leaves a hollow copy on the ground
> history | OpticalHalo glow bloom wing companion light contamination parallax source depth | CASE-07 CASE-10 CASE-14 FX-02 FX-03 FX-04 LIT-06
@a P docs/GlowAndGrass.md 1-17,25-33
@b P docs/GlowAndGrass.md 35-41,69-82
@c P tests/LitStereoTests.cpp 3335-3366,3367-3388
@d P docs/RenderingReview.md 171-175

## Separate a luminous border from the emitter

REPORT.symptom[a] In the field comparison the wing and floating companion had pale hollow copies beyond them. The copy shifted relative to the object during head movement. A screen pixel can contain ground, foreground emission and light added outside the original effect. Removing only the effect contribution from a receiver can leave the luminous border at ground depth.

REPORT.remedy[a] The 0.9.51.15 review describes using verified foreground depth and increases in light after accounting for ground marks. Weighted depth moments estimate distance and ambiguity. Only positive excess outside the original effect moves. Both eyes share the scene measurement, then test visibility individually when adding the light back.

LIMIT.distinct[a,d] An earlier sparse upward view had no separate transparent surface submissions. A glow that first appears when those inputs disappear warrants inspecting layer capture. A hollow ground trace beside an already measured foreground effect instead tests the border estimate.

## Understand the denominator

MEASURE.controls[a] The study selected possible contaminated ground before consulting the replays. Each accepted case needed four or more unchanged controls with exactly matching source RGB and a narrow final-color spread. Only 43179 of 174655 candidates qualified. The target was estimated finished ground color before relocated glow returned to the eye.

MEASURE.error[b] At more than sixteen levels in any channel, errors fell from 894 to 160 on 16687 development samples and from 1531 to 226 on 26492 independent samples. The combined eight-level count fell from 8050 to 3080. Among matched samples 33 became worse, each by at most four levels.

MEASURE.preserve[b] Across 4152482 samples where the original transparent draw changed the image, receiver output remained identical in the compared replays. This constrains unintended alteration inside the effect. It cannot establish the correct destination, parallax or strength of the relocated border.

## Make a wrong depth observable

CODE.fixture[c] haloOwnership moves the eye by .24 metre each way. It distinguishes a wall shift of five pixels from an emitter shift of thirty. It expects the wall and dim exterior band to clear at wall depth, the emitter contribution to arrive at foreground depth and an unrelated bright patch and darkening to stay in place.

CHECK.negative[c] A closer blocker must prevent the addition. Repeat separation with empty verifying coverage after the valid case. The old observation must no longer shift light from the wall. A first pass that succeeds and a subsequent empty pass that still moves the halo point to stale evidence.

OPEN.overlap[a,b,c] Ambiguous depths, very dim sources and unmatched ground still lack a quantified field verdict. A useful repeat includes separated and overlapping emitters, a true shadow, one passing foreground blocker and both eye parallax paths under the same display curve.

# CASE-12 | A sunlit facade turns dark beyond the desktop image
> history | pyramid shade lamp baked light edgeProjection gloss sparkle wall boundary | LIT-03 LIT-04 LIT-07 LIT-08 LIT-09 CASE-13
@a P docs/handover/FINDINGS.md 15-19,31-34,47-56
@b P docs/handover/fixer2.md 15-18
@c P docs/Review49.md 129-154,496-514
@d P tests/LitStereoTests.cpp 1838-1878,1879-1907
@e P docs/RenderingReview.md 65-82

## Identify the boundary before naming the cause

REPORT.day[a] A hard dark region changed shape with each new game image. One brick sample shifted from RGB 121,107,84 in view to 72,71,69 when hidden. A daytime comparison over buildings at 120–300 metres recorded jump scores of .72 to 1.59 and .90 to 1.35 for the newer lighting. The switch attribution partly relied on run order after files were lost.

REPORT.night[a,b] The recorded lamp case was at night. The computed sum agreed out to 200 metres. In the band from 200 to 300 metres about 45 percent of sites were too dark by roughly 22,15,12 levels. The light-rest experiment did not cure distant darkening. Missing baked light is a candidate explanation. The note did not establish that cause for the daytime pyramid.

LIMIT.local[a,c] A wall at five metres also alternated between stone, blur and strong gloss under a separate switch combination. An earlier directional highlight correction reduced mean paving variation from 17.67 to 5.17 over 30430 positions on identical replay inputs. That test measured a view-dependent reflection. Neither observation identifies the cause of the distant defect.

## What a passing edge test would cover

REPORT.filter[c,e] Two earlier mechanisms moved a light boundary. Foreground posts could occupy the remaining samples near a corner. A grid could also take the fraction and cell from different origins and extend a narrow lit stripe too far. Repositioning taps and stabilizing the plane estimate address those sampling errors. A whole patch of unseen illumination still lacks direct evidence.

MEASURE.stripe[c] In the 0.9.49.32 review a controlled moving desktop camera reduced worst outside wall error from 106 to two and worst floor error from 69 to eight. On 138681 matching samples exposed by a second recorded view, mean largest channel error only fell from 42.20 to 40.10. One of eight directions regressed.

CODE.control[d] edgeProjection moves the lens in twelve steps over neutral geometry while both eyes check an off-axis plain area and a real stripe. Its acceptance bounds are 16 levels of plain error, twelve of temporal step and eight on the measured stripe. It supplies the luminance pattern itself.

CHECK.partition[a,c,d] For a fresh darkening, follow one facet with unchanged neutral material and depth through visible, edge and completely hidden intervals. A failure only on entry or exit implicates edge sampling. A broad deficit persisting well beyond the lens calls for comparison against measured incident and background light there.

OPEN.repeat[a,b,c] Daylight measurements with matched camera, light payload and material on the same distant surface could separate a missing contribution from an overestimated shadow. Compare the first pair of each scene and the later held pairs independently. Repeating a synthetic stripe alone cannot close this question.

# CASE-13 | A cached wall changes brightness on a later pair
> history | half estimates kept picture history exact earlier pose lighting reuse scenery automatic | LIT-10 LIT-11 CASE-10 CASE-12 TIME-01
@a P docs/handover/RELEASE-0.9.51.6.md 4-5,17
@b P docs/handover/fixer2.md 6-20,34-47
@c P docs/SceneryTiming.md 50-65,84-88,100-104
@d P docs/SparseLighting.md 3-22,25-32,36-53
@e P docs/RendererAudit5126.md 33

## Three different things kept between renders

REPORT.estimate[a,b] A half-size estimate supplies illumination where the desktop image lacks it. In a stationary night test it reduced the lighting time from 5.85 to 4.67 ms per stereo pair. Rebuilding after three centimetres still affected 96 to 97 percent of later pairs while running in the cited recordings. Increasing the permitted movement changes that population.

REPORT.picture[a,b] The release planning note excluded a trial that kept a finished picture because of a sun and shade fault on turns. The investigator subsequently attributed much of the failure to the comparison tool. Its approximate earlier picture was half a pixel out. The corrected tool no longer showed increasing error with turn angle.

MEASURE.corrected[b] With exact earlier images the fraction over eight levels fell from 45.5 to .8 percent in one particularly bad region. The dragon case stayed at about 11.5 percent. The timing runs preceded the correction or other changes to estimation. They cannot establish a combined saving or eliminate shimmer across several later pairs.

LIMIT.schedule[e] A separate scheduling fault in optional lighting history wrote both eyes on the first pair with some large scene identifiers. A focused check recovered the stagger by matching identifier widths. Both eyes can still update together after missing a scene. This timing distinction alone says nothing about color correctness.

## Keep the reference and the workload honest

MEASURE.surface[c] A later controlled comparison of surface reuse against an ordinary redraw of the same input sampled 89 eyes. Median mean largest channel error was .96 of 255 before effects. The median proportion above twenty levels was .012 percent. A single pixel could differ by 118. Thin branches can be objectionable despite a low aggregate.

MEASURE.cost[c] Unmoved repeats saved 57–69 percent of the measured lighting pass in four recorded scenes. Storing the first pair cost .16–.37 ms. On a slight forest turn and a twenty centimetre gate step lighting took 7.3 and 8.5 percent longer respectively. Automatic cost sampling cannot judge visibility of a defect.

LIMIT.alternate[d] A distinct partial lighting experiment required an unchanged view. Only 617 of 4324 pairs naturally matched. Tracking distant reads raised the estimated break-even fraction to about 31 percent on crossing edits. Forced camera matches and exact color in isolated fixtures cannot make such matches common in play.

CHECK.compare[b,c] Compare each eye against its own fresh redraw with identical camera, timestamps, inputs and exposure. Divide by first, eligible later, refused later and first after expiry. A difference already present in the fresh image belongs upstream of reuse. A difference tied to one retained footprint warrants checking its material and depth neighborhood.

OPEN.repeat[b,c] Wide turns with moving figures and repeated gentle motion over thin leaves still need a physical display comparison. Preserve camera identity separately from scene number. Count first-pair cost, fallback fraction, eye differences and the longest consecutive run of bad pixels at a fixed surface.

# CASE-14 | An upward glow or a black shape follows the skyline
> history | sparse sky glow outline silhouette aperture chasm far depth tree | CASE-08 CASE-11 CASE-15 FX-01 LIT-12 LIT-13
@a P docs/RenderingReview.md 171-186
@b P docs/Release5014.md 39-47,51-61
@c P tests/LitStereoTests.cpp 4852-4863
@d P tests/SkySteadyTests.inl 837-873
@e P docs/Sky.md 3-9,16-20

## First ask which input exists

REPORT.sparse[a] Two early headset looks upward had 29 and 17 input meshes. Single-threaded capture had required 32 staged solids. The before and after pictures matched and no separate transparent draws arrived. The finished glow could enter the sky. Looking up can change the available evidence abruptly even on an otherwise static map.

REPORT.retry[a] After switching to actual target and state checks following opaque geometry, a headset test near +46 and +55 degrees submitted 18 and 14 surfaces. The large glow was absent from both eye recordings. Locations differed and only the capture change had this trial. Combining it with the later sky work lacks that same direct observation.

MEASURE.outline[a,e] An angular color average normalized by measured coverage reduced sharp changes around desktop foreground outlines in two upward replays from 31681 to six. Near the camera boundary the count fell from 3509 to zero. This counted clear rays above the horizon with a local three by three range above twelve levels. Real clouds can contribute.

LIMIT.persistent[a] In a separate daylight replay the proportion of matching sky directions changing by over sixteen levels remained .50 percent over 530994 samples. The geometry rate stayed 4.64 percent. Reducing a local seam did not eliminate general daylight variation.

## Sky can also be visible downward

REPORT.chasm[b] At a floating island a close obstruction could hide the entire far half of the projected search line. The eye looked past it below the horizon. A second search on a 64 by 40 coverage field tested nearer evidence while avoiding the shared convergence point.

MEASURE.replay[b] On the full-color left input, 551672 empty black recovery pixels became zero. All 4897037 finite-depth pixels kept their RGB and every depth was unchanged. The right-eye comparison used an empty target and the recorded transform. It tested directional support without the full right intermediate color reconstruction.

LIMIT.none[b] Of 942102 unresolved rays across 154 eyes after the change, 942098 came from a single pair without any far source depth. Archived finished images did not show matching holes there. The single-frame aperture probe deliberately excluded retained sky.

CHECK.exclude[b,c,d] Require sky behind the displaced foreground strip in both views and keep finite depth when reinserted. Repeat over a chasm and in an enclosed room. A fix painting the room below the horizon also fails. Check fresh source coverage before enabling retained observations.

OPEN.retest[a,b,e] The discriminating field case is a sparse, steep look with a nearby occluder, simultaneous layer evidence and both full eye intermediates. Split unsupported directions, pre-existing foreground glow and later grading before attributing a halo to sky memory.

# CASE-15 | A crescent becomes a square or an even sky pulses
> history | night moon spill variance age exposure sRGB curve finished sky quantization | CASE-14 LIT-12 LIT-13 FX-02 EYE-09
@a P docs/Quality51.md 43-47,121-125,143-149
@b P docs/Sky.md 11-20
@c P tests/SkySteadyTests.inl 572-610
@d P tests/SkySteadyTests.inl 399-419,456-487
@e P docs/handover/fixer2.md 15-18

## Check location and shape separately

REPORT.location[b] An early test rotated a source screenshot through 90 degrees and moved six metres under a synthetic depth mask. The 19372-pixel crescent region retained its direction in both eyes at 64 mm separation. That establishes a useful coordinate control. It lacks the changing exposure and partial support of a continuous session.

REPORT.shape[a] A later night sequence observed a small crescent while looking up. After the source looked down the headset could still see that part of the sky. The feature spread over a square. A rule intended to recover broad sky regions had propagated compact light across a coarse texel.

REPORT.filter[a] The proposed remedy recorded brightness variance and its relation to age. An abrupt local contrast feature and an exposure step between older and newer measurements can have similar mean brightness. Filtering them identically loses either detail or continuity. A dark image already present after effect separation needs a different investigation.

MEASURE.spill[a] Of 1418 bright reference samples in a two-view replay, 1263 survived before and all survived afterward. Surrounding samples above the spill threshold fell from 13560 of 137261 to 86. The original continuous session looked worse than the replay baseline. Its full history is missing from that comparison.

CODE.bounds[c] skyBeyondTheLens tests both a lowered camera edge and a half turn. Within a 110 by 110 box it counts fresh green above 164 as reference, retained green above 125 as a match and fresh below 40 followed by above 55 as spill. It requires at least 95 percent retained and fewer than twenty spills in this synthetic fixture.

## Check brightness without feature motion

REPORT.rounding[a,e] A full hardware exposure run produced a two-code step where software stayed within one. The candidate restored discrete source values only on unfiltered eight-bit sRGB reads, retained interpolation and floating inputs elsewhere and rounded at the destination. The reported maximum finished sky step became one at night and zero by day. The handover itself distinguished recorded evidence from the investigator's live experience.

CODE.control[d] skyUnderACurve compares a separate curve per scene, a following curve and retained finished sky. It requires the baseline to show at least three units of change. For the last path the largest change must be at most one and at most thirty percent of baseline. A quiet control cannot validate this remedy.

CHECK.order[a,c,d] Follow the same angular patch through a day and night exposure sweep. Compare shape, background and temporal step before and after display conversion. An unchanged footprint with whole-patch changes after conversion implicates brightness treatment. Growth around a stationary center already present in the retained sky implicates reconstruction.

OPEN.continuous[a,b] A convincing repeat needs continuous aging, a thin moving foreground, both eyes, partial lens crossings and a known unobserved region. A full test suite passed in a build whose night run still revealed the square. Test totals cannot substitute for these conditions.

# CASE-16 | Glass erases a lit pool or a particle fades out
> history | scene color refraction Forge crystal glass slot depth soft particle reset | FX-01 FX-02 FX-05 FX-06 CASE-11 CASE-17
@a P docs/RenderingReview.md 298-308,312-318,324-330
@b P docs/Review49.md 746-754
@c P docs/Review49.md 756-770
@d P docs/SessionRecovery.md 83-87

## Before changing the blend equation

REPORT.start[a] A plaza trace had one early blend followed by more than 500 depth-writing draws. Subtraction from that unfinished background produced sky-colored silhouettes. The historical capture retired an early list and its associated depth and texture lookups after a resumed run of 32 qualifying writes. Short runs remained a blind spot.

REPORT.version[a,b] A later Forge trace showed a different failure. Refraction could replace a luminous pool with its own earlier background and leave a floating crystal dark. The source texture kept its identity while its contents changed between groups. One frozen eye copy could be correct for the first reader and wrong for the next.

REPORT.measure[b] The revision compared eight rows of the actual input, versioned the ordered readers and rebuilt the background in each eye at a version boundary. Its limits included 127 readers, 16 MiB staging and four retained versions. A tiny change between sampled rows or an unavailable staging read could preserve old content.

MEASURE.reset[b] On sixteen diagnostic scanlines the problematic pool draw reset 1391 changed pixels. Across all background readers the Fixed Mode reset count fell from 1567 to zero. A separate Orbit comparison went from 28 to zero. Both eyes showed the illuminated objects. Variation in foreground and time of day and the possibility of legitimate resets limit interpretation.

## A draw may survive while its samples disappear

REPORT.distance[c] At a camera displacement over thirteen metres, a particle vertex could still express distance from the source while sampling a distance measured from the eye. The late pass reconstructed the eye-visible receiver along the game forward axis. Occlusion continued to use eye depth.

MEASURE.same[c] With the same 127 draws in the same order, changing only distance input restored 285 and 306 changed samples in two refractive draws and 1342 in one particle draw from zero. Sampling used sixteen rows and a threshold above eight levels. Restored contribution cannot prove correct opacity. A partly missing player also lacked mesh coverage independently.

LIMIT.brightness[c] A separate matched-sky test reduced differences over eight levels from 473640 to six on 476997 supported samples. It estimated the missing background brightness under effects. Neither draw order nor particle visibility follows from that result.

CHECK.isolate[a,b,c,d] Freeze camera, input order and depth. Change only background version, then only the distance field. The former should affect readers after refresh. The latter should change fades where depth comparisons matter. Include back and front layers around a refractive sheet to detect a hole disguised as a blend.

OPEN.overlap[a,b,c] Revisit when a rapid sequence contains a small refresh entirely between sampled rows or overlapping native and recovered effects. Compare both eye backgrounds at every reader and count valid visible samples independently of resets. An isolated bright pool is insufficient evidence for that stack.

# CASE-17 | A river reflection slides or cracks on a lean
> history | water reflection tilted bank parallax crack visibility predicate wave mirror | FX-05 FX-06 FX-07 CASE-16
@a P docs/RenderingReview.md 136-169
@b P docs/RenderingReview.md 86-114
@c P docs/Release5013.md 36-40,91-104
@d P docs/SessionRecovery.md 83-87

## Separate image motion from sheet coverage

REPORT.direction[a] Rotation-only lookup gives a wall the same angular response as a far cloud. A sideways lean should move the wall relative to the cloud. The historical depth-guided route mirrored current opaque geometry across a horizontal sea plane and supplied each eye with its own reprojected color. It assumed the camera was over fifteen centimetres above the plane.

MEASURE.marker[a] For synthetic markers at six and eighteen metres, mean position error across 76 observations fell from 7.236 to .016 pixels. A flat lake case including the water mesh and separate color, depth and reflection inputs had a maximum error of .256 pixels over 26 eye views. Neither test contains a hidden real shoreline.

MEASURE.river[a] In two recorded views, changes over sixteen levels between adjacent poses fell from 6.82 to .33 percent on the bridge and from 8.61 to .98 percent at wide offset. Those recordings had undergone the old angular conversion. The comparison inverted it and estimated reflection depth from visible geometry. It ended before wave distortion.

## A second failure survived the translation correction

REPORT.slope[b] Projecting a sample as a screen-parallel patch can open cracks between adjacent points on a slope. A background search can then rediscover the same tilted surface. Estimating the screen-space gradient of reciprocal axial distance lets coverage, intersection and filtering follow the same plane.

MEASURE.planes[b] A 17-pose sweep over eight analytic planes reduced 17940 interior misses to zero out of 1560549. Wrong background samples went from 429 to zero of 3614. A two-texel edge margin was excluded. Unfiltered wide-offset disagreement with original color actually rose from 3.74 to 3.83 percent in recorded views.

MEASURE.visibility[b] Removing points possibly behind foreground reduced the latter comparison from .73 to .68 percent on 352873 remaining samples. That mask estimated visibility from a three-pixel neighborhood and 2.5 percent separation. Preserve both denominators when interpreting the conflicting directions of change.

LIMIT.other[c,d] A later hidden-water predicate matched color and depth on 42 comparisons, including an edge visible to only one eye. Software statistics still reported hidden work. A separate transparent sheet fixture allowed neighboring coverage on 394 raster-edge samples of 368616. Those checks constrain skipped work and layer count independently of reflected radiance.

CHECK.distinguish[a,b,c] On a repeat, inspect the raw mirror, measured guide, projected mirror and shaded sheet at one pose. Repeat a lean and a pure turn. A gap already inside a projected sloping bank points to coverage. An intact projected image followed by a missing surface directs attention to passes and occlusion.

OPEN.water[a,b] Live waves, high pools, submerged views and a thin far shore hidden behind moving foliage remain distinct cases. A direct mirror-depth observation and final eyes through the same lean could resolve the uncertainty left by the reconstructed guide.

# CASE-18 | A ground ring flashes off in both eyes together
> history | ground marks Market Waypoint overlapping capture ring lane short particle stale expiration | FX-04 FX-08 FX-10 CAP-01 TIME-01 CASE-10
@a P docs/GroundEffects.md 3-23,25-27,36-38
@b P tests/CapturePipelineTests.cpp 358-395
@c P tests/OverlayTests.cpp 284-306
@d P docs/SceneryTiming.md 56-60
@e P docs/PairOverlap.md 428-443,470-476
@f P docs/EffectScatter.md 3-23,30-45

## Locate the first absent observation

REPORT.symptom[a] The rotating blue mark near Market Waypoint remained visible on the monitor while it vanished simultaneously from both eyes. Ground and grass could remain stable. A mark changes existing surface color. Its absence need not remove a triangle or create a depth gap.

REPORT.cause[a] CaptureRing inherited a ground observation method addressing the first buffer even as the second recorded the next scene. Other scene data reached the correct buffer. The documented change routed observations through the recording owner and used private inheritance so omitted forwarding becomes a build failure.

MEASURE.before[a] In the live game with a 60 percent simulated headset, both ground draws appeared in 214 of 214 scenes on the first buffer and zero of 188 on the second. Of 200 inspected stereo pairs, 102 lacked the mark in both eyes. No pair lost only one eye. Scene and pair counts cover different populations.

MEASURE.after[a] Stationary and small-motion trials after the change reported complete first and second draws on both buffers, including 216 of 216 and 141 of 141 scenes on the second. Neither 200-pair sample lost the mark. The region test checks presence. It cannot establish exact phase, color or behavior of every skill.

## Forbid the convenient false repair

CODE.fixture[b] The overlapping test assigns distinct colors, expects two and three draws across one and two runs, and checks two copies per run. The second run after a particle must remain isolated. On reuse of the second lane with an empty scene, both counts must be zero. Retaining the old mark to hide a miss violates expiration.

CODE.reject[c] Another fixture withholds the scene depth input and expects a DepthInput refusal. Supplying the depth texture and substituting a full-screen vertex program must still fail as Vertex. Missing proof and routing a valid mark to the wrong buffer need separate denominators.

LIMIT.transient[d,e,f] A scheduling study reported one skipped intermediate identifier in the control and eleven in its trial. This cannot count missed skills. Some short effects can sample intervening frames. A separate effects search comparison matched over 253 million recorded pixels on each device, using relatively sparse inputs. A missing source event never reaches that search.

CHECK.partition[a,b,d] Compare desktop presence, owner lane, run counts, scene adoption and each eye region. Retain one repeated scene and a later genuinely empty observation. A fresh presence alternating by lane implicates capture. A stale ring surviving the empty refresh implicates age or ownership. One-eye loss with valid shared inputs requires an occlusion check.

OPEN.combat[a,d,e] A useful extension is a known short event beginning and ending between full captures with and without overlap. Require time-aligned source evidence and count both disappearance and ghost persistence. The fixed waypoint framing and minimum draw count cannot classify an arbitrary combat shot.

# CASE-19 | A quiet segment still gives only twelve serial steps per second
> history | H026 physical runtime owner headset eleven slow 3036 fixed 1043 log missing breath map focus | CASE-20 FAULT-01 EXP-01 EXP-04 USER-11 TIME-01

@a E H026
@b P src/Addon.cpp 846-863,1464-1471,1487-1492,2368-2379
@c P src/Session.cpp 2258-2273,2281-2298
@d P src/WorldThread.h 138-149
@e P src/PerfMonitor.h 24-63
@f P src/FocusReport.h 11-27
@g B src/Session.cpp 2271-2285
@h B src/Addon.cpp 866-884
@i E X014

## Establish the observation before explaining it

RECORD.custody[a] Two adjoining byte ranges identify the earlier log prefix and the observed session. The combined file also survives as an exact prefix of the next timing archive. The reader checks both hashes, product startup, a single 3,036 × 3,036 per-eye 100% activation, map samples and interruption order before emitting a redacted record. The archive name of the following session does not identify the application that wrote the prefix.

MEASURE.signals[a] Thirty-four cone reports say map 1043. One reports zero while focus is elsewhere. There are 37 Fixed Mode reports across the query envelope. This observation does not establish the behavior of a particular city, encounter, other headset or different mode. Count the clock domains independently.

MEASURE.whole[a,b,c] Thirty-five Geometry lines advance from 90 to 4,106 in 342.688 wall seconds, or 11.7191 serial steps/s. Independently 35 XR marks span 340.031 tick seconds. They add 29,333 nonempty frames and 29,064 projection pairs, or 86.2657 and 85.4746/s. The extra 269 frames are one reason to keep two numerators. The windows overlap but their edges differ.

## Isolate the interruption

MEASURE.split[a] Links zero through eight give 913 steps in 80.288 s, or 11.3716/s. Two focus returns occurred. A world-map suspension and resume occurred before sample nine. From nine to 34, without those logged transitions, 2,987 steps in 250.945 s give 11.9030/s. The remaining segment itself divides into 11.3301 and 12.4321/s at sample 21. This symptom survives excluding the observed interruptions.

MEASURE.pixels[a,b,c] Over corresponding XR marks nine through 34, nonempty frames and projection pairs both advance by 21,581 in 250.031 tick seconds. The pixel counter gains 397,836,929,952, exactly 21,581 × 2 × 3,036². This constrains the submitted area. It cannot establish internal world scale, time spent in shaders, display completion or eye visibility.

## What the owner saw and what the log retained

CODE.footer[b,c,d,e] The footer uses differences of successful scene-change counts between retained marks. The Geometry line logs a matching published surface serial after a coverage delay. A later serial can replace a never-selected serial. A running sum of serial steps can exceed the number of changes seen. A lower bound on steps cannot be advertised as a lower bound on presentation.

LIMIT.focus[b,d,f] The focus-return message labels a difference between two shown serials as new scenes. That line cannot restore the missing intermediate observations. The first baseline can occur after the interruption began.

CHECK.next[a,g,h,i] Use the later world's cumulative selection and view totals on a single matched route. Compare the time charged per interval with duration and pressure share before attributing the bottleneck. Require a separate GPU completion observation. Neither the rough agreement here nor the validation in X014 proves on-time display.

# CASE-20 | When the sparse Geometry counter is usable
> history | calibration serial X014 sdScene validation bounded error selected changes sparse clock drift skips | CASE-19 LAB-01 EXP-03 FAULT-01 TIME-01

@a E X014
@b E H026
@c B tests/ActorDelta.h 17-29
@d B tools/BenchScore.py 106-140
@e P src/Addon.cpp 1464-1470,1487-1492
@f P src/WorldThread.h 144-149
@g P src/Session.cpp 2264-2273
@h B src/Session.cpp 2271-2285

## Cross-check instead of trusting an identifier

RECORD.route[a,c,d] Fourteen saved takes qualify for this particular comparison. Six come from delta83, four from delta92 and four from delta93. Each is a strict simulated clock at 3,036 square. Each contributes a single interval between consecutive in-take Geometry messages. The paired timing column sdScene is a sequence member alongside generation, publication, pickup and joining stamps.

CHECK.conditions[a,c,d] Require a complete nonnegative segment after warmup, ascending time, populated identifiers, matching scene and sdScene, projection through the geometry route and pressure level one or two in every compared row. A higher level dominating does not mean it was constant. An invalid interior row invalidates the comparison. Do not quietly interpolate it.

CODE.readout[e,f,g] The asynchronous surface report, current shown serial and completed application picture are three different observations. The sparse line requires a current report match. The successful scene counter requires a changed nonzero value within the projected route. An interval ending on a completed but unselected world may not show that world's identifier.

## Join two time axes conservatively

MEASURE.edges[a] The initial correspondence estimates zero from the retained file's write time less its final elapsed second stamp. The archive records that offset relative to its own first recognized log line. A later copy with changed filesystem metadata can therefore be verified. The procedure does not prove when a log line reached disk relative to a GPU event.

MATH.window[a] For open interval (a, z), count a transition only if both consecutive rows are inside it. The first observed row is a baseline. Separately count skipped positive identifiers as the excess over one in each forward step. Compare total transitions with the serial delta using the exact duration of that take's interval. No averaging of incompatible endpoint seconds.

MEASURE.result[a] Eleven comparisons agree exactly. In delta83 takes one and five and delta93 take three the sparse count exceeds the dense count by one. The maximum absolute rate discrepancy in this selection is below 0.1001/s. None of these windows skips a positive identifier in the dense trace.

MEASURE.shifts[a] Shift the window by one, two and three nominal 90 Hz periods each way. Separately repeat with offsets inferred by aligning nearby application tick reports to the submit clock. All these alternative counts remain within one of the serial difference. Agreement under those shifts is a sensitivity test. The counter origins do not become interchangeable.

## Stop at the scope boundary

LIMIT.transfer[a,b,h] No empirical universal error bound follows. A different schedule could obsolete multiple built sequences per display. A visit boundary can reset the sequence. Another compositor can present frames differently. Prefer the later selected-scene counter when available. Use this historical estimate only to constrain explanations of the old report and retain both failure examples and the clean calibration.

# CASE-21 | Slow views hidden by filtering display-period changes
> history | cadence True VR FPS slowdown transitions head pacing missed periods coverage playtest timing | TIME-01 TIME-02 CASE-19 CASE-20 EXP-10 USER-11 ENV-06
@a G31 tools/PlaytestTiming.py 19-32,62-115,144-221,295-334
@b G31 tools/TestPlaytestTiming.py 24-73
@c G30 src/Addon.cpp 853-896
@d G31 src/Addon.cpp 853-896
@e G31 src/Session.cpp 2378-2428
@f E P30A
@g G31 docs/Control31.md 20-40,73-108
@h G31 docs/HeadsetPressure27.md 1-26

## What a report represents

CODE.denominator[c,e] A presented stereo pair can reuse world content. The game emits cumulative world views, fresh work, distinct shown scene changes, view age sum and missed steps alongside projection counters. Use differences of those totals and their own monotonic stamp. A rate from the last visible geometry identifier can include captures that never made either eye.

CODE.separate[a,b,d,e] The strict segments require unchanged period and dimensions. The optional cadence report keeps intervals with a changed period when both reports pass state, focus, dimensions, counter and pixel checks. G31 also logs menu and travel presentations separately. Reject such an interval from cadence if that counter changes. Earlier reports lack the extra safeguard.

CHECK.equivalence[a,b,f] On the same ordinary log prefix compare the strict rows and summary to G30. Require identical results. Inject decreasing counters, an unreadable sample, an eye-size change and focus loss around a period crossing. A stable comparison must not silently widen to include these observations.

## Observed lower tail

MEASURE.scope[f,g] One G30 Fixed playtest at 3036 by 3036 per eye yielded 41 usable intervals across seven stretches. The strict output kept 29 of them. These are the selected foreground portions ending at the first switch to Depth. The periods are runtime end samples. Neither endpoint guarantees an uninterrupted cadence in between.

MEASURE.same[f] Across 290.110 seconds with matching endpoint periods the player reported 24,027 pairs, 4,498 fresh renders and 4,435 scene advances. That is 82.82 pairs and 15.29 distinct scenes per second. The mean world age weighted by views was 183.50 ms. The strongest work reduction covered 91.71 percent of views.

MEASURE.cross[f] The twelve changing-period intervals covered 120.047 seconds with 6,536 pairs, 1,285 fresh renders and 1,226 distinct scene changes. That is 54.45 pairs and 10.21 scenes per second. Age reached 265.86 ms on the same basis. The strongest reduction applied throughout those views. The two groups cover different moments.

MATH.samples[f] The medians of the end-sampled requested interval divided by measured span were 2.05 and 2.21. Pair numerators with the span from the same report before taking the median. Neither number is a per-frame timeline or the fraction of time that a new picture actually waited for permission.

OPEN.pressure[f,g,h] Preserve the slow intervals for a matched follow-up. Distinguish work ready before admission from a card still busy when the next head update is due. Verify completion and start times, head misses, age, scene advancement and rendering agreement on identical motion. A higher world rate at the cost of head continuity is a failure. This launch alone cannot attribute a regression to a setting or version.
