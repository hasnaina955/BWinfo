#!/bin/sh
# Build the same probe sources as the app with a small, UI-free entry point.
set -eu
project=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
mkdir -p "$scratch/ws/bwinfo"
for file in model parse probe live linux_sensors linux_inventory pci_ids render win_probe; do
    cp "$project/$file.blood" "$scratch/ws/bwinfo/"
done
cp "$project/win_probe_stubs.c" "$scratch/ws/bwinfo/"
cp "$project/tools/probe-benchmark.blood.in" "$scratch/ws/bwinfo/main.blood"
echo 'Workspace { members: ["bwinfo"] }' > "$scratch/ws/workspace.blood"
echo 'Package { name: "bwinfo", version: "0.1.0", entry: "bwinfo.main", ffi: .Some { value: Ffi { symbols: ["bwinfo_win_*"], linux: Link { c_sources: ["win_probe_stubs.c"] } } } }' > "$scratch/ws/bwinfo/package.blood"
cd "$scratch/ws"
blood build --opt 2 bwinfo.main -o "$scratch/probe-bench"
"$scratch/probe-bench"
