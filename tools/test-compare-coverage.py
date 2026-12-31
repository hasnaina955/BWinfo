#!/usr/bin/env python3
"""Synthetic-fixture tests for tools/compare-coverage.py (stdlib only, no real recordings)."""

import contextlib
import importlib.util
import io
import json
import tempfile
import unittest
from pathlib import Path

MODULE_PATH = Path(__file__).resolve().parent / "compare-coverage.py"
SPEC = importlib.util.spec_from_file_location("compare_coverage", MODULE_PATH)
compare_coverage = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(compare_coverage)


def sensor(name, kind, value, label="synthetic"):
    return {"name": name, "kind": kind, "label": label, "value": value}


def frame(sensors, sample=0):
    return json.dumps({
        "timestamp": "PRIVATE-TIMESTAMP",
        "sample": sample,
        "alerts": [],
        "report": {"system": {"hostname": "PRIVATE-HOST-123"}, "sensors": sensors},
    })


class CompareCoverageTests(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = Path(self.tmp.name)
        self.addCleanup(self.tmp.cleanup)

    def write(self, name, data):
        path = self.dir / name
        if isinstance(data, bytes):
            path.write_bytes(data)
        else:
            path.write_text(data, encoding="utf-8")
        return path

    def ndjson_fixture(self):
        first = frame([
            sensor("hwmon/coretemp/temp1", "cpu-temp", "42.5 °C", "CPU Package"),
            sensor("hwinfo/0/CPU-Temp", "hwinfo-temp", "43 °C", "HWiNFO CPU"),
            sensor("event-log-status", "event-log-status", "1 complete"),
            sensor("sys/info", "system-info", "42"),
            sensor("svc/status", "service-status", "1"),
            sensor("lhm/ata/smart/5", "disk-smart", "N/A", "Reallocated"),
            sensor("os/uptime", "uptime", "1234 s"),
            sensor("cpu/load", "cpu-load", "12.5 %"),
        ], 0)
        second = frame([
            sensor("hwmon/coretemp/temp1", "cpu-temp", "45.0 °C", "CPU Package"),
            sensor("gpu/0/power", "gpu-power", "100 W", "GPU Board"),
            sensor("nvme/0/temp", "disk-temp", ">=50 °C", "Drive"),
        ], 1)
        return self.write("sample.ndjson", first + "\n" + second + "\nnot-json\n")

    def test_exclusions_dedup_and_categories(self):
        ndjson = self.ndjson_fixture()
        csv_path = self.write(
            "hwinfo.csv",
            'Date,Time,"CPU (Tctl/Tdie) (°C)","VRM, Load (%)",CPU Fan (RPM),'
            'Mystery Channel,"CPU (Tctl/Tdie) (°C)"\r\n'
            "SENTINEL-DATA-ROW,00:00:01,1,2,3,4,5\r\n",
        )
        report = compare_coverage.compare(ndjson, csv_path)
        bw = report["bwinfo"]
        hw = report["hwinfo"]

        self.assertEqual(bw["samplesParsed"], 2)
        self.assertEqual(bw["malformedLines"], 1)
        self.assertEqual(bw["distinctChannels"], 10)
        self.assertEqual(bw["excludedInfoOrStatus"], 3)
        self.assertEqual(bw["excludedNonNumeric"], 2)
        self.assertEqual(bw["importedHwinfoChannels"], 1)
        self.assertEqual(bw["nativeChannels"], 4)
        self.assertEqual(bw["byCategory"]["temperature"], 1)
        self.assertEqual(bw["byCategory"]["utilization"], 1)
        self.assertEqual(bw["byCategory"]["power_energy"], 1)
        self.assertEqual(bw["byCategory"]["unknown"], 1)
        self.assertEqual(bw["importedByCategory"]["temperature"], 1)

        self.assertTrue(hw["headerOnly"])
        self.assertEqual(hw["dataRowsRead"], 0)
        self.assertEqual(hw["encoding"], "utf-8")
        self.assertEqual(hw["delimiter"], ",")
        self.assertTrue(hw["headerRecognized"])
        self.assertEqual(hw["headerColumns"], 7)
        self.assertEqual(hw["timestampColumns"], 2)
        self.assertEqual(hw["sensorColumns"], 4)
        self.assertEqual(hw["duplicateColumns"], 1)
        self.assertEqual(hw["byCategory"]["temperature"], 1)
        self.assertEqual(hw["byCategory"]["utilization"], 1)
        self.assertEqual(hw["byCategory"]["fan_cooling"], 1)
        self.assertEqual(hw["byCategory"]["unknown"], 1)

        areas = {(a["area"], a["missingIn"]) for a in report["uncoveredAreas"]}
        self.assertIn(("power_energy", "hwinfo-header"), areas)
        self.assertIn(("fan_cooling", "bwinfo-native"), areas)
        self.assertTrue(report["unknowns"])

    def test_privacy_safe_output_and_no_device_ranking(self):
        ndjson = self.ndjson_fixture()
        csv_path = self.write(
            "hwinfo.csv",
            'Date,Time,"CPU (Tctl/Tdie) (°C)",CPU Fan (RPM)\r\n'
            "SENTINEL-DATA-ROW,00:00:01,1,2\r\n",
        )
        payload = json.dumps(compare_coverage.compare(ndjson, csv_path))
        for forbidden in (
            "PRIVATE-HOST-123",
            "PRIVATE-TIMESTAMP",
            "SENTINEL-DATA-ROW",
            "CPU (Tctl/Tdie)",
            "CPU Fan",
            "CPU Package",
            "hwinfo/0/CPU-Temp",
            "sample.ndjson",
            "hwinfo.csv",
            str(self.dir),
        ):
            self.assertNotIn(forbidden, payload)
        self.assertIn("do not rank physical devices", payload)
        self.assertIn("No external calibration", payload)
        self.assertIn("unknown", payload)

    def test_utf8_bom_quoted_multiline_header_and_header_only_read(self):
        header = (
            '\ufeffDate;Time;"Sensor, with ""quotes"" and; delimiter\n'
            'continuation";"CPU (Tctl/Tdie) (°C)";GPU (RPM)\r\n'
        )
        # Deliberately invalid UTF-8 in the data row: must never be decoded.
        data = header.encode("utf-8") + b"12.12.2026;00:00:01;\xff\xfe;bad\r\n"
        csv_path = self.write("bom.csv", data)
        ndjson = self.write("empty.ndjson", "")
        report = compare_coverage.compare(ndjson, csv_path)
        hw = report["hwinfo"]
        self.assertEqual(hw["encoding"], "utf-8-sig")
        self.assertEqual(hw["delimiter"], ";")
        self.assertTrue(hw["headerRecognized"])
        self.assertEqual(hw["sensorColumns"], 3)
        self.assertEqual(hw["byCategory"]["temperature"], 1)
        self.assertEqual(hw["byCategory"]["fan_cooling"], 1)
        self.assertEqual(hw["byCategory"]["unknown"], 1)
        self.assertLess(len(header.encode("utf-8")), len(data))
        # Verify the reader stops at the first header record without parsing data rows.
        fields, encoding, delimiter = compare_coverage.read_hwinfo_header(csv_path)
        self.assertEqual(encoding, "utf-8-sig")
        self.assertEqual(delimiter, ";")
        self.assertEqual(fields[:2], ["Date", "Time"])
        self.assertEqual(len(fields), 5)

    def test_cp1252_semicolon_header(self):
        header = "Date;Time;CPU (\xb0C);GPU Core Load (%);\"USB Device, A;B (V)\"\r\n"
        data = header.encode("cp1252") + "1.1.2026;00:00:01;40;50;5;ignored\r\n".encode("cp1252")
        csv_path = self.write("cp1252.csv", data)
        report = compare_coverage.compare(self.ndjson_fixture(), csv_path)
        hw = report["hwinfo"]
        self.assertEqual(hw["encoding"], "cp1252")
        self.assertEqual(hw["delimiter"], ";")
        self.assertEqual(hw["sensorColumns"], 3)
        self.assertEqual(hw["byCategory"]["temperature"], 1)
        self.assertEqual(hw["byCategory"]["utilization"], 1)
        self.assertEqual(hw["byCategory"]["voltage"], 1)
        self.assertEqual(hw["dataRowsRead"], 0)

    def test_cli_stdout_and_output_file(self):
        ndjson = self.ndjson_fixture()
        csv_path = self.write(
            "cli.csv", "Date,Time,CPU (Tctl/Tdie) (°C)\n1.1.2026,00:00:01,42\n"
        )
        out = io.StringIO()
        with contextlib.redirect_stdout(out):
            rc = compare_coverage.main([str(ndjson), str(csv_path)])
        self.assertEqual(rc, 0)
        from_stdout = json.loads(out.getvalue())
        self.assertEqual(from_stdout["schema"], "bwinfo-coverage-comparison/1")

        target = self.dir / "report.json"
        rc = compare_coverage.main([str(ndjson), str(csv_path), "--output", str(target)])
        self.assertEqual(rc, 0)
        self.assertEqual(json.loads(target.read_text(encoding="utf-8")), from_stdout)

    def test_missing_inputs_and_unrecognized_header_are_labeled(self):
        missing = self.dir / "missing.ndjson"
        csv_path = self.write("odd.csv", "OnlyOneColumn\nvalue\n")
        report = compare_coverage.compare(missing, csv_path)
        self.assertFalse(report["bwinfo"]["inputReadable"])
        self.assertFalse(report["hwinfo"]["headerRecognized"])
        self.assertTrue(any("could not be read" in item for item in report["unknowns"]))
        self.assertTrue(any("Date/Time" in item for item in report["unknowns"]))

    def test_numeric_parsing_edge_cases(self):
        self.assertTrue(compare_coverage.is_numeric_reading("42.5 °C"))
        self.assertTrue(compare_coverage.is_numeric_reading("-0.5"))
        self.assertFalse(compare_coverage.is_numeric_reading(">=50 °C"))
        self.assertFalse(compare_coverage.is_numeric_reading("N/A"))
        self.assertFalse(compare_coverage.is_numeric_reading(""))
        self.assertFalse(compare_coverage.is_numeric_reading(None))
        self.assertEqual(compare_coverage.classify_bwinfo_kind("hwinfo-temp"), "temperature")
        self.assertEqual(compare_coverage.classify_hwinfo_header("Disk Read Rate (MB/s)"), "storage")
        self.assertEqual(compare_coverage.classify_hwinfo_header("CPU Package Power (W)"), "power_energy")


if __name__ == "__main__":
    unittest.main()
