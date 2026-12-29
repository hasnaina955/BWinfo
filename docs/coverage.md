# Hardware coverage and measurement

The table compares bhwinfo’s source with the features REALiX documents for HWiNFO64 8.70, released December 22, 2026. Individual readings depend on hardware, firmware, permissions and drivers. [HWiNFO version history](https://www.hwinfo.com/version-history/) · [Product features](https://www.hwinfo.com/about-software/) · [Edition limits](https://www.hwinfo.com/licenses/)

| Area | bhwinfo | HWiNFO64 |
| --- | --- | --- |
| Platforms | Native Linux and Windows probes. The CLI also reads captured Linux filesystem trees. | Windows x64. The portable package also contains separate x86 and ARM64 programs. |
| Identification | CPU topology and features, firmware, memory modules, drives, network, PCI, USB, graphics and displays. | Extensive device hierarchy, including vendor-specific CPU, chipset, GPU and memory details. |
| Monitoring | Per-core CPU activity on Linux and Windows, memory, temperatures, clocks, fans, power, storage and network. Windows also reads dedicated VRAM usage by adapter, NVMe SMART health and battery health, cycles, temperature and charge rate where exposed. | Dedicated low-level support for many boards, embedded controllers, GPUs and drives. |
| Coverage gaps | Windows CPU die and board readings may need HWiNFO shared memory. Direct drive health queries target compatible Windows NVMe devices. | Broader direct board monitoring, drive diagnostics and failure prediction. |
| Displays and alerts | Sortable sensor table, session statistics, pinned sensors, plots, compact desktop overlay and CLI threshold rules. On Windows, `--panel` opens a sensor panel with a notification icon and `--tray` starts it in the notification area. | Tables, graphs, tray icons, customizable OSD and per-sensor alerts with user-defined actions. |
| Reports and recording | Text, JSON, XML, searchable HTML, CSV, NDJSON, inventory comparison and interactive recording replay. CLI automation is included under the MIT license. | HTML, CSV, XML and sensor logs. Automatic command-line reporting and logging require Pro on Windows x64. |
| Integration | Local JSON file publishing, an optional authenticated loopback API and optional HWiNFO shared-memory input. Remote fleet monitoring and a compatible shared-memory server are gaps. | Shared-memory output, third-party extensions, remote monitoring and local REST API. Edition limits apply. |
| Diagnostics | An optional [PowerShell stability check](stability.md) exercises one CPU worker and up to 64 MiB of test buffers for up to 60 seconds. It records telemetry and stops on reported heat. Full-memory validation and GPU or multi-worker stress testing remain gaps. | Basic stress testing and additional workloads in Pro. |

## Feed a local widget

The optional [snapshot server](../tools/serve-snapshot.ps1) reads a single JSON file from `--publish`. It uses PowerShell 7.4 or newer, binds only to IPv4 `127.0.0.1` and needs ordinary user permissions. Keep the snapshot in a private local directory. Reports can contain the hostname, interface addresses and device IDs.

On Windows, start the publisher in one terminal and leave it running.

```powershell
bhwinfo.exe --watch 1000 --mem --publish "$env:LOCALAPPDATA\bhwinfo-widget.json" | Out-Null
```

In a second PowerShell 7.4+ terminal at the repository root, create a fresh session token and start the server in its own window. Wait for the listening message before querying it.

```powershell
$env:BHWINFO_TOKEN = [Convert]::ToHexString([Security.Cryptography.RandomNumberGenerator]::GetBytes(32))
$snapshot = Join-Path $env:LOCALAPPDATA 'bhwinfo-widget.json'
Start-Process pwsh -ArgumentList "-NoProfile -File .\tools\serve-snapshot.ps1 -Snapshot `"$snapshot`""
$auth = @{ Authorization = "Bearer $env:BHWINFO_TOKEN" }
Invoke-RestMethod -Uri 'http://127.0.0.1:17851/health' -Headers $auth
Invoke-RestMethod -Uri 'http://127.0.0.1:17851/sensors' -Headers $auth
```

Only trusted local clients should inherit the token. Send it in the authorization header on every request. Keep it out of URLs, files and shell history. Close the server and publisher with **Ctrl+C** in their respective terminals, then clear the session variable with `Remove-Item Env:BHWINFO_TOKEN` and remove the snapshot when finished.

| HTTP/1.1 GET | Response |
| --- | --- |
| `/health` | `{"ok":true}` when a valid report can be read. A stopped publisher can leave an older file behind. |
| `/sensors` | The report's sensor array. |
| `/report` | The complete nine-section JSON snapshot. |

Use the literal host and port in the example. To choose another port, supply `-Port` to the script and update the client URL. The server checks the Host header, rejects Origin headers and sends no CORS permissions. It handles one client at a time, limits headers to 8 KiB and snapshots to 4 MiB, and returns HTTP 503 for missing, invalid or oversized snapshots. Each request has 1.5 seconds to supply headers and up to two seconds for the response body.

## Reproduce a Windows comparison

Use one physical Windows x64 system with a fixed power plan, display layout and repeatable workload. Record the OS, hardware, driver versions, app builds, access level, active sensors and configured polling interval. Keep HWiNFO shared-memory input disabled for independent runs. The Linux development environment cannot measure the Windows hardware drivers. Wine is useful for smoke testing only.

### GUI resource use

1. Launch one monitor at a time. Use HWiNFO64 in Sensors-only mode or `bhwinfo.exe --ui --tab 1`. Select a 1,000 ms polling period in each app. Press **I** in bhwinfo to cycle periods. Match enabled sensor groups as closely as possible, keep the window visible at the same size and turn off logging and overlays.
2. Open PowerShell 5.1 or newer with permission to read the target process. From the repository root, run the corresponding command below while that application is open. The harness observes the target and records the supplied interval. It does not change app settings. Use `-ProcessId` to select a particular instance.
3. Repeat at least three times per app, alternating the order. Save each trial under a distinct filename. Report medians across runs separately for idle and loaded workloads. Describe any differences in monitored hardware.

```powershell
.\tools\compare-windows.ps1 -Application HWiNFO64 -ConfiguredMs 1000 | Set-Content -Encoding UTF8 hwinfo-1.json
.\tools\compare-windows.ps1 -Application bhwinfo -ConfiguredMs 1000 | Set-Content -Encoding UTF8 bhwinfo-1.json
```

The defaults allow 15 seconds of warm-up and 60 seconds of observation. Process counters include cumulative CPU seconds, mean CPU use relative to one logical processor (100% means one busy thread), resident working set and private committed bytes. Memory summaries use the median, nearest-rank 95th percentile and maximum of roughly one-second observations. Driver work, GPU cost, child processes and transient peaks between samples can escape these counters.

### Sensor log cadence

Manually start CSV sensor logging in HWiNFO64. In a separate trial, run `bhwinfo.exe --watch 1000 --count 121 --csv` with output redirected to `bhwinfo.csv`. Match the sensor and logging intervals, workload and duration. The harness accepts comma- or semicolon-delimited HWiNFO logs with date and 24-hour time first. For alternate dates, pass a .NET pattern such as `-DateFormat 'M/d/yyyy'`. Use original logs with fractional seconds.

```powershell
.\tools\compare-windows.ps1 -Application HWiNFO64 -ConfiguredMs 1000 -SensorLog hwinfo.csv
.\tools\compare-windows.ps1 -Application bhwinfo -ConfiguredMs 1000 -SensorLog bhwinfo.csv
```

The script groups bhwinfo’s metric rows by sample, then reports intervals between logged timestamps and counts gaps longer than 1.5 times the target period. Clock adjustments, log buffering, per-device polling and different sensor counts can affect interpretation. These measurements describe logging regularity. UI redraw latency, actual sensor update frequency and scan duration require separate instrumentation.

### Review the trials offline

Save each JSON result in UTF-8. Open [compare.html](../tools/compare.html) locally and select an equal number of JSON measurements from each application in a single batch. The report shows medians across trials and differences relative to HWiNFO64. Select log results and process counters in separate batches. Measurements stay local. The viewer checks for duplicate records and inconsistent settings, but only you can verify matching hardware, enabled sensors and workload. Print the report to save a PDF.

### File size

Compare the byte lengths of the individual Windows x64 executable files. HWiNFO64.exe 8.70-6150 measured **12,694,504 bytes** inside the official portable ZIP. The complete ZIP bundles three architectures. Executable size alone gives no estimate of memory use, speed or total installed footprint. [Official download page](https://www.hwinfo.com/download/) · [Measured archive](https://www.hwinfo.com/files/hwi_870.zip)
