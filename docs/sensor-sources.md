# Independent Windows CPU and board sensors

bwinfo can read these local sources without HWiNFO. It does not start the
publishers, install drivers, change firmware settings or request elevation.
Each reading depends on what the running publisher can measure and share.

| Source | What bwinfo reads | How to recognize it |
| --- | --- | --- |
| BWinfoSensors with [LibreHardwareMonitorLib 0.9.6](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases/tag/v0.9.6) | CPU die temperature, package power, voltages, motherboard thermals and fans where supported | `lhm/…` via a local read-only mapping |
| [Core Temp](https://www.alcpu.com/CoreTemp/developers.html) | Absolute CPU temperatures in the current Windows session, converted to °C when needed | `coretemp/cpu/…/core/…` |
| [Libre Hardware Monitor WMI](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/blob/v0.9.4/LibreHardwareMonitor/WMI/Sensor.cs) | CPU and motherboard temperatures, voltage, current, power and motherboard fan speed | `lhm/…`, with an LHM CPU or LHM Board label |
| [Open Hardware Monitor WMI](https://github.com/openhardwaremonitor/openhardwaremonitor/blob/master/WMI/Sensor.cs) | The same types of channels as the Libre WMI provider | `ohm/…`, with an OHM CPU or OHM Board label |

## Optional driver-backed measurements

Use the signed [PawnIO driver](https://github.com/namazso/PawnIO.Setup/releases/tag/2.2.0)
on a compatible Windows machine. Installation is a separate administrator action.
Build the optional local publisher once in a **new** directory.

```powershell
.\tools\build-sensors.ps1 -Destination .\provider
Start-Process -Verb RunAs -FilePath .\provider\BWinfoSensors.exe
.\bwinfo.exe
```

The build checks the upstream archive SHA-256 before extracting libraries.
The new publisher is an unsigned local build. Run only your trusted copy
and keep its DLLs together. It enables CPU and motherboard monitoring only,
with no hardware controls. Close its console with Ctrl+C when finished.
For a bounded test, add `-ArgumentList '--seconds 120'` to Start-Process.
Leave BWinfo itself unelevated in the same account and desktop session.
The Windows ZIP includes the helper source and build script. After setup,
double-click `Start BWinfo with sensors.cmd` in the extracted folder to
start both programs. If building from source, copy the launcher from
`tools` next to `bwinfo.exe` and the `provider` folder.
The sensor console remains open until stopped even after BWinfo closes.

The helper publishes once per second, using a session-local mapping with
read access for the current user. Each snapshot contains up to 256 typed
channels. The reader rejects torn, expired (>3 s), invalid and out-of-range
values. Unknown, disabled and zero channels are omitted. A valid frame
takes precedence over duplicate WMI data. A local publisher is a source
of display data, never a trusted authority for automatic control.
Use one hardware reader at a time to avoid contention. Include the helper
in cost measurements when active.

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
conversion, invalid readings, source attribution, JSON escaping and cache
expiry. A compatible running publisher is needed to verify real channels.
