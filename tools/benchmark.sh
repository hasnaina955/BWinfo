#!/bin/sh
# Build the same probe sources as the app with a small, UI-free entry point.
set -eu
project=$(CDPATH='' cd -- "$(dirname -- "$0")/.." && pwd)
scratch=$(mktemp -d)
trap 'rm -rf -- "$scratch"' EXIT
mkdir -p "$scratch/ws/bhwinfo"
for file in model parse probe live linux_sensors linux_inventory pci_ids render win_probe; do
    cp "$project/$file.blood" "$scratch/ws/bhwinfo/"
done
cp "$project/win_probe_stubs.c" "$scratch/ws/bhwinfo/"
cp "$project/tools/probe-benchmark.blood.in" "$scratch/ws/bhwinfo/main.blood"
echo 'Workspace { members: ["bhwinfo"] }' > "$scratch/ws/workspace.blood"
echo 'Package { name: "bhwinfo", version: "0.1.0", entry: "bhwinfo.main", ffi: .Some { value: Ffi { symbols: ["bhwinfo_win_*"], linux: Link { c_sources: ["win_probe_stubs.c"] } } } }' > "$scratch/ws/bhwinfo/package.blood"
cd "$scratch/ws"
blood build --opt 2 bhwinfo.main -o "$scratch/probe-bench"
"$scratch/probe-bench"
