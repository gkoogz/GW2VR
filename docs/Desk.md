# GW2 VR 0.9.50.0 · Turning at your desk

Press **Ctrl+Alt+V** and click **True VR Mode** for the third-person view. Choose **Depth Mode** to play on a fixed screen. The highlighted button shows your selection. During setup the full game image stays on a fixed panel until both eyes have geometry.

## First turn

1. Start with the headset connected to your OpenXR runtime. Then start GW2. [Install](Install.md) covers the setup.
2. Stand still on foot in a quiet public area. Zoom out and press **Ctrl+Alt+V**.
3. Face your keyboard and select **True VR Mode**. The panel closes when the first third-person pair is ready. Look to the side. The game camera should follow your head.
4. Right-drag to turn the world. An active right-drag over the game closes the VR settings panel. With independent strafing enabled, you can keep looking around throughout the turn. Use **Ctrl+Alt+C** to recenter.

When you steer with the right button, the view follows the mouse one to one and your character turns to face it. GW2 still controls his turning speed and your path, so after a fast flick he needs a moment to catch up. Fixed Mode also follows new character positions between scenery updates.

## Health, skills and names

Face your desk and press **Ctrl+Alt+C**. Glance below your character for the skill bar. To raise the entire interface, lower **Skill bar angle** in **Ctrl+Alt+V → Settings → True VR interface**. The skill bar and the rest of the HUD form one surface. At default settings on a 16:9 display, the upper center sits 20° above eye level and the skill icons sit about 48° below. Use **HUD size** to bring the corners closer without raising the lower edge. Reduce **HUD curvature** for a gentler bend or set it to 0% for a flat HUD. [HUD controls and limitations](Interface.md) explains which labels can appear in 3D. Press **Ctrl+Alt+B** for the full game screen and again to return.

## Camera position and pointer

Press **Ctrl+Alt+V**. The two large buttons start or switch between **Depth Mode** and **True VR Mode**. Camera choices belong to **True VR Mode**. You can also set the camera before starting. The add-on leaves GW2’s camera options alone.

* **Fixed Mode** keeps your seat behind the character as you turn your head. The seat follows mouse turns. **Picture → World → Match GW2 zoom** starts on. Scroll out to use the full camera distance available on your character or mount. The seat follows GW2's measured reach at level gaze. Looking up, down or behind does not pull the seat around the character. Nearby walls can still shorten the distance. Turn this setting off for the closer view if you notice pop-in at the sides.

  Both settings keep the same close framing through 3 m. The full setting eases into GW2's measured distance between 3 m and 5 m. At one waypoint, with the wheel at maximum, the previous camera sat 9.55 m behind the character. The new one sat 15.21 m behind, matching GW2 to the nearest centimetre. Other camera options, mounts and walls can change that distance.
* **Orbit mode** uses the zoom, height and shoulder offset measured in GW2. Both eyes move around the same pivot as you pan or turn your head. A nearby wall can shorten the orbit. When looking almost straight up or down, the view eases back toward the native position because the horizontal heading becomes ambiguous.

In Fixed Mode, **Settings** shows the actual distance and height during play. The game receives your wheel input as usual. Looking up, turning your head and switching windows should keep the last position. A solid obstacle on the path between you and your character can temporarily bring you closer. At GW2’s first-person limit, the add-on keeps a short third-person view.

The **3D mouse pointer and gold beam** appear in True VR Mode while GW2 has focus and the mouse is free. Close VR settings to use them. The familiar wedge moves across a small curved surface below eye level as you move the mouse. Its travel follows the same curve as the full HUD. The beam tapers along most of its length and leaves a small gap before the ring. Move the mouse to point the beam at a target. Aim with the **center of the gold ring**. The wedge points at the ring even as the ring changes depth. Touch an edge of the mouse area to reveal the boundary. The glow fades in 1.5 seconds.

In **Fixed Mode** the pointer aims from the floating seat behind your character. In **Orbit mode** it uses the position calculated for the two eyes as they orbit. Both modes include leaning in the headset. Small head turns leave the center of the pointing area facing your desk. During larger turns the area rotates as a whole to keep the pointer in reach. Near the limits of GW2’s own view you can run out of targets before you reach the edge of the mouse area.

Aiming uses the same curved surface, size and seated origin as the HUD, including when you lean. The ring sits on the curved interface over controls and uses the game's depth for the world. If the wedge has a silver back edge, the depth estimate is uncertain. A very fast move from a panel to the ground can get ahead of the next depth measurement. Transparent surfaces and overlapping targets can differ from the game's clickable shapes. Check which target GW2 highlights. The add-on updates GW2’s hover pixel as the camera turns. It keeps the visible mouse position separate from the pixel the camera uses to pick a world target.

Aim with the ring and left-click normally. The add-on keeps the press position through slight finger movement, including Shift-clicks, Ctrl-clicks and the second press of a double-click. A tap on a visible control keeps the same position even if the game temporarily hides its cursor or changes the button highlight. If the camera tries to return to a different pixel, the add-on keeps the physical press position for the ring, the wedge and the game’s mouse messages. This also applies to a short right tap after the add-on has ruled out a turn. The next physical movement after release takes over immediately. A deliberate drag hands the camera to the mouse. During a short drag, the hidden pointer continues to follow head motion and depth for up to half a second. If the camera or headset loses tracking, the pointer can briefly disappear until its position is known again.

When a relative mouse is active, True VR Mode keeps a single hand position through camera drags. One relative mouse count moves the hand by one client pixel. This can feel different from Windows pointer acceleration. The hidden Windows cursor can move during a turn. Releasing right and starting another turn should keep your hand in place. A brief camera interruption keeps the hand in place while the add-on waits for a fresh view to project the next target. See the [repeated-turn tests](Release5019.md) and [tracking recovery tests](Release5021.md).

For an instant ground-targeted skill, put the gold ring on a reachable spot and press the normal skill key. With the independent right grip held, moving the mouse steers the character. The grip remembers where the hand started. Release right to move the hand to a different spot. For a placement check, try open, level ground without a selected enemy. The add-on leaves GW2's own ground targeting, range and snap options alone. [Ground targeting tests](Release5018.md) cover keyboard actions with and without right held. The [fast turn test](Release5020.md) checks the distance to the ground while the camera swings behind a moving character.

When you keep the hand still during a turn or strafe, the add-on tries to keep your shot on the world point shown by the last gold ring. It projects that point into the latest game camera. The point expires after 100 ms. Moving your hand, switching views or moving over a control can change the pick immediately. [Movement and aim](Release5022.md) covers the tests and known limits.

GW2 chooses what the click hits. Something passing in front can take the click, even while the ring stays steady. The Windows cursor can be elsewhere on the monitor. You can select only things GW2 can pick in its current view. A nameplate, invisible target boundary, transparent surface or HUD element can intercept a click.

With [Windows in VR](Windows.md) switched on, the mouse can also leave the game's rectangle at its edges. The ring turns red there and on your own windows, and a click on a window never reaches the game. Move back inside and the gold ring continues where the mouse enters. With that switch off, nothing about the pointer changes.

## Depth Mode

Face your desk and press **Ctrl+Alt+C** to place the screen in front of your seat. The screen, HUD and pointer stay there when you turn or lean. You can look away from the screen. If you change seats, recenter again. Both mouse drags turn the game inside the frame. True VR Mode resumes from the mode button, or press **Ctrl+Alt+B** again after a temporary switch.

## How the controls work

**Strafe with independent head look** · Enable this in True VR Mode settings if **Turn Left** is bound to **Left Arrow** and **Turn Right** to **Right Arrow**, with A/D bound to strafe. Disable the option if you rebind either arrow. The add-on leaves your GW2 bindings unchanged. Pressing the physical arrows takes priority.

1. Hold right over the world with the mouse still. Strafe with A or D. Turning your head controls the game camera through free look. The headset has no input to the character turn calculation.
2. Move the mouse horizontally during the hold to steer. The add-on translates horizontal mouse movement into game-window arrow input. The desk follows the measured character turn. GW2’s key turn speed limits fast swipes. A quick stationary right tap goes to the game on release. A hold takes effect after 120 ms or on movement. While strafing, the camera can prepare for the hold after 64 ms. Preparation alone cannot turn the character. Use the wheel to zoom without releasing right.
3. Release right. The add-on releases any turn it started. Headset free look can continue. Map, chat, menu, stale tracking and loss of focus suspend input. The option does not apply to Depth Mode.

**Right-drag sensitivity** starts at 100% and ranges from 25% to 200%. At 100%, the mouse requests about 0.22° of turn per horizontal count. Lower it if you tend to steer past a target. The view takes every count. GW2 turns the character in steps of several degrees, so he can rest a few degrees away from the exact view. See [the steering measurements](Release5025.md). After a left orbit, holding right turns your character to the angle you chose. You can still look to either side with the headset.

**Right hold alignment** in the Nexus log reports the worst and final angle between the desk and character. It also reports how far the most recently sampled scene faced away from either eye, including pitch. The central overlap estimates how much of a 40° square at 20 m fell inside GW2’s source view, using the weaker result of the two eyes. The capture age reported here is capped at 250 ms. These are samples from the game thread. Even 100% overlap can include an object the engine left out.

**Live check** · Hold right, leave the mouse still, strafe a few steps in a clear area, look to one side and return. Release right and check **Split grip** in the Nexus log. Look for lateral motion, little fore/aft excursion, no turn commands and a camera sweep comparable to the headset sweep. The log summarizes the hold without writing coordinates. Repeat while deliberately moving the mouse horizontally. The character and desk should turn together. The log also reports **Free look during right hold** for stretches of movement with at least a 10° look and no active mouse turn. It measures the maximum change from the beginning of that stretch. A gap in game capture can delay what the eyes see even with accurate source yaw.

For a real game run with simulated headset and grip input, see [Gendarran Fields and the turn tests](StrafeMotion.md).

**Left drag** · Hold left and move the mouse to orbit around your character. With **Keep left and right drags level** enabled, you can look to the side with the headset while dragging. GW2 handles your click and the horizontal stroke. A short click still selects a target. The character keeps its facing.

**Standard right drag** · If independent strafing is off, the game handles the right button directly. The source camera can lag behind the headset until you release it.

**Effects** · While looking at a moving effect, shift your head slightly from side to side, then look up and down. Check for a second copy on the ground or a wall. True VR Mode removes independently measured particles from the color used to recover solid surfaces. Effects without their own usable depth can still be missing or misplaced.

**Settings → Behind character** now starts at **8 m** and goes from 1 to 16 m. **Above character base** starts at **5 m** and goes from 1 to 10 m. The settings persist across sessions. Larger offsets can put the observer through a wall or outside the area visible to GW2. Zooming out in GW2 can help.

**Settings → Transparent surfaces and effects** retains your previous choice. True VR Mode compares the scene before and after transparent draws. On a single-threaded Direct3D device it also replays supported vertex programs privately to locate the surfaces. Transparent layers can overlap. Only one depth per pixel is available, so thin glass, reflections and particles can still appear displaced or missing. The Nexus log reports sampled effect pixels in each eye, with -1 indicating no measurement. See the [rendering review](RenderingReview.md).

**Sky and clouds** use the background before blending when the pass is available. Otherwise they use the finished pre-HUD scene. With **Soften view edges** enabled, Solid surfaces keeps a 1024 × 1024 image per cube face on the XR device, updated once per captured frame. It only records directions with a clear depth neighborhood. Samples with private effect depth are excluded. Both eyes sample the same directions, regardless of their position. Directions expire after 12 seconds. A long capture gap, new calibration with a restarted sequence or teleport over 35 m clears the cache. Unseen directions can still use an estimated sky color.

**If a scene stops at a straight edge**, check whether the desktop camera turns too. Automatic steering pauses if no new geometry has been adopted for 250 ms, capture age exceeds 650 ms, or tracking or camera feedback becomes stale. A brief gameplay interruption suspends steering and keeps your desk direction when the same instance resumes. Manual input still takes priority. A busy GPU and objects the engine has already culled can leave gaps during fast turns.

**Nexus log** · Look for **Sky**. **Cube 1** means the directional cache is running. **Source rays** counts sampled directions projected into the game view. **Confirmed sky** is the subset with clear far depth. **Local contrast** counts sampled clear directions where a nearby clear pixel differs by more than four color levels in at least one channel. This helps distinguish a nearly flat sky image from one with visible detail. It does not identify the game’s original texture or prove that clouds are visible in the headset. **Previous sky directions** counts a sparse sample of retained directions before the update. The log reads a small delayed GPU counter, never the complete sky texture.

### Aim the game camera with your head

True VR Mode automatically points the game camera toward the headset. Fixed Mode keeps the VR viewpoint behind the character. The add-on uses measured game camera movement to estimate mouse sensitivity. The add-on starts a camera drag within the GW2 window. It waits for the game to hide its cursor. The headset then supplies relative mouse movement through Windows while GW2 has focus. Before the drag it compares the center of the game scene before and after the interface is drawn. Only a matching patch permits a game-window left drag. This can hide the in-game cursor. It does not press a system mouse button or change focus.

**With VR Settings open.** In the standalone install, you can keep looking around while you point at the panel or drag a slider. This works in Fixed and Orbit. The gold pointer controls Settings while the headset turns the game camera. The host keeps the camera's own left-button messages separate from your mouse clicks. GW2VR checks the game underneath the panel before starting free look, so the panel itself no longer blocks a turn. A game dialog can still block it.

**When input pauses.** Chat, text entry, the world map, loss of focus, a game-owned mouse drag or stale tracking can still pause automatic camera input. A separate add-on loader without the standalone host's mouse routing continues to pause steering with Settings open. Steering retries after ordinary interruptions and missed captures. If your character turns with your headset unexpectedly, the add-on stops steering to protect your movement direction.

A mount can turn in steps even when the game camera is still. A step that happens to match a head turn for up to a quarter second used to leave the camera stuck. Since 0.9.51.19, that brief match allows one retry after a 200 ms pause. The same retry is available after an ambiguous reading or previously verified free look. A second warning stops steering until the camera has proved it can move independently. Waiting longer cannot renew the retry.

If scenery stays missing when you turn your head, hold the left mouse button, rotate the camera at least 15° with your character facing steadily ahead, then release. You can also face forward and press **Ctrl+Alt+C** to reset the steering reference and recenter both views. Choose **Depth Mode** to release the camera. The game can still omit objects outside its current view, especially during fast turns.

The Nexus log reports **Game camera responding to headset** when movement is measured. **Cone steering** logs camera and character travel, remaining horizontal error and sensitivity. An error of -1 means no current reading. These measurements do not prove complete visibility in both eyes.

### Check the camera and recovered surfaces

Choose **True VR Mode**. Automatic recovery starts on. Face a fence, crowd or group of mounts. Keeping the game camera still, lean slightly to either side. If you want to compare, open **Settings → Advanced True VR Mode controls** and switch **Check every depth pixel** off and on under **Solid surfaces**. Off restores the old grid. The setting applies to this session. See [Surface recovery](Coverage.md) for measurements and limits.

**Keep left and right drags level** starts on. During True VR Mode camera drags it filters both relative raw input and cursor messages, including when Shift is held or the two buttons overlap. When you add left during a right hold, GW2 takes over both-button movement. Release both buttons for headset free look to resume. The game must have focus and the cursor must be hidden. Look up and down with the headset.

1. Stand still clear of walls, keeping your head level.
2. Drag up and down, then diagonally, with one mouse button at a time. Repeat with Shift held. Where it is safe to walk forward, briefly overlap left and right and check both release orders. Horizontal movement should turn the camera, and vertical motion should leave its pitch unchanged.
3. Open **Ctrl+Alt+V → Settings**. **Last drag tilt change** shows the largest change in GW2 camera pitch during the drag and the next two samples. Look for a reading close to zero. Amber means the excursion exceeded 0.5°. This measures game camera movement, including camera collision and animation. If the view breaks with a reading near zero, the projection or missing surfaces need separate investigation.

**Mount and dismount** while looking at a wall or the ground. The add-on checks for newly visible objects on a mount change. During walking, it checks unfamiliar draws periodically. A newly approved draw can appear after several captures. The old scenery filter also excludes small triangles around previous character positions to reduce floating equipment. Small pieces of nearby scenery may disappear from older views.

**Settings → Texture detail** starts on **Adaptive**. Eligible compressed color textures can use one sharper mip level, up to 512 pixels on the long edge. **High** spends more of the transfer budget on color textures. **Low** uses the earlier limit. GPU space, game texture availability and headset render scale still limit sharpness.

## Recover True VR Mode

Choose **True VR Mode** once. The panel can show **Waiting for the world**, **Waiting for scenery** or **Preparing both eyes**. It changes to **True VR Mode active** once the first stereo pair is displayed. Optional effects capture starts after the initial frames.

Open the world map as usual. The map and loading screens appear on the curved HUD sheet. The last scene stays still and dimmed behind the map. Automatic camera control and world targeting pause. The normal screen cursor can be used on the map with the cursor setting enabled. On return to the same instance, the add-on reuses a healthy calibration and waits for a new pair. A different zone, shard or instance clears the old scene and triggers a new calibration. The loading artwork stays on the panel while the new scene prepares. Gameplay can already be running on the desktop. Wait for True VR Mode to return before moving. You can leave the world map open as long as you like.

**Depth Mode** and **Stop VR** cancel automatic recovery. Manually frozen scenes and panoramas stay tied to their original world. Your selection lasts for the current VR session.

A refresh with no matching geometry gets a second chance using a fresh frame. If the new projection invalidates that fit or the scene is still empty, True VR Mode waits and measures the new world again. It keeps the selected effects. A capture or graphics error has a separate recovery path. **Recovery mode** temporarily pauses extra surface capture and sky extension. **Settings → Advanced True VR Mode controls → Restart True VR Mode** requests a rebuild. **Depth Mode** cancels a pending restart. See [what a map transition resets](MapTravel.md).

The Nexus log records the capture sequence, number of indexed inputs and matches, GPU poll count and last headset import and display numbers. A timeout can have several causes. A log entry showing an acknowledged capture alone does not confirm a displayed stereo pair.

Choose **True VR Mode** to resume. Returning from **Depth Mode** can reuse a healthy calibration. A failed capture starts a new one. If you need to force a rebuild, stand still and use **Settings → Advanced True VR Mode controls → Restart True VR Mode**. Wait several seconds. A game device change or a late add-on load can still require a full game restart.

## Check the rendering

Open **Settings → Advanced True VR Mode controls** to find these options.

- **Solid surfaces** keeps each eye’s own textures on matching surfaces. Try **Material light** if those surfaces look too dark or bright. Lighting can look flatter. Effects and water may disappear.
- **Recover missing surfaces** projects the latest paired game color and depth into each eye to fill gaps and restore missing foreground objects. It needs opaque depth inside GW2’s view. Turn it off to compare if you see rough edges, stray effects or lower frame rates.
- **Learn new objects automatically** tests unfamiliar draws in small batches against measured game depth. **New layouts learned** counts accepted shader layouts, not individual objects. Unsupported draws and hidden surfaces can still leave holes.
- **Lighting + depth fill** restores the previous image for comparison, including brighter lighting, missing foreground detail and the risk of effects appearing on the ground. Switch between these modes under **Eye color** without restarting.
- **Learn visible scenery** checks for shader layouts missing from the first calibration. Stand still with the game camera facing the missing detail. The scan may interrupt geometry for several seconds. Existing validated layouts remain available. No scan can recover a mesh GW2 never submitted.

## What the display means

| Panel | Expected behavior |
|---|---|
| **True VR Mode · Fixed Mode / Orbit mode** | Two eye views replay game geometry. The observer sits behind your character along the desk direction. The HUD faces your seat and supported labels sit near their subjects. |
| **Depth Mode active** | Reprojects the game camera’s image and depth into two eyes. A rectangle surrounded by black and a flat HUD are possible. Right drag still updates the neutral view. |
| **True VR Mode · World map** | The map appears on the curved HUD sheet with the last scene behind it and steering suspended. Close it for automatic return to True VR Mode. |
| **Screen** | The full monitor image for menus. **Ctrl+Alt+B** toggles it. If you change zones in Screen, toggle back for a fresh capture. |

**Remember scenery for 12 seconds** supplements the depth view with older images. It cannot make GW2 submit fresh scenery behind you. True VR Mode mode also has its own short history. Neither provides complete 360° visibility. For capture errors, the panel and Nexus log now show the fallback reason and the log includes shader and draw counts.

## Checks

The automated tests cover full circles in both directions, stereo eye spacing, camera tilt, independent head motion, a moving avatar, handed-off frames, loss of focus, left-button interruption and recentering. They cannot establish headset comfort or how reliably GW2 will submit off-camera scenery on your PC.
