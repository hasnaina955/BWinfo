"""Compare --disk on identical, generated /sys and /proc snapshots under Linux."""
import argparse
import json
import statistics
import subprocess
import tempfile
import time
from pathlib import Path


def measure(root, count, before, after):
    proc = root / "proc"
    proc.mkdir(parents=True)
    mounts = []
    for i in range(count):
        device = f"nvme{i}n1"
        block = root / "sys/class/block" / device
        (block / "queue").mkdir(parents=True)
        (block / "size").write_text("1048576\n")
        (block / "queue/rotational").write_text("0\n")
        for part in range(1, 5):
            mounts.append(f"/dev/{device}p{part} /mnt/{device}-{part} ext4 rw 0 0\n")
    (proc / "mounts").write_text("".join(mounts))

    def trial(binary):
        start = time.perf_counter_ns()
        out = subprocess.check_output([binary, "--root", root, "--disk", "--no-color"])
        return out, (time.perf_counter_ns() - start) / 1e6

    reference, _ = trial(before)
    if reference.count(b"/mnt/") != len(mounts) or trial(after)[0] != reference:
        raise RuntimeError("Mount report is incomplete or changed")
    data = {"devices": count, "mounts": len(mounts), "beforeMs": [], "afterMs": []}
    for variant in "ABBAABBA":
        output, elapsed = trial(before if variant == "A" else after)
        if output != reference:
            raise RuntimeError("Mount reports differ")
        data["beforeMs" if variant == "A" else "afterMs"].append(elapsed)
    data["speedup"] = statistics.median(data["beforeMs"]) / statistics.median(data["afterMs"])
    return data


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("before", type=Path)
    parser.add_argument("after", type=Path)
    args = parser.parse_args()
    with tempfile.TemporaryDirectory() as scratch:
        print(json.dumps([measure(Path(scratch) / str(n), n, args.before.resolve(), args.after.resolve())
                          for n in (16, 256, 1024)], indent=2))
