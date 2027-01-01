# USER-01 | Which profile did the player actually load?
> player | settings.ini settings.txt windows.ini migration defaults v3 profile | USER-02 USER-03 USER-06 USER-08 BOOT-05 IO-05
@a P CMakeLists.txt 173-187
@b P src/host/Host.cpp 109-120,141-145,239-245,488-502
@c P src/Addon.cpp 2672-2699,2714-2723
@d P src/Settings.h 31-50,75-87,97-105,130-140
@e P src/Settings.cpp 98-121,231-262,263-329,330-343
@f P tests/EyeResolutionTests.cpp 563-590,628-638,644-668
@g P src/Settings.cpp 168-172,198-206
@h P src/HudPlacement.h 14-21

## Establish the host and folder before comparing defaults

CODE.scope[a,b,c] The standalone player builds GW2VRCore with the lab renderer and player menu. Its path callback places the GW2VR add-on directory under the game directory's addons folder. The resulting player profile is addons/GW2VR/settings.ini. The lookup contains no character, account, monitor or headset identity. Different characters using that game installation therefore resolve the same path.

CODE.separate[b,c] ImGui receives windows.ini under the host files directory for window state. GoodRender receives its own runtime/GoodRender path under those files. Neither is a fallback for player settings. An empty add-on path leaves the settings destination unset. Directory creation errors or exceptions set saveError.

CODE.first[c,d,e] Before loading, the player sets immersive true, lockHeading and desk false and renderScale 0.70. A stored profile replaces this object. Parsing starts from Settings defaults including immersive false, desk true and renderScale 0.80. Thus an absent profile and a header-only profile can produce different values. Both start with mode two, True VR Fixed, unless overridden.

CODE.order[c,e] The existence of any settings.ini, settings.ini.bak or settings.txt triggers loading. A first whitespace-delimited word exactly equal to gw2vr selects the primary, then the backup in that order. Otherwise the reader tries settings.txt, including the keyed format. A valid header with damaged fields still wins over an intact backup. An unusable positional file can return plain defaults.

## Positional formats migrate only in the old path

CODE.versions[e,g] Positional versions one through three require screen dimensions and cursor, stereo, strength and focus. Version two adds immersive, worldScale, renderScale and hud. Three also requires lockHeading and surround. Optional groups continue through desk, camera, pointer, layout, keyboard and motion. A missing late group can leave earlier choices intact. Origin two implies Orbit. Other values imply Fixed and obsolete origins normalize to zero.

CODE.migration[c,e] Without a layout revision, the exact old combination of size 100, skill drop 58.5 and curvature 100 becomes the new drop and curvature. Custom combinations survive. The player's Upgrade policy caps positional nonimmersive renderScale at 0.65. Keyed profiles bypass both migrations even under settings.txt or in a backup.

MATH.example[e,f,h] A positional preset with size 100 and that old pair now shows 51.5 degrees and 40 percent. Changing size alone to 95 retains 58.5 degrees and 100 percent. Saving the old values deliberately in the current keyed format should also retain them on the next read.

CHECK.matrix[c,e,f] In isolated test directories compare absence, a header only, a corrupt header with keyed backup and a nonimmersive version-two screen preset at 0.80. Expect player startup scales 0.70, 0.80, the backup value and 0.65 respectively. Calling Settings::load directly on the empty directory omits the player's preload overrides. Compare the object immediately after load before launch changes immersive.

# USER-02 | What saves, what resets and what survives an error
> player | saveError Restore defaults backup parser unknown key temporary write | USER-01 USER-05 USER-13 USER-16 LIFE-10 IO-06
@a P src/Settings.cpp 15-61,62-97,98-121,345-364
@b P src/Addon.cpp 516-520,556-599,1661-1662,2336-2341
@c P src/Addon.cpp 2081-2092,2771-2775,2789-2794,2810-2819
@d P src/VrMenu.cpp 305-316,375-381,927-934
@e P src/host/Host.cpp 407-429
@f P src/Settings.h 31-50,82-98,105-128
@g P tests/EyeResolutionTests.cpp 581-590,628-641,725-731
@h P tests/UxTests.cpp 398-405

## Read a keyed file one field at a time

CODE.format[a] The writer emits gw2vr 4 and a fixed list of case-sensitive keys. The reader checks the first word and discards the header line without enforcing a version number. It skips lines longer than 512 bytes or lacking an equals sign. Only the first equals splits a pair. Spaces, tabs and carriage returns trim off the ends.

CODE.types[a] Boolean values must be exactly 0 or 1. Numeric values need complete conversion, with finite floats. Failed assignment leaves the field as it was. A later valid duplicate replaces the earlier value. Clamping happens after reading the whole file. Thus a malformed duplicate can preserve an earlier assignment whereas an out-of-range number can replace it and then be normalized.

CODE.extra[a,f] Up to 256 unknown nonempty keys survive and are appended after the known list. The retired menus key and seat. prefix are discarded. Comments and original formatting are not reconstructed. keyboardLay, demo and staticSource are absent from the field registry. A transient controller-placement request does not become an instruction to repeat it next session.

## The live change precedes the write

CODE.apply[b,c] A changed menu wish invokes configure. It clamps settings, updates capture preferences, passes geometry selection and an effective settings copy to XR, rebinds shortcuts and schedules a save 450 ms later. Further changes push that deadline out. The effective copy can restrict desktop panes while the profile still remembers the requested setting. Automatic interface-scale updates can independently schedule writes.

CODE.write[a,b,c] A due post or pending save on unload attempts settings.write. The timer is cleared before writing. The writer closes and checks a .tmp file first. For an existing keyed destination it attempts ReplaceFileW with .bak, then falls back to replacing by MoveFileExW. The fallback also covers first writes. A successful return does not promise a new backup.

LIMIT.failure[b,c,d,e] A failed write or exception sets the settings warning below Performance. No retry timer is installed by that catch. The host's emergency close path can call saveSettings and log that settings were saved without a success result. Check the file itself before relying on that message.

CODE.reset[c,d,f] Advanced's Restore defaults preserves keys, unknown fields, mode, origin, automatic start, quick menu, icon appearance and placement, interface scale and monitor coordinates. It sets immersive true and renderScale 0.70 on fresh Settings. It cancels pending resolution edits, stops and reapplies head controls and requests configuration. Performance visibility, pane choices, keyboard geometry and headThread can change. The action does not request a scene rebuild.

CHECK.roundtrip[a,d,g,h] Use a future header with one invalid key binding, an unknown value containing equals, and repeated nameSize values ending in malformed text. Check every field before and after saving. Then restore defaults with a custom key and floating monitor position. The key and coordinates should survive while the monitor toggle resets.

# USER-03 | Start, stop, recenter and change the current mode
> player | mode cameraOrigin immersive Start Stop nextMode status Recenter | USER-01 USER-04 USER-05 USER-08 USER-16 LIFE-02 LIFE-10 XR-14
@a P src/VrMenu.h 17-31,48-54
@b P src/VrMenu.cpp 187-200,325-398,425-461,1070-1094
@c P src/Addon.cpp 1978-2015,2017-2045,2081-2092,2204-2239
@d P src/Addon.cpp 531-540,629-634,1635-1655,2344-2366
@e P src/Settings.h 55-61,97-104
@f P src/Settings.cpp 18-22,29-37,201-207
@g P tests/UxTests.cpp 670-679,818-828

## A saved preference and a running view can disagree

CODE.navigation[a,b,c] The player menu exposes Start, Picture, Interface, Mouse, Keys and Advanced, plus an update page when available. MenuView.trueVr defaults true for this build and means those features can be presented. On each active tab the body can scroll independently while Performance stays below it. A visible True VR control alone says nothing about the current renderer.

CODE.modes[a,b,c,e,f] mode zero selects Depth, one True VR Orbit, two True VR Fixed. Two is default and the fallback for an invalid number. The Start page outlines the remembered choice when running is negative and fills the active choice otherwise. Hover changes the short explanation only. Orbit stores cameraOrigin two, Fixed zero. Choosing Depth leaves that origin available.

CODE.running[c] Busy means an active XR session or a pending start. Only busy plus immersive assigns a nonnegative running index. If geometry is unwanted, that index is zero even when settings.mode still names Fixed. The picture and interface can therefore expose Depth controls during a geometry fallback. Flat presentation leaves running negative.

CODE.select[b,c,d] A mode button asks to launch. Quick menu's idle combo only sets preference. Next mode advances the stored index modulo three without requesting a launch. While busy, either kind of selection forces immersive on and applies the selected route. Launch while already running does not ordinarily create another session. While stopping it can request a restart.

## Decide whether to wait, change modes or reset alignment

CODE.status[c] Status prioritizes automatic no-headset and stopped errors, countdown, idle, stopping, sleep and flat mode before immersive detail. There the map can outrank missing world data. With service available, distinguish waiting for source, waiting for scenery, preparing, projected without a character anchor and reduced effects after recovery. Depth with a failure reason offers a retry through mode selection.

CODE.recenter[c,d] Recenter releases the pointer, refreshes automatic aim if engaged and requests both desk and XR recenter. The flat-screen shortcut toggles immersive only while active. Stop cancels a queued start and pending geometry, requests XR stop if active and calls the automatic-start stop handler. It leaves the remembered mode in place.

CODE.dismiss[c,d] Requesting geometry from another route sets closeOnReady. Automatic hiding of the settings window waits for a projected walking view, a current pair and active avatar on the ready-report path. Staying open while the camera follows the game without an avatar can follow from that gate.

CHECK.state[b,c,d,g] Begin idle with Fixed saved. Cycle once and inspect mode zero with no pending start. Launch, select Orbit, then toggle flat and return with a mode button. Record running, immersive, cameraOrigin and wantsGeometry each time. Comparing the button color to mode alone misses both flat and fallback states.

# USER-04 | Find the icon and the character-select quick menu
> player | iconPlace iconSlots iconX iconY interfaceScale quickMenu showIcon | USER-03 USER-05 USER-11 LIFE-01 LIFE-02 IO-13
@a P src/Addon.cpp 2133-2162,2258-2269,2336-2342,2379-2390
@b P src/VrMenu.cpp 699-718,968-1029,1052-1096
@c P src/IconPlace.h 16-48,64-74
@d P src/IconPlace.cpp 17-47,49-79
@e P src/GamePhase.h 12-35
@f P src/Settings.h 97-109
@g P src/Settings.cpp 18-22,205-211
@h P src/VrMenu.h 68-75
@i P tests/UxTests.cpp 32-73,594-603,819-841

## Where the button lands

CODE.visibility[a,b,f] Show the icon defaults on. Positive display extent is required. Starting hides it. Loading hides it unless the automatic countdown is active. An already open settings window is drawn outside those gates. Left click toggles settings. Right click offers Start or Stop, Recenter while busy, Performance display and the settings toggle. The status dot uses warning color before busy color.

CODE.scale[a,c,d,e,g] interfaceScale starts at one. Playing with a recognized uisz uses 0.90, 1, 1.11 or 1.22 times monitor scaling. DPI above 96 contributes DPI divided by 96 only if the game's XML dpiScaling option was observed true. The file check runs at most every five seconds. A scale change over 0.004 schedules persistence. Icon layout limits scale to 0.5 through four.

MATH.place[b,c,f,g] Place zero, Below the game's icons, starts at x zero and floor of 30 times scale, with side round of 34.2 times scale. Place one, After the game's icons, uses a 30-unit side and iconSlots from one through 30, default eleven. Its x rounds the full product. At 1.11 the side is 33 and x is 366.

CODE.neighbor[a,b,c,d] Default placement can instead follow another QuickAccess bar. A live shared window supplies its bounds. A shared window more than two frames inactive or without positive size counts as hidden. Only an unknown shared bar falls back to process mapping and the cached Nexus imgui.ini rectangle. Right-edge overflow moves the icon to the bar's left.

CODE.move[b,c,g] Shift-drag selects Where I put it, iconPlace two. Coordinates iconX and iconY store unscaled pixels, clamped to plus or minus 8000 on configuration. Layout clamps the rendered position to the available area. Choosing free placement with both coordinates zero seeds a position from the previous row. A drag suppresses the ordinary toggle.

## Three ways the quick menu can disappear

CODE.quick[a,b,f,h] Quick menu at character select maps to quickMenu, initially on. It requires CharacterSelect, hidden full settings and no verified loading layers. Its x button hides it until a phase transition into play resets quickClosed. Disabling showIcon alone only sets the anchor width to zero. The quick panel can still appear and offers Settings.

CODE.countdown[a,b,f] Start VR when a headset is connected, autoStart, defaults off. Positive countdown bypasses the quick-menu preference and dismissal and shows the rounded-up seconds with Cancel. Cancel sends a stop wish. Otherwise idle quick controls include Start VR and a mode choice, while busy replaces them with Stop and Recenter.

CHECK.escape[a,b,i] Simulate a moved neighbor bar, then Shift-drag toward each corner at two scales. Verify bounds, no settings toggle and correct quick-panel reversal near the bottom. With showIcon off, confirm a working menu key before hiding quick access. The warning for a missing menu key does not install one.

# USER-05 | Bind a shortcut and tell who consumed the press
> player | key.menu key.recenter key.startStop key.fullScreen key.nextMode key.performance key.windows AltGr | USER-03 USER-04 USER-09 USER-10 HUD-11 IO-16
@a P src/Settings.h 18-29,122-127
@b P src/Settings.cpp 27-34,124-166,226-229
@c P src/Hotkeys.cpp 6-34,36-68,85-118,120-145
@d P src/Hotkeys.h 15-38,40-47
@e P src/VrMenu.cpp 318-323,388-398,741-771,772-821
@f P src/Addon.cpp 80-91,575-589,2341-2366,2636-2645
@g P tests/UxTests.cpp 78-107,110-152,155-169,783-817
@h P src/Addon.cpp 556-573,2772-2781

## Bindings are physical positions plus exact modifiers

CODE.defaults[a,b,c] Open this menu, Recenter, Flat game screen and Windows in VR default to Ctrl+Alt with scan codes 2f, 2e, 30 and 11 hexadecimal. Those positions correspond to V, C, B and W on a US layout. key.startStop, key.nextMode and key.performance default to none. Display names use the OS key-name lookup and may vary by layout.

CODE.storage[a,b] The four populated keys are key.menu, key.recenter, key.fullScreen and key.windows. Their text uses optional ctrl+, alt+ and shift+ prefixes followed by sc or ex and nonzero hexadecimal up to ff. ex carries the extended bit. mouse3, mouse4 and mouse5 select middle or side buttons. The parser also accepts none.

CODE.editor[c,e] Click a row to listen for eight seconds. Esc cancels. Switching tabs or closing the window clears the question. Modifiers alone cannot answer. The editor rejects Windows keys, Esc, Alt with ordinary F4, Tab or Enter, and extended horizontal arrows while split steering needs them. Clear, Default and Reset all keys change the stored chords directly.

CODE.conflict[b,c,e,h] A visible conflict offers Use it here, clearing the prior row, or Cancel. The Windows row disappears without both pane preference and access. A hidden binding does not participate in this editor search. During configure, clamp clears the Windows chord if it duplicates any earlier action. Other duplicated bindings loaded from disk resolve to the first matching bound row.

## A press can be swallowed without a second action

CODE.route[c,d,f,h] In the registered message callback, aspect handling and desktop withholding can return before Hotkeys. With no keyboard registration the add-on logs a warning. A captured down stores the physical code in an eight-slot held list. Its repeated downs, character messages and release stay consumed. Losing focus clears held entries. A full list resets on the next hold.

CODE.typing[c,f] Text mode follows ImGui text input or the game's text flag during play. Bare or Shift-only keyboard actions then pass through, as does detected AltGr using right Alt and left Control. Other Control or Alt chords and mouse bindings remain eligible. Listening for a replacement precedes the text guard. Modifier matching during normal play is exact.

CODE.coalesce[c,d,f] Menu, Flat game screen, Show performance and Windows in VR toggle pending bits. Two presses before consumption cancel. Recenter, Start or stop VR and Next mode set bits, so two can collapse to one. Draw consumes only Menu. The game pulse takes the other actions on a separate schedule.

CHECK.press[c,f,g] Reproduce two complete presses between reads, once for Menu and once for Recenter. Then hold a bound chord through focus loss and release it in the game. Expect no double-toggle action and no stale release capture. Test extended arrow and keypad positions separately before attributing a missing turn to input lag.

# USER-06 | Eye resolution, Apply and the last working pair
> player | EyeScale renderScale eyePixels Custom Preview Apply resolution resizeFailed | USER-01 USER-02 USER-07 USER-11 EYE-08 XR-03 OXR-04 ENV-05
@a P src/VrMenu.cpp 318-324,509-512,927-932
@b P src/EyeResolutionControl.h 10-35,37-80,82-117
@c P src/EyeResolution.h 9-26,30-54
@d P src/Settings.cpp 37-40,197-201
@e P src/Session.cpp 639-657,712-746,1515-1519,1671-1677
@f P src/Session.cpp 892-900,1034-1040,1183-1190,2281-2289
@g P tests/EyeResolutionTests.cpp 750-787,788-831
@h P src/Addon.cpp 556-573,2081-2092

## Preview is local to the editor

CODE.read[a,b] Picture shows OpenXR 100% when both recommendations are known. Now requires projection and valid submitted dimensions. Different eye sizes appear separately. While editing, Preview describes the pending request. Selected can describe a saved but currently unapplied size. Limit displays the resolved constrained pair. A resize failure warning takes precedence over that limit when projecting outside editing.

CODE.input[b,c,d] Scale offers 50 through 200 percent in five-point increments and disables direct numeric entry. The profile accepts renderScale 0.42 through 2.0. Activating the slider can snap an older value to a menu tick. Moving the slider while Custom is selected switches back to Scale. eyePixels zero means use renderScale.

CODE.custom[b,c,d] Custom accepts digits giving 256 through 8192 pixels per side. Its percentage equivalent appears only with matching square recommendations. An invalid editor entry cannot apply. A stored out-of-range eyePixels normalizes to zero. A valid typed side can be committed before connecting. Unknown limits mean no size preview yet.

CODE.commit[a,b,e,h] Apply resolution or valid Enter commits both fields and invokes configuration. Cancel discards the draft. Closing the menu clears key-listening state but the closed handler leaves resolution editing intact. Restore defaults explicitly cancels it. Session reads a locked settings copy each loop so changing a committed size does not require restarting VR.

## Calculate the dimensions before diagnosing image softness

MATH.scale[c,e] Scale is rounded to hundred-thousandths, multiplied into each recommended dimension and divided with integer truncation. At 3036 pixels and 70 percent the result is 2125, before limits. Doubling both sides requests four times the area. Scaled axes cap independently at 8192 and their runtime view and swap-chain maxima.

CODE.square[c] Custom instead takes the minimum of the typed side, 8192 and all four eye maxima. Every axis uses that one number. A single restrictive right-eye height can reduce both left-eye dimensions. sameSize compares actual dimensions independent of the limited flag.

CODE.failure[e,f] Projection preparation creates both replacement targets before exchanging either. A runtime allocation failure with a healthy device preserves a previous pair. Without one, a 65 percent fallback is attempted only if at least one left-eye dimension would shrink. The rejected size is remembered to prevent repeated attempts. Selecting the current submitted pair clears rejection.

CHECK.resize[b,e,f,g] Drag across several ticks without Apply and inspect change count. Enter 2160, then 8193, then Cancel. Expect exactly one commitment. In a separate allocation fixture fail only the second eye. Verify identical prior submitted dimensions, a resize warning after projection and no repeated allocation of the rejected request on each frame.

# USER-07 | Dynamic resolution changes more than pixel count
> player | adaptiveWorld dynamicLevel Light Medium Strong worldSize smoothEdges | USER-06 USER-11 USER-13 USER-14 EYE-08 TIME-01 XR-08
@a P src/VrMenu.cpp 202-206,489-495,509-529
@b P src/Settings.h 82-87
@c P src/Settings.cpp 37-39,198-202
@d P src/DynamicLevels.h 17-48,59-76,137-172
@e P src/WorldBudget.h 65-77,94-123,128-166,168-216
@f P src/Session.cpp 1154-1174,1315-1325,1367-1374,2154-2156
@g P src/WorldThread.h 670-678,783-815
@h P tests/EyeResolutionTests.cpp 837-877,883-897
@i P src/LiveSwitch.h 18-31

## The dropdown combines two stored fields

CODE.level[a,b,c] Dynamic resolution uses adaptiveWorld, initially on, and dynamicLevel, initially two. No dynamic resolution clears the switch while retaining the last numeric level. A stored level zero or above three returns to two. To distinguish Off from Medium, read both fields. Make it smoother uses their displayed combination and advances one step up to Strong.

CODE.policy[d,i] With default switches, Light uses minimum 80 percent and budget share 0.74. Medium uses 60 percent and 0.62. Strong specifies a nominal minimum of one percent and share 0.50 before the pixel floor. Their small-scenery thresholds are 0.004, 0.008 and 0.016 respectively. Strong disables effective edge smoothing regardless of the saved checkbox.

CODE.rim[a,d,f] Strong also specifies a 0.9 rim. Direct geometry rendering can intersect lens coverage with bands around the eye's forward axis, preserving a circular region on symmetric optics. The menu description changes to keeping corners for the wider source. While busy it uses the active head renderer for that text. Before starting it uses the preference.

MATH.floor[e] For each eye axis compute max of 1024 and integer two-fifths of its recommendation. Convert this to a ceiling percentage of submitted size, cap at 100, then round upward to five percentage points. The largest of these four limits and the selected floor wins. A 3036 recommendation and 2125 submission impose 60 percent even in Strong. A 1024 submission cannot shrink.

## Why the world can stay full size

CODE.route[e,f,g] The direct path needs inspection, geometry, enabled adaptation and world resolve support. A smaller intermediate buffer must prepare successfully. Otherwise worldSize remains submitted. The worker configures a separate budget from its request and eye capabilities. Both require known recommendations, valid output and a nonzero generation to adapt. A Depth picture alone cannot demonstrate adaptive geometry.

CODE.clock[e,f,g] Direct timing samples use the predicted display period. Worker samples use the lesser of 22 ms and 1.5 times its period. The budget keeps a qualifying short period and rejects mismatched revisions and GPU samples outside 0.05 through 500 ms. Changes in effective size advance the revision, preventing old measurements from immediately resizing a new buffer.

CODE.recovery[e] Reductions need at least 330 ms since the last change and qualifying pressure. Where pixel timing is known the code also tests the saving from reducing pixels. Increases are five points at a time after at least twelve samples, 2700 ms quiet and 3500 ms since change, with a further cost test.

CHECK.compare[a,e,h] Use the EyeResolutionTests synthetic load of three fixed milliseconds plus six scaled by relative area at a 12.5 ms period. Compare the four settled percentages while submitted dimensions stay fixed. Repeat at a 1024 submission. A level-dependent crop or missing small object can persist even when the dimensional floor prevents further scaling.

# USER-08 | Interface edits the live mode's layout
> player | hud gameHud worldLabels nameSize hudCurve skillDrop hudAspect theater | USER-02 USER-03 USER-15 HUD-01 HUD-06 HUD-08 DEP-02
@a P src/VrMenu.cpp 556-585,586-623
@b P src/Settings.h 38-44,64-81,109-110
@c P src/Settings.cpp 21-22,40-48,56-58,176-193
@d P src/HudPlacement.h 14-25,31-62
@e P src/ClientAspect.h 8-12,36-42
@f P src/Addon.cpp 160-168,2035-2041,2292-2299,2318-2320
@g P src/HudDraw.cpp 272-290,308-316
@h P tests/UxTests.cpp 705-732

## First read the section heading

CODE.scope[a,b,f] True VR HUD serves Fixed and Orbit together. Depth Mode theater has its own values. The running index takes precedence when nonnegative. Idle or flat uses settings.mode. The menu gives the layouts different slider IDs so an ongoing drag should not transfer to the other layout after a mode shortcut.

CODE.toggle[a,b,c] Show the game HUD controls gameHud in True VR and hud in Depth, both initially on. Hiding True VR's HUD hides its geometry sliders and their reset button. Depth retains those controls because they move the entire theater. The game aspect choice belongs only to True VR and remains available even with its HUD hidden.

CODE.labels[a,b,c,f,g] Names and damage numbers in 3D controls worldLabels or depth.worldLabels, both initially on. Each exposes its own Name size, nameSize or depth.nameSize, from 75 through 200 percent, initially 100. The labels switch can keep capture alive while ordinary HUD visibility is off. In Depth, the separated HUD preparation path itself requires labels.

## Read the units beside the control

CODE.size[a,b,c,d] Size maps to hudSize or depth.size, initially 100 percent with limits 70 and 130. Tilt maps to skillDrop in True VR, zero through 88 degrees down and initially 51.5. This control formerly used the Height label. Depth uses depth.down from minus 60 through plus 60 degrees around zero. Negative points upward.

CODE.translate[a,c,d] Height now changes hudLift or depth.lift by up to 1.25 m either way, positive upward. Forward / back uses hudForward or depth.forward from minus 0.60 to plus 2 m, positive away along the floor. Defaults are zero. The geometry can restrict how close a steeply tilted surface comes to the seat.

CODE.shape[a,b,c,d] HUD curvature uses hudCurve or depth.curve from zero through 100 percent with initial values 40 and zero respectively. Bulge uses hudBulge or depth.bulge over the same range, initially zero. It changes vertical stretch most at the center. Reset HUD position restores these six geometry choices without resetting name size or visibility. True VR reset also restores Match game.

CODE.aspect[a,e,f] hudAspect zero through six requests Match game, 16 by 9, 16 by 10, 3 by 2, 4 by 3, 5 by 4 or nominal square. The menu distinguishes applied size, waiting, refusal and need for windowed play. Resize permission checks saved mode while the editor chooses by running mode. After fallback inspect both.

CODE.extras[a,b,c] Say when the game is not in front maps to focusNotice. Show the VR notice on the monitor maps to flatNotice. Both start enabled and are shared across layouts. The first concerns a headset message. The second controls the desktop exit card.

CHECK.isolate[a,f,h] Reproduce Orbit running with Depth remembered. Edit curvature and select square. Reverse the two mode indicators, disable hud, adjust theater geometry and reset it. Confirm gameHud, hudAspect and the Orbit curve survive. Returning to Fixed should expose those same True VR choices.

# USER-09 | Mouse controls change different parts of a gesture
> player | worldCursor cursorSpeed arrowTurn turnSensitivity horizontal menuGuard aimLead aimSettle aimHold | USER-05 USER-10 USER-16 CTL-05 CTL-06 CTL-11 CTL-12
@a P src/VrMenu.cpp 720-739
@b P src/Settings.h 49-61,88-89,111-114
@c P src/Settings.cpp 21-23,49-51,215-218,224-225
@d P src/Addon.cpp 352-364,1340-1346,1356-1395,2039-2046
@e P src/PointerPace.h 17-42
@f P src/DragAxis.h 280-301,330-340,2025-2036,2797-2808
@g P src/PopupGuard.h 63-81,82-115
@h P src/AimLead.h 78-96
@i P src/PointerAction.h 107-117
@j P src/Session.cpp 1290-1299,1432-1447
@k P tests/UxTests.cpp 748-751,768-771

## Pick the setting that controls the observed motion

CODE.pointer[a,b,d,j] 3D pointer with golden beam enables worldCursor, initially true. The world input path additionally requires a projected current pair, auto aim, active axis window and no menu mouse claim. Desktop and staged sheet use their own route. In seated Depth the golden ray also requires cursor, exposed separately under Flat game screen, and prepared ray resources.

MATH.speed[a,b,c,d,e] Pointer speed appears with worldCursor. cursorSpeed ranges from 50 through 300 percent and starts at 125. The setting multiplies even the slow part of the relative pointer curve. At 200 percent the slow gain is two and maximum gain is 4.8. The curve changes with stroke rate. Equal total counts at different speeds can end at different pixels.

CODE.body[a,b,c,d] Look around freely while strafing enables arrowTurn, initially off. GW2 must interpret horizontal arrows as left and right turn and A and D as strafe. Turning speed, turnSensitivity, appears only when enabled. It defaults to 100 and ranges from 25 through 200 percent. This sets the right-drag body control separately from the pointer and head rotation.

CODE.level[a,b,d] Keep mouse turns level controls horizontal, initially on. It requests horizontal left and right mouse turns while preserving head pitch. If enabled without the required filter the menu shows a warning. The availability test requires axis::target plus either an absent game window or installed messages. No warning alone cannot prove a live filter.

## Separate a popup, a predicted hit and a delayed key

CODE.popup[a,b,f,g] Hold the camera while a right-click menu is open sets menuGuard, initially on. After delivering a right release near interface evidence, the guard allows 450 ms for opening, up to four seconds for uncertainty and at most 15 seconds for an open result. A new press shortens the deadline. Turning the option off clears the guard.

CODE.lead[a,b,c,d,h] Ground skill aim uses aimLead zero through three. Automatic, the default, uses a learned share when prediction is enabled. A little requests one camera interval, More two and Off zero. These choices target the future camera position. They do not select a skill, determine map range or change the game's targeting mode.

CODE.delivery[a,b,d,f,i] Settle the camera before a skill enables aimSettle, off by default, making an eligible key wait under owned orbit with a recent ground pick. Wait for my click after a skill key enables aimHold, also off. The latter can block a new drag for three seconds after nonrepeat keys, excluding WASD and Q, E, F, V. Eligible classes also include function, keypad and selected punctuation keys.

CHECK.separate[a,d,f,h,k] With a fixed pointer trace vary only Turning speed and inspect the split-turn request. Next vary Pointer speed while leaving that turn unchanged. For a stationary ground cast compare forwarded key time under Settle and the next eligible camera press under Wait. A delayed key and a three-second pause have different owners.

# USER-10 | Windows in VR and the keyboard camera
> player | panes paneAltTab paneUse keyboard keyboard.auto keyboard.width keyboard.depth | USER-05 USER-09 USER-17 HUD-10 HUD-11 HUD-12 HUD-14 HUD-15
@a P src/VrMenu.cpp 624-654,655-698,741-749
@b P src/Settings.h 88-93,122-128
@c P src/Settings.cpp 34-35,52-55,219-225
@d P src/Addon.cpp 507-520,890-911,2060-2065,2286-2290
@e P src/Session.cpp 639-648,1758-1776,1812-1815,1952-1963
@f P src/panes/PaneRoom.cpp 94-127,137-158
@g P src/DeskWindow.h 32-48
@h P tests/UxTests.cpp 734-751,766-767
@i P tests/KeyFinderTests.cpp 175-199

## Showing a row and typing into a window are separate

CODE.access[a,b,c,d] Windows in VR maps to panes, default on. Access also depends on the distribution service. Without it, Interface reports checking or describes Pro Forever, and Keys hides the Windows action. The stored preference can stay true while the effective settings copy sends panes false. When access changes the add-on updates XR and rebinds shortcuts.

CODE.open[a,d,h] With access and preference enabled, Show my windows needs a busy, nonstopping, nondemo view, worldCursor and no reported pane failure. It works with a staged game screen, Depth or geometry. The handler checks actual capture before hiding settings and requesting a row. A queued start alone can therefore display a button whose action cannot yet open a row.

CODE.input[a,b,c,e,f] Alt+Tab opens my windows in VR maps to paneAltTab. Click and type in my windows maps to paneUse, called paneInput in memory. Both default on. The pane heartbeat sends both to the helper. Missing presentation or pointer visibility can rest the row. Disabling the feature stops the helpers. A failed helper can stay unavailable for that session.

CODE.shortcut[a] The Alt+Tab control can warn that the game reads its own keyboard or that Windows refused interception. The key binding is an alternate game command. Turning interception off does not clear that key. The checkbox for typing controls desktop interaction independently of the list and shortcut preferences.

## Place the physical opening in seat coordinates

CODE.camera[a,b,e] Show my keyboard (experimental) maps to keyboard, initially off. The menu replaces its placement controls with a capability message when busy, projected and lacking passthrough. Their presence at idle proves no runtime support. A valid anchor, immersive mode and alpha support gate search. Exactly two drawn openings enable alpha submission.

CODE.manual[a,c,g] With keyboard.auto off, Distance maps to keyboard.forward from 0.10 through 1 m and Below eyes to keyboard.down from 0.15 through 1 m, both initially 0.42. Sideways uses keyboard.right up to 0.60 m either way. Turn exposes plus or minus 45 degrees and stores keyboard.turn in radians. Positive moves the right end away.

CODE.width[a,c,g] Width uses keyboard.width from 0.25 through 1.20 m, initially 0.56. Depth uses keyboard.depth from 0.10 through 0.60 m when edited. Default zero derives 42 percent of width. Reset keyboard window restores that relationship and is available in manual mode. Follow my typing hands hides the four pose sliders while leaving Width and Depth available.

CODE.search[a,b,d] Find it with my controllers increments a request while busy. A new completed placement copies right, forward, down, turn and width into settings and reconfigures. Explicit depth survives. Follow my typing hands controls keyboard.auto, initially off. Its messages distinguish searching, found and unavailable hands.

CHECK.isolate[a,d,g,h,i] Compare disabled panes, unavailable access and a missing world pointer while keyboard mode remains enabled. Then fit a controller width with derived depth and repeat with explicit depth. Only the derived value should track width. Check opening visibility separately from successful placement.

# USER-11 | Read the Performance footer without mixing clocks
> player | performance monitor.x monitor.y Headset World Game GPU Sharpness | USER-04 USER-06 USER-07 USER-13 TIME-01 XR-13 ENV-06
@a P src/PerfMonitor.h 7-35,37-70
@b P src/Addon.cpp 2135-2163,2357-2378
@c P src/Session.cpp 2086-2098,2110-2122,2201-2219,2258-2285
@d P src/VrMenu.cpp 463-507,1008-1017,1098-1131,1141-1151
@e P src/Settings.h 97-110
@f P src/Settings.cpp 21-22,208-211
@g P tests/UxTests.cpp 368-396,643-669

## Three rates, one period and one age

CODE.show[b,d,e] Show these numbers while playing, the icon's Performance display and the Show performance key control performance, initially off. The full settings footer remains available independently. The floating view requires capture outside CharacterSelect and passes through the icon area's phase and extent gates. An asleep session invalidates samples. Measuring can remain visible during a reset.

CODE.rates[a,b,c] Headset counts increases in presented, including nonempty staged presentations. World counts changes of a nonzero lab::shown observed during projected geometry. One jump of several IDs increments scenes once. Outside True VR the internal update counter uses bridge copies and the menu hides World. Game counts calls to PerfMonitor::sample from the game pulse.

MATH.window[a] Marks are separated by at least 500 ms. Rates use differences between oldest and latest retained marks divided by elapsed seconds. Five marks give roughly two seconds at regular cadence. A valid display needs at least three marks. Inactivity, mode-class change, decreasing counters, backward time or a gap over 3000 ms resets history.

CODE.gpu[a,c] The displayed target is 1000 divided by the retained display period in milliseconds. Session keeps the smallest qualifying predicted period above one and below 100 ms. Positive GPU samples enter a smoother with weight 0.2 after initialization. With a world worker, its GPU sample replaces the local warp timing for this metric.

CODE.age[a,b,c,d] World age comes from the latest recorded scene age. A displayed worker pair uses elapsed time since its captured timestamp. The footer's Sharpness percentage rounds 100 times world width divided by output width using the first eye. A width ratio of 60 percent corresponds to roughly 36 percent of the area if height scales identically.

## Color, advice and position

CODE.hints[a,d] Slow means under 36 headset images per second. GPU over means strictly more than one positive display period. GPU over plus world width at most 42 percent of output with both widths present wins the Heavy hint. Otherwise slow with GPU over or adaptation disabled selects TooSharp. Otherwise True VR with game rate at most 32 selects GameLimit.

LIMIT.smoother[a,d] Make it smoother appears for TooSharp below Strong and increments the displayed dynamic level. Heavy suggests changing game shadows and reflections. GameLimit suggests checking the game limiter. The 42 percent heuristic does not inspect the actual adaptive floor. A renderer pinned to a higher minimum can miss the Heavy classification.

CODE.drag[d,e,f] Right-dragging the numbers works only in free icon placement. monitor.x and monitor.y store fractions of the available travel after subtracting window size, starting at minus one. Invalid coordinates reset both. Automatic placement follows the icon and disables monitor input. Returning to free placement can reveal the prior position.

CHECK.trace[a,c,g] Hold presented increasing while repeating one scene ID. Only World should approach zero. Then use 17.5 ms GPU against 12.5 ms display with 1214 world pixels against 3036 output. Expect about 40 percent and Heavy. Increase only the world width past 42 percent and examine the next hint.

# USER-12 | Original timing, animation priority and Custom timing
> player | sceneryPace sceneryLighting Balanced Automatic Last check deferred reuse | USER-07 USER-11 USER-13 USER-14 TIME-01
@a P src/VrMenu.cpp 208-239,240-262,263-281,823-841
@b P src/Settings.h 115-121
@c P src/Settings.cpp 24-26,212-215
@d P tests/LabControl.h 41-60,586-611,756-773
@e P src/SceneryCadence.h 8-26,39-74,77-106
@f P src/Addon.cpp 556-568,841-855,957-969,1044-1065
@g P src/SceneryFeedback.h 7-35
@h P src/SceneryTime.h 30-33,63-82,93-114,135-147
@i P tests/LabEyes.h 1702-1725
@j P tests/UxTests.cpp 489-509,511-536,537-552

## Two values determine the selected radio button

CODE.preset[a,b,c] Advanced opens True VR performance (experimental) by default. Original timing selects sceneryPace zero and sceneryLighting zero, their initial values. Favor character animation selects two and two. The other seven combinations show Custom timing. Expanding Adjust scenery and lighting separately has no assignment side effect. Each invalid stored value above two resets independently to zero.

CODE.codes[a,h] Scenery choices zero, one and two mean Full speed, Balanced and Favor characters. Lighting zero, one and two mean Every frame, Per scene (test only) and Automatic. The lighting rows display in order zero, two, one. Selecting a timing pair leaves Smooth character motion and the three Other experiments settings alone.

## Expect delays only under the right conditions

CODE.admit[d,e] The scenery control can defer a complete capture when due. It needs a walking current world with at least eight captures and something shown, usable animation, ready source, game input, still head activity and no combat, map, scanning, pending shadow or interfering work. Link motion, manual travel or required effects can interrupt quiet operation.

MATH.wait[e] Default settlement takes 500 ms. Pose and world must each be no older than 75 ms and head speed below 0.24 radians per second. Six posts since start ends deferral. Below that count, age plus the larger of five milliseconds and half the latest integer post gap must remain below 54 ms for Balanced or 72 ms for Favor characters. These limits govern admission. Actual intervals also depend on available work and renderer readiness.

CODE.light[f,h,i] Supply below the medium tier forces Every frame. Otherwise reuse still depends on suitable separated lighting, surface mode and compatible captures, maps, optics and generation. Age at least 125 ms prevents reading that old estimate. Automatic can pause reuse after timing evaluation. A preference alone cannot establish that any pixel received reused light.

## Interpret Last check literally

CODE.sample[f,g] The game samples pacing and lighting counts on a new projected pacing report with logging available, walking, world ready and no map pause. Feedback resets on preference change. A whole period needs a previous sample and a strictly positive interval at most 8000 ms. Nonzero pace additionally needs observed posts. Reports expire after 8000 ms.

CODE.words[a,f,g] A deferred count above zero supports the message that some scenery updates waited. With requested lighting and read attempts, positive coverage reports reuse, negative coverage reports testing, and zero reports recalculation. Without attempts the result is also fresh. Low supply can replace this feedback with a warning even if a recent report exists.

CHECK.combinations[a,g,j] Iterate all nine preference pairs without clicking and verify no rewrite. Starting at two and one, choose Favor character animation twice. Only the first should change settings. With the same values feed two samples five seconds apart with negative coverage then positive. A first partial interval cannot support Last check. Movement can remove delay while lighting reuse continues.

# USER-13 | Which performance experiments need a restart?
> player | Smooth head motion headThread sceneSlots keepScenery pending session | USER-07 USER-11 USER-12 USER-14 LIFE-10 TIME-01 XR-12
@a P src/VrMenu.cpp 282-297,823-845
@b P src/Settings.h 115-121
@c P src/Addon.cpp 556-569,803-827,1331-1336
@d P src/Session.cpp 1553-1588,1678-1698,2118-2152,2191-2199
@e P tests/CaptureRing.h 12-24,41-64,90-122,149-181
@f P tests/LabEyes.h 269-283
@g P tests/NativeStereo.h 2180-2215,2240-2258
@h P tests/UxTests.cpp 553-570
@i P tests/StillSceneryTests.cpp 247-271,295-338,414-428

## One choice is latched at session creation

CODE.switches[a,b] Other experiments counts enabled preferences among headThread, sceneSlots and keepScenery. All three initially default off. The count excludes scenery timing, dynamic resolution and character interpolation. A pending head change contributes according to its saved setting even before it takes effect.

CODE.restart[a,d] Smooth head motion sets headThread. Stop and start VR to activate or deactivate it. Session reads this setting before the frame loop. Starting the worker requires feature level 11 or higher and successful head-view initialization. Exceptions retire the head view, mark failure and retain a reason. The menu reports an off-for-session result separately from an unapplied preference.

CODE.measure[a,d] When active without a pending switch and with a report serial, the group can show headset and new stereo views per second. Projected geometry with a pair increments shown count and separately counts fresh pairs. A span of at least 2000 ms yields a report. Repeated use of a pair can separate these two rates while head presentation continues.

CODE.failure[c,d] A failed pacing judgment can fail the worker. On observed termination Session drops the pair and worker, requests the prior GPU priority, clears shown and signals a renderer change if the scene was not already discarded. Control receives that change on a subsequent game tick. A reappearing preparation screen can follow from renderer fallback even with the checkbox still selected.

## Two choices can affect play before restart

CODE.early[a,c,e] Prepare the next scene early sets sceneSlots. The second capture lane requires overlap admission. At least four consumed captures, adequate spacing, sealed live nonempty work, an idle older lane and no protected retry are necessary. Permission for adjacent starts can reduce spacing from two game frames to one. A checked box cannot force the previous scene to retire.

CODE.reserve[e] The lane's memory test checks for 1024 MiB spare local budget on the first wanted check and every 256 checks thereafter. Missing interfaces, query failure or zero reported budget allow the test through. A successful query showing insufficient room prevents the extra lane. Turning the option off permits a return to one lane as active work settles.

CODE.keep[a,c,f,g] Keep scenery outside the view sets keepScenery. A stereo build takes the value into keepStill. History adoption still tests camera continuity and device. Additional still scenery is constrained by half the remaining draw allowance and one third of remaining byte capacity. A changed or newly missing object can briefly disagree with a retained view.

CODE.reset[a,h] Turn off all performance experiments restores timing to zero and zero and clears the three booleans together. It preserves the scenery memory choice, character smoothing and resolution scale. A currently active head worker still requires a stop and start to turn it off.

CHECK.scope[a,d,h,i] Set all three preferences while running with no worker. Inspect pending state, actual lane count and retained still calls independently. After restarting with a worker, reset all experiments. Expect the opposite pending message until restart. Compare a turned-away stationary panel with one removed in plain view before crediting the history option.

# USER-14 | Scenery memory, texture detail, effects and edges
> player | sceneryMiB detail effects smoothEdges Picture details graphics memory | USER-07 USER-12 USER-13 USER-16 EYE-09 FX-04 OS-09
@a P src/VrMenu.cpp 846-864
@b P src/Settings.h 49-55,93-95,117-121
@c P src/Addon.cpp 556-568,841-858,2714-2723
@d P src/SceneryBudget.h 10-41,46-63
@e P tests/MaterialCapture.h 563-579,689-737,881-890,1311-1322
@f P tests/SharedBlocks.h 41-65,200-217,373-389,418-427
@g P tests/DrawBatch.h 1586-1598,1864-1865
@h P tests/LabEyes.h 1093-1115,1219-1224,2021-2049,2064-2077
@i P src/DynamicLevels.h 28-42,59-65
@j P tests/SceneryBudgetTests.inl 25-41,42-62,65-81
@k P src/Settings.cpp 24-26,39-40,198-201,211-215

## The selected memory tier is an upper bound

CODE.limit[a,b,c,d,k] In Advanced, Picture details offers sceneryMiB 512, 768 or 1024. Default is 768. Invalid stored values select 512. Each unit is 1,048,576 bytes. The running geometry menu reports the lesser of requested and supplied tiers. Initial supply is 512. While capturing, resource checks run immediately when due and roughly every ten seconds afterward.

MATH.tiers[c,d] The supply input in MiB is the minimum of local budget minus use, system commit limit minus committed and available memory. Invalid readings return 512. Holding 768 requires 2560 spare. Holding 1024 requires 3072. Promotion adds 512 to the corresponding requirement. With 3000 spare an existing medium tier survives but a base tier cannot promote.

CODE.scope[c,d,h] Stereo import reads the effective limit when seeding walking or rolling angles. History admission checks charged bytes alongside separate slot and record pressure. A higher value does not waive those limits or guarantee more history. The resource check uses supply itself to qualify lighting reuse, so selecting a low scenery limit need not disable that independent option.

## More detail depends on the source

CODE.detail[a,b,c,e,k] Texture detail maps detail zero to Low, one to Adaptive and two to High. One is default. MaterialCapture samples textureQuality on first visit. Its color request covers BC1, BC2 and BC3 sRGB in slots zero through three. Their ordinary UNORM versions qualify at slot zero or with High. Overlays ask for zero here.

CODE.capacity[e,f] The extra request requires unpressured staging and room under a 112 MiB check including 512 squared bytes of margin. The shared block path can attempt a one-level sharper mip on eligible images at most 256 per side with resulting dimensions at most 512 and divisible by four. Added bytes and forecast row use still constrain High.

LIMIT.adaptive[a,e,f] Adaptive in this selector describes a request for certain textures. The cited path tests format, capacity, pressure and transfer eligibility. Inferring from the label that each tile was chosen against a measured remaining frame time would require additional evidence. Dynamic resolution has its own timing controller.

CODE.effects[a,b,c,g,h] Transparent surfaces and effects defaults on. effects updates captureOverlays. Capture samples it when preparing a batch, and allowEffects also requires the startup or refresh permission. The eye path samples it separately. Turning it on cannot reconstruct missed draws in an existing packet.

CODE.edges[a,b,h,i] Smooth edges maps to smoothEdges, initially on. Effective smoothing also requires a permitting dynamic level. With a smaller world image and scene view, the eye path attempts smoothing before enlargement and clears the later smoothing request. Otherwise it can apply after composition. Refusals are counted separately. A checked control cannot override Strong.

CHECK.shrink[d,h,j] Compare the synthetic fresh-only scene with retained content charged near 600 MiB. Reuse under 768, then reduce to 512 for the next adoption. Check both eyes' color and depth against fresh-only and validate the pressure reason. Repeat with an expired packet under the larger allowance to separate age from memory.

# USER-15 | World size, stereo strength, zoom and character motion
> player | worldScale stereoDepth depth.stereoDepth cameraOrigin fullZoom smoothMotion | USER-03 USER-07 USER-08 USER-13 CTL-08 CTL-09 DEP-03
@a P src/VrMenu.cpp 530-554
@b P src/Settings.h 43-46,55-62,75-81,93-94
@c P src/Settings.cpp 35-44,195-205
@d P src/WorldStereo.h 10-44
@e P src/Session.cpp 107-127,828-840,865-870,1234-1243
@f P src/Theater.h 30-36,50-58
@g P src/Addon.cpp 556-568,1415-1423,2204-2223
@h P tests/LabEyes.h 1252-1288,1312-1337
@i P tests/WalkAnchor.h 352-370,385-394,443-460
@j P tests/UxTests.cpp 680-699

## Compare scale and disparity with the same pose

CODE.size[a,b,c,e] Picture's World size sets worldScale from 0.50 through 2.00, initially one. Seat-relative positions divide by this value. Rotation and the eye's tangent bounds are calculated independently. In geometry at two, ten centimeters of physical displacement become five centimeters in scene coordinates. This slider never issues a game wheel event.

CODE.stereo[a,b,c,d] Stereo depth edits stereoDepth for Fixed and Orbit or depth.stereoDepth for Depth. Running mode wins over remembered mode. The two defaults are 100 percent. The allowed interval is 100 through 120. An invalid stored percentage reverts to 100, so entering 130 in a file cannot produce the highest menu value.

MATH.summary[a,d,e] The combined percentage displayed is the selected percentage divided by worldScale. At size 1.5 and 120 percent the menu shows 80 percent. Geometry adds 20 percent of the scaled half-baseline to either side of the eye midpoint. The hand offset retains the unboosted baseline. A 64 mm physical separation thus gives about 51.2 mm of world separation in this example.

CODE.theater[a,e,f] Depth applies gain through sceneScale equal to size divided by stereo gain. It recovers physical seat positions by multiplying the relative inputs by size. The combined number still changes scene disparity, but it cannot predict the result for every depth along a curved theater. Interface geometry and depth convergence have their own effects.

CODE.worker[e] A worker request includes the current room origin, yaw, scale and stereo setting. The displayed pair can supply the room values used when it was built. A committed slider change can therefore precede seeing the new effective geometry on a fresh pair. Check which pair is being reused before assuming that the control requires restart.

## Two options with different scopes

CODE.zoom[a,b,g,h,i] Match GW2 zoom appears in Fixed only. fullZoom defaults on. It controls the blend toward a larger fitted arm at sufficient reach. The blend parameter moves over 400 ms under continuous updates and can snap on first use or after a gap over 250 ms. The wheel estimator is separately enabled by Fixed origin. Turning matching off still permits wheel input.

CODE.motion[a,b,g,h] Smooth character motion maps to smoothMotion, initially on. The menu shows it regardless of selected player mode. In the geometry eye path the flag reaches animate for a live nonheld renderer. A held picture skips that update and clears pose reporting. This setting is distinct from headThread and the two scenery timing preferences.

CHECK.compare[a,d,g,h,j] Set different stereo percentages in Orbit and Depth. Reopen Picture with running Depth and Fixed remembered. A drag should affect only depth.stereoDepth. Switch to Fixed and compare zoom at small and large reach, then leave pose data unchanged while toggling head smoothing. New headset views alone cannot verify new animation samples.

# USER-16 | Flat screen, GPU sharing and older stored controls
> player | screen.width screen.distance screen.height cursor stereo strength focus shareGpu wheelZoom behind above desk lockHeading surround | USER-02 USER-03 USER-09 USER-14 DEP-07 LIFE-10
@a P src/VrMenu.cpp 865-883,884-903,907-934
@b P src/Settings.h 31-61,115-118,130-131
@c P src/Settings.cpp 26-27,56-61,173-175,193-217
@d P src/Addon.cpp 485-494,556-568,1415-1423,2204-2223
@e P src/Session.cpp 102-106,1047-1055,1848-1858,1966-2008
@f P src/Session.cpp 749-756,1290-1310,1352-1367,1432-1447
@g P tests/DrawBatch.h 1595-1611,1773-1780,2416-2423
@h P tests/SharedBlocks.h 310-328,373-390
@i P tests/MaterialCapture.h 702-737
@j P tests/LabEyes.h 1252-1286
@k P CMakeLists.txt 173-187

## Which controls belong to the whole game picture?

CODE.group[a,b,c] Advanced's Flat game screen shows the shortcut reminder and four controls. Screen width, screen.width, is 1.2 through 5 m, initially 2.8. Screen distance, screen.distance, is 1 through 4 m, initially 2. Screen height, screen.height, ranges from minus one through plus one metre relative to eye level, initially minus 0.10. Mark the mouse on the screen sets cursor, initially enabled.

CODE.route[e] A staged nonimmersive view can consume these dimensions in PanelSurface::flat. The composition quad route uses the anchored yaw, distance and height and derives physical height from width and source aspect. At width 2.8 m with a 16 by 9 game picture that dimension is 1.575 m. The slider named Screen height changes vertical position.

CODE.pointer[a,b,e,f] cursor also participates in the seated Depth golden-ray condition and fallback marker. A missing Depth beam warrants checking this Advanced option alongside worldCursor on Mouse. Hiding the mark and disabling the 3D pointer are independent changes. A game-provided pointer baked into color would remain part of that image.

CODE.legacy[a,b,c,e] Older keys stereo, strength and focus survive serialization. Defaults are off, 0.25 and 5. The last two normalize to zero through one and one through 20 respectively. A two-quad stereo result additionally needs nonimmersive presentation, positive strength, positive far distance and at least two available layers. These values have no matching sliders in the player Flat game screen group.

## Rendering changes and compatibility fields

CODE.share[a,b,d,g,h,i] Rendering exposes Share data on the graphics card, shareGpu, initially on. Configuration assigns both streamTransferEnabled and blockTransferEnabled. Vertex sampling, residency, GPU pages and texture publication have separate eligibility checks. Recalibration can block stream use. Unsupported block images can take the staging path. The checkbox does not guarantee that all game data travels by the selected path.

CODE.rebuild[a,k] The player exposes Rebuild the view under Rendering. The separate Help with problems branch with Learn missing scenery, camera watching, background testing and frame examination is excluded by GW2VR_PLAYER_RELEASE. Instructions relying on those buttons need a different build. Rebuilding targets geometry and has a separate availability gate.

CODE.heading[b,c,d,f] Stored desk and lockHeading can both be forced true by applyTurning. surround defaults off. Entering geometry without an existing busy capture can clear it. The direct surround history condition also excludes a seated theater and active material inspection. Treat these fields as implementation state when comparing files across mode changes.

LIMIT.old[b,c,d,j] behind and above default to eight and five, with ranges one through 16 and one through ten. wheelZoom defaults true. The current walking call passes 2.8 and 1.9 into observer measurement and chooses wheel admission from cameraOrigin. The presence of old keys alone is insufficient evidence that they drive Fixed placement.

CHECK.trace[d,e,g,h,i] Keep source sequence fixed and change only screen distance. A quad can move without recopying pixels. Next change cursor and expect redraw. With geometry selected, compare transfer eligibility in calibration and ordinary refresh before attributing any capture difference to shareGpu.

# USER-17 | Update, activation and desktop access states
> player | Update Pro activation preview reminder scheduled Access canInstall | USER-03 USER-10 HUD-11 PKG-11 PKG-12 PKG-13 PKG-15
@a P CMakeLists.txt 72-94,181-187
@b P src/distribution/BuildRelease.cpp.in 1-10
@c P src/ProMode.h 6-26,28-61,64-100
@d P src/VrMenu.cpp 118-146,147-185,325-334,383-393
@e P src/VrMenu.cpp 401-423,624-634
@f P src/distribution/Service.cpp 18-28,115-156,171-215,262-279
@g P src/distribution/Service.cpp 80-97,280-327,329-359,360-369
@h P src/Addon.cpp 2067-2072,2150-2160,2270-2291,2700-2703
@i P tests/ProMenuTests.cpp 79-118,119-151

## Do not infer release capabilities from the tab title

CODE.build[a,b,c,f] The build supplies installed version, authorities, checkout and approval. CMake defaults approval off and the other service inputs empty. Service starts in preview unless approval, activation and update capability and an accepted checkout link are all present. A preview can still have a file picker or update check depending on those inputs. Confirm the capabilities of a particular packaged DLL from its own build record.

CODE.page[c,d,e] Preview or enabled licensing labels the tab Update / Pro Mode. A view with only check capability can show Update. Without any of these capabilities the tab is hidden. Desktop windows are allowed when licensing is disabled or access is ProForever or Existing. A missing windows switch therefore cannot establish that the general VR session was denied.

CODE.access[c,f,g,h] With an activation capability the worker starts a load. Verified selects ProForever and Missing selects Free. The initial access enum is Unknown. An activation request can enter Checking. Cancellation restores the prior activation status. Only successful verification on this path changes access to ProForever. A changed windowsAllowed value triggers reconfiguration and shortcut rebinding.

CODE.purchase[c,d,f,g] Get Pro Forever requires an enabled offer to a Free view with idle activation and purchase capability. Working suppresses the purchase action. The worker attempts to open the release checkout. Its result controls the failure message only. Successful opening provides no license result. The menu's displayed offer text describes this build and cannot verify a current external price.

## Read an update result in stages

CODE.check[c,d,g] Check for updates clears the prior latest candidate. Versions compare major, minor, patch and build in order with each component fitting 16 bits and at least one nonzero. Install when I exit GW2 needs Available, permission to install and a strictly newer version. While checking, a retained newer version distinguishes preparation from discovery.

CODE.result[c,d,f,g] The install request consumes its current permission. Collection distinguishes Scheduled, Unconfirmed, Unverified and Failed. Scheduled asks the player to close the game and verify installed version after setup. Unconfirmed suppresses another in-session check and directs the player to manual setup. Neither result changes the installed version in this service snapshot.

## The reminder has a separate clock

CODE.play[c,f,g,h] Eligible play accumulates only with an offer and continuous qualifying samples at most 1000 ms apart. World phase, current own link, nonzero map, awake capture, game focus, closed map and foreground output window are required. The service checkpoints elapsed milliseconds in PlayTime.bin at 60,000 ms advances or key boundaries. The clock saturates at ten hours.

CODE.quiet[c,e,g,h] Combat can count toward elapsed play but suppresses display. Competition, text entry, open settings, desktop interaction and stopping also restrict display. Presentation consumes the interval once and can last up to 15 seconds. Dismiss hides the reminder. Details requests the update tab. A small viewport under 22 by 12 font units can prevent drawing the card.

CHECK.matrix[c,d,g,i] Use synthetic menu views with preview, active ownership, update-only capability and an unverified version. Confirm which buttons exist and what single action a click returns. Test Details and Dismiss independently of purchase. A menu fixture can verify action selection without contacting a service, scheduling installation or granting access.

# USER-18 | Two mode choices and the everyday Advanced profile
> player | mode buttons checkbox configuration restore settings everyday advanced smooth character sensitivity overlap | USER-03 USER-12 USER-13 USER-15 CTL-21 CTL-22 CTL-23 DEP-09
@a G30 src/PlayMode.h 5-34
@b G30 src/VrMenu.cpp 232-300,435-458,865-932
@c G31 src/Addon.cpp 2187-2195,2305-2331,2463-2467,2793-2810
@d G30 src/Settings.h 57-66,118-146
@e G30 src/Settings.cpp 49-54,225-235
@f G31 tests/UxTests.cpp 529-588,682-728
@g G31 tests/HostTests.cpp 129-143,165-184
@h G31 docs/Control30.md 3-34,40-72
@i E PAD30
@j G31 docs/SceneryTiming.md 3-18,68-92

## Preferences survive a new menu

CODE.buttons[a,b,c] G30 retained four stored states. Depth and True VR select the image producer. Orbit selects the behavior when the wearer turns. Depth is 0, True VR with Orbit 1, True VR Fixed 2 and Depth with Orbit 3. Switching the primary selection retains the Orbit choice. Switching Orbit retains the primary selection. An unrecognized saved mode resolves to Fixed.

CODE.intent[a,b,c] The Start tab reads the running mode when present. A main button requests a start or change. Changing Orbit publishes a preference with launch false. choose records the mode and sets the True VR camera origin only for geometry. A running session applies it. A stopped session stays stopped. The Next mode key swaps producers with Orbit retained.

CODE.gain[b,d,e] Orbit reveals one slider bound to either depth.orbitSensitivity or orbitSensitivity. Both values default to 100 percent and remain between 25 and 200. Switching modes changes which value the control edits. It does not copy one over the other. True VR head rotation and mouse sensitivity keep their own scales.

## Defaults have an owner

CODE.subset[b,c,d] recommendedFields supplies fifteen values, consumed by both the comparison and the setter. Apply before reading the player's configuration. That order preserves already saved choices. The settings constructor remains neutral for fixtures and legacy paths. Use recommended(true) for a deliberate one-time reset of only these fields. Reopening Advanced is read-only.

CODE.everyday[b,d,h] Collect full-speed scenery and choose automatic lighting reuse. Keep the head worker and character interpolation on, early overlap off, remembered scenery on with a requested 768 MiB, adaptive material detail, effects, edge smoothing and GPU sharing on. The fallback screen is 2.80 m wide, 2.00 m away and 0.10 m below eye height with a pointer mark. The two primary HUD layouts retain their own placements.

INFER.trade[j,h] Animation priority improved still-camera pose counts in one earlier scene but the advantage largely disappeared on broad turns. Slowing scenery can defer a short effect. Refreshing each eligible scene leaves less time for extra poses. The recommendation prioritizes appearance in motion. No profile guarantees a particular frame rate across locations and adapters.

## Reproduce only the outstanding question

MEASURE.start[g,i] Four old startup checks looked for an obsolete fourth button. Clicking the Orbit checkbox first in the appropriate cases and checking no launch occurred before selecting the primary mode fixed the test route. All 69 selected cases passed across the original run and the six-case host rerun. The player binary stayed unchanged.

CHECK.boundaries[f,g,h] Change both gains independently, stop and re-enter each mode. Preserve resolution, world size, camera adjustments, HUD, controls and controller enablement across an Advanced reset. A change to the head worker requires cycling the session. Evaluate joint splitting separately from the rate of scenery arrival.
# USER-19 | GW2VR wordmark, launcher and Pro Forever status
> player | white headset icon cyan VR top left logo bar quick Settings Update Pro Forever paid badge missing preview entitlement launcher menu desktop | USER-04 USER-18 BOOT-10 PKG-11 PKG-12 PKG-13
@a G35 src/Brand.h 1-109
@b G35 src/VrMenu.cpp 117-178,332-364,405-427
@c G35 src/VrMenu.cpp 1000-1056,1088-1138
@d G35 src/Addon.cpp 72-77,2128-2137,2911-2919
@e G35 src/ProMode.h 6-61
@f G35 src/distribution/Service.cpp 168-188,279-314
@g G35 src/MenuCapture.cpp 125-174,260-290
@h G35 tests/ProMenuTests.cpp 80-168,170-209,246-249
@i G35 tests/StageTests.cpp 1257-1305,1480-1488
@j G35 tools/MenuShots.cpp 273-306,346-376
@k G35 tools/Brand.py 1-128
@l G35 tools/BrandIcon.cjs 1-47
@m G35 installer/Embed.cmake 40-51
@n E LOGO35
@o E PKG35
@p G35 assets/brand/GW2VR.svg 1-12
@q G35 assets/brand/ProForever.svg 1-18
@r G36 src/VrMenu.cpp 1002-1090,1121-1140
@s G36 tests/ProMenuTests.cpp 128-182
@t E ICON36

## Account status and display are independent

CODE.status[d,e,f] The host publishes a view. Only Access::ProForever earns the gold PRO FOREVER tag. Existing and ProForever both count as owned for window eligibility. A preview can allow windows without any purchase. The approved-sales predicate, available update, pending license selection and receipt of a purchase request are separate facts. Use the resulting access value after verification.

CODE.same[a,b,c,r,s] The upper left of every Settings tab, character-select quick menu, shortcut menu and launcher tooltip use the same mark. A verified license adds the tag directly after it. G35 used a cyan VR button. G36 restores the light headset, brighter on hover or while open. Its status dot still reports activity or a warning. The optional free reminder uses the plain mark. No additional window enters the game.

CODE.input[a,b,c,d] The existing GW2 VR window identity still anchors saved positions, tab IDs, Escape and the native X. The backdrop covers the ordinary caption within the bar. Reserve the close target on the right. Drawing adds no input item to the title. Compact menus reserve a row. Keep the existing icon position, modifier and drag policy.

## Path from the original artwork to the eyes

CODE.geometry[a,k,l,m,p,q] Both vector assets lean forward ten degrees. Only the art tools read them. Tessellation includes letter holes and one coverage fringe around each outline. The runtime emits indexed triangles sampling the host atlas white pixel. The logo needs no file access, installed font or new image resource in the game. Setup resource 1 uses a square mark. Below 48 pixels it shows VR alone. At larger sizes GW2 sits above VR.

CODE.change[a,g] A license transition changes the geometry and therefore the menu digest. An unchanged title can reuse its sheet until refresh. Accept a new frame at the regular producer cadence. A missing headset sheet when the desktop title is correct calls for checking menu producer and ownership before investigating licensing.

MEASURE.eyes[h,i,j,n] The private ImGui test covers active and inactive access, restoration of external style, dragging, closing and the small menus. Two software devices pass an actual caption through MenuCapture and MenuFeed to a curved sheet. At ±32 mm both eyes show cyan. Gold appears only in the middle state of Free, ProForever and Existing. Each state produced one update across three draws 30 ms apart. Display previews also exercise production font choices. No purchase or player profile was involved.

MEASURE.icon[r,s,t] G36 draws the same headset as G34. The idle and hover checks reject a logo over the visor. Twelve checks passed. The installed files matched the rollback rehearsal. No physical headset check.

CHECK.regress[h,i,j,k,l,r,s] For art changes regenerate the mesh and installer icon, then check small and large type, full words, clear letter holes, the X, drag and right-click. Use a mock owner for a positive badge check. Do not modify a player's license or infer a permanent grant from available desktop windows.

LIMIT.package[n,o] The installed G35 preview has no commercial checkout or license key configured. Its plain title is expected. Separate installed file identity, synthetic two-eye delivery and a wearer seeing small text under a particular lens and scale. No live commercial activation or physical readability has been established.
