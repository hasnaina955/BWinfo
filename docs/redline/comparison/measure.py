"""Measure Windows x64 file bytes without launching or extracting either app."""

import argparse
import hashlib
import json
from pathlib import Path
import re
import struct
import zipfile


def metadata(name, data):
    if data[:2] != b"MZ":
        raise ValueError(f"{name} is not a PE image")
    offset, = struct.unpack_from("<I", data, 0x3C)
    signature, machine = struct.unpack_from("<4sH", data, offset)
    if signature != b"PE\0\0" or machine != 0x8664:
        raise ValueError(f"{name} is not an AMD64 Windows executable")
    return {
        "name": name,
        "machine": "AMD64",
        "bytes": len(data),
        "MiB": round(len(data) / 1048576, 4),
        "sha256": hashlib.sha256(data).hexdigest(),
    }


parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument("archive", type=Path, help="HWiNFO portable 8.70 ZIP")
parser.add_argument("bhwinfo", type=Path, nargs="?", help="Windows x64 bhwinfo.exe")
args = parser.parse_args()

archive_sha256 = hashlib.sha256(args.archive.read_bytes()).hexdigest()
if archive_sha256 != "611c7afa75b0f3abdc8886705a35b987930af279834ddfdd1138996f292a5023":
    raise ValueError("Archive differs from the measured 8.70 build. Check source and version.")
with zipfile.ZipFile(args.archive) as archive:
    member = archive.getinfo("HWiNFO64.exe")
    data = archive.read(member)
    report = {
        "source": "https://www.hwinfo.com/files/hwi_870.zip",
        "release": "https://www.hwinfo.com/version-history/",
        "released": "2026-12-22",
        "archive_bytes": args.archive.stat().st_size,
        "archive_sha256": archive_sha256,
        "archive_members": {f.filename: f.file_size for f in archive.infolist()},
        "hwinfo": metadata(member.filename, data),
    }
    version_tag = "FileVersion".encode("utf-16le")
    at = data.index(version_tag) + len(version_tag)
    version = data[at:at+80].decode("utf-16le").lstrip("\0").split("\0")[0]
    if not re.fullmatch("8[.]70-[0-9]+", version):
        raise ValueError("Unexpected HWiNFO version string")
    report["hwinfo"]["file_version"] = version

if args.bhwinfo:
    report["bhwinfo"] = metadata(args.bhwinfo.name, args.bhwinfo.read_bytes())
    relative_size = report["bhwinfo"]["bytes"] / report["hwinfo"]["bytes"]
    report["bhwinfo_percent_fewer_exe_bytes"] = round(100 * (1 - relative_size), 2)
print(json.dumps(report, indent=2))
