# Compare channel coverage offline

`tools/compare-coverage.py` compares a local BWinfo `--ndjson` recording with the **first header only** of a local HWiNFO CSV sensor log. It uses Python 3 and the standard library. It never launches either application, reads HWiNFO data rows, or writes sensor values, hostnames, paths, timestamps, or device identifiers to its output.

```powershell
python tools\compare-coverage.py session.ndjson hwinfo.csv
python tools\compare-coverage.py session.ndjson hwinfo.csv --output coverage.json
```

The tool detects UTF-8, UTF-8 with BOM, or cp1252, and comma or semicolon delimiters, including quoted header fields with doubled quotes or embedded newlines. Only the first CSV header record is parsed; `hwinfo.dataRowsRead` stays `0`.

## What the counts mean

- BWinfo channels are deduplicated by `(name, kind)` across all valid NDJSON frames. Only numeric readings are counted (`-info`, `-status`, `event-log-status`, nonnumeric values and partial `>=` counts are excluded).
- Imported HWiNFO rows (`hwinfo/*` names or `hwinfo-*` kinds) are excluded from `bwinfo.nativeChannels` and reported separately in `bwinfo.importedHwinfoChannels` and `bwinfo.importedByCategory`.
- HWiNFO counts are distinct column labels after the leading Date/Time columns. Because data rows are not read, the tool cannot tell whether a column contains a valid numeric measurement, a status string, or an unused header.
- Both sides use the same broad measurement categories (`temperature`, `clock`, `voltage`, `power_energy`, `fan_cooling`, `memory`, `storage`, `network`, `gpu_display`, `battery`, `utilization`, `events`, `unknown`). Categories with no channels on one side are listed in `uncoveredAreas`; `unknowns` and `interpretationLimits` record detection and interpretation limits.

Counts describe logged channels in those two files only. They do not rank physical devices, measure accuracy, or establish equivalent hardware, enabled sensor groups, driver support, or measurement quality. Overlapping counters and differently named channels are not reconciled.

Run the synthetic tests with:

```powershell
python tools\test-compare-coverage.py -v
```

Numeric channels can include software counters, limits and static memory timing specifications (`memory-spd-timing`). A total is not a count of physical sensors or a measure of accuracy.
