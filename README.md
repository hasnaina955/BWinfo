[![BWinfo · Follow every spike · Watch the 28-second launch film](docs/redline/cover.jpg)](https://github.com/hasnaina955/BWinfo/raw/refs/heads/main/docs/redline/Redline.mp4)

# BWinfo

[![Build and tests](https://github.com/hasnaina955/BWinfo/actions/workflows/ci.yml/badge.svg?branch=main)](https://github.com/hasnaina955/BWinfo/actions/workflows/ci.yml)
[![Latest release](https://img.shields.io/github/v/release/hasnaina955/BWinfo?color=dc263d&label=download)](https://github.com/hasnaina955/BWinfo/releases/latest)
[![Blood 0.0.26](https://img.shields.io/badge/Blood-0.0.26-dc263d)](https://github.com/anomalyco/blood/releases/tag/v0.0.26)
[![MIT license](https://img.shields.io/badge/license-MIT-555)](LICENSE)

**A native hardware monitor for Windows and Linux, built with [Blood](https://blood-lang.org/).** Watch live sensors, record a workload, then step through the exact moment a temperature or power reading crossed a limit.

**[Windows installer](https://github.com/hasnaina955/BWinfo/releases/latest/download/BWinfo-Setup.exe)** · [Portable EXE](https://github.com/hasnaina955/BWinfo/releases/latest/download/bwinfo.exe) · [Linux downloads](#download-bwinfo-040) · [Watch Redline · 28 seconds](https://github.com/hasnaina955/BWinfo/raw/refs/heads/main/docs/redline/Redline.mp4) · [Windows benchmarks](docs/benchmarks/windows-2026-12-30/README.md) · [Hardware coverage](docs/coverage.md) · [CLI](#cli) · [Build from source](#building--testing)

## What’s new in 0.4.0

- On Windows, use **BWinfo-Setup.exe** for a per-user install with optional daily updates, or keep using the portable app. See [Windows setup and updates](docs/installation.md). Linux users can [install the Debian package](docs/linux-install.md) or extract a tarball. The Debian package is upgraded manually.
- Open [Power](#power-and-electricity-use) to set a price per kWh in INR, EUR or USD. The dashboard shows the hourly, session and cumulative cost of tracked electricity.
- Windows adds per-processor performance, parking and interrupt metrics, storage activity, and supported GPU readings. The optional reader adds fan control levels, ATA attributes and memory timing specifications. Linux adds hardware limits, thermal trip points, fan PWM and energy counters where available. Availability depends on hardware and permissions.
- To check what your machine reports, see the [offline HWiNFO CSV comparison](docs/compare-coverage.md). The tool reads only the HWiNFO header. A count includes software counters and may include static specifications. It cannot establish equivalent hardware support.

## Download BWinfo 0.4.0

| Download | Best for |
| --- | --- |
| [Windows x64 installer](https://github.com/hasnaina955/BWinfo/releases/download/v0.4.0/BWinfo-Setup.exe) | Install for your Windows account with Start menu shortcuts and optional daily updates. Requires .NET Framework 4.8. |
| [Windows x64 portable EXE](https://github.com/hasnaina955/BWinfo/releases/download/v0.4.0/bwinfo.exe) | Open the dashboard directly. Includes the optional sensor helper and C runtime. |
| [Windows x64 ZIP](https://github.com/hasnaina955/BWinfo/releases/download/v0.4.0/bwinfo-0.4.0-windows-x86_64.zip) | Includes the same EXE, a sample recording, diagnostics and the [controls guide](docs/controls.md). |
| [Debian / Ubuntu amd64](https://github.com/hasnaina955/BWinfo/releases/download/v0.4.0/bwinfo-0.4.0-linux-amd64.deb) | Install the desktop app and CLI with [APT](docs/linux-install.md). |
| [Linux x86-64 desktop](https://github.com/hasnaina955/BWinfo/releases/download/v0.4.0/bwinfo-0.4.0-linux-desktop-x86_64.tar.gz) | Extract and run `./bwinfo --ui`. Includes the CLI and the Vulkan renderer. Requires a Vulkan driver and desktop libraries. |
| [Linux x86-64 CLI](https://github.com/hasnaina955/BWinfo/releases/download/v0.4.0/bwinfo-0.4.0-linux-x86_64.tar.gz) | Take inventory and log sensors from the terminal. |

The Windows installer and portable app are **unsigned** and target Windows 10 or 11 on an x86-64-v3 CPU (including AVX2). Compare the SHA-256 hash of your download with the [release checksums](https://github.com/hasnaina955/BWinfo/releases/download/v0.4.0/SHA256SUMS.txt) before opening it. For the installer, run `Get-FileHash .\BWinfo-Setup.exe -Algorithm SHA256` in PowerShell.

## Replay a temperature spike

Extract the Windows ZIP and open PowerShell in the folder containing `bwinfo.exe`. Start the included 44-sample recording on the Alerts page.

```powershell
.\bwinfo.exe --replay example.ndjson --tab 5
```

Watch the GPU junction cross **85 °C twice** and peak at **93 °C**. Press **Space** to pause, **N** to advance one sample, and **R** to rewind. Switch to **Overview** to see how the CPU and RAM behaved at the same moment.

![BWinfo overview with activity graphs and per-core CPU readings from the demo](docs/dashboard.png)

<details>
<summary>See the sensor table and compact overlay</summary>

![Sensor table with filters, pins and current, minimum, peak and average readings](docs/redline/assets/sensors.png)

<img src="docs/redline/assets/overlay.png" width="480" alt="Compact BWinfo overlay with CPU, GPU, memory and temperature readings">

</details>

The screenshots and [Bloodshot film](docs/redline/README.md) use a simulated workstation. See the [measurements](docs/redline/comparison/README.md) for the Windows executable sizes and the Linux probe benchmark.

## Windows performance

See the [Blood performance measurements](docs/benchmarks/blood-fast-paths/README.md) for Windows panel redraws, CLI launch times, logging intervals and Linux disk scans.

In a [Windows 11 comparison with HWiNFO64](docs/benchmarks/windows-2026-12-30/README.md), the development dashboard used **40.20 MiB** of resident memory, down from **91.88 MiB** in the previous build. The dashboard and optional sensor helper together used **74.51 MiB** in a separate trial. The report also covers startup, CLI, sensor completeness, compression and games. Sensor coverage and polling differed between applications.

## Windows x64

BWinfo was previously named bhwinfo. Existing NDJSON recordings still work.

The portable `bwinfo.exe` launches the dashboard on Windows 10 or 11 x64. Run it from an ordinary user account. The normal window uses a low-memory software renderer with DirectWrite. Set `BWINFO_D3D12=1` to use the Direct3D 12 renderer. Offscreen screenshots still use the GPU path. If the graphics host cannot open, BWinfo tries a Win32 sensor panel. Choose the panel directly on older GPUs or remote desktops.

```powershell
.\bwinfo.exe --panel
.\bwinfo.exe --tray
.\bwinfo.exe --overlay
.\bwinfo.exe --cli --json
```

The panel supports pausing, changing intervals, rescanning, resetting statistics, copying readings and switching to inventory. Press **Ctrl+F** to match a sensor label, type or source and **Esc** to clear it. Filtering leaves monitoring and alerts active. Minimizing the panel sends it to the notification area. Click the pulse icon to restore the panel or right-click to quit. The tooltip shows the latest readings. A threshold crossing requests a Windows notification, subject to desktop settings.

See [hardware coverage and testing](docs/coverage.md) for supported readings, feature gaps, the optional local API and Windows comparison tools. The Windows release job checks the CLI and opens and closes the native sensor panel on a GitHub-hosted Windows runner. Device-specific readings still need verification on physical hardware.

### Measuring startup and RAM

The dashboard opens without a separate console or an elevation prompt. Live device discovery overlaps window creation. Use `--panel` for the compact native sensor table. CPU and memory appear first, followed by the device inventory. Windows performance counters initialize in parallel and join the live view on a later refresh. CLI calls preserve redirected output and attach to an existing terminal when needed. Windows shells can return immediately for GUI executables. Use `.\bwinfo.exe --version | Out-String` in PowerShell or `start "" /wait bwinfo.exe --version` in Command Prompt when the shell must wait.

See the [Windows startup and memory protocol](docs/coverage.md#startup-and-idle-memory-on-windows) for the benchmark included in the Windows ZIP.

## Desktop

The [controls guide](docs/controls.md) covers every dashboard page, the overlay, replay, keyboard shortcuts and the Windows tray panel.

Run `bwinfo --ui` for the full dashboard or `bwinfo --overlay` for the compact CPU, GPU, RAM, and temperature monitor. The compact view requests a floating window where supported by the desktop. Windows opens the dashboard by default. Use `--cli` to force terminal output.

| View | What to do |
| --- | --- |
| Overview | Watch CPU and memory trends, switch to GPU activity when available, and inspect individual logical CPUs. |
| Sensors | Filter readings, pin a row with +, and click column headings to sort current, minimum, maximum, and average readings. |
| Storage & Net | Review drives, mounts, interfaces, link state, and transfer rates. |
| PCI & USB | Inspect device IDs, vendors, slots, and drivers. |
| System | Review CPU features, firmware, memory modules, graphics adapters, and displays. |
| Alerts | Change temperature, CPU, and memory limits. Track current warnings, peak values, and threshold crossings. |
| Power | View live watts, session and cumulative kWh, estimated cost and the last 30 days monitored. |
| Diagnostics | Review current warnings, hardware history, sensor coverage and missing data. Follow a finding to the relevant page. |

Press **1–8** to change views, **Space** to pause or resume, **I** to cycle between 0.5, 1, 1.5, 3, and 5 seconds, **R** to rescan hardware, and **T** to toggle the theme. **Reset statistics** restarts session totals and preserves saved energy history.

```sh
bwinfo --ui --light --tab 1
bwinfo --screenshot overview.png
bwinfo --tab 5 --screenshot alerts.png
bwinfo --overlay --screenshot monitor.png
```

CLI tab numbers run from 0 to 7 in the order shown above. Screenshots use an offscreen surface. Linux screenshots of the overview, overlay, sensors, and alerts collect a short burst of samples for history and statistics.

## Hardware diagnostics

Press **8** or run `bwinfo --ui --tab 7`. **Findings** includes historical observations. **Issues** shows warnings and critical conditions. **Coverage** and **Gaps** identify the channels available in the current sample. Open **Sensors → Health** for the underlying readings.

```sh
bwinfo --diagnose
bwinfo --diagnose --html > health.html
bwinfo --diagnose --json
bwinfo --diagnose --ndjson --watch 1000 --count 60 > health.ndjson
```

Read the [diagnostics guide](docs/diagnostics.md) for thresholds, optional hardware sources, event history and sampling limits. See the [Windows sensor coverage measurements](docs/benchmarks/sensor-coverage/README.md) for a comparison with the previous release.

## Power and electricity use

Open **Power** with **7** or run `bwinfo --ui --tab 6`. Leave the dashboard running or use `bwinfo.exe --tray` on Windows to track while the panel is hidden. **One electricity unit is 1 kWh**, equivalent to 1,000 W for one hour. The chart shows up to 60 consecutive samples. The average is time-weighted. For a terminal session use `bwinfo --energy --watch 1000`. The terminal shows its own session total and leaves saved history alone. The existing `--power` option still reports power supplies.

### Set your electricity price

Select **INR**, **EUR** or **USD**, choose **Set price per kWh**, enter the price of one unit from your bill and choose **Apply**. Each currency has its own saved price. A blank price means unknown. Zero means free. Enter up to four decimal places, using a dot or comma. Switching currency never resets your energy history.

The hourly estimate uses current watts × price ÷ 1,000. Session, daily and cumulative amounts use tracked kWh at the currently selected price. Editing it recalculates the displayed cost for all tracked days. There is no exchange-rate conversion, tiered pricing, tax or fixed-fee calculation. Estimates based on component power inherit the uncertainty of the wattage estimate.

BWinfo saves prices beside the energy file in `energy.json.rates`. For a temporary rate, set `BWINFO_CURRENCY` and `BWINFO_PRICE_PER_KWH` before starting the app or `--energy`. For example, at a constant 200 W and a sample INR 8.50 per kWh the cost is INR 1.70 per hour. Environment overrides leave saved prices unchanged.

### Power sources

The page keeps these totals separate.

* **Wall input** comes from a dedicated AC meter or a matching PSU input reading. For an external plug or UPS that measures only this computer, set `BWINFO_WATTS_FILE` to a local file. Have the meter software replace the file every few seconds with a single number in watts, such as `127.4`. Accepted readings range from 0 to 20,000 W. A missing, invalid, future-dated or over-ten-second-old file suspends tracking. The file takes precedence over other sources. On Windows, BWinfo recognizes fresh HWiNFO power channels with the original name `PSU Input Power` or `AC Input Power` and unit `W` as `wall-power`. Check the channel mapping before relying on it.
* **Battery discharge** uses reported battery draw when unplugged. This excludes charging and adapter losses.
* **Estimated PC** adds one CPU package, one reading per identified discrete GPU and an allowance for other components, then divides by PSU efficiency. With only unidentified GPU channels the estimate uses one reading. When package power is unavailable, BWinfo interpolates between idle and full-load watts using CPU load. The defaults are generic. The result can differ substantially from a wall meter, especially on laptops, multi-socket systems and machines with overlapping or incomplete telemetry. No separate monitor or peripheral allowance is included. With no usable input the page shows unavailable.

Set environment variables before opening BWinfo to calibrate the estimate.

| Variable | Default | Accepted values |
| --- | --- | --- |
| `BWINFO_CPU_IDLE_W` | 12 W | 0 to the full-load setting |
| `BWINFO_CPU_LOAD_W` | 85 W | 1 to 2,000 W |
| `BWINFO_OTHER_W` | 35 W | 0 to 2,000 W |
| `BWINFO_PSU_EFFICIENCY` | 0.85 | 0.1 to 1.0 |

Energy accrues only while sampling. BWinfo integrates adjacent readings using elapsed time and skips pauses, gaps over three polling periods (minimum two seconds), missing samples and source changes. The local day of the later reading receives the interval. A recording replay uses its own timestamps and skips gaps over 15 seconds. Closing the app stops tracking.

The first live window owns the history file. BWinfo saves aggregate totals and up to 30 tracked dates every 30 seconds and on normal exit. Windows uses `%LOCALAPPDATA%\BWinfo\energy.json`. Linux uses `$XDG_STATE_HOME/bwinfo/energy.json` or `~/.local/state/bwinfo/energy.json`. Set `BWINFO_ENERGY_DIR` to another directory or `off` to disable persistence. **History off** indicates a session-only view, including when another window owns the file or saved data is unreadable. Replay, offline roots and screenshots never write to this file.

## CLI

```sh
bwinfo --short
bwinfo --cpu --mem --no-color
bwinfo --root /path/to/linux-snapshot --sensors
bwinfo --json > baseline.json
bwinfo --diff baseline.json
bwinfo --html > hardware.html
bwinfo --xml > hardware.xml
```

`--json` and `--xml` include all nine sections. The standalone HTML report supports search. Inventory comparisons skip changing measurements such as load, usage, and transfer counters. Use `--root` with a directory containing a captured Linux filesystem tree, including `proc/`, `sys/`, and `etc/`.

### Watch and export

```sh
bwinfo --watch 500 --count 120 --csv > session.csv
bwinfo --watch 1000 --ndjson --alert-temp 85 --alert-memory 90 > timeline.ndjson
bwinfo --watch 1000 --sensors --above gpu-power=250 --below hwmon-fan@hwmon0/fan1=600
bwinfo --watch 1000 --mem --publish current.json
```

- `--watch` takes milliseconds, from 100 through 86400000. Stop with Ctrl+C or supply a positive `--count`. Setting only a count uses a one-second interval. Linux CPU usage and transfer rates start after two counter samples.
- On Linux, text and CSV watches collect the sections needed for output and alerts. For example, `bwinfo --mem --watch 1000` reads only `/proc/meminfo` each second. Adding `--alert-temp 85` also collects sensor readings. NDJSON and `--publish` always collect a full report.
- CSV logs one metric per row. NDJSON emits one record per sample with a timestamp, sample number, active alerts, and the full report.
- `--publish` atomically replaces the specified file with a complete JSON snapshot on every sample. A local widget can reopen the file each time it needs fresh readings. On Linux you can use a path under `/dev/shm` for a memory-backed file.
- `--alert-temp` and `--alert-memory` trigger at or above the configured limit. `--above` and `--below` are strict comparisons against the leading number in a sensor value. Use the `kind` and optional `name` from `--json`, in the units reported by that device. Rules can be repeated.
- Alert transitions go to stderr. The process returns 0 on success, 1 for an output failure, 2 for invalid options or an unavailable UI host, and 3 at the end of a successful capture that crossed an alert threshold.

### Replay a recording

Capture a workload and review it later, including on a different machine.

```sh
bwinfo --watch 500 --count 120 --ndjson > session.ndjson
bwinfo --replay session.ndjson
bwinfo --replay session.ndjson --tab 5 --screenshot peaks.png
```

Replay advances one sample per selected interval. Use **Space** to pause, **N** to advance one sample, and **R** to rewind and reset statistics. Playback stops on the last sample. Press Play to start again. Replay recalculates dashboard alerts with the current UI limits. The original CLI alerts remain in the NDJSON. A replay screenshot summarizes the entire recording at its last sample.

The recording is held in memory as text, with one report decoded at a time. Limit long captures with `--count`. Reports and recordings may include hostnames, interface addresses and device identifiers. Review them before sharing.

## Hardware coverage

**Linux** uses procfs and sysfs. It reads CPU topology and frequencies, memory and swap, BIOS and motherboard details, PCI and USB devices, block storage, network counters, pressure stalls, thermal zones, fans, hwmon voltage and power, GPU activity and VRAM, and battery health. It uses SMBIOS or EDAC for memory modules, EDAC for memory errors, and DRM and EDID for displays. A reported supported display mode can differ from the active mode.

**Windows** uses Win32, CPUID, DXGI, and performance counters. It can read processor activity, disk and network throughput, memory, display modes, SMBIOS DIMMs, PCI and USB devices, storage, power, and ACPI thermal zones. Compatible NVMe drives expose SMART health, spare capacity, warning flags, temperatures and lifetime counters. Drive queries are cached for 30 seconds and detailed battery readings for 15 seconds between rescans. The probe also reports CPU cache topology, hybrid core classes, battery wear and per-adapter VRAM when available. AMD ADL, NVIDIA NVML, and HWiNFO64 shared memory provide additional readings when available.

Open **Sensors → Start advanced sensors** for CPU die and board temperatures, fans and power on supported Windows hardware. Only the embedded helper needs administrator approval. The [PawnIO driver](docs/sensor-sources.md) is separate. For repeatable timing and resource tests, see [Windows workloads](docs/workload-windows.md).

Readings depend on drivers, permissions, and virtualization. A VM or WSL guest may see only a subset of host devices. Periodic refreshes reuse static hardware inventory. Rescan after connecting a new device.

## Building & Testing

The CLI, dashboard, Linux probes, parsers and tests are written in Blood. A C bridge calls Windows APIs, hosts the Win32 sensor panel and connects to optional GPU libraries.

`package.blood` declares `ui` and `ui.tokens` as workspace dependencies (not fetched from a registry), so build inside a Blood workspace that includes `anomalyco/blood`'s UI packages alongside `bwinfo/`.

### Linux / WSL2 (Blood v0.0.26)

```sh
git clone --depth=1 --filter=blob:none --sparse --branch v0.0.26 \
  https://github.com/anomalyco/blood.git /tmp/blood-pkgs
git -C /tmp/blood-pkgs sparse-checkout set \
  pkg/abi pkg/color pkg/gpu pkg/motion pkg/verify pkg/ui

mkdir -p /tmp/bwinfo-ws
cp -r /tmp/blood-pkgs/pkg /tmp/bwinfo-ws/pkg
cp -r . /tmp/bwinfo-ws/bwinfo

cat > /tmp/bwinfo-ws/workspace.blood <<'EOF'
Workspace {
    members: [
        "pkg/abi",
        "pkg/color",
        "pkg/gpu",
        "pkg/motion",
        "pkg/verify",
        "pkg/ui",
        "pkg/ui/authority",
        "pkg/ui/doc",
        "pkg/ui/handoff",
        "pkg/ui/render_plan",
        "pkg/ui/tokens",
        "bwinfo",
    ]
}
EOF

cd /tmp/bwinfo-ws
blood check bwinfo
blood test bwinfo
blood lint bwinfo
mkdir -p bin
blood build bwinfo.main -o ./bin/bwinfo
```

On Blood `v0.0.23`, only `pkg/abi` and `pkg/ui` (plus `pkg/ui/{authority,doc,handoff,render_plan,tokens}`) are required in `workspace.blood`.

For Linux desktop and offscreen builds, install Clang 19 or newer, [wgpu-native v29](https://github.com/gfx-rs/wgpu-native/releases/tag/v29.0.1.1), Vulkan, and development headers for Wayland, XCB, xkbcommon, FreeType, HarfBuzz and Fontconfig. Use a Vulkan software driver such as Mesa lavapipe on a headless machine. The CLI also builds with the headless stubs.

### Windows x64 cross-build on Linux or WSL

Prepare the same Blood v0.0.26 workspace as above. On Debian 13 install Clang 19, LLD 19, MinGW-w64 x64 development headers, the x64 POSIX GCC runtime and GNU windres. Run these commands from the workspace root with `blood` on PATH.

```sh
sudo apt-get install clang-19 lld-19 mingw-w64-x86-64-dev gcc-mingw-w64-x86-64-posix binutils-mingw-w64-x86-64
blood check bwinfo
blood test bwinfo
blood lint bwinfo
./bwinfo/tools/build-windows.sh ./bin/bwinfo.exe
```

The script emits Windows MSVC-targeted LLVM IR, compiles the Blood UI host, application bridge and resources, and links a PE32+ Windows GUI application with a console-aware CLI. Windows charging, storage and GPU capabilities depend on driver support. Override `LLVM_BIN`, `MINGW_SYSROOT` and `MINGW_GCC_LIB` for locally extracted toolchains. The output is unsigned. From an extracted Windows ZIP, use `pwsh -NoProfile -File .\tools\smoke-windows.ps1 -Panel` to check the CLI and sensor panel. Omit `-Panel` for CLI-only checks.

To include the provider when cross-building, first [prepare the Windows sensor bundle](docs/sensor-sources.md#building-from-source-and-using-v011). Set `BWINFO_SENSOR_DIR` to the absolute Linux path of that directory. Use `LLVM_BIN=/usr/lib/llvm-21/bin` with LLVM 21 or newer for the MinGW linker's `--dependent-load-flag` option. Without the sensor directory, the cross-build provides basic sensors and reads any existing publishers.

### Running the release checks

Pushing a `release/**` branch runs the Linux build, the Blood test suite and the Windows build and smoke tests without publishing. The Release workflow also accepts a manual run with the tag left blank. Publishing requires a pushed version tag matching `package.blood` or a manual run with an existing tag. The release contains the Linux tarball, Windows ZIP, standalone Windows EXE and SHA-256 checksums.

### Measuring Linux polling cost

With Blood and Clang on your PATH, run `./tools/benchmark.sh` from the source directory. The script builds an isolated Blood benchmark using the same probe sources and optimization level 2. After a warm-up it reports 100-sample median and 95th-percentile times in nanoseconds for a full hardware scan, a monitored refresh, and memory-only discovery. Measurements exclude process startup, output formatting, rendering, and the wait between UI samples. Device count, kernel drivers and host load affect the results.

To check which files a filtered watch opens, run the release binary under `strace`. This example should show three opens of `/proc/meminfo` and no other hardware probes. Substitute `--net --csv`, `--sensors` or `--all` for `--mem` to compare the paths. Use the benchmark above for timing since tracing adds overhead.

```sh
strace -qq -e trace=open,openat bwinfo --mem --watch 100 --count 3 2>&1 >/dev/null |
    grep -E '"/(proc/|sys/|etc/os-release")'
```

## Support and contributions

[Report a problem or request hardware support](https://github.com/hasnaina955/BWinfo/issues/new/choose). Include your BWinfo version, OS, device model and steps to reproduce. Remove hostnames, serial numbers, addresses and device identifiers before sharing reports.

For a code change, run the Blood checks above and include a small test or a sanitized fixture when possible. For a platform-specific change, tell reviewers which hardware or VM you used and which checks you ran.

## License

MIT — see [LICENSE](LICENSE). The optional Windows sensor libraries retain their [own licenses and notices](docs/sensor-notices.txt).
