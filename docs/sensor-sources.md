# Independent Windows hardware sensors

BWinfo can read these local sources without HWiNFO. Opening the dashboard
or panel uses ordinary Windows permissions. Advanced sensors are optional.
Readings depend on the hardware and the active publisher.

| Source | What bwinfo reads | How to recognize it |
| --- | --- | --- |
| BWinfoSensors with [LibreHardwareMonitorLib 0.9.6](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases/tag/v0.9.6) | CPU temperatures, power, clocks, busiest thread, board sensors, DIMM temperatures, SPD timing specifications and ATA SMART where supported | `lhm/…` via a local read-only mapping |
| [Core Temp](https://www.alcpu.com/CoreTemp/developers.html) | Absolute CPU temperatures in the current Windows session, converted to °C when needed | `coretemp/cpu/…/core/…` |
| [Libre Hardware Monitor WMI](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.4/LibreHardwareMonitor/WMI/Sensor.cs) | CPU and motherboard temperatures, voltage, current, power and motherboard fan speed | `lhm/…`, with an LHM CPU or LHM Board label |
| [Open Hardware Monitor WMI](https://github.com/openhardwaremonitor/openhardwaremonitor/blob/master/WMI/Sensor.cs) | The same types of channels as the Libre WMI provider | `ohm/…`, with an OHM CPU or OHM Board label |

## Optional driver-backed measurements

### Portable Windows builds with the helper inside

1. Open `bwinfo.exe` and select **Sensors**. The same controls appear in
   the compact `--panel` window.
2. If **Get PawnIO** appears, it opens the
   [PawnIO driver release](https://github.com/namazso/PawnIO.Setup/releases/tag/2.2.0).
   Install the signed driver separately if you want hardware access. BWinfo
   never installs or starts a driver. Basic sensors work without PawnIO.
3. Select **Start advanced sensors**. Windows asks for approval to run a
   second copy of BWinfo as the sensor host. Approve with the same Windows
   account. The dashboard keeps its original permissions. Canceling leaves
   ordinary readings available.
4. Check **Thermal**, **Power**, **Clocks & fans** or the disk filter for supported channels.
   Use **Stop advanced sensors** or exit BWinfo to stop the reader.
   Minimizing to the tray keeps monitoring active. Pausing the display
   pauses sampling in that window, while the reader continues publishing.

The release build includes the compiled helper and its libraries. No ZIP,
PowerShell command or helper installation is needed. After approval, the
sensor host unpacks those resources in a fresh administrator-only directory
under Windows Temp. It starts the .NET Framework helper without a console
and removes the temporary files on normal exit. If the reader stalls on
shutdown, the host gives it eight seconds to close before ending its job.
One window owns the reader. Other BWinfo windows in the same session can
read its data but cannot stop it from their sensor controls.

See [third-party notices and sources](sensor-notices.txt) or run
`bwinfo.exe --sensor-notices | Out-String` in PowerShell.

### Building from source and using v0.1.1

The published v0.1.1 downloads predate bundling. For that ZIP or a standalone
development publisher, build in a **new** directory and start it separately.
Use the signed PawnIO driver for direct hardware access.

```powershell
.\tools\build-sensors.ps1 -Destination .\provider
Start-Process -Verb RunAs -FilePath .\provider\BWinfoSensors.exe
.\bwinfo.exe
```

The build checks the upstream archive SHA-256 before extracting libraries.
The new publisher is an unsigned local build. Run only your trusted copy
and keep its DLLs together. The helper provides read-only measurements.
Close its console with Ctrl+C when finished.
For a bounded test, add `-ArgumentList '--seconds 120'` to Start-Process.
Leave BWinfo itself unelevated in the same account and desktop session.
The standalone publisher runs independently until stopped.

For a bundled build run `./tools/build-sensors.ps1 -Destination ./bundle -Bundle`
from Windows PowerShell in the checkout. This compiles the GUI helper and
stages the runtime libraries from the verified archive. Compile `sensors.rc`
from that directory and link the resulting resource alongside `bwinfo.res`.
The Windows release workflow performs these steps and checks the embedded
resources against the originals. For a locally rebuilt library, replace the
corresponding staged DLL before compiling the resources, then relink.

## Data sharing

The helper publishes once per second, using a session-local mapping with
read access for the current user. Each snapshot contains up to 256 typed
channels. The reader rejects torn, expired (>3 s), invalid and out-of-range
values. The first valid row for each hardware identifier wins. A valid frame
takes precedence over duplicate WMI data. A local publisher is a source
of display data, never a trusted authority for automatic control.
Use one hardware reader at a time to avoid contention. Include the helper
in cost measurements when active.

## Advanced channels

The helper preserves the `Local\BWinfoSensors-v1` layout, CPU identifiers and
original channel names such as `Tctl/Tdie`. It collects the existing CPU and
board readings before adding DIMM temperatures, storage, clocks and
multipliers. Fan control levels, busiest thread load and DIMM specifications
use the remaining space in the 256-row frame. Missing channels stay absent.
The helper accepts reported zeros for fan speed, control level, flow, current,
power, clocks, load and ATA raw counters. The separate WMI adapters still omit zeros.

| Kind | Measurement |
| --- | --- |
| `cpu-clock`, `board-clock` | LHM clocks in MHz. Look for the LHM prefix to distinguish physical core, effective, bus and other hardware clocks from Windows processor frequency counters. |
| `cpu-multiplier` | AMD Zen core clock multiplier in ×, where the provider reports a core factor. |
| `cpu-max-load` | The [busiest logical thread](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Cpu/GenericCpu.cs) in the latest sampling interval, in percent. The first frame omits it. |
| `board-flow` | Motherboard water flow in L/h, subject to firmware and sensor calibration. |
| `board-fan-control` | The [Super I/O controller output](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Motherboard/SuperIOHardware.cs) as a percentage. Use `board-fan` for actual RPM. An unconnected header may also report a control level. BWinfo cannot change the output. |
| `memory-temp` | [DIMM thermal channel 0](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Memory/DimmMemory.cs) in °C. Fixed SPD thermal limits and resolution are excluded. |
| `memory-spd-timing` | Fixed DDR4 or DDR5 module specifications in ns. SPD minima for tCK, tAA, tRCD, tRP, tRAS and tRC describe the module. Actual running timings can differ. |
| `disk-temp`, `disk-life` | ATA temperature in °C and estimated remaining life in percent, when the drive supplies these measurements. Life remaining is distinct from NVMe percentage used. |
| `disk-power-hours` | ATA power-on time in hours, only when the library identifies attribute 9 in hours and the positive decoded count matches its complete raw value. |
| `disk-smart` | Raw ATA attributes recognized by the bundled disk library. These include sector errors, reallocation events, CRC errors, power cycles, spin retries, start/stop and load/unload cycles, emergency retracts, power losses, flash failures, wear leveling and SATA downshifts. Vendor interpretations vary. A zero does not certify drive health. |

The helper uses the [bundled storage library](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.6/LibreHardwareMonitorLib/Hardware/Storage/StorageDevice.cs)
directly to preserve nullable readings. Only disks identified as ATA or SATA
are eligible. Native Windows monitoring handles NVMe, disk throughput,
total and per-thread CPU loads and GPU sensors. In particular, Radeon
readings use the native AMD reader only. The SMART ID `lhm/ata/2/smart/197` means attribute 197 on
Windows physical disk 2. Disk numbers can change after hardware changes.
Raw counters above 16,777,216 are skipped to avoid v1 float rounding.

SMART polling runs independently about once a second and may keep a disk
awake. The helper omits a disk when the [library refresh](https://github.com/Blacktempel/DiskInfoToolkit/blob/25319eae5781e75bcf141e844ceab2afe94d40ea/DiskInfoToolkit/Smart/SmartAttributeHandler.cs)
leaves the previous attribute objects in place. Samples older than 1.5 seconds
are omitted at publication. The frame
uses the older of the included sample times for its three-second expiry.
The helper exposes no control commands or disk serial numbers.

## Other publishers

For a single reading, run `bwinfo.exe --cli --sensors --json`. In a live
view, allow one more refresh for WMI. To check whether a compatible WMI
publisher exposes channels, use this read-only PowerShell query. Replace
`LibreHardwareMonitor` with `OpenHardwareMonitor` for the other provider.

```powershell
Get-CimInstance -Namespace root\LibreHardwareMonitor -ClassName Sensor |
    Select-Object Identifier, SensorType, Name, Value
```

Only builds that publish the WMI `Sensor` class work with this reader.
bwinfo looks for the standard executable names `LibreHardwareMonitor.exe`
and `OpenHardwareMonitor.exe`. It tries Libre first and uses one WMI
publisher at a time. When neither works, live reads can retry after 30
seconds. No WMI connection stays open while both are absent. An explicit
sensor snapshot waits up to 1.2 seconds for a running publisher. Other
inventory reads do not wait for WMI.

## Interpreting a reading

- A `cpu-temp` is a temperature from a CPU channel. Look for the publisher's
  exact channel name to identify die, package or core readings. An LPC
  controller channel called CPU remains a `board-temp`. ACPI zones remain
  separate thermal readings.
- Core Temp shared memory has no sample timestamp. bwinfo reopens the
  read-only mapping on each sample. It skips distance-to-TjMax mode and
  invalid counts or values. The indices are Core Temp's socket and core slots.
- Both WMI providers can encode a missing value as zero. bwinfo skips
  nonpositive readings, including possible stopped fans and negative rails.
  WMI refreshes about once a second. Incomplete queries are discarded and
  cached results expire after three seconds. A successful read cannot tell
  whether the publisher itself has frozen its sensors.
- An unavailable reading is omitted. A missing row cannot establish that
  the processor is cool or a fan is running.

## Native tests

In an x64 Visual Studio developer PowerShell at the repository root, compile
the fixture test and run it only if compilation succeeds.

```powershell
cl /nologo /std:c11 /utf-8 /O2 "/Fe:$env:TEMP\test-sensor-sources.exe" "/Fo:$env:TEMP\test-sensor-sources.obj" tools\test-sensor-sources.c /link advapi32.lib iphlpapi.lib setupapi.lib psapi.lib pdh.lib dxgi.lib shell32.lib gdi32.lib user32.lib ole32.lib oleaut32.lib wbemuuid.lib ws2_32.lib dxguid.lib
if ($LASTEXITCODE -eq 0) { & "$env:TEMP\test-sensor-sources.exe" }
```

These tests use an unnamed mapping and synthetic WMI rows. They cover
conversion, invalid readings, source attribution, JSON escaping, duplicate
IDs, typed zeros, SMART counter precision, power-on hours, DIMM timing indices,
fan control levels, load channel selection and cache expiry.
A child copy of the test executable simulates a stalled reader
after the parent exits. The shutdown test takes about eight seconds.
A compatible running publisher is needed to verify real channels.
