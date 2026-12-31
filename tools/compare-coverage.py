#!/usr/bin/env python3
"""Privacy-safe local coverage comparison between a BWinfo NDJSON stream and an HWiNFO CSV header.

Usage:
    python tools/compare-coverage.py BWINFO.ndjson HWINFO.csv [--output REPORT.json]

Only the first HWiNFO CSV header record is read; no HWiNFO data rows are parsed.
Output contains counts and caveats only: no hostnames, sensor names, values,
timestamps, paths, device rankings, or accuracy claims.
"""

import argparse
import codecs
import json
import re
import sys
from collections import OrderedDict
from pathlib import Path

SCHEMA = "bwinfo-coverage-comparison/1"

CATEGORIES = (
    "temperature",
    "clock",
    "voltage",
    "power_energy",
    "fan_cooling",
    "memory",
    "storage",
    "network",
    "gpu_display",
    "battery",
    "utilization",
    "events",
    "unknown",
)

DISCLAIMER = (
    "Channel counts from local files only. They do not rank physical devices, "
    "measure accuracy, or prove equivalent hardware, enabled sensors, or "
    "measurement quality. Unclassified channels are reported as unknown."
)

INTERPRETATION_LIMITS = [
    "HWiNFO CSV data rows are never read; header columns show configured/logged channels, not numeric values or valid readings.",
    "BWinfo counts are distinct numeric channels observed across the NDJSON recording, excluding imported HWiNFO rows and -info/-status channels.",
    "Different channel naming, overlapping counters, duplicate physical sources, and device/driver/permission differences are not resolved by counting.",
    "No external calibration, hardware identification, or performance claim is made.",
]

UNIT_TEMPERATURE = {"°c", "°f", "celsius", "fahrenheit", "degc", "degf"}
UNIT_CLOCK = {"mhz", "ghz", "khz", "hz"}
UNIT_VOLTAGE = {"v", "mv", "uv", "volt", "volts", "millivolt"}
UNIT_POWER = {"w", "mw", "kw", "wh", "mwh", "va", "a", "ma", "amp", "amps", "ampere"}
UNIT_FAN = {"rpm"}
UNIT_PERCENT = {"%", "percent", "pct"}
UNIT_RATE = {
    "b/s", "byte/s", "bytes/s", "kb/s", "kib/s", "mb/s", "mib/s",
    "gb/s", "gib/s", "iops", "io/s", "ops/s",
}

TIME_HEADERS = {"date", "time", "datum", "uhrzeit", "fecha", "hora", "data", "ora"}
TRAILING_UNIT = re.compile(r"\(([^()]*)\)\s*$")
NUMBER_PREFIX = re.compile(r"^[+-]?(?:\d+(?:\.\d*)?|\.\d+)")


def empty_categories():
    return OrderedDict((name, 0) for name in CATEGORIES)


def add_category(counts, category, amount=1):
    key = category if category in counts else "unknown"
    counts[key] += amount


def classify_bwinfo_kind(kind):
    """Map a BWinfo SensorInfo.kind to a broad measurement category."""
    k = kind.lower().strip()
    if "temp" in k or "thermal" in k:
        return "temperature"
    if "fan" in k or "rpm" in k or "pump" in k:
        return "fan_cooling"
    if "volt" in k or "vcore" in k or "vdd" in k:
        return "voltage"
    if any(word in k for word in ("power", "watt", "energy", "current", "amp")):
        return "power_energy"
    if any(word in k for word in ("clock", "mhz", "freq", "multiplier", "bclk")):
        return "clock"
    if any(word in k for word in ("memory", "mem", "swap", "dimm", "vram", "page")):
        return "memory"
    if any(word in k for word in ("disk", "nvme", "ata", "smart", "storage", "ssd", "hdd")):
        return "storage"
    if any(word in k for word in ("net", "eth", "wifi", "wlan", "packet")):
        return "network"
    if any(word in k for word in ("battery", "charge", "ups")):
        return "battery"
    if any(word in k for word in ("gpu", "vram", "display", "monitor")):
        return "gpu_display"
    if any(word in k for word in ("load", "util", "usage", "busy")):
        return "utilization"
    if any(word in k for word in ("event", "whea", "error", "throttle", "warning")):
        return "events"
    return "unknown"


def classify_hwinfo_header(label):
    """Map one HWiNFO CSV header column to a broad measurement category."""
    raw = label.strip().lower()
    unit = ""
    match = TRAILING_UNIT.search(raw)
    if match:
        unit = match.group(1).strip()
        raw = raw[: match.start()].strip()

    if unit in UNIT_TEMPERATURE or any(
        word in raw for word in ("temp", "tctl", "tdie", "tjunction", "thermal", "°c")
    ):
        return "temperature"
    if unit in UNIT_FAN or "fan" in raw or "pump" in raw or "rpm" in raw:
        return "fan_cooling"
    if unit in UNIT_VOLTAGE or "voltage" in raw or "vcore" in raw or "vdd" in raw:
        return "voltage"
    if unit in UNIT_POWER or any(
        word in raw for word in ("power", "watt", "energy", "current", "amperage")
    ):
        return "power_energy"
    if unit in UNIT_CLOCK or any(
        word in raw for word in ("clock", "frequency", "multiplier", "bclk", "fsb")
    ):
        return "clock"
    if any(word in raw for word in ("vram", "dimm", "memory", "swap", "page file")):
        return "memory"
    if "batter" in raw or "charge" in raw or "ups" in raw:
        return "battery"
    if unit in UNIT_PERCENT or any(word in raw for word in ("load", "usage", "utilization")):
        return "utilization"
    if unit in UNIT_RATE or any(
        word in raw for word in ("disk", "nvme", "ssd", "hdd", "smart", "ata", "storage", "iops", "read rate", "write rate", "throughput")
    ):
        return "storage"
    if any(word in raw for word in ("network", "ethernet", "wifi", "wlan", "packet", "bytes received", "bytes sent")):
        return "network"
    if any(word in raw for word in ("gpu", "graphics", "display", "monitor", "vga")):
        return "gpu_display"
    if any(word in raw for word in ("event", "error", "warning", "throttle", "whea")):
        return "events"
    return "unknown"


def is_numeric_reading(value):
    """Accept a leading decimal number with optional trailing unit text (BWinfo reading_number)."""
    if not isinstance(value, str):
        return False
    match = NUMBER_PREFIX.match(value.strip())
    if not match:
        return False
    try:
        number = float(match.group(0))
    except ValueError:
        return False
    return -1.0e12 <= number <= 1.0e12


def is_info_or_status(kind):
    k = kind.lower().strip()
    return (
        k.endswith("-info")
        or k.endswith("-status")
        or k == "status"
        or k == "event-log-status"
    )


def is_hwinfo_import(name, kind):
    return name.startswith("hwinfo/") or kind.startswith("hwinfo-")


def analyze_ndjson(path):
    """Deduplicate numeric native channels across all samples in a BWinfo NDJSON stream."""
    result = {
        "samplesParsed": 0,
        "malformedLines": 0,
        "distinctChannels": 0,
        "nativeChannels": 0,
        "importedHwinfoChannels": 0,
        "excludedNonNumeric": 0,
        "excludedInfoOrStatus": 0,
        "byCategory": empty_categories(),
        "importedByCategory": empty_categories(),
    }
    channels = {}
    try:
        with open(path, "r", encoding="utf-8-sig", errors="replace") as handle:
            for line in handle:
                line = line.strip()
                if not line:
                    continue
                try:
                    record = json.loads(line)
                except (ValueError, TypeError):
                    result["malformedLines"] += 1
                    continue
                if not isinstance(record, dict):
                    result["malformedLines"] += 1
                    continue
                report = record.get("report")
                if report is None and "sensors" in record and "system" in record:
                    report = record
                if not isinstance(report, dict):
                    result["malformedLines"] += 1
                    continue
                sensors = report.get("sensors")
                if not isinstance(sensors, list):
                    result["malformedLines"] += 1
                    continue
                result["samplesParsed"] += 1
                for sensor in sensors:
                    if not isinstance(sensor, dict):
                        continue
                    name = sensor.get("name")
                    kind = sensor.get("kind")
                    if not isinstance(name, str) or not isinstance(kind, str):
                        continue
                    key = (name, kind)
                    entry = channels.setdefault(key, {"numeric": False, "infoStatus": False})
                    if is_info_or_status(kind):
                        entry["infoStatus"] = True
                    if is_numeric_reading(sensor.get("value")):
                        entry["numeric"] = True
    except OSError:
        result["inputReadable"] = False
        return result

    result["inputReadable"] = True
    result["distinctChannels"] = len(channels)
    for (name, kind), entry in channels.items():
        if entry["infoStatus"]:
            result["excludedInfoOrStatus"] += 1
            continue
        if not entry["numeric"]:
            result["excludedNonNumeric"] += 1
            continue
        category = classify_bwinfo_kind(kind)
        if is_hwinfo_import(name, kind):
            result["importedHwinfoChannels"] += 1
            add_category(result["importedByCategory"], category)
            continue
        result["nativeChannels"] += 1
        add_category(result["byCategory"], category)
    return result


def detect_encoding(path):
    """Choose utf-8-sig, utf-8, or cp1252 from the leading bytes only."""
    with open(path, "rb") as handle:
        probe = handle.read(4096)
    if probe.startswith(b"\xef\xbb\xbf"):
        return "utf-8-sig"
    # Tolerate a multibyte UTF-8 character split at the probe boundary.
    for trim in range(min(4, len(probe))):
        try:
            probe[: len(probe) - trim].decode("utf-8")
            return "utf-8"
        except UnicodeDecodeError:
            continue
    return "cp1252"


def first_unquoted_delimiter(text):
    """Find the first unquoted comma or semicolon in the first CSV record."""
    in_quotes = False
    index = 0
    length = len(text)
    while index < length:
        char = text[index]
        if in_quotes:
            if char == '"':
                if index + 1 < length and text[index + 1] == '"':
                    index += 2
                    continue
                in_quotes = False
            index += 1
            continue
        if char == '"':
            in_quotes = True
            index += 1
            continue
        if char in (",", ";"):
            return char
        if char in ("\r", "\n"):
            return None
        index += 1
    return None


def parse_first_csv_record(text, delimiter):
    """Parse exactly one CSV record; return (fields, consumed_chars) or (None, 0) if incomplete."""
    if not text:
        return None, 0
    fields = []
    field = []
    in_quotes = False
    index = 0
    length = len(text)
    while index < length:
        char = text[index]
        if in_quotes:
            if char == '"':
                if index + 1 < length and text[index + 1] == '"':
                    field.append('"')
                    index += 2
                    continue
                in_quotes = False
                index += 1
                continue
            field.append(char)
            index += 1
            continue
        if char == '"' and not field:
            in_quotes = True
            index += 1
            continue
        if char == delimiter:
            fields.append("".join(field))
            field = []
            index += 1
            continue
        if char in ("\r", "\n"):
            fields.append("".join(field))
            if char == "\r" and index + 1 < length and text[index + 1] == "\n":
                return fields, index + 2
            return fields, index + 1
        field.append(char)
        index += 1
    if in_quotes:
        return None, 0
    fields.append("".join(field))
    return (fields, length) if len(fields) > 1 or fields[0] else (None, 0)


def read_hwinfo_header(path):
    """Read only the first HWiNFO CSV header record; never parse a data row."""
    encoding = detect_encoding(path)
    decoder = codecs.getincrementaldecoder(encoding)("replace")
    text = ""
    with open(path, "rb") as handle:
        while len(text) < 65536:
            chunk = handle.read(4096 if not text else 256)
            if not chunk:
                text += decoder.decode(b"", final=True)
                break
            text += decoder.decode(chunk)
            delimiter = first_unquoted_delimiter(text)
            if delimiter is None:
                # Could be a single-column header ending at a newline, or an
                # unterminated quoted field needing more bytes.
                if "\n" in text or "\r" in text:
                    parsed, _ = parse_first_csv_record(text, ",")
                    if parsed is not None:
                        return parsed, encoding, None
                continue
            parsed, _ = parse_first_csv_record(text, delimiter)
            if parsed is not None:
                return parsed, encoding, delimiter
    return [], encoding, first_unquoted_delimiter(text)


def analyze_hwinfo_header(path):
    result = {
        "headerOnly": True,
        "dataRowsRead": 0,
        "inputReadable": True,
        "encoding": None,
        "delimiter": None,
        "headerRecognized": False,
        "headerColumns": 0,
        "timestampColumns": 0,
        "sensorColumns": 0,
        "duplicateColumns": 0,
        "valueTypesKnown": False,
        "byCategory": empty_categories(),
    }
    try:
        fields, encoding, delimiter = read_hwinfo_header(path)
    except OSError:
        result["inputReadable"] = False
        return result
    result["encoding"] = encoding
    result["delimiter"] = delimiter
    result["headerColumns"] = len(fields)
    if len(fields) >= 2 and all(
        part.strip().lower() in TIME_HEADERS for part in fields[:2]
    ):
        result["timestampColumns"] = 2
        sensor_fields = fields[2:]
        result["headerRecognized"] = bool(sensor_fields)
    else:
        sensor_fields = fields
        result["headerRecognized"] = False

    seen = set()
    for field in sensor_fields:
        normalized = " ".join(field.strip().lower().split())
        if not normalized:
            continue
        if normalized in seen:
            result["duplicateColumns"] += 1
            continue
        seen.add(normalized)
        result["sensorColumns"] += 1
        add_category(result["byCategory"], classify_hwinfo_header(field))
    return result


def build_uncovered_areas(bwinfo_counts, hwinfo_counts):
    areas = []
    for category in CATEGORIES:
        native = bwinfo_counts.get(category, 0)
        header = hwinfo_counts.get(category, 0)
        if native == 0 and header > 0:
            areas.append({
                "area": category,
                "missingIn": "bwinfo-native",
                "observedIn": "hwinfo-header",
                "detail": "No native BWinfo channels in this category; HWiNFO header lists log columns. Channel identity and values are unknown.",
            })
        elif header == 0 and native > 0:
            areas.append({
                "area": category,
                "missingIn": "hwinfo-header",
                "observedIn": "bwinfo-native",
                "detail": "No HWiNFO header columns in this category; BWinfo reported native numeric channels.",
            })
    return areas


def compare(bwinfo_path, hwinfo_path):
    bwinfo = analyze_ndjson(bwinfo_path)
    hwinfo = analyze_hwinfo_header(hwinfo_path)
    unknowns = []
    if not bwinfo["inputReadable"]:
        unknowns.append("BWinfo NDJSON could not be read; its counts are unavailable.")
    if bwinfo["malformedLines"]:
        unknowns.append("Some BWinfo NDJSON lines were not valid report frames and were skipped.")
    if not hwinfo["inputReadable"]:
        unknowns.append("HWiNFO CSV could not be read; its header counts are unavailable.")
    if hwinfo["inputReadable"] and not hwinfo["headerRecognized"]:
        unknowns.append("HWiNFO first header did not show the expected Date/Time columns; column roles are unknown.")
    if hwinfo["delimiter"] is None and hwinfo["inputReadable"]:
        unknowns.append("CSV delimiter could not be determined from the first header.")
    if hwinfo["sensorColumns"]:
        unknowns.append("HWiNFO header-only counts cannot distinguish numeric readings from text or status columns.")
    if bwinfo["byCategory"]["unknown"] or hwinfo["byCategory"]["unknown"]:
        unknowns.append("Some channels could not be placed in a broad category and are reported as unknown.")
    if bwinfo["importedHwinfoChannels"]:
        unknowns.append("Imported HWiNFO rows were excluded from BWinfo native counts and reported separately.")

    report = OrderedDict()
    report["schema"] = SCHEMA
    report["disclaimer"] = DISCLAIMER
    report["bwinfo"] = bwinfo
    report["hwinfo"] = hwinfo
    report["totals"] = OrderedDict((
        ("bwinfoNative", bwinfo["nativeChannels"]),
        ("hwinfoHeader", hwinfo["sensorColumns"]),
        ("bwinfoImportedExcluded", bwinfo["importedHwinfoChannels"]),
    ))
    report["uncoveredAreas"] = build_uncovered_areas(bwinfo["byCategory"], hwinfo["byCategory"])
    report["unknowns"] = unknowns
    report["interpretationLimits"] = list(INTERPRETATION_LIMITS)
    return report


def main(argv=None):
    parser = argparse.ArgumentParser(
        description="Compare BWinfo NDJSON channel counts with an HWiNFO CSV first header (counts only)."
    )
    parser.add_argument("ndjson", help="BWinfo --ndjson stream file")
    parser.add_argument("hwinfo_csv", help="HWiNFO CSV file (first header only)")
    parser.add_argument("-o", "--output", help="Write JSON report to this file instead of stdout")
    args = parser.parse_args(argv)
    report = compare(Path(args.ndjson), Path(args.hwinfo_csv))
    payload = json.dumps(report, indent=2, ensure_ascii=True, sort_keys=False) + "\n"
    if args.output:
        Path(args.output).write_text(payload, encoding="utf-8")
    else:
        sys.stdout.write(payload)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
