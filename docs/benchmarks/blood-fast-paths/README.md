# Blood performance and energy tracking

December 31, 2026 · Windows 11 x64 and Ubuntu 24.04 under WSL2 · Ryzen 5 5500 with 12 logical processors · Radeon RX 570

These runs compare the previous bundled BWinfo build at `18c80c8` with `3dd5daa`. Both have the same optional embedded helper. It stayed off for these tests. The [raw measurements](measurements.json) include the Windows binary hashes, timings, category names, sensor counts and logging intervals. See the [earlier HWiNFO comparison](../windows-2026-12-30/README.md) for its separate workloads and limitations.

## Results

All times are median elapsed milliseconds. Each row measures its own workload.

| Workload | Before | After | Change |
| --- | ---: | ---: | ---: |
| Windows panel update through paint, 64 sensors | 16.124 | 2.230 | 7.23× faster |
| Windows panel update through paint, 4,096 sensors | 770.656 | 2.863 | 269.2× faster |
| Windows full JSON inventory | 1,422.363 | 1,234.960 | 13.2% less elapsed time |
| Windows memory-only CLI | 28.530 | 27.560 | 3.4% less elapsed time |
| Windows CPU-only CLI | 27.225 | 27.875 | 2.4% more elapsed time |
| Linux disk inventory, 16 devices | 3.276 | 3.099 | 1.06× faster |
| Linux disk inventory, 256 devices | 12.955 | 10.213 | 1.27× faster |
| Linux disk inventory, 1,024 devices | 65.742 | 29.850 | 2.20× faster |

The large improvement applies specifically to updating a synthetic, oversized native table. The new virtual list supplies visible cells on demand. Each panel trial starts with a preformatted five-column buffer and excludes hardware access and Blood formatting. The full process and real hardware inventory have smaller gains. In particular, overlapping work reduced JSON elapsed time while median process CPU time increased from 1,437.5 to 1,578.1 ms. Short runs on one active machine do not establish an overall reduction in power consumption or a performance lead over HWiNFO.

Both Windows builds produced 46 sensor entries and 3 network adapters in each full inventory. At a requested 100 ms logging interval, 60 subsequent samples per build had all 12 logical CPU rows. The 95th percentile interval was 100.751 ms before and 100.762 ms after. The sample count excludes the initial warm-up reading.

## Reproduction

Use the same host and release flags for both versions. Keep the hardware configuration, sensor providers and desktop size fixed. Close unrelated monitoring programs. Run each workload separately.

* **Table** — From a Visual Studio x64 developer shell, compile the same [panel harness](../../../tools/benchmark-panel.c) once for each source directory. Use `cl.exe /nologo /O2 /MT /std:c17 /utf-8 /D_WIN32_WINNT=0x0A00 /I<source> tools\benchmark-panel.c /Fe:bench.exe /link shell32.lib comctl32.lib gdi32.lib user32.lib`. Run the binaries in before, after, after, before order. The harness sets the same 940 by 390 table viewport, changes every reading and checks the row count. Each run covers 64, 4,096 and 64 rows. Each group has 3 warm-ups followed by 15 timed frames using QueryPerformanceCounter. Pool `throughPaintUs` by size and variant, then divide by 1,000. This measures synchronous control paint and GDI flush, excluding desktop compositor latency.
* **Windows CLI** — Put the two executables under `before\bwinfo.exe` and `after\bwinfo.exe` in an empty staging directory. Run [benchmark-cli-pair.ps1](../../../tools/benchmark-cli-pair.ps1) with `-Stage <directory>`. The harness uses two rounds of before, after, after, before for each single-scan mode, plus one round of 31-frame NDJSON recordings. It reads stdout fully before stopping the timer and parses it afterward. Reported intervals use the timestamps in the recordings.
* **Linux** — Build both CLI binaries on Linux using Blood 0.0.26 and Clang 20. Run `python3 tools/benchmark-mounts.py /path/to/before /path/to/after` on a Linux filesystem. The [fixture generator](../../../tools/benchmark-mounts.py) creates four mounts per device, warms each binary once and compares every output byte. Each test includes process startup and file access.

## Power verification

The Blood suite covers a 1,000 W hour, changing loads, pause and resume, clock rollback, gaps, source changes, GPU deduplication, a stale meter, disabled offline integration, retrying a failed save, restart, replay and daily retention. Native Windows tests cover the original HWiNFO input label, watt unit and freshness checks.

The delivered executable passed the Windows smoke check with a 100.624 ms p95 interval and no missing CPU samples across 20 intervals. A controlled 200 W file input over 3.0252069 seconds accumulated 0.16806705 Wh. The second dashboard left the history file untouched. A stale file stopped integration. Real PC estimates use observed component telemetry and configurable assumptions. Accuracy against a physical wall meter remains unverified.
