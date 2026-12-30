# Windows workload comparisons

See the [30 December 2026 benchmark and raw observations](benchmarks/windows-2026-12-30/README.md) for a worked example.

Use [workload-windows.ps1](../tools/workload-windows.ps1) in PowerShell 7.4 or newer on Windows. Each invocation measures one application or a control with both monitors closed. Choose a private local output directory. The script writes a separate JSON file per trial and returns its path.

## Sensor helper costs

When one BWinfoSensors process is present at the start of a BWinfo trial,
the JSON contains separate `monitor`, `helper` and `combined` results.
Combined metrics use the sum at each sample before calculating percentiles.
Working sets can include shared pages in both processes. The harness rejects
a helper that starts or stops mid-trial and requires it closed for controls
and HWiNFO trials. External WMI readers and drivers need separate accounting.
Confirm published channels in BWinfo before attributing any coverage to a helper.
The older `benchmark-windows.ps1` measures just the app process. It reports
the first CPU and RAM presentation, populated device view and first successful
background PDH collection separately. Rate deltas require a subsequent refresh.

## Set up one matched group

Keep the machine, power plan, cooling, display layout, window size and visibility, foreground work, app versions and privileges fixed. Disable overlays, logging and HWiNFO shared-memory input for independent trials. Match the sensor groups as closely as possible and record remaining differences. Use the same polling period in both applications. Set `-ConfiguredMs` only when you know the setting. If omitted, the report records 1500 ms for a newly launched BWinfo and null for attached monitors. The script cannot configure the apps or verify sensor cadence. For a separate logging test, see [sensor log cadence](coverage.md#sensor-log-cadence).

From the repo root, set the path to a trusted Windows build and a results directory.

```powershell
$trial = '.\tools\workload-windows.ps1'
$bw = '.\bwinfo.exe'
$out = Join-Path $env:TEMP 'bwinfo-workloads'
$settings = @{ Workload = 'Idle'; Seconds = 1800; WarmupSeconds = 30; ConfiguredMs = 1500; OutputDirectory = $out }
```

1. With both monitors closed, including tray icons, run the control. For idle this checks the sampling schedule. There is no monitor CPU or memory reading in the control.

   ```powershell
   & $trial @settings -Application Control
   ```

2. With both monitors still closed, measure BWinfo. The script waits up to 60 seconds for the first populated view before warm-up. It requests a normal close only for the copy it started. Add `-Panel` to test the native panel as a separate group.

   ```powershell
   & $trial @settings -Application bwinfo -Exe $bw
   ```

3. With BWinfo closed, start HWiNFO64 manually in Sensors-only mode. Confirm the polling period, wait for data and run the same trial. The script leaves HWiNFO open. Close it yourself before a control or BWinfo trial.

   ```powershell
   & $trial @settings -Application HWiNFO64
   ```

Omit `-Exe` to measure an existing BWinfo process. Supply `-ProcessId` to require a specific existing monitor. Only one monitor may run during an application trial. Each sample checks the process list and creation time. A second monitor at a sample, a missing target or a changed process identity invalidates the trial. A process that starts and exits between samples can escape detection.

Repeat each condition at least three times. Rotate the order, for example control/BWinfo/HWiNFO, HWiNFO/control/BWinfo and BWinfo/HWiNFO/control. Allow the machine to return to comparable conditions between runs. Preserve each result and report the median and range across complete runs per condition. Investigate partial or failed runs separately. Avoid drawing a performance conclusion from a single short run.

## Choose a workload

For each workload, change `$settings` and repeat the matched group. Idle and Game default to 600 measured seconds after 15 seconds of warm-up and support up to 86,400 measured seconds. For long sessions, inspect both the trace and the first-to-last change in memory. A positive endpoint difference alone cannot establish a leak.

**Game** observes a running game. Use a repeatable built-in benchmark or a fixed replay. Start each monitor first and attach to it without `-Exe` so the game keeps focus. Use the game process ID shown in Task Manager, replacing it when the game restarts. Match the replay segment, graphics settings, frame limit and foreground state. Use the game's own benchmark results for frame rates and frame times. The script records process costs only. It never launches a game, injects code or reads game memory. If access is denied, leave game protections in place and record the trial as unavailable.

```powershell
$settings.Workload = 'Game'
$settings.GameProcessId = [int](Read-Host 'Running game process ID')
$settings.Seconds = 180
$settings.WarmupSeconds = 15
& $trial @settings -Application Control
```

**Compression** and **Render** use one background worker with a clock deadline. Each defaults to 30 measured seconds and 3 warm-up seconds. The combined limit is 60 seconds. Start with a cool machine and observe temperatures independently. The harness has no thermal cutoff. Press **Ctrl+C** to stop. A unit in progress can finish before cleanup. Forced terminal closure can interrupt cleanup and output. No drivers or settings changes are required.

```powershell
$settings.Remove('GameProcessId')
$settings.Seconds = 30
$settings.WarmupSeconds = 3
$settings.Workload = 'Compression'
& $trial @settings -Application Control
$settings.Workload = 'Render'
& $trial @settings -Application Control
```

- Compression repeatedly deflates the same seeded 1 MiB block to a discard stream at the .NET Optimal setting. Compare completed MiB/s and per-block durations. This is a single-thread CPU workload. It does not measure disk or all-core performance.
- Render shades a 640 x 360 sphere under a rotating light in a CPU buffer at 60 scheduled slots per second. It skips expired slots. Compare completed frames, missed slots and drawing times. The proxy includes scheduler delays and excludes GPU presentation, game logic and display synchronization. Report it separately from gameplay. A missed slot is a proxy count and gives no evidence of a dropped game frame.

## Interpret the JSON

- `status` is `complete`, `partial`, `failed` or `cancelled`. A partial result had missing sample ticks, zero completed synthetic work or no observed game CPU time. Inspect `stage` and `rawSamples`. Parameter errors can occur before an output file exists.
- `monitor` and `game` each describe one process. `meanCpuOneCorePercent` uses cumulative processor time divided by measured wall time, with one fully occupied logical processor at 100%. `intervalCpuOneCorePercent` describes variation across observed intervals. Driver, helper-process and GPU work can fall outside these counters.
- `workingSetBytes` includes shared resident pages. `privateBytes` measures private committed memory. Both include baseline, end, signed change, mean, median, nearest-rank p95, maximum and sample standard deviation. Standard deviation is null for fewer than two observations. The baseline and approximately one-second samples can miss short peaks. `missedSampleTicks` counts gaps in the observer schedule. It does not measure monitor polling.
- `work` reports only completed synthetic units within the requested window. The last in-flight unit can be excluded. `unitDurationMs` excludes pacing waits. Idle and Game have null synthetic work. Separate control runs quantify observer and background variation only through their workload results.
- `executableSha256` identifies the file at the image path returned by Windows for the monitor. If Windows hides the path or denies file access the hash stays null. The harness never substitutes a guessed installation path. Restricted process-counter access fails the trial. JSON omits paths, PIDs, game names, window titles, sensor values, hostnames and device IDs. It includes runtime and OS versions, logical processor count and the monitor hash when available. Review files before sharing. This schema is separate from the idle comparison viewer.

## Smoke test

With both monitors closed, run the short controls and an optional owned BWinfo idle trial. Omitting `-Exe` skips the application trial. This test leaves its JSON files in the chosen directory.

```powershell
.\tools\test-workload-windows.ps1 -OutputDirectory $out -Exe $bw
```
