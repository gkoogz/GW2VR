# Pinned video and foreground play

## PW-01 / Q-040 / IF-046

G38 requests 30 Hz for a visible inactive pane and 60 Hz during direct use.
Those requests drain Windows Graphics Capture. They cannot animate a
source whose renderer stopped. The report of a blurred video after
returning to the game does not by itself locate that failure.

Before modifying scheduling, separate the producer from the consumer.
Chromium tracks whether opaque windows cover a whole browser window
([design](https://chromium.googlesource.com/chromium/src/+/main/docs/windows_native_window_occlusion_tracking.md),
[Windows visibility check](https://github.com/chromium/chromium/blob/main/ui/gfx/win/hwnd_util.cc)).
Its decision skips windows with a complex region. Can the owning game
request this treatment for the life of a pinned browser, including the
transition back to play, while leaving every on-screen pixel unchanged?

* Start with an isolated, hidden test window. Check no input, placement,
  client extent or style change. Require a complex region containing
  every point of the original bounds, including all four corner pixels.
  Preserve existing and subsequently replaced regions, drop old requests
  and restore on resize, timeout, unpin, stop and unload. No window
  owned by another process may be modified. Do not request capture of
  protected content or change the browser, the Windows configuration,
  keyboard focus, tab, or video playback.
* Where an interactive desktop is available use a separate local test
  video and the production frame reader. Compare a visible control, an
  ordinary covering window, the proposed treatment and a restoration.
  Distinguish delivery timestamps from actual changes to video pixels.
  A running clock alone does not establish playback. Check the browser
  tab stays selected. No personal profile or account, desktop capture,
  streaming service, identifiable images or audio in this test.
* Decline a method that clips content, disturbs input, affects a different
  window, fails to restore, or shows no recovery in a confirmed stall.
  Stop for foreground interruption, loss of window identity, storage
  guard or graphics failure. Use only bounded local scratch, no frame
  recording. Keep G38 recoverable. Separate compatibility and compositor
  cost from a claim about True VR performance. A hidden or paused tab,
  a minimized app, other covering windows and content a service declines
  to supply remain distinct cases.

## Behavior in 0.9.51.39

The capture worker identifies a Chromium top-level window by class and
overlap with the game. It checks its HWND, process and thread as for any
other capture. An open stream for an actual pane can request the hint
even before its first image. Switcher cards, popup captures, a minimized
or protected window and a parked stream do not qualify. The normal
visibility budget still applies. A window outside the headset view for
ten seconds can park until the user looks back.

The XR thread publishes a short lease. Present posts a message to the
game without waiting. Only the owning window thread changes the game's
region. The extra point sits one row below the window. Existing regions
take precedence. Resize, headset pause, last pane closed and shutdown
release only a region that matches the installed shape. The filter leaves
the browser, its flags, global Windows settings, input and Z order alone.
The game must be running windowed or borderless with a usable window
message callback. The log's game-window hint line reports application
of the hint only. It never verifies motion or audio.

An irregular game window can make other windows behind it eligible to
repaint too. This is a desktop compositing tradeoff during playback.
The hint does not grant capture rights and cannot keep a minimized,
suspended or different browser tab visible. The site, browser and audio
device still own playback. No attempt is made to start, unmute or resume
any content. A browser update can change its visibility rule.

## Reproduction

With approval for a free desktop and GW2 closed, use the existing guarded
Ninja lab and a local ffmpeg with VP9 support.

```
python -B tools/CheckPinnedPlayback.py --lab LAB --browser CHROMIUM_EXE --interactive
```

The opt-in fixture uses a temporary profile, a generated silent test film,
a grey game-style foreground window and the production WGC reader. It
restricts enumeration to the child application. No personal windows,
recordings, web requests for videos or real profiles are needed. A
foreground change aborts the run. The scratch profile goes away on exit.
The ordinary PaneBrowser and PaneCapture tests never launch a browser.

On Chromium 155 the first trial was misleading. An opaque generic
WS_POPUP is ignored as a transient cover. Use a non-popup cover with the
game's style and verify the whole browser is inside it. In each 2.3 s
observation, delivery timestamps alone looked healthy. One changing
video channel at the center showed the difference.

| Phase | Fresh frames | Pixel changes of at least three codes | Page visibility |
| --- | ---: | ---: | --- |
| Visible | 69 | 55 | visible |
| Covered without hint | 69 | 0 | hidden |
| Hint enabled while covered | 69 | 36 | visible |
| Uncovered | 69 | 48 | visible |
| Returned to foreground game stand-in | 70 | 55 | visible |
| Region restored | 68 | 40 | visible |

The last phase did not instantly re-trigger browser suspension. The hidden
window test verifies restoration by comparing the actual region. Do not
convert the change count into a video frame rate. This result covers a
local clip in a normal tab. YouTube site behavior, audio and the final
headset view were not measured in this fixture.
