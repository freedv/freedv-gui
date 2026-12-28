#!/usr/bin/env python3
"""Checks test/rade_verification_report.py: what it makes of logs from both
loss tests (test/test_rade_loss.sh and test/TestFreeDVRadeLoss.ps1), and the
report it writes from them. Needs no audio devices, FreeDV or network.

    test_rade_verification_report.py
"""

import io
import os
import sys
import tempfile
import unittest
from contextlib import redirect_stderr, redirect_stdout

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)

import rade_verification_report as rvr  # noqa: E402

# Trimmed from real runs of each loss test.
SH_PASS = """\
Cloning into 'rade_src'...
RADE loss baseline: 0.1123 (rade_tx_wav/rade_rx_wav on all.wav)
RADE loss bounds: 0.1011 to 0.1235
12:00:01 [2] INFO src/main.cpp:723: Loading configuration from freedv-ctest-loss.conf
Loss between txfeatures.f32 and rxfeatures.f32
  loss: 0.118 start: 208 acq_time:  1.08 s
Loss 0.118 is within 0.1011 to 0.1235
PASS
"""

SH_FAIL = SH_PASS.replace("loss: 0.118", "loss: 0.582").replace(
    "Loss 0.118 is within", "Loss 0.582 is outside").replace("PASS\n", "FAIL\n")

# TestFreeDVRadeLoss.ps1 computing its own baseline: loss.py's output for the
# baseline comes before the "RADE loss baseline:" line, and must not be taken
# for the loopback's loss.
PS1_PASS = """\
software-only baseline: Loss between baseline_txfeatures.f32 and baseline_rxfeatures.f32\r
  loss: 0.113 start: 100 acq_time:  0.00 s\r
RADE loss baseline: 0.113 (rade_tx_wav.exe/rade_rx_wav.exe)\r
RADE loss bounds: 0.1017 to 0.1243\r
Loss between txfeatures.f32 and rxfeatures.f32\r
  loss: 0.121 start: 210 acq_time:  1.10 s\r
\r
Loss 0.121 is within 0.1017 to 0.1243\r
PASS\r
Mode: RADEV2, Passed: 1, Failures: 0\r
"""

# Stopped after the baseline's loss.py but before the loopback's.
PS1_ERROR = """\
software-only baseline: Loss between baseline_txfeatures.f32 and baseline_rxfeatures.f32
  loss: 0.113 start: 100 acq_time:  0.00 s
RADE loss baseline: 0.113 (rade_tx_wav.exe/rade_rx_wav.exe)
Exception: FreeDV did not start
"""


class ParseLevel1Log(unittest.TestCase):
    def test_sh_pass(self):
        self.assertEqual(rvr.parse_level1_log(SH_PASS),
                         ("0.1123", "rade_tx_wav/rade_rx_wav on all.wav", "0.118", "PASS"))

    def test_sh_fail(self):
        self.assertEqual(rvr.parse_level1_log(SH_FAIL)[2:], ("0.582", "FAIL"))

    def test_ps1_pass(self):
        text = PS1_PASS.replace("\r\n", "\n")
        self.assertEqual(rvr.parse_level1_log(text),
                         ("0.113", "rade_tx_wav.exe/rade_rx_wav.exe", "0.121", "PASS"))

    def test_baseline_loss_not_taken_for_loopback_loss(self):
        self.assertEqual(rvr.parse_level1_log(PS1_ERROR), ("0.113", "rade_tx_wav.exe/rade_rx_wav.exe", None, "ERROR"))

    def test_last_verdict_wins(self):
        self.assertEqual(rvr.parse_level1_log(SH_PASS + "FAIL\n")[3], "FAIL")

    def test_verdict_must_be_whole_line(self):
        # "Failures: 0", "PASS: file input" and the like aren't verdicts.
        text = "loss: 0.1\nMode: RADEV2, Passed: 1, Failures: 0\nPASS: something else\n"
        self.assertEqual(rvr.parse_level1_log(text)[3], "ERROR")

    def test_no_baseline_line(self):
        self.assertEqual(rvr.parse_level1_log("loss: 0.2\nPASS\n"), (None, None, "0.2", "PASS"))


class ReadLog(unittest.TestCase):
    def check(self, data):
        with tempfile.NamedTemporaryFile(delete=False) as f:
            f.write(data)
        try:
            return rvr.read_log(f.name)
        finally:
            os.unlink(f.name)

    def test_utf16_from_windows_powershell(self):
        # Windows PowerShell 5.1's Tee-Object writes UTF-16LE with a BOM.
        text = self.check(b"\xff\xfe" + PS1_PASS.encode("utf-16-le"))
        self.assertEqual(rvr.parse_level1_log(text)[2:], ("0.121", "PASS"))

    def test_utf8_bom_and_crlf(self):
        text = self.check(b"\xef\xbb\xbf" + PS1_PASS.encode("utf-8"))
        self.assertNotIn("\r", text)
        self.assertEqual(rvr.parse_level1_log(text)[2:], ("0.121", "PASS"))


class Report(unittest.TestCase):
    def setUp(self):
        self.tmp = tempfile.TemporaryDirectory()
        self.dir = self.tmp.name
        self.cwd = os.getcwd()

    def tearDown(self):
        os.chdir(self.cwd)
        self.tmp.cleanup()

    def run_report(self, *args, log_text=None):
        argv = ["-C", self.dir, "-o", "report.md", "--repo-root", self.dir,
                "--platform", "Test OS", "--radae-commit", "r1", "--rade-c-commit", "c1"] + list(args)
        if log_text is not None:
            path = os.path.join(self.dir, "level1.log")
            with open(path, "w", encoding="utf-8") as f:
                f.write(log_text)
            argv += ["--level1-log", path]
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            self.assertEqual(rvr.main(argv), 0)
        self.stderr = err.getvalue()
        with open(os.path.join(self.dir, "report.md"), encoding="utf-8") as f:
            report = f.read()
        self.assertNotIn("{{", report)
        return report

    def test_sh_pass(self):
        report = self.run_report("--style", "sh", "--tester", "AB1CDE", log_text=SH_PASS)
        self.assertIn("| Tester name / callsign | AB1CDE |", report)
        self.assertIn("| Platform (OS + version) | Test OS |", report)
        self.assertIn("| Baseline loss | 0.1123 |", report)
        self.assertIn("| 10% tolerance window | baseline ± 0.0112  (0.1011 – 0.1235) |", report)
        self.assertIn("_The baseline the Level 1 run below used (test_rade_loss.sh: "
                      "rade_tx_wav/rade_rx_wav on all.wav)._", report)
        self.assertIn("- [x] Pass (loss within ±10% of baseline)", report)
        self.assertIn("| Loss result | 0.118  (PASS) |", report)
        self.assertIn("| Level 1 — Software loopback | PASS |", report)
        self.assertIn("# Result parsed from an existing run", report)
        self.assertIn("RADE_BASELINE_LOSS=0.1123 test/test_rade_loss.sh", report)

    def test_ps1_fail_ran_here(self):
        report = self.run_report("--style", "ps1", "--level1-ran-here",
                                 log_text=SH_FAIL.replace("rade_tx_wav/rade_rx_wav on all.wav", "supplied"))
        self.assertIn("(TestFreeDVRadeLoss.ps1: supplied)", report)
        self.assertIn("- [ ] Pass (loss within ±10% of baseline)  <!-- FAIL -->", report)
        self.assertIn("| Loss result | 0.582  (FAIL) |", report)
        self.assertIn("| Level 1 — Software loopback | FAIL |", report)
        self.assertNotIn("# Result parsed from an existing run", report)
        self.assertIn("-ComputerToSpeakerDevice \"<device>\" -BaselineLoss 0.1123", report)

    def test_error_is_reported_as_fail(self):
        report = self.run_report("--style", "ps1", log_text=PS1_ERROR)
        self.assertIn("| Loss result | ERROR (see log) |", report)
        self.assertIn("| Level 1 — Software loopback | FAIL |", report)
        self.assertIn("- [ ] Pass (loss within ±10% of baseline)\n", report)

    def test_log_baseline_wins_over_supplied(self):
        report = self.run_report("--style", "sh", "--baseline-loss", "0.2", log_text=SH_PASS)
        self.assertIn("| Baseline loss | 0.1123 |", report)
        self.assertIn("the Level 1 run used 0.1123", self.stderr)

    def test_skip_level1_with_supplied_baseline(self):
        report = self.run_report("--style", "ps1", "--skip-level1", "--baseline-loss", "0.113")
        self.assertIn("| Baseline loss | 0.113 |", report)
        self.assertIn("_Supplied via -BaselineLoss._", report)
        self.assertIn("| Loss result | _not run_ |", report)
        self.assertIn("Not run by RadeVerificationReport.ps1 (-SkipLevel1 was set).", report)
        self.assertIn("| Level 1 — Software loopback | PASS / FAIL / N/A |", report)

    def test_missing_log(self):
        out, err = io.StringIO(), io.StringIO()
        with redirect_stdout(out), redirect_stderr(err):
            rvr.main(["-C", self.dir, "-o", "report.md", "--repo-root", self.dir, "--style", "sh",
                      "--baseline-loss", "0.1", "--level1-log", os.path.join(self.dir, "nope.log")])
        with open(os.path.join(self.dir, "report.md"), encoding="utf-8") as f:
            report = f.read()
        self.assertIn("| Loss result | ERROR (see log) |", report)
        self.assertIn("does not exist", err.getvalue())

    def test_values_are_inserted_literally(self):
        path = os.path.join(self.dir, "t.md.in")
        with open(path, "w", encoding="utf-8") as f:
            f.write("[{{A}}] [{{B}}]")
        self.assertEqual(rvr.render({"A": "{{B}} $1 \\1", "B": "x"}, path), "[{{B}} $1 \\1] [x]")


if __name__ == "__main__":
    result = unittest.main(exit=False, verbosity=2).result
    if result.wasSuccessful():
        print("rade_verification_report tests OK")
    sys.exit(0 if result.wasSuccessful() else 1)
