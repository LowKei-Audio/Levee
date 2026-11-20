"""Tests for tools/run_pluginval_linux.py's verdicts.

The two fixtures are real gdb logs captured by the script itself (pluginval
1.0.4, strictness 10, --validate-in-process, under xvfb-run):
  pass.log         a clean run of Levee's Release VST3 (seed 0xd3ac35)
  known_crash.log  SUCCESS, then the known JUCE host crash, from JUCE's own
                   example plug-in with a 1 ms timer (the same host bug,
                   independent of Levee's code)
Every failure case is derived from those real logs, so the tests track gdb's
actual output format rather than a hand-written imitation of it.
"""

import os
import sys
import unittest

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, os.path.join(HERE, "..", "tools"))

import run_pluginval_linux as rpl  # noqa: E402


def fixture(name: str) -> str:
    with open(os.path.join(HERE, "pluginval_logs", name), encoding="utf-8") as f:
        return f.read()


class Verdicts(unittest.TestCase):
    def setUp(self):
        self.ok = fixture("pass.log")
        self.crash = fixture("known_crash.log")

    def assertVerdict(self, log, expected):
        verdict, reason = rpl.classify(log)
        self.assertEqual(verdict, expected, reason)

    # --- What passes ---------------------------------------------------------------------------
    def test_clean_run_passes(self):
        self.assertVerdict(self.ok, rpl.PASS)

    def test_known_host_crash_after_success_is_allowed(self):
        self.assertVerdict(self.crash, rpl.KNOWN_HOST)

    # --- Everything else fails -----------------------------------------------------------------
    def test_crash_before_success_fails(self):
        log = "\n".join(l for l in self.crash.splitlines() if l.strip() != "SUCCESS")
        self.assertVerdict(log, rpl.FAIL)

    def test_known_crash_with_failed_test_fails(self):
        log = self.crash.replace("Completed tests in pluginval / Fuzz parameters",
                                 "*** FAILED: Fuzz parameters\nCompleted tests in pluginval / Fuzz parameters", 1)
        self.assertVerdict(log, rpl.FAIL)

    def test_different_crash_site_fails(self):
        log = self.crash.replace(rpl.KNOWN_TOP_FRAME, "LeveeProcessor::processBlock")
        self.assertVerdict(log, rpl.FAIL)

    def test_known_frame_only_in_other_threads_fails(self):
        # The crashing thread is somewhere else; the RunLoop frame appears only in the
        # all-threads dump, which must not count.
        head, marker, rest = self.crash.partition(rpl.ALL_THREADS_MARKER)
        self.assertTrue(marker, "fixture must contain the all-threads marker")
        head = head.replace(rpl.KNOWN_TOP_FRAME, "juce::SomethingElse::run")
        self.assertVerdict(head + marker + rest, rpl.FAIL)

    def test_other_signal_fails(self):
        self.assertVerdict(self.crash.replace("received signal SIGSEGV", "received signal SIGABRT"), rpl.FAIL)

    def test_failed_test_with_nonzero_exit_fails(self):
        log = self.ok.replace("SUCCESS", "*** FAILED: Plugin state\nFAILURE")
        log = log.replace("exited normally]", "exited with code 01]")
        self.assertVerdict(log, rpl.FAIL)

    def test_normal_exit_without_success_fails(self):
        log = "\n".join(l for l in self.ok.splitlines() if l.strip() != "SUCCESS")
        self.assertVerdict(log, rpl.FAIL)

    def test_unfinished_run_fails(self):
        cut = self.ok.index("Starting tests in: pluginval / Fuzz parameters")
        self.assertVerdict(self.ok[:cut], rpl.FAIL)

    def test_exit_code_is_read_as_octal(self):
        verdict, reason = rpl.classify("[Inferior 1 (process 42) exited with code 011]")
        self.assertEqual(verdict, rpl.FAIL)
        self.assertIn("code 9", reason)


if __name__ == "__main__":
    unittest.main()
