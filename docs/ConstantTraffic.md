# Can the world renderer send just the changed shader constants?

Keep complete immutable D3D11.1 constant buffers for now. Smaller transfers helped with sparse changes, but typical changes in the live scene landed in the range where the patch cost more CPU and GPU time.

## After packing

The [command audit](CommandReuse.md) found repeated geometry with frequently changing parameters. [PageTraffic](../tests/PageTraffic.h) compares the bytes actually uploaded, after deduplication and 256-byte padding. A new page can reuse a prior row only at the same position. Newly grown rows count as changes. A shrinking page with an identical prefix still needs the correct shorter range. The marker `pages` retains at most 8 MiB of previous data per stream during a [guarded motion run](RecordingStorage.md). Only counts and timings leave memory. Run [PageTiming](../tools/PageTiming.py) against a completed timing file.

Six live 30-second pans used Fixed Mode at 1,821 × 1,821 pixels per eye, an 80 Hz simulated headset and a stationary character in the Wizard’s Tower. The two middle runs included the probe. These measurements cover seconds 10 through 26 and exclude the probe from ordinary performance comparisons.

| Run | Stream | Pages | Mean KiB | Changed rows | Mean changed ranges | Pages ≤25% changed | Estimated byte savings | Probe µs/page |
| --- | --- | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 3 | Material | 463 | 941 | 47.55% | 2,838 | 0.65% | 50.89% | 182 |
| 3 | Surface | 463 | 519 | 47.07% | 1,394 | 3.46% | 51.37% | 90 |
| 4 | Material | 386 | 1,357 | 47.37% | 4,765 | 0.78% | 51.07% | 259 |
| 4 | Surface | 385 | 646 | 48.13% | 2,071 | 2.34% | 50.31% | 118 |

No skipped observations, no identical whole pages and no pages with 10% or fewer changed rows were observed in this window. Moving a constant to another offset may count as a change even if that constant has identical contents. A stable placement scheme is a separate experiment. Texture reuse and retained meshes have different inputs and lifetimes.

## Isolated GPU transport

[UniformTransitTests](../tests/UniformTransitTests.cpp) exercises 1.5 MiB synthetic pages with clustered and scattered changes. SSE2 compares 16-byte rows without interpreting floating-point bits. A packet includes an eight-byte prefix and mask per 32 rows, then all changed rows in order. A compute shader takes the remaining rows from the preceding resident buffer, writes a fresh raw buffer and copies that to a constant buffer. Hardware checks read back the complete result and the offset-bound shader output. The ordinary control submits an immutable constant buffer.

`UniformTransitTests --cpu` checks packing and row accounting. On a D3D11.1 machine, `UniformTransitTests --gpu 80` alternates submission order and both directions. All 12 distributions passed on the test Radeon. Timings below are medians in microseconds through a shared first-use copy. CPU totals include packing. GPU times can exclude deferred driver work. They overlap with CPU submission.

| Changed | Layout | Bytes sent by patch | CPU full | CPU patch | GPU full | GPU patch |
| ---: | --- | ---: | ---: | ---: | ---: | ---: |
| 1% | Scattered | 40,304 | 149.35 | 102.00 | 3.04 | 16.00 |
| 10% | Clustered | 181,856 | 142.80 | 105.05 | 2.64 | 20.44 |
| 10% | Scattered | 181,856 | 153.30 | 130.60 | 2.64 | 20.80 |
| 25% | Scattered | 417,792 | 151.70 | 172.60 | 2.64 | 29.10 |
| 50% | Scattered | 811,008 | 132.85 | 196.95 | 2.64 | 43.08 |
| 100% | Scattered | 1,597,440 | 126.45 | 174.70 | 2.64 | 68.84 |

These controls already have two same-sized pages and a resident predecessor. Any live version would also have to handle growth, cold starts, retirement and synchronization across builders and eyes. Only consider that work if a future organization of the data produces sustained sparse changes.
