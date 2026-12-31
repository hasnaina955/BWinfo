# Windows channel coverage

31 December 2026 · Windows 11 Pro · Ryzen 5 5500 · Radeon RX 570 · NVMe and SATA drives

## Independent probes

Two runs per build, ordered release, candidate, candidate, release. Each process ran `bwinfo.exe --ndjson --watch 500 --count 9`. The first frame warms up rate counters. Neither HWiNFO nor the advanced helper was running. A separate BWinfo instance continued collecting energy history. The results measure coverage only.

| Build | First frame | Numeric channels in the next eight frames | Kinds after warm-up |
| --- | ---: | --- | --- |
| 0.2.0 | 37 | 55, 55, 55, 55, 55, 55, 55, 55 | 27 |
| Candidate | 55 | 130, 132, 131, 131, 131, 131, 132, 131 | 56–58 |
| Candidate | 55 | 131, 131, 131, 130, 132, 132, 132, 132 | 56–58 |
| 0.2.0 | 37 | 55, 55, 55, 55, 55, 55, 55, 55 | 27 |

The median moved from 55 to 131 channels. All 32 warm frames contained 12 unique logical CPU load readings. There were no duplicate name and kind pairs or HWiNFO imports. The 48 per-thread user, kernel, interrupt and DPC channels account for much of the increase. These counters overlap and must not be added together. Disk latency needs completed I/O, so the count varies.

The count includes numeric activity, health, limit and error channels, including valid zeros. It excludes inventory rows ending in `-info`, the log status row and missing data. These are software and hardware channels, not a count of distinct physical sensors. Counts do not establish equivalent device coverage or accuracy against another application.

## Optional helper

In a separate, administrator-approved test, the candidate collected six samples at 1,000 ms. The first had no helper readings. Each of the next five had 70, including 15 CPU clocks, six multipliers, one Ryzen temperature, seven CPU power readings, eight CPU voltage readings, six board temperatures, 12 board voltage readings, eight fan channels and seven SATA channels. The last frame contained 202 distinct numeric channels across 66 kinds with no HWiNFO imports. Five fan channels and four SATA raw attributes were zero. A zero RPM reading can represent an unused header. No DIMM temperature was observed.

The final executable repeated a nine-frame standard run after the diagnostics review. The eight warm counts were 131, 132, 130, 131, 131, 132, 132 and 132. HWiNFO was open during this final verification. The import count remained zero. The 100 ms smoke test on that build had a 109.9751 ms p95 over 100 intervals, zero over 150 ms and zero incomplete logical CPU samples. The same embedded helper was used in both builds. The elevation test ran on the candidate.

| Binary | SHA-256 |
| --- | --- |
| Release 0.2.0 | `56e02aa60e6342d909ca2e3931ad7d65a0c07e558b6bea85c83dff0388e95b5b` |
| Candidate | `79802be05c9f1d840d2be95b0bbed1efb23aa8828d35b94762e3831142a7acc5` |
| Final development executable | `55514e5e5a51cf8fb7bfebda37cb3ceb8366706678a47db7bb00668ed0ae12c8` |
| Embedded helper | `ff9144cc8b6baf0bc6e570395b98c4e3898d3b7921b0056bf103ed789ad36590` |
