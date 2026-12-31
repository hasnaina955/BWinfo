#!/usr/bin/env bash
set -euo pipefail
export LC_ALL=C
umask 022

if [[ $# -ne 2 || ! $1 =~ ^[0-9]+[.][0-9]+[.][0-9]+$ || ! -d $2 ]]; then
    printf 'Usage: bash tools/package-linux-deb.sh VERSION DISTDIR\n' >&2
    exit 2
fi

version=$1
dist=$(realpath -- "$2")
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
desktop="bwinfo-$version-linux-desktop-x86_64"
archive="$dist/$desktop.tar.gz"
output="$dist/bwinfo-$version-linux-amd64.deb"

if [[ ! -f $archive ]]; then
    printf 'Missing desktop archive: %s\n' "$archive" >&2
    exit 1
fi

tmp=$(mktemp -d)
deb=
trap 'rm -rf -- "$tmp"; if [[ -n $deb ]]; then rm -f -- "$deb"; fi' EXIT
tar --extract --gzip --file "$archive" --directory "$tmp" --no-same-owner --no-same-permissions
source_dir="$tmp/$desktop"
stage="$tmp/debian/bwinfo"
docs="$stage/usr/share/doc/bwinfo"

install -d "$stage/DEBIAN" "$stage/usr/bin" "$docs" \
    "$stage/usr/share/applications" "$stage/usr/share/icons/hicolor/scalable/apps"
install -m 0755 "$source_dir/bwinfo" "$stage/usr/bin/bwinfo"
install -m 0644 "$repo/assets/bwinfo.desktop" "$stage/usr/share/applications/bwinfo.desktop"
install -m 0644 "$repo/assets/bwinfo.svg" "$stage/usr/share/icons/hicolor/scalable/apps/bwinfo.svg"
install -m 0644 "$source_dir/LICENSE" "$docs/copyright"
install -m 0644 "$source_dir/README.md" "$source_dir/WGPU-LICENSE-MIT.txt" \
    "$source_dir/example.ndjson" "$source_dir/docs/controls.md" \
    "$source_dir/docs/diagnostics.md" "$repo/docs/linux-install.md" "$docs/"

cat > "$tmp/debian/control" <<'EOF'
Source: bwinfo
Section: utils
Priority: optional
Maintainer: hasnaina955 <70817307+hasnaina955@users.noreply.github.com>

Package: bwinfo
Architecture: amd64
Description: Hardware information and sensor monitoring
EOF

# Derive library versions from the packaged ELF. The renderer loads Vulkan at runtime.
shlibs=$(cd -- "$tmp" && dpkg-shlibdeps -O -e debian/bwinfo/usr/bin/bwinfo)
if [[ $shlibs != shlibs:Depends=?* ]]; then
    printf 'Could not determine desktop runtime dependencies.\n' >&2
    exit 1
fi
read -r installed_size _ < <(du -sk -- "$stage/usr")

cat > "$stage/DEBIAN/control" <<EOF
Package: bwinfo
Version: $version
Architecture: amd64
Section: utils
Priority: optional
Maintainer: hasnaina955 <70817307+hasnaina955@users.noreply.github.com>
Installed-Size: $installed_size
Depends: ${shlibs#shlibs:Depends=}, libvulkan1
Recommends: mesa-vulkan-drivers | vulkan-icd, fonts-dejavu-core
Homepage: https://github.com/hasnaina955/BWinfo
Description: Hardware information and sensor monitoring
 BWinfo provides hardware inventory, live sensor readings, and diagnostics
 through a graphical dashboard and a command-line interface.
EOF

deb=$(mktemp -- "$dist/.bwinfo-$version-linux-amd64.deb.XXXXXXXX")
dpkg-deb --root-owner-group -Zxz --build "$stage" "$deb"
chmod 0644 "$deb"
mv -fT -- "$deb" "$output"
printf '%s\n' "$output"
