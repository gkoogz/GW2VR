# Glow and grass in True VR Mode

Version 0.9.51.15. These changes apply automatically in Fixed Mode and Orbit mode. No equipment names, shader IDs, positions or map IDs select the correction.

## What was visible

In Gendarran Fields a wing and a floating companion had pale, hollow copies on the ground beyond them. The copies shifted as the player looked around. Nearby grass flashed even when the player stood still. These symptoms came from different operations.

### Light outside the effect

An opaque surface, a bright particle and the soft border produced later by the game can all contribute to a single screen pixel. Removing the particle from the lighting measurement still left some border light at the distance of the ground. Stereo parallax separated this from the particle.

[OpticalHalo](../tests/OpticalHalo.hlsli) measures increases in light that agree with the original depth test and a replayed foreground draw. Ground markings are accounted for first. Each tile collects the intensity weight and the first two weighted depth moments. The renderer combines the moments before estimating distance and spread. This avoids putting the glow halfway between unrelated sources.

[LitStereo](../tests/LitStereo.h) uses this evidence outside the original effect, where the before and after colours agree. It estimates how the underlying surface would have looked without the extra light. Only positive excess can move. The amount depends on the brightness, consistency of the measured depths and separation from the ground. The renderer adds the difference in linear light at the estimated source depth, so a nearer surface in either eye can block it. The original effect, a ground shadow and the sky are excluded from this new operation. Both eyes use the same source measurement. Its contents are rebuilt for each measured scene.

Very dim sources, effects with no usable replay depth and overlapping glows at different distances can still leave a faint trace. The game supplies no unique depth for the blurred border.

### Grass, slopes and object outlines

* A blade can cover a sample from the game camera and miss the corresponding sample in one eye. The old repair could put an extra copy over terrain that the eye had already drawn. [MixedPixels](../tests/MixedPixels.hlsli) records evidence from a reference render through the original camera. The eye uses its own depth neighbourhood to check thin edges before replacing existing detail. An unobserved wire, a real gap and a foreground occluder have separate tests.
* A continuous slope can change depth more than the previous limit on both sides of one pixel. Treating such a row as facing the viewer changed its lighting and invalidated earlier observations. The new slope estimate requires two consistent gradients in the same direction. A thin peak or trough cannot pass that rule. The history lookup projects the surface into the earlier camera and tests the depth expected on each sample ray.
* When edge smoothing is enabled, [EdgeSmooth](../tests/EdgeSmooth.h) looks for a depth step followed by its reverse. It shares a small amount of light across that thin feature in the current eye. It uses the existing filter passes and no past colour. Single depth edges, the sky and smooth slopes have separate guards.

## What was checked

The game ran in Gendarran Fields with the character stationary and a simulated stereo headset at 60% scale, 1,821 × 1,821 per eye. The live comparison used 0.9.51.14 and an early 0.9.51.15. The final refinement for dim light and steep slopes was tested by replaying saved inputs. There is no new physical headset verdict or performance estimate.

### Ground light

[StudyHalo](../tools/StudyHalo.py) chooses the samples from the recorded game before reading the two replay outputs. The test requires ground behind a measured effect and a nearby positive colour change. For each target it finds at least four unmodified pixels elsewhere with exactly the same original RGB. It uses their median finished game colour, rejecting ambiguous controls with an interquartile spread above three codes in any channel. Matching succeeded for 43,179 of 174,655 candidate samples. Results for the unmatched samples are unknown.

Each entry below counts errors above 16 levels in at least one 8-bit colour channel. These are estimates of ground contamination before the light returns to the stereo image.

| Views | Matched samples | 0.9.51.14 | 0.9.51.15 |
| --- | ---: | ---: | ---: |
| Eight development views | 16,687 | 894 | 160 |
| Twelve independent views | 26,492 | 1,531 | 226 |
| Combined | 43,179 | 2,425 | 386 |

At a threshold of eight levels the count went from 8,050 to 3,080. Among matched samples 3,272 improved by more than eight levels. A total of 33 became worse, none by more than four. All 20 pairs used the same display response within each pair. Across 4,152,482 samples where the original transparent draw changed the image, the receiver output at those pixels stayed identical between the two replays. This test alone cannot establish the depth of the relocated halo. Separate two-eye shader checks cover the emitter, a dimmer band, occlusion, real shadows and conflicting source depths.

### Grass

[CheckContours](../tools/CheckContours.py) compares two still poses about seven seconds apart. Its stable population has eye depth within 0.1 mm and unlit colour within one code before any repair. A large difference means more than 30 levels in at least one channel. The filtered columns isolate the edge filter on these same ungraded lighting images. The older filter receives colour alone. The new filter also receives eye depth.

| Crop | Stable samples | Earlier lighting | New lighting | Earlier filtered | New filtered |
| --- | ---: | ---: | ---: | ---: | ---: |
| Fixed | 331,761 | 8,487 | 4,752 | 8,524 | 4,044 |
| Orbit | 58,623 | 1,809 | 680 | 1,813 | 318 |

With the whole patch included, the filtered counts went from 27,486 to 18,513 in Fixed and from 7,881 to 4,170 in Orbit. These two moments do not establish the frequency of flashing. Some wind and animation are genuine. Smoothing can soften the fine detail of a blade.

[MeasureFlicker](../tools/MeasureFlicker.py) counted reversals across three consecutive new scenes in the live recordings. The camera had to stay still. Each change had to exceed 28 green levels with the second change in the opposite direction. Repeats, missing scene IDs and intervals outside 25–90 ms were excluded. This left unequal sample counts. The broad Fixed patch avoids an animated wing tip that crossed a smaller test crop.

| Live crop | Earlier | New run 1 | New run 2 |
| --- | ---: | ---: | ---: |
| Fixed | 691 / 435,420 (0.159%) | 295 / 318,816 (0.093%) | 325 / 262,728 (0.124%) |
| Orbit | 152 / 124,320 (0.122%) | 69 / 88,620 (0.078%) | 71 / 89,040 (0.080%) |

These live comparisons are directional. The sessions sampled different wind, lighting and update intervals. Some recording packets were lost. The rates apply only to the available uninterrupted samples. The per-pass samples cover the left eye. The paired thumbnail check can inspect both eyes when the same scene repeats.

### Motion and remaining risk

[CompareAngles](../tools/CompareAngles.py) on the saved lighting inputs found fewer large errors adjacent to silhouettes. At the 45-level threshold the count fell from 1,936 to 1,630 in the initial eight views, 2,148 to 1,759 in twelve moving field views and 764 to 664 in six Lion's Arch palm views. At the exact silhouette the first set worsened from 87 to 93 on 20,486 common samples. The moving field set went from 131 to 119, and the palm set from 52 to 51. Inspect isolated blade tips and high contrast lines again on the headset.

The final renderer passed hardware checks for glow, history and contours, the software edge check, and separate software checks of glow, history, contours, exposure, edge projection, sky and lenses. The analysis suite passed 159 tests. An earlier build passed the map transition rehearsal on its own after a suite timeout. The final software rehearsal stopped before publishing its first scene at a guard that checks both the mock headset and a 5.5-second wait. Repeat it on an idle PC with the existing limits. No game screenshot or runtime log belongs in the source repository.

## Repeating the measurements

Use the same take as input to both versions. For the glow study run each renderer's LitStereoTests from the take directory with `--gpu-study-response OUTPUT TAG POSE` and unique tags. For contours use two completed incident studies with matching inputs. The examples use the original desktop coordinates and left-eye crops. Choose new crops for a different camera. The only extra output of the filter comparison is a temporary image per pass.

```text
python tools/StudyHalo.py TAKE --pose 7 --variant OUTPUT before --variant OUTPUT final --region 1065 970 1470 1140
python tools/CheckContours.py STUDY FIXED_TAKE --poses 0 5 --tag before --tag final --near 4 --far 45 --region 468 1220 1510 1640 --smooth PATH/EdgeSmoothTests.exe --guide final
python tools/CheckContours.py STUDY ORBIT_TAKE --poses 0 5 --tag before --tag final --near 4 --far 45 --region 690 945 1060 1190 --smooth PATH/EdgeSmoothTests.exe --guide final
python tools/MeasureFlicker.py FIXED_TAKE --region 56 135 97 171 --desktop 72 156 89 175
python tools/MeasureFlicker.py ORBIT_TAKE --region 84 106 104 127 --desktop 72 156 89 175
python tools/CompareAngles.py --out STUDY --tag before --tag final --edges --columns 358 --report silhouettes.json
```

A useful physical test is a gentle circle with the head, first in Fixed Mode and then in Orbit mode. Watch the glow relative to the tips of the wings and the companion. Check how the grass behaves to one side, away from the moving effect. Revisit the same spot after a map change.
