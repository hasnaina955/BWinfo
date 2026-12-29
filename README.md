# bhwinfo

A fast, lightweight hardware and sensor information utility (an `hwinfo` alternative) written in [Blood](https://blood-lang.org/), with native **Linux** (`/proc` & `/sys`) and **Windows** (pure Win32 C — no PowerShell/WMI, no admin required) backends plus a native Blood `ui` / `ui.kit` desktop dashboard.

## Features

- **Cross-platform probes**
  - **Linux / WSL2:** OS, kernel, uptime, load average, DMI/BIOS, CPU topology/flags (`SSE4.2`, `AES-NI`, `AVX2`, `AVX-512`), RAM/swap/hugepages, block storage & mount points, network adapters & RX/TX counters, PCI devices (with built-in vendor & class lookup tables), USB devices, thermal zones/cooling devices/`hwmon`, and power supplies.
  - **Windows:** System/OS/BIOS/board, CPU (`__cpuid` + `GetLogicalProcessorInformationEx`), RAM/pagefile, physical drives (`PhysicalDrive*` IOCTLs + mount mapping), network adapters, PCI & USB devices, AC/battery, and live sensors:
    - CPU load (`GetSystemTimes`)
    - AMD ADL (`atiadlxx.dll`, dynamic)
    - Optional NVIDIA NVML (`nvml.dll`, dynamic)
    - DXGI VRAM + PDH dedicated usage & ACPI thermal zones
    - Optional **HWiNFO64** shared memory (`Global\HWiNFO_SENS_SM2`) for desktop CPU/motherboard/NVMe temperatures
- **Fast CLI:** Full report, compact `--short` summary, pretty `--json` (all 9 sections), section filters, `NO_COLOR` / `--color` / `--no-color`, `--root PATH` offline/mocked probing, and proper exit codes (`0` success, `2` bad/missing flags).
- **Native Desktop UI (`--ui` / default on Windows):** 4 tabs (`Overview`, `Sensors`, `Storage & Net`, `PCI & USB`), live 1.5s auto-refresh, Dark/Light theme toggle (`--light`), and offscreen PNG capture (`--tab N --screenshot out.png`).
- **Testable by design:** All Linux probing uses Blood's `std.sys.Fs` and `std.sys.Env` services, so the test suite mocks entire `/proc` and `/sys` trees in memory with `std.sys.MemFs`.

## CLI Usage

```sh
bhwinfo                          # Full report (Linux) or GUI (Windows)
bhwinfo --cli --short            # Compact hwinfo-style summary
bhwinfo --cpu --mem --no-color   # Specific sections without ANSI colors
bhwinfo --json                   # Structured JSON report (always emits all 9 sections)
bhwinfo --root /path/to/mock     # Probe /proc and /sys relative to a custom root

# Desktop UI options
bhwinfo --ui
bhwinfo --ui --light --tab 1
bhwinfo --tab 0 --screenshot overview-dark.png
bhwinfo --light --tab 0 --screenshot overview-light.png
```

## Building & Testing

`package.blood` declares `ui` and `ui.tokens` as workspace dependencies (not fetched from a registry), so build inside a Blood workspace that includes `anomalyco/blood`'s UI packages alongside `bhwinfo/`.

### Linux / WSL2 (Blood v0.0.26)

```sh
git clone --depth=1 --filter=blob:none --sparse --branch v0.0.26 \
  https://github.com/anomalyco/blood.git /tmp/blood-pkgs
git -C /tmp/blood-pkgs sparse-checkout set \
  pkg/abi pkg/color pkg/gpu pkg/motion pkg/verify pkg/ui

mkdir -p /tmp/bhwinfo-ws
cp -r /tmp/blood-pkgs/pkg /tmp/bhwinfo-ws/pkg
cp -r . /tmp/bhwinfo-ws/bhwinfo

cat > /tmp/bhwinfo-ws/workspace.blood <<'EOF'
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
        "bhwinfo",
    ]
}
EOF

cd /tmp/bhwinfo-ws
blood check bhwinfo
blood test bhwinfo
blood lint bhwinfo
blood build bhwinfo.main -o ./bhwinfo
```

On Blood `v0.0.23`, only `pkg/abi` and `pkg/ui` (plus `pkg/ui/{authority,doc,handoff,render_plan,tokens}`) are required in `workspace.blood`.

> **Note:** On headless Linux without Wayland/XCB/xkbcommon headers and `wgpu-native`, all CLI modes build and run normally (`~4 ms`), while `--ui` exits with code `2` and reports that the native window host is unavailable.

### Windows (`x86_64-pc-windows-msvc`)

Cross-compile Blood IR in WSL2, compile C sources, and link with MSVC:

1. `blood build --release --emit ir --target x86_64-pc-windows-msvc` (in WSL2)
2. Compile the generated `.ll` shards plus `pkg/ui/linux/wayland_stubs.c` and `pkg/ui/win/*.c` to COFF `.obj` with Clang
3. Compile `win_probe.c` with MSVC `cl.exe`
4. Link with VS 2022 `link.exe` against:
   `kernel32 advapi32 iphlpapi setupapi psapi pdh d3d12 dxgi dwrite dcomp dwmapi imm32 ole32 oleaut32 dxguid user32 gdi32 synchronization bcrypt ws2_32 legacy_stdio_definitions msvcrt ucrt vcruntime`

## Notes

- **CPU die temperature on Windows desktops:** Windows does not expose Ryzen/Intel die temperatures without a kernel driver. Start **HWiNFO64** with *Shared Memory Support* enabled and `bhwinfo` picks up the readings automatically.
- **JSON schema:** `--json` intentionally always emits all 9 sections even when section filter flags are passed.
- **Pre-alpha warning:** Blood itself is early pre-alpha (`0.x`); breaking changes are expected before `1.0`.

## License

MIT — see [LICENSE](LICENSE).
