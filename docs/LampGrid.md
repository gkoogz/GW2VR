# Reusing distances within a light grid

Each frame, for each valid lamp, the renderer decides which cells of two grids the light reaches. A lamp’s distance to one face of a cell depends only on the coordinate on that axis. [LampInsert](../tests/LampInsert.h) computes the squared distances once per axis, then uses the original sum and strict radius comparison. Tangency, origin snapping, slot numbers and uploaded cell masks retain the original definitions. No light survives a frame change through this optimization. Both complete buffers still go to the GPU.

[The test](../tests/LampGridTests.cpp) compares an independent copy of the old algorithm with three candidates. It checks both origins and all 32,768 cells, including scenes with no lights, cell boundaries, motion, reordered slots and a simulated incremental upload. Run `LampGridTests.exe` for the synthetic cases. Add `--bench` followed by local VLI1 incident files to measure private recordings.

Eight Gendarran Fields lighting inputs contained between 12 and 24 lamps. The full validation passed 283 scenes with all three candidates. CPU timings below are medians of nine rotating batches on one machine, in microseconds per scene.

| Input | Original | Axis reuse | Entire grid reuse | Slot merge |
| --- | ---: | ---: | ---: | ---: |
| Cycle of eight inputs | 62.02 | 9.55 | 7.22 | 11.06 |
| Two inputs with changing light coverage | 71.58 | 10.30 | 10.31 | 16.07 |
| Two inputs with matching coverage | 54.31 | 8.71 | 0.11 | 0.11 |

Choose axis reuse. The extra state and invalidation checks of whole-grid reuse would save about two microseconds per scene on the cycle. The CPU measurements exclude GPU uploads. The cycle saved 0.052 ms per light-grid preparation, which is a small part of a complete frame.
