# Independent Windows CPU and board sensors

BWinfo can read these local sources without HWiNFO. Opening the dashboard
or panel uses ordinary Windows permissions. Advanced sensors are optional.
Readings depend on the hardware and the active publisher.

| Source | What bwinfo reads | How to recognize it |
| --- | --- | --- |
| BWinfoSensors with [LibreHardwareMonitorLib 0.9.6](https://github.com/LibreHardwareMonitor/LibreHardwareMonitor/releases/tag/v0.9.6) | CPU die temperature, package power, voltages, motherboard thermals and fans where supported | `lhm/…` via a local read-only mapping |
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
4. Check **Thermal**, **Power** or **Clocks & fans** for supported channels.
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
and keep its DLLs together. It enables CPU and motherboard monitoring only,
with no hardware controls. Close its console with Ctrl+C when finished.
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
expiry. A child copy of the test executable simulates a stalled reader
after the parent exits. The shutdown test takes about eight seconds.
A compatible running publisher is needed to verify real channels.
