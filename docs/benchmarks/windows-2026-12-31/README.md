# BWinfo 0.4.0 Windows candidate measurements

Measured on 31 December 2026 on the same Windows 11 PC with a Ryzen 5 5500, 12 logical processors and Radeon RX 570. The released 0.3.0 executable and local 0.4.0 candidate were both launched from Downloads. An existing BWinfo session and HWiNFO64 remained open. No HWiNFO channels were imported during these trials.

## Sampling at 100 ms

Five runs per executable used `--cli --watch 100 --count 41 --ndjson`, alternating which version went first. Channel counts use the 40 warm frames per run. Intervals use all 41 timestamps. The table gives pooled medians and nearest-rank p95.

| Build | Numeric channels | Range | Median interval | p95 | Longest | Over 150 ms |
| --- | ---: | ---: | ---: | ---: | ---: | ---: |
| 0.3.0 | 130 | 130–132 | 100.006 ms | 101.154 ms | 104.916 ms | 0/200 |
| 0.4.0 | 234 | 232–240 | 99.988 ms | 100.995 ms | 120.579 ms | 0/200 |

The 80% increase includes software metrics such as per-processor performance and interrupt counters. The candidate had a longer worst interval. Neither run set lost a logical processor load channel or repeated a name and kind pair within a warm frame. A fast application refresh does not guarantee a fresh underlying hardware sample.

The count includes sensor rows beginning with a signed or unsigned number, excluding kinds ending in `-info`, `event-log-status` and HWiNFO imports. Counts vary with the active devices and counters. [Summary](comparison.json) and [per-run counts and intervals](intervals.json) are local aggregate data. The first group in the interval file is 0.3.0.

## Advanced reader

The 0.4.0 candidate ran a separate 15-frame trial at 500 ms with the bundled helper and PawnIO. Its median was **335 numeric channels** after the first frame. All 15 frames included 98 helper rows. Those include 12 fixed memory timing specifications, leaving 323 median rows after excluding those specifications. Other counters can also represent limits or reported zero values. Fan control percentages and fan speed are different measurements.

A separate diagnostic sample reported CPU die temperature, six board temperatures, nine fan speeds, drive health and eight component power readings. No wall-input meter was present. See [helper and diagnostic group counts](advanced.json). The helper refreshes independently of the dashboard.

## Dashboard overhead

The new dashboard ran for 60 seconds after 15 seconds of warm-up with the helper off. The process used 0.52% of one CPU core, 36.05 MiB median resident memory and 31.39 MiB median private commit. The window title appeared at 111 ms in this single launch. This measures the time until Windows exposed the title. Sensor readiness comes later. [One-second samples](observation.json) include elapsed milliseconds and cumulative CPU seconds.

The existing monitors and other workloads were active. No matched HWiNFO log was supplied. These trials cannot establish comparative sensor accuracy, unique physical sensor counts or a performance win against HWiNFO. For a local comparison, see the [CSV header comparison guide](../../compare-coverage.md).

## Windows SHA-256

- 0.3.0 `c1b8a0fce7eca3eb36550dffc3ca2c2eb0d733233ea7cd577d2c1ddf178bb631`
- 0.4.0 `e13301527b73681b016001aec1ce6056f9cef8990c4937abd0f5084ac5e15155`
