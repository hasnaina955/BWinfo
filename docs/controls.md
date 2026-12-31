# BWinfo controls

On Windows, open `bwinfo.exe`. On Linux, extract the desktop archive and run `./bwinfo --ui`. For a guided first look without touching live hardware, open the included recording with `bwinfo --replay example.ndjson`.

## Dashboard

Use the sidebar or number keys. The command line uses zero-based tab numbers.

| Key | Page | What you can do |
| --- | --- | --- |
| 1 | Overview | Click CPU, GPU or the logical CPU panel to open Sensors. Click Memory, Processor, System or Uptime for System. Hottest sensor opens Alerts. Network opens Storage & Net when shown. Click RAM or GPU on the chart to switch its second trace when GPU load is available. |
| 2 | Sensors | Filter the table, pin channels and sort readings. Start or stop the optional Windows helper here. |
| 3 | Storage & Net | Scroll through drives, mount points, network interfaces and transfer statistics. |
| 4 | PCI & USB | Scroll through the detected devices and identifiers. |
| 5 | System | Inspect platform, firmware, processor, memory and other inventory details. |
| 6 | Alerts | Use − and + to change the hottest sensor, CPU or memory threshold by 5 °C or five percentage points. A badge counts active alerts. Events count new threshold crossings. |
| 7 | Power | Check current watts, session and cumulative kWh, average, peak and tracked duration. Scroll to the input breakdown and daily totals. One electricity unit equals one kWh. |
| 8 | Diagnostics | Read findings and recommended actions. Select Issues for warnings and critical events, Coverage for monitored groups or Gaps for incomplete groups. The arrow opens the relevant page. |

**Pause / Resume** also works with **Space** or **A**. **Rescan** or **R** discovers devices again. **I** or the interval button cycles through 0.5, 1, 1.5, 3 and 5 seconds. **T** or the light mode switch changes the theme. **Reset statistics** restarts the current measurement window, keeping pins, limits and stored energy history.

## Sensors and power

- Choose All, Thermal, Usage, Power, Clocks & fans, I/O, Pinned or Health. The Power filter lists individual electrical readings. The Power page tracks energy for the computer. Health includes event counts, SMART readings, device alarms and resource pressure.
- Click **+** beside a channel to pin it. Click **−** to unpin it. Pinned shows the saved selection for this session.
- Click Current, Minimum, Peak or Average to sort high to low. Click the same heading again to reverse it. Click Sensor to restore discovery order. Values in different units are ordered by their displayed numbers.
- On Windows, **Start advanced sensors** asks for administrator approval for the embedded helper. **Stop advanced sensors** ends the helper launched from that window. **Get PawnIO** opens driver setup information. Another publisher must be stopped from its original window. Basic monitoring works without elevation.
- On **Power**, select **INR**, **EUR** or **USD** and choose **Set price per kWh**. Enter a flat rate, then **Apply**. Scroll down and choose **Show cost** to review the last 30 tracked days at that rate. **Show kWh** returns to energy units. BWinfo saves a separate price for each currency.
- **Estimated PC** uses component readings and configurable assumptions. **Wall input** requires a compatible AC channel or external meter feed. **Battery discharge** is tracked separately. See [power settings](../README.md#power-and-electricity-use) for calibration and input requirements.
- **History off** means session-only tracking. Only the first live instance saves history. **Save pending** means a write failed and BWinfo will retry. Keep BWinfo running to accumulate use. Pauses, missing data and long gaps are excluded.

## Replay and overlay

In replay, **Play / Pause** controls the recording. **Next sample** or **N** advances one sample and pauses. **Rewind** or **R** returns to the first sample. Step interval changes playback speed. Recorded timestamps determine energy and replay never modifies live history.

Run `bwinfo --overlay` for the compact CPU, GPU, RAM and temperature view. Toggle live updates with the switch or **Space**. **T**, **R** and replay **N** also work here.

## Windows sensor panel and tray

Start with `bwinfo.exe --panel` or use `bwinfo.exe --tray` to begin hidden.

| Control | What happens |
| --- | --- |
| Find sensor or Ctrl+F | Match part of a label, sensor type or source. Esc in the field clears it. Filtering leaves the sampling and alerts active. |
| Pause / Resume, Rescan, Interval, Reset | Control sampling, scan hardware, change the interval or reset session statistics. |
| Inventory / Sensors | Switch between the text report and sensor table. |
| Copy | Copy the filtered table with column headings, or the inventory text when that view is active. |
| To tray or minimize | Hide the window and continue monitoring. Hover over the icon for a summary. |
| Tray icon | Click to restore. Right-click for Show BWinfo, Pause / Resume, Rescan devices and Exit. |
| Close or Exit | Stop this instance and save any pending energy history it owns. |
