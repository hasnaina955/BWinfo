# Short CPU and memory check

Use PowerShell 7.4 or newer and a trusted bhwinfo executable. Run this command manually in the repository root when the machine is cool and idle. Choose a private local output directory.

```powershell
.\tools\stability.ps1 -Bhwinfo .\bhwinfo.exe -OutputDirectory .\results
```

One worker repeats an integer sum-of-squares check and compares two buffers filled from matching seeded random streams. The defaults are 10 seconds, 16 MiB of test buffers and an 80 °C cutoff. Set `-Seconds` from 1 to 60, `-MemoryMiB` from 2 to 64, and `-StopC` from 40 to 90. The shell, runtime and monitor use additional memory. Startup and teardown add time. Press **Ctrl+C** to cancel.

The script requests bhwinfo snapshots every 500 ms. It stops at the first reported Celsius reading at or above the cutoff, including non-CPU readings. The default requires a recognizable CPU temperature before and during the run. If you can independently monitor cooling, `-AllowMissingCpuTemperature` permits a run with a warning when no CPU reading is identifiable. This retains the cutoff for any reported readings. Labels are heuristic, and sensors can be absent, delayed or stale. The cutoff depends on telemetry and cannot guarantee a safe temperature.

The output directory receives a JSON result and a matching NDJSON recording. The latter can include host and device identifiers. Replay it with `bhwinfo.exe --replay <recording.ndjson>`. Review `outcome`, `completedPasses`, `missingCpuTemperature` and `peakObservedC` in the summary. A completed run checks only the exercised arithmetic and allocated memory over a short interval. It cannot certify stability, test all RAM, or validate GPU, drive or power-supply behavior.
