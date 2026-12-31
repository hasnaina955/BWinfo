#!/usr/bin/env bash
# Run from the Blood workspace with a checked out bwinfo package.
set -euo pipefail
version=${1:?supply the version from package.blood}
dist=${2:?supply an existing output directory}
[[ "$version" =~ ^[0-9]+[.][0-9]+[.][0-9]+$ ]]
dist=$(realpath "$dist")
tmp=$(mktemp -d)
trap 'rm -rf -- "$tmp"' EXIT
pkg="bwinfo-$version-linux-desktop-x86_64"
stage="$tmp/$pkg"
mkdir "$stage" "$tmp/static" "$stage/docs"
if [[ -n "${WGPU_CACHE:-}" ]]; then
    cp "$WGPU_CACHE/wgpu-linux-x86_64-release.zip" "$tmp/wgpu.zip"
    cp "$WGPU_CACHE/WGPU-LICENSE-MIT.txt" "$stage/"
else
    curl -fsSL --retry 3 --connect-timeout 15 --max-time 120 -o "$tmp/wgpu.zip" https://github.com/gfx-rs/wgpu-native/releases/download/v29.0.1.1/wgpu-linux-x86_64-release.zip
    curl -fsSL --retry 3 --connect-timeout 15 --max-time 30 -o "$stage/WGPU-LICENSE-MIT.txt" https://raw.githubusercontent.com/gfx-rs/wgpu-native/v29.0.1.1/LICENSE.MIT
fi
echo "95a4d90c071005a98d03eab348beaa6b07e16eb00d1dcdb9f8348f75eb97ec5a  $tmp/wgpu.zip" | sha256sum -c -
unzip -q "$tmp/wgpu.zip" -d "$tmp/wgpu"
ln -s "$tmp/wgpu/lib/libwgpu_native.a" "$tmp/static/libwgpu_native.a"
echo "c7fea58d1cfe49634cd92e54fc10a9d871f4b275321a4cd8c09e449122caaeb4  $stage/WGPU-LICENSE-MIT.txt" | sha256sum -c -

cat > "$tmp/wgpu-clang" <<'CLANG'
#!/bin/sh
prefix=$(dirname "$0")
exec clang-20 -DUI_LINUX_HAS_WGPU=1 -I"$prefix/wgpu/include" -L"$prefix/static" "$@"
CLANG
chmod +x "$tmp/wgpu-clang"
BLOOD_CC="$tmp/wgpu-clang" blood build --release bwinfo.main -o "$stage/bwinfo"
test "$("$stage/bwinfo" --version)" = "bwinfo $version"
ldd "$stage/bwinfo" > "$tmp/linked"
if grep -E 'not found|libwgpu_native' "$tmp/linked"; then exit 1; fi
cp bwinfo/{README.md,LICENSE,docs/redline/example.ndjson} "$stage/"
cp bwinfo/docs/controls.md "$stage/docs/"
cp bwinfo/docs/{diagnostics,linux-install,sensor-sources}.md "$stage/docs/"
# Exercise the actual renderer on a software Vulkan device in headless CI.
icd=$(find /usr/share/vulkan/icd.d -name 'lvp_icd*.json' -print -quit)
test -s "$icd"
VK_DRIVER_FILES="$icd" "$stage/bwinfo" --replay "$stage/example.ndjson" --tab 6 --screenshot "$tmp/power.png"
test -s "$tmp/power.png"
VK_DRIVER_FILES="$icd" "$stage/bwinfo" --replay "$stage/example.ndjson" --tab 7 --screenshot "$tmp/diagnostics.png"
test -s "$tmp/diagnostics.png"
tar -czf "$dist/$pkg.tar.gz" -C "$tmp" "$pkg"
