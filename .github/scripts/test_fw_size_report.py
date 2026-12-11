"""Tests for fw_size_report.py: python3 -m unittest discover -s .github/scripts"""

import io
import json
import tempfile
import unittest
from contextlib import redirect_stdout
from pathlib import Path

import fw_size_report as r

RED, GREEN, WHITE = "🔴", "🟢", "⚪"
SHA_A, SHA_B = "a" * 40, "b" * 40


def size_output(fw, bss):
    """`size -A` text for a firmware footprint of `fw` bytes and RAM of 1000 + `bss`."""
    start = r.FLASH_BASE + fw
    return "\n".join([
        "firmware.elf  :",
        "section size addr",
        f".text {fw - 1000} {r.FLASH_BASE}",
        ".data 1000 536870912",
        f".bss {bss} 536871912",
        f".free_flash {r.FLASH_TOP - start} {start}",
        "Total 1 2",
    ])


class Report:
    """One run of the script over a synthetic build, in a temporary directory."""

    def __init__(self, tmp, fw=870000, bss=7000, branch="dev", **opts):
        tmp = Path(tempfile.mkdtemp(dir=tmp))
        (tmp / "size.txt").write_text(size_output(fw, bss), encoding="utf-8")
        (tmp / "copro.bin").write_bytes(bytes(116956))
        (tmp / "fw.dfu").write_bytes(bytes(fw + 309))
        self.json = tmp / "fw_size.json"
        argv = ["--size-output", str(tmp / "size.txt"), "--dfu", str(tmp / "fw.dfu"),
                "--copro-bin", str(tmp / "copro.bin"), "--branch", branch,
                "--json-out", str(self.json), "--out", str(tmp / "report.md")]
        for key, value in opts.items():
            argv += [f"--{key.replace('_', '-')}", str(value)]
        with redirect_stdout(io.StringIO()):
            r.main(argv)
        self.md = (tmp / "report.md").read_text(encoding="utf-8")
        self.cells = {}
        for line in self.md.splitlines():
            parts = [p.strip() for p in line.split("|")]
            if line.startswith("| ") and len(parts) == 5 and parts[1] != "Metric":
                self.cells[parts[1].strip("*")] = parts[3]


class DeltaTest(unittest.TestCase):
    def test_colour_follows_lower_is_better(self):
        self.assertEqual(r.delta(1100, 1000, True), f"+100 B {RED}")
        self.assertEqual(r.delta(1000, 1100, True), f"−100 B {GREEN}")
        self.assertEqual(r.delta(1100, 1000, False), f"+100 B {GREEN}")
        self.assertEqual(r.delta(1000, 1100, False), f"−100 B {RED}")
        self.assertEqual(r.delta(1000, 1000, True), f"±0 {WHITE}")
        self.assertEqual(r.delta(3048, 1000, True), f"+2.00 KiB {RED}")

    def test_missing_or_bad_values_are_na(self):
        self.assertEqual(r.delta(1000, None, True), "n/a")
        self.assertEqual(r.delta(1000, "1000", True), "n/a")

    def test_branch_noise_slack_is_strict(self):
        self.assertTrue(r.delta(1012, 1000, True, 5).endswith(WHITE))  # 7 B off the shift
        self.assertTrue(r.delta(1013, 1000, True, 5).endswith(RED))  # 8 B off
        self.assertTrue(r.delta(998, 1000, True, 5).endswith(WHITE))
        self.assertTrue(r.delta(997, 1000, True, 5).endswith(GREEN))

    def test_no_noise_means_no_slack(self):
        self.assertTrue(r.delta(1003, 1000, True).endswith(RED))

    def test_unchanged_size_under_a_longer_branch_is_a_saving(self):
        self.assertEqual(r.delta(1000, 1000, True, 29), f"±0 {GREEN}")


class ReportTest(unittest.TestCase):
    def setUp(self):
        tmp = tempfile.TemporaryDirectory()
        self.addCleanup(tmp.cleanup)
        self.tmp = tmp.name
        self.dev = Report(self.tmp).json

    def pr(self, **kw):
        opts = dict(baseline=self.dev, baseline_sha=SHA_A, base_sha=SHA_A, baseline_status="ok")
        opts.update(kw)
        return Report(self.tmp, **opts)

    def test_round_trip_is_unchanged(self):
        rep = self.pr()
        self.assertIn("Δ vs dev aaaaaaaa", rep.md)
        self.assertEqual(len(rep.cells), 5)
        for metric, cell in rep.cells.items():
            self.assertEqual(cell, f"±0 {WHITE}", metric)
        self.assertNotIn("Δ unavailable", rep.md)
        self.assertNotIn("commit this build merges onto", rep.md)
        self.assertNotIn("branch name is compiled", rep.md)

    def test_growth_is_red_on_both_flash_rows(self):
        rep = self.pr(fw=871000)
        self.assertEqual(rep.cells["Firmware (flash)"], f"+1000 B {RED}")
        self.assertEqual(rep.cells["Free flash (usable)"], f"−1000 B {RED}")

    def test_branch_shift_is_white_on_flash_rows_only(self):
        rep = self.pr(fw=870008, bss=7004, branch="dev12")
        self.assertTrue(rep.cells["Firmware (flash)"].endswith(WHITE))
        self.assertTrue(rep.cells["DFU image"].endswith(WHITE))
        self.assertTrue(rep.cells["Free flash (usable)"].endswith(WHITE))
        self.assertEqual(rep.cells["RAM (.data + .bss)"], f"+4 B {RED}")
        self.assertIn("2 B longer than `dev`'s", rep.md)

    def test_real_growth_beyond_the_branch_shift_is_red(self):
        rep = self.pr(fw=870016, branch="fix/12345ab")  # 8 B longer name, 16 B bigger
        self.assertEqual(rep.cells["Firmware (flash)"], f"+16 B {RED}")

    def test_branch_length_counts_utf8_bytes(self):
        self.assertIn("3 B longer", self.pr(branch="fix/ї").md)

    def test_older_baseline_is_named(self):
        rep = self.pr(base_sha=SHA_B, baseline_behind=3)
        self.assertIn("bbbbbbbb, the commit this build merges onto", rep.md)
        self.assertIn("dev aaaaaaaa, 3 commits earlier", rep.md)

    def test_unavailable_baseline_says_why(self):
        missing = Path(self.tmp) / "missing.json"
        cases = {"none": "no recent commit", "ok": "could not be read",
                 "": "could not be fetched"}
        for status, why in cases.items():
            rep = self.pr(baseline=missing, baseline_status=status)
            self.assertNotIn("Δ vs dev", rep.md)
            self.assertIn(why, rep.md, status)

    def test_baseline_that_is_not_an_object_is_unreadable(self):
        bad = Path(self.tmp) / "list.json"
        bad.write_text("[1, 2]", encoding="utf-8")
        self.assertIn("could not be read", self.pr(baseline=bad).md)

    def test_no_json_without_a_measured_firmware(self):
        blank, out = Path(self.tmp) / "blank.txt", Path(self.tmp) / "empty.json"
        blank.write_text("", encoding="utf-8")
        with redirect_stdout(io.StringIO()):
            r.main(["--size-output", str(blank), "--json-out", str(out),
                    "--out", str(Path(self.tmp) / "empty.md")])
        self.assertFalse(out.exists())

    def test_dev_json_has_every_compared_key(self):
        data = json.loads(self.dev.read_text(encoding="utf-8"))
        for key in ("firmware_flash_bytes", "dfu_bytes", "radio_reserved_bytes",
                    "usable_free_bytes", "ram_bytes"):
            self.assertIsInstance(data[key], int, key)
        self.assertEqual(data["branch"], "dev")


if __name__ == "__main__":
    unittest.main()
