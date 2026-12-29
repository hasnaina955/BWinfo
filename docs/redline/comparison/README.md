# bhwinfo comparison notes

## Measured Windows x64 file sizes

On 2026-12-29 UTC, the official portable archive yielded an AMD64 PE file called HWiNFO64.exe whose FileVersion is 8.70-6150. REALiX lists the 8.70 release on December 22, 2026. The archive member was read in memory without executing the program. The bhwinfo candidate is the stripped, cross-compiled Windows x64 desktop preview. The exact builds and file lengths are identified by SHA-256 in [evidence.json](evidence.json). [Official download](https://www.hwinfo.com/download/) · [Release history](https://www.hwinfo.com/version-history/)

| File | Bytes | Decimal MB | MiB |
| --- | ---: | ---: | ---: |
| bhwinfo x64 preview | 2,641,408 | 2.64 | 2.5190 |
| HWiNFO64.exe 8.70-6150 | 12,694,504 | 12.69 | 12.1064 |

The preview uses 79.19% fewer executable bytes, calculated as 100 × (1 − 2,641,408 ÷ 12,694,504). The full 22,360,914-byte vendor archive also contains x86 and ARM64 executables. Download size, dependency size, installed disk use, process memory and speed are separate measurements. Feature breadth and bundled data differ.

To reproduce, download a local copy of the official archive and supply the path to the exact bhwinfo Windows x64 build. The script uses Python 3 and the standard library. It verifies the archive hash and checks both machine types. The second argument is optional for checking HWiNFO64 alone.

```sh
curl -fL https://www.hwinfo.com/files/hwi_870.zip -o hwi_870.zip
python3 measure.py hwi_870.zip /path/to/bhwinfo.exe
```

## Runtime measurements

A controlled comparison requires a native Windows x64 machine and matched drivers, privileges, polling intervals, visible windows and sensor coverage. The build host is Linux x86-64. Its hardware interfaces differ from those that native Windows drivers expose. Running the vendor utility in a compatibility layer would measure a different workload.

The source tree includes `docs/coverage.md` with a paired-run protocol and `tools/compare-windows.ps1` for sampling each application individually and analyzing log cadence. The script was checked with PowerShell 7.7.1 on Linux against a real bhwinfo process and CSV, plus hand-authored HWiNFO-format fixtures covering midnight, repeated headers, quoted fields, decimal commas, semicolon delimiters, custom dates and reversed timestamps. Actual Windows GUI and driver results are pending. The vendor documents automatic command-line logging as a Pro feature. Manual CSV logging avoids that dependency. [Edition comparison](https://www.hwinfo.com/licenses/)

For an independent Linux-only probe benchmark, put Blood 0.0.26 and Clang 19 on PATH and run `./tools/benchmark.sh` from the bhwinfo repository. The script times a full inventory scan, a monitored refresh and a memory-only probe. It uses one warm-up iteration followed by 100 observations per operation. Results exclude startup, rendering, wait intervals and formatting. They characterize bhwinfo on the machine tested.


## Measurements in Redline

This build uses **79.19% fewer Windows x64 executable bytes** than HWiNFO64 8.70. The vendor executable and bhwinfo differ in device coverage, drivers and features.

The time comparison in the film measures two paths inside bhwinfo. In 100 samples on a Linux VM with 5 logical processors, 19 block devices and 3 network interfaces, the median full scan took 1,897,099 ns and the median monitored refresh took 430,705 ns. The ratio 1,897,099 ÷ 430,705 is **4.40×**. The time reduction is **77.3%**. The primary saving comes from reusing the static device inventory. Neither timing includes UI, driver installation or startup time. Host load and device count affect both paths. HWiNFO was never timed. See [raw timings](linux-probes.txt).

The animated temperature trace uses the included 44-sample synthetic recording. It crosses the 85 °C threshold twice and peaks at 93 °C. No physical temperature measurement is implied.
