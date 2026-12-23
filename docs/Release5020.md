# 0.9.50.20 · Ground aim during fast turns

This build includes the [mouse changes in 0.9.50.19](Release5019.md). In **Fixed Mode** it also keeps the measured distance to the ground through a turn. An instant cast still uses the normal GW2 binding.

## Why the point moved

The previous calculation treated a change of more than 35 cm in the camera offset as a new view. At a horizontal distance of 9.55 m behind the character, a turn of just over 2.1° in one frame could reach that limit. The add-on then started estimating range again from 20 m. Several quick turns could restart the estimate on every frame.

[PointerAim](../src/PointerAim.h) rotates the previous offset into the new heading before checking the distance. The 35 cm limit still applies to a change in height, length or sideways position. A change of tracking origin, a large abrupt change of direction or a mode change still restarts the estimate. Orbit mode retains its original calculation.

## Measurement

[GroundPan](../tests/GroundPan.inl), part of ActionAimTests, intersects a ray with a known plane independently of the add-on. It compares that result with the ground position under the integer pixel sent to the game. Each series has 1,080 observations after settling. The test moves the player, turns the head and camera, reverses direction and crosses the ±180° boundary. It uses level ground and a 6% slope, a 2560 × 1440 game image and a one-frame delay for depth at 22 ms per frame.

| Simulated movement | Mean error | Largest error | Over 25 cm | Default range |
| --- | ---: | ---: | ---: | ---: |
| Fast Fixed Mode in 0.9.50.19 | 121.65 cm | 191.58 cm | 1,074 | 1,074 |
| Fast Fixed Mode in 0.9.50.20 | 1.38 cm | 4.27 cm | 0 | 0 |
| Slow Fixed Mode in 0.9.50.20 | 1.51 cm | 4.58 cm | 0 | 0 |
| Orbit mode in 0.9.50.20 | 0.71 cm | 1.62 cm | 0 | 0 |

Fast turns use 2.5°, 4° and 5.5° per frame. Slow turns use 1° per frame. The test also verifies that actual changes to the camera offset or tracking still clear the saved distance.

The [hand test](../tests/HandMotionTests.cpp) passed 1,024 repeated right drags, including a group with brief gaps in the camera data. It also passed the first movement and action checks after release. A replay of 741 recorded mouse samples had zero pixels of drift from the expected hand.

## Limits and live check

The measurements above describe controlled inputs. Real maps contain overlapping surfaces, water, moving objects and terrain edges. In a separate sweep using three saved scenes and simulated poses, 7,175 of 166,074 supported points differed from the reference by over 15 depth texels. Within 20 m the count was 1,162 of 61,642. These comparisons measure surface estimates. Only a cast in the game can establish where a skill lands.

Aim near the center, release and re-grip right several times between turns, then make one fine adjustment. Try a ground-targeted skill on reachable open ground with and without right held. Compare the result with the point under the gold ring at the moment of the key press. See [keyboard aiming](Release5018.md) for GW2 settings that can change placement.
