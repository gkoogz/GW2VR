# Hero panel · equipment model

Working note for the next reference revision. See LIFE-05, HUD-16 to
HUD-18, IF-017, IF-033 and IF-053. The starting player is 0.9.51.27
at 195967c. The menu candidate at b47096c is a separate branch tip.

## Q-025 · Which surface owns the preview?

The desired effect is a character with stereo volume inside the
equipment window. The icons, statistics, borders, nested menus and
client click coordinates must remain in their respective places.
Character select already replays a full-screen sequence under the
painted cards. That sequence and its lens do not establish how an
in-world window works.

First distinguish the following with the headset off.

1. A model writes a local target with depth. A later quad samples the
   result directly, or through a sequence of render targets.
2. Geometry is drawn into a client-sized image using a local viewport.
3. The window reuses cached art, a copy/resolve or an unobserved writer.
   A missing writer in one sample does not imply that the image is flat.

Compare a closed panel, open Equipment, rotation and another closed
panel in the same world. Look for repeated local depth-tested mesh
draws and an ordered path to the actual window, absent from both
closed periods. Preserve every contradictory and incomplete sample.
A bound resource is a candidate input. It does not prove the shader
read it or that it contributed to the final pixel. Frame-local tokens
are never stable across frames. Unknown writers or subresources, an
ambiguous source or a missing boundary cannot justify changing a pixel.

The narrow observation target uses the normal draw notifications,
numeric draw dimensions, state and relative ordering only. No shader
replacement, screenshots, vertex data, input log, chat, account data,
game memory, application settings or headset session. No object is
retained across draws. Reject incomplete frames. Do not race a world
transition, shutdown or a busy game. Use only a guarded data volume,
restore the exact player afterward and never distribute a study DLL.

## Acceptance before enabling a replacement

* Preserve the native picture on ambiguity, busy or missing input,
  overlay or generation mismatch, resize, close and every device reset.
  Draw both eyes or neither. No added closed-panel GPU submission.
* Measure relative stereo displacement at two model depths, first
  centred then leaning. The original plane must not remain underneath.
  Check hair, weapons crossing the chest, transparent cloth and feet.
* Keep icons, statistics and hovering tooltips fixed relative to the
  window and visible in front. Keep the ring and click on the original
  game pixel. Exercise both HUD placements, labels off and a rotated
  character. A card pulled toward the viewer alone is insufficient.
* Compare the game thread, stereo work and headset image on the same
  scene. A single hardware profile cannot set an absolute time budget
  for everyone.

## Developer-only procedure

The separately built `GW2VRHeroStudy` target is excluded from the
player and installer. It uses the existing four D3D11 draw callbacks.
It disables automatic headset start in that DLL only. It never changes
the saved preference. A manual XR start ends sampling.

1. Check the installed player, five managed hashes and rollback. Confirm
   the game is closed. Follow [the guarded procedure](RecordingStorage.md).
   Verify C, D, F, count takes, run `CaptureStorageTests --inspect` on
   the shared root and frame-audit directory, and allow at most
   45,091,584 bytes plus overhead. Do not activate another study or
   install a player update while this temporary DLL is in place.
2. Use a fresh empty `hero.once` file only under the configured
   frame-audit directory. Output is `hero.grh`, created exclusively.
   A missing request, unsafe root, active lease or existing output
   cannot start a new recording. The full storage check runs at startup.
3. With no headset, remain stationary. Wait for the game world. Leave
   Equipment closed for about five seconds, open it for about ten,
   turn the model for another ten and close the panel. Leave about
   fifteen seconds for the comparison and exit normally. Avoid map
   changes. Stop the run on an error or sustained slowdown.
4. With the game closed, restore and check the original player *first*.
   Disarm the request. Verify and archive numeric evidence and the
   input digest locally under the same guarded data root. Repeat the
   storage check. Run `python -B tools/ReadHero.py <trace>` and inspect
   a specific draw sequence with `--frame N`. The sample index is
   one-based. `--json` gives one record per line.

One observation is a single drawn frame. The bounded run takes up to
32 samples at least 1.25 seconds apart. The entire gap between posts
is a frame interval, **not** the cost of the observer. Two intervals
above 250 ms end the run. The test keeps no COM objects between calls,
queries the first color target and depth, examines PS slots 0–15 for
short draws, late draws and draws without a depth target, and retains
at most four renderable textures per run. Ordinals cover observed
draws before UI finished. A run groups adjacent equal measured state.
Phase 4 follows world completion and phase 5 follows the before-windows
marker. Unknown mips, additional inputs on a path, overwrites, stale
identities and missing phases demand separate review. No readbacks.

Run `HeroTraceTests --warp`, then `python -B tools/TestReadHero.py
--fixture <HeroTraceTests.exe>` to check C++ wire compatibility and the
closed/open/closed control. This fixture never invokes the game.
