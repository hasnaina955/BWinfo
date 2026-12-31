# Diagnostics

Press **8** in the dashboard, or start it with `bwinfo --ui --tab 7`. Allow a few refreshes for rate counters and Windows event history. You can use a recorded session with `bwinfo --replay example.ndjson --tab 7`. Replay evaluates only the recorded readings.

## Reading the results

- **Findings** lists critical conditions first, then warnings and informational history. Each entry shows the evidence, a suggested check and the related page.
- **Issues** hides informational entries. The Alerts page still uses your own thresholds. Its count can differ from the diagnostics count.
- **Coverage** shows selected groups of related channels. **Gaps** includes missing, loading and partial sources. A group can have one sensor available while a second device in the same group has none.
- Open **Sensors → Health** to check individual readings and their source names. On Windows, **Start advanced sensors** launches the bundled helper with administrator approval. See [optional sources](sensor-sources.md). The helper can poll SATA disks that would otherwise sleep.

The sensor count includes numeric measurements, limits and cumulative counters. It excludes static inventory, log status, missing readings and incomplete event counts. HWiNFO imports appear separately within that count. The coverage groups are a checklist, so their counts need not add up to the total. Neither the number of rows nor the absence of warnings establishes that a device is healthy.

## Checks and interpretation

| Evidence | How BWinfo uses it |
| --- | --- |
| NVMe SMART | Decodes critical warning flags. Compares spare capacity with that drive's threshold. Warns at 90% endurance used or above and reports recorded media errors. Unsafe shutdown and thermal time counters describe the lifetime of the drive. |
| ATA SMART | Checks the attribute ID and its recognized meaning. Pending and uncorrectable sectors prompt review. Reallocated sectors and SATA CRC errors are historical. Look for increases over time. Raw values are vendor dependent. |
| Temperature | Uses a matching hwmon critical point for the same channel. A CPU or GPU channel without a valid paired limit gets an advisory at 90 °C. This is a general investigation threshold. Check the manufacturer's rating. |
| Memory | Reports RAM use or Windows commit load at 90% and above. Linux EDAC corrected and uncorrected counts are separate. Both can include past events. |
| Resource pressure | Linux full memory or I/O stalls at 10% or higher over 10 seconds trigger a warning. CPU throttle counters are cumulative and shared counters are never summed. |
| Hardware monitoring | Reports asserted hwmon alarms and faults. A faulted hwmon channel's input is suppressed. A stopped fan can correctly report zero RPM. |
| Other history | Reports cumulative packet errors or discards and battery capacity below 80% of design. These are prompts to investigate trends. |

### Windows event history

The System log reader requests only provider names and event IDs for the last 24 hours. It reads retained records and refreshes at most once a minute. It caps each query at 512 candidate records and uses a 250 ms scan budget. The operating system may take longer to answer. A partial scan reports observed lower bounds such as `>=2` and omits categories with no observed events. Partial counts are excluded from numeric statistics and threshold comparisons. Unavailable history never implies zero events.

| Category | Selected records |
| --- | --- |
| Hardware | WHEA-Logger 1, 17–20, 46 and 47, including corrected errors |
| Storage | Disk 7, 11, 51 and 153, plus 129 for recognized controller drivers |
| Display | Display 4101 |
| Unexpected restart | Kernel-Power 41. EventLog 6008 is excluded to avoid counting the same restart twice. |

These are event counts, not unique incidents. Inspect Event Viewer for details and timing before attributing a cause.

## Command line

```sh
bwinfo --diagnose
bwinfo --diagnose --html > health.html
bwinfo --diagnose --json
bwinfo --diagnose --watch 1000 --count 60 --ndjson > health.ndjson
```

The JSON formats include a timestamp, sample number, findings, coverage and counts. The HTML report supports search. A diagnostic export may contain local channel and device names. Review it before sharing.

Use ordinary `--ndjson` to make replayable recordings. Diagnostic NDJSON contains summaries only. Combine `--diagnose` with `--publish PATH` to save the latest full hardware snapshot separately. Findings do not change the exit code. Explicit monitoring rules such as `--above disk-media-errors=0` still exit with code 3 when triggered.
