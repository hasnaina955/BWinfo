# BWinfo and HWiNFO64 on Windows 11

**30 December 2026** · [BWinfo source](https://github.com/hasnaina955/BWinfo/commit/fee5f94bf64268665452dd7131d40d9a864b2df2) · [Measurements](measurements/) · [Reproduction steps](#reproduce-the-tests)

The BWinfo dashboard used **40.20 MiB** of resident memory, down **56.2%** from 91.88 MiB in the previous build. In a separate trial, [the dashboard and optional helper together](#optional-cpu-and-motherboard-sensors) used **74.51 MiB**. HWiNFO64 used 94.96 MiB in the later Sensors-only trial. BWinfo's process used less CPU during compression and gameplay, but the workloads themselves ran slightly faster with HWiNFO. The tests establish neither equivalent sensor coverage nor an overall performance lead.

The machine ran Windows 11 Pro build 26300 on a Ryzen 5 5500 (6 cores, 12 threads) with a Radeon RX 570, 16 GiB of RAM, an NVMe SSD and a SATA hard drive. The power plan was Balanced. BWinfo ran as a standard user at a 1.5 s refresh interval. HWiNFO64 8.70-6150 ran elevated in Sensors-only mode. Its polling interval was unconfirmed. The monitors ran separately. Background activity, window sizes and enabled sensor groups varied.

## Monitor overhead

Each idle trial used a 15 s warm-up and 60 s of measurement. The two loaded trials used a 3 s warm-up and 30 s of measurement each. The optional CPU and board sensor helper was closed throughout these comparisons.

| Workload | BWinfo dashboard CPU | HWiNFO64 CPU | BWinfo resident MiB | HWiNFO64 resident MiB |
| --- | ---: | ---: | ---: | ---: |
| Idle | 4.35% | 5.78% | 40.20 | 94.96 |
| Compression | 1.51% | 6.97% | 40.54 | 94.96 |
| Game replay | 0.73% | 8.17% | 39.55 | 95.28 |

CPU is cumulative process CPU time divided by elapsed wall time, with 100% representing one logical processor. Resident memory is the median working set. Private commit includes pages that may be outside RAM. These measurements exclude GPU time and work performed in other processes or drivers. [Later HWiNFO trials](measurements/fresh/) · [BWinfo dashboard](measurements/BWinfo-Dashboard-20261230-090350-817.json) · [All workload samples](measurements/)

### Impact on the workload

| Configuration | Compression in 30 s | Game process CPU time in 30 s | Timedemo FPS, three trials | Median FPS |
| --- | ---: | ---: | --- | ---: |
| Both monitors closed | 1,296 MiB | 55.55 s | 1243.2 / 1277.3 / 1295.0 | 1277.3 |
| BWinfo dashboard | 1,246 MiB | 56.27 s | 1226.8 / 1277.3 / 1260.0 | 1260.0 |
| HWiNFO64 Sensors-only | 1,260 MiB | 58.55 s | 1195.4 / 1313.2 / 1277.3 | 1277.3 |

- **Compression** used one thread to deflate a seeded 1 MiB block repeatedly. Throughput was 3.9% below the control with BWinfo and 2.8% below it with HWiNFO. There was one completed run per condition. An [interrupted HWiNFO trial](measurements/excluded/) is marked failed and excluded.
- **Game replay** used Freedoom 2 v0.13.0 DEMO1 in dsda-doom v0.30.2, windowed OpenGL at 960 × 540 with sound disabled. Process CPU seconds can exceed wall time across multiple threads.
- **Timedemo** measured the engine's uncapped throughput over the same 2,664 game ticks. Warm-ups were excluded. The approximately 1.4% difference in medians was smaller than the spread of the trials. These short runs say little about display frame times, other games or repeatable gaming impact. [Control and BWinfo runs](measurements/game-timing.json) · [HWiNFO runs](measurements/fresh/game-timing.json)

### Build comparisons and repeats

| 60 s trial | Resident MiB | Private commit MiB | CPU, one core |
| --- | ---: | ---: | ---: |
| Previous dashboard | 91.88 | 117.29 | 1.22% |
| Updated dashboard | 40.20 | 32.68 | 4.35% |
| Previous native panel | 26.89 | 9.98 | 0.49% |
| Updated native panel | 31.33 | 11.05 | 11.14% |
| HWiNFO64, first session | 82.95 | 62.34 | 6.22% |
| HWiNFO64, later session | 94.96 | 62.21 | 5.78% |

The native panel used more CPU and memory in these captures. Both versions also showed substantial CPU variation in shorter repeats, so the cause of the CPU difference remains uncertain.

| 15 s repeat after 3 s warm-up | Resident MiB | Private commit MiB | CPU, one core |
| --- | ---: | ---: | ---: |
| Previous dashboard | 95.79 | 104.68 | 4.79% |
| Updated dashboard | 39.88 | 32.71 | 5.10% |
| Previous panel | 30.68 | 10.51 | 10.93% |
| Updated panel | 31.02 | 10.69 | 12.39% |

[Previous captures](measurements/prior/) · [Updated panel](measurements/BWinfo-Panel-20261230-090350-817.json) · [Previous repeats](measurements/repeat-original/) · [Updated repeats](measurements/repeat-new/)

In a separate [five-minute dashboard run](measurements/workload-bwinfo-Idle-20261230-091115-7664588.json), CPU averaged 1.49% of a core. The working set started at 39.71 MiB, had a median of 40.16 MiB and finished at its peak of 40.44 MiB. Private commit changed by −0.09 MiB. The harness missed zero process observations. A five-minute run cannot rule out longer-term growth.

## Startup

The table shows medians of three launches in milliseconds. The OS reported window creation separately from the app's presentation signals. HWiNFO startup was excluded because it required interactive administrator approval and a launch dialog.

| View | Window | CPU model and RAM | Populated view | First Windows counter collection |
| --- | ---: | ---: | ---: | ---: |
| Previous dashboard | 372 | — | 1963 | — |
| Updated dashboard | 53 | 110 | 483 | 1203 |
| Previous panel | 77 | — | 1828 | — |
| Updated panel | 79 | 138 | 556 | 1308 |

The dashboard displayed its device overview in 475, 501 and 483 ms. The previous build waited for Windows performance counters before showing the populated view. The new build starts them in parallel. Rate deltas appear on a subsequent refresh. **483 ms measures the overview**, while the first counter collection took about 1.2 s. Dashes indicate missing instrumentation in the older build.

## CLI latency and sample completeness

| Five process launches, median | Previous | Updated |
| --- | ---: | ---: |
| Memory only | 1,707.88 ms | 32.67 ms |
| Full JSON | 1,741.86 ms | 1,561.40 ms |

The memory-only command now skips unrelated device discovery. [Previous CLI times](measurements/prior/cli-times.json) · [Updated CLI times](measurements/cli-times.json). Both tests captured redirected output and alternated query order. The older memory command also passed `--no-color`.

| NDJSON at 100 ms, 150 intervals | Median | p95 | Intervals over 150 ms | Incomplete samples after the first |
| --- | ---: | ---: | ---: | ---: |
| [Previous](measurements/baseline-100.json) | 100.028 ms | 101.439 ms | 0 | 20 |
| [Intermediate](measurements/interim/after-100.json) | 99.988 ms | 100.771 ms | 0 | 0 |
| [Updated](measurements/final-100.json) | 99.971 ms | 100.786 ms | 0 | 0 |

Missing rows in the previous build were per-core CPU readings. The comparison counts rows by sensor kind against the maximum observed after warm-up. The first report cannot contain all rate deltas. A separate Windows smoke test during build activity found all 12 logical CPU rows in every post-warm-up sample, with p95 of 104.20 ms and one interval over 150 ms.

Earlier baseline traces measured [100 ms](measurements/prior/cadence-100.json) and [1,000 ms](measurements/prior/cadence-1000.json) targets over 100 and 30 intervals. Their p95 intervals were 100.859 and 1,002.894 ms. Timestamps indicate report cadence. Hardware updates can be slower, including the 30 s drive-health cache.

## Optional CPU and motherboard sensors

### Final build with the helper

The [combined trial](measurements/combined/) attached to an already running dashboard and BWinfoSensors. After 15 seconds of warm-up it recorded all 60 seconds of process observations, with HWiNFO closed. The interval, selected tab, window visibility and user activity were uncontrolled. Treat this as an additional observation, separate from the isolated dashboard runs.

| Process | Resident MiB | Private commit MiB | CPU, one core |
| --- | ---: | ---: | ---: |
| Dashboard | 36.62 | 29.84 | 0.62% |
| Helper | 37.89 | 24.05 | 0.26% |
| Combined | 74.51 | 53.89 | 0.89% |

The combined row uses sample-by-sample sums before rounding. Shared pages may appear in both working sets. A separate [channel count](measurements/combined/channels.json) taken just afterward with the same build found 38 nonzero readings, including one CPU temperature, six board temperatures and three fans. Only counts by sensor type were retained for this check.

### Earlier build with the helper

[Five samples](measurements/independent.json) with HWiNFO closed contained 37 nonzero CPU and board channels via LibreHardwareMonitorLib 0.9.6 and the signed PawnIO driver. Ryzen Tctl/Tdie ranged from 73.9 to 74.6 °C, the system board from 46.0 to 46.5 °C and the pump from 2,222 to 2,255 RPM. The table also displayed CPU socket, VRM and chipset temperatures. These readings have no external calibration. Zero and unavailable provider values are omitted.

This trial used an **intermediate dashboard** before the final Windows counter startup change. The elevated helper refreshed about once a second. The compression and game trials used the dashboard alone.

| Simultaneous readings over 61.1 s | Resident MiB | Private commit MiB | CPU, one core |
| --- | ---: | ---: | ---: |
| Dashboard | 39.66 | 31.77 | 4.81% |
| Helper | 38.08 | 23.79 | 0.23% |
| Combined | 77.75 | 55.56 | 5.04% |

The [helper trace](measurements/helper.json) uses launch numbers in place of local process IDs. The table uses the last 61 observations from the third launch. Memory totals are added per observation before taking medians, and may count shared pages twice. The [separate 60 s dashboard sampler](measurements/enhanced/) recorded 4.79% of a core. An [earlier 20 s development run](measurements/interim/) used 39.29 MiB at 1.33% of a core.

## Reproduce the tests

Use the [Windows workload guide](../../workload-windows.md) and [sensor setup](../../sensor-sources.md). For a closer comparison, match polling intervals, enabled channels, window size and power settings. Run one monitor at a time, alternate order and repeat each workload. Keep hardware inventories and unsanitized logs private.

From the repository root, use PowerShell 7.4 or newer with a trusted build named `bwinfo.exe`. Choose a new local results directory. Run the following with HWiNFO and the helper closed.

```powershell
$results = Join-Path $env:TEMP 'bwinfo-trials'
$exe = '.\bwinfo.exe'
.\tools\benchmark-windows.ps1 -Mode Both -Exe $exe -Launches 3 -WarmupSeconds 15 -Seconds 60 -RequireReady -OutputDirectory $results
.\tools\smoke-windows.ps1 -Exe $exe -Panel -CadenceSamples 150
.\tools\workload-windows.ps1 -Application bwinfo -Exe $exe -Workload Idle -Seconds 300 -WarmupSeconds 15 -OutputDirectory $results
.\tools\workload-windows.ps1 -Application Control -Workload Compression -Seconds 30 -WarmupSeconds 3 -OutputDirectory $results
.\tools\workload-windows.ps1 -Application bwinfo -Exe $exe -Workload Compression -Seconds 30 -WarmupSeconds 3 -OutputDirectory $results
```

For HWiNFO, leave BWinfo closed, start Sensors-only and run the workload script with `-Application HWiNFO64` and no `-Exe`. Use 60 s for idle. For game trials, supply the running game PID as described in the guide, then run the engine's separate `-timedemo` mode using DEMO1 from the same WAD. The first HWiNFO session used a local variant of the comparison script to identify the elevated executable by its verified install path and leave the polling interval unknown. The later workload harness reads process counters using limited query access.

### Binary provenance

The [previous candidate](https://github.com/hasnaina955/BWinfo/actions/runs/52651933586) shared the source tree of [11c394e](https://github.com/hasnaina955/BWinfo/commit/11c394e858d76d4195134be92c54b8cbeb66545a). Both Windows builds identified themselves as 0.1.1. The published v0.1.0 binary was not used. Sizes below are for the executables alone.

| Binary | Bytes | SHA-256 |
| --- | ---: | --- |
| Previous BWinfo | 2,967,040 | `c7e29c1abc1d95fdc10943be156689ccd30ae2edd8f3e6522d98775034da1371` |
| Updated BWinfo | 3,030,528 | `5784d47b4139e22ed8897cae0bf828aa226157acf90d155584ad0cd20a3861b9` |
| BWinfoSensors | 7,680 | `bba30a9f58777bd9240e9719505358880d4eb1fc050d57c29eb51b5f4b8fc6e9` |
| HWiNFO64 | 12,694,504 | `8ec6b6363144996c0c8a2a0bd20214bea3767668af288a9e46e767fc776f0d8d` |

For the earlier Linux probe benchmark and the published v0.1.0 size comparison, see [Redline measurements](../../redline/comparison/README.md).
