#!/usr/bin/env bash
# Cross-build the native x64 app in a Linux/WSL Blood workspace.
set -euo pipefail
project=$(cd "$(dirname "$0")/.." && pwd)
workspace=$(dirname "$project")
out=${1:-"$workspace/bin/bwinfo.exe"}
mkdir -p "$(dirname "$out")"
out=$(realpath -m "$out")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
mkdir "$tmp/obj" "$tmp/blood-obj"
cd "$workspace"
test -f workspace.blood && test -f pkg/ui/win/shaders_dxil.inc || {
    echo "Expected workspace.blood and pkg/ui beside the bwinfo folder" >&2
    exit 1
}
export PATH="${LLVM_BIN:-/usr/lib/llvm-19/bin}:$PATH"
sdk=${MINGW_SYSROOT:-/usr}
gcc_lib=${MINGW_GCC_LIB:-}
if [[ ! $gcc_lib ]]; then
    gcc_lib=$(dirname "$(x86_64-w64-mingw32-gcc-posix -print-libgcc-file-name)")
fi
for tool in blood clang ld.lld x86_64-w64-mingw32-windres; do
    command -v "$tool" >/dev/null || { echo "Missing $tool" >&2; exit 1; }
done
test -f "$gcc_lib/libgcc.a" && test -f "$sdk/x86_64-w64-mingw32/lib/libucrt.a" || {
    echo "Check MINGW_SYSROOT and MINGW_GCC_LIB" >&2
    exit 1
}
blood build bwinfo.main --release --target x86_64-pc-windows-msvc --emit ir -o "$tmp/ir"
export objdir="$tmp/blood-obj"
printf '%s\0' "$tmp"/ir/*.ll | xargs -0 -n1 -P"${BLOOD_JOBS:-3}" bash -c '
    clang --target=x86_64-pc-windows-msvc -Os -Wno-override-module -ffunction-sections -fdata-sections \
        -c "$1" -o "$objdir/$(basename "$1" .ll).obj"
' _
objdir="$tmp/obj"
win=(--target=x86_64-w64-windows-gnu --sysroot="$sdk")
ui=(-include "$project/tools/windows-ui.h" -Ipkg/ui -Ipkg/ui/mac -Ipkg/ui/win -std=c23 -DWIN32_LEAN_AND_MEAN -DNOMINMAX
    -DCOBJMACROS -D_UNICODE -DUNICODE -D_WIN32_WINNT=0x0A00 -Wno-cpp
    -Wno-cast-function-type-mismatch -ffunction-sections -fdata-sections -O2)
for file in pkg/ui/linux/wayland_stubs.c pkg/ui/win/{text_win,uia_win}.c "$project/tools/windows-software.c" "$project/tools/windows-software-shell.c"; do
    clang "${win[@]}" "${ui[@]}" -c "$file" -o "$objdir/$(basename "$file" .c).obj"
done
clang "${win[@]}" -Wno-cpp -Wno-cast-function-type-mismatch -ffunction-sections -Os -c "$project/win_probe.c" -o "$objdir/win_probe.obj"
clang "${win[@]}" -ffunction-sections -Os -c "$project/win_panel.c" -o "$objdir/panel.obj"
clang "${win[@]}" -c "$project/tools/mingw-runtime.s" -o "$objdir/runtime.obj"
(cd "$project/assets" && x86_64-w64-mingw32-windres --preprocessor=cat -i bwinfo.rc -O coff -o "$objdir/assets.obj")
sensor_ld=()
if [[ -n ${BWINFO_SENSOR_DIR:-} ]]; then
    # The bundle can relaunch the host elevated. Restrict static imports
    # before any application code runs (requires a recent MinGW LLD).
    sensor_ld+=(-Wl,--dependent-load-flag=0x800)
    (cd "$BWINFO_SENSOR_DIR" && x86_64-w64-mingw32-windres --preprocessor=cat -i sensors.rc -O coff -o "$objdir/sensors.obj")
else
    echo "Building without the optional provider. Set BWINFO_SENSOR_DIR to the build-sensors.ps1 -Bundle output to embed it." >&2
fi
# Resolve DwmFlush from dwmapi before the legacy dcomp import library.
clang "${win[@]}" -fuse-ld=lld -mwindows -Wl,-e,mainCRTStartup -L"$gcc_lib" -Wl,--stack,16777216 \
    -Wl,--gc-sections,--no-insert-timestamp,--dynamicbase,--nxcompat,--high-entropy-va \
    -s -static "${sensor_ld[@]}" -o "$tmp/bwinfo.exe" "$objdir"/*.obj "$tmp"/blood-obj/*.obj \
    -ladvapi32 -liphlpapi -lsetupapi -lpsapi -lpdh -ld3d12 -ldxgi -ldwrite -ldwmapi -ldcomp \
    -limm32 -lole32 -loleaut32 -lwbemuuid -ldxguid -luser32 -lgdi32 -lsynchronization -lbcrypt -lws2_32 \
    -luuid -lntdll -lshell32 -lcomctl32 -lwinmm -luserenv -lversion -lrpcrt4 -lshlwapi \
    -lcrypt32 -lwintrust -ldbghelp -lucrt
install -m 755 "$tmp/bwinfo.exe" "$out"
sha256sum "$out"
