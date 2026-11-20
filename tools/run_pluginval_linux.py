#!/usr/bin/env python3
"""Run pluginval on Linux under gdb and judge the result.

Why this exists
---------------
pluginval 1.0.4 on Linux can crash *after* every test has passed. It deletes
the plug-in instance from inside a message callback; that frees JUCE's
VST3-host RunLoop object, while JUCE's Linux event loop still holds a copied
callback that captured a raw pointer to it. If the plug-in's message pipe was
ready in the same event-loop pass, the copied callback runs on freed memory.
The fault is in JUCE's hosting code compiled into pluginval, not in the
plug-in: JUCE's own example plug-in reproduces it (see the README, "Linux
pluginval and the known JUCE host crash").

Upstream: fixed in JUCE commit 04e167d (first released in JUCE 9.0.2);
pluginval 1.0.4 is built on JUCE 8.0.3. Tracked as
https://github.com/Tracktion/pluginval/issues/185 ("will be fixed in the
upcoming v2"). Remove this allowance once CI runs a pluginval built on a
fixed JUCE.

Verdicts
--------
  pass        the run exited normally and printed SUCCESS
  known-host  SIGSEGV *after* SUCCESS, with JUCE's RunLoop callback at the top
              of the crashing stack: passes, with a CI warning
  fail        anything else: a failed test, a crash before SUCCESS, any other
              crash, a hang, or a run that never finished

Usage
-----
  run_pluginval_linux.py PLUGINVAL PLUGIN [extra pluginval args...]
  run_pluginval_linux.py --classify LOGFILE      (judge a saved gdb log)
"""

import os
import re
import subprocess
import sys

# Marker printed by gdb between the crashing thread's stack and the dump of
# every thread, so the classifier only looks at the thread that crashed.
ALL_THREADS_MARKER = "---ALL-THREADS---"

# The known crash: JUCE's host-side RunLoop callback, entered from the event
# loop's dispatch, at the top of the crashing stack.
KNOWN_TOP_FRAME = "juce::RunLoop::Impl::registerEventHandler"
KNOWN_CALLER = ("juce::LinuxEventLoop", "juce::MessageManager::runDispatchLoop")
KNOWN_TOP_DEPTH = 3     # the RunLoop callback must be within frames #0..#2
KNOWN_CALLER_DEPTH = 5  # and dispatch-loop code within frames #0..#4

PASS, KNOWN_HOST, FAIL = "pass", "known-host", "fail"


def classify(log: str):
    """Returns (verdict, reason) for a gdb log of one pluginval run."""
    lines = log.splitlines()
    success_at = next((i for i, l in enumerate(lines) if l.strip() == "SUCCESS"), None)
    failed = any(l.strip() == "FAILURE" or "*** FAILED" in l for l in lines)

    signal_at = next((i for i, l in enumerate(lines) if "received signal SIG" in l), None)
    if signal_at is not None:
        sig = re.search(r"received signal (SIG\w+)", lines[signal_at]).group(1)
        frames = []
        for l in lines[signal_at + 1:]:
            if ALL_THREADS_MARKER in l:
                break
            if re.match(r"#\d+\s", l):
                frames.append(l)
        top = frames[:KNOWN_TOP_DEPTH]
        near = frames[:KNOWN_CALLER_DEPTH]
        known = (sig == "SIGSEGV"
                 and success_at is not None and success_at < signal_at
                 and not failed
                 and any(KNOWN_TOP_FRAME in f for f in top)
                 and any(c in f for f in near for c in KNOWN_CALLER))
        if known:
            return KNOWN_HOST, ("all tests passed; pluginval then hit the known JUCE host crash "
                                "(RunLoop callback on freed memory after the plug-in was deleted)")
        where = frames[0].strip() if frames else "no stack"
        return FAIL, f"{sig}: {where}"

    if failed:
        return FAIL, "one or more pluginval tests failed"
    if re.search(r"\[Inferior \d+ \(process \d+\) exited normally\]", log):
        if success_at is not None:
            return PASS, "all tests passed"
        return FAIL, "pluginval exited without reporting SUCCESS"
    code = re.search(r"\[Inferior \d+ \(process \d+\) exited with code (\d+)\]", log)
    if code:
        return FAIL, f"pluginval exited with code {int(code.group(1), 8)}"
    return FAIL, "pluginval did not finish (no exit status in the log)"


def annotate(level: str, message: str) -> None:
    """Prints a GitHub Actions annotation when running in CI, plain text otherwise."""
    if os.environ.get("GITHUB_ACTIONS"):
        print(f"::{level} title=pluginval::{message}")
    else:
        print(f"[{level}] {message}")


def run(pluginval: str, plugin: str, extra: list) -> str:
    """Runs pluginval under gdb, echoing its output live; returns the full log."""
    cmd = ["gdb", "-q", "-batch",
           "-ex", "set pagination off",
           "-ex", "run",
           "-ex", "bt 12",
           "-ex", f"echo {ALL_THREADS_MARKER}\\n",
           "-ex", "thread apply all bt 20",
           "--args", pluginval, *extra, "--validate", plugin]
    proc = subprocess.Popen(cmd, stdout=subprocess.PIPE, stderr=subprocess.STDOUT, text=True)
    out = []
    for line in proc.stdout:
        sys.stdout.write(line)
        out.append(line)
    proc.wait()
    return "".join(out)


def main(argv) -> int:
    if len(argv) == 3 and argv[1] == "--classify":
        with open(argv[2], encoding="utf-8", errors="replace") as f:
            verdict, reason = classify(f.read())
        print(f"{verdict}: {reason}")
        return 0 if verdict != FAIL else 1

    if len(argv) < 3:
        print(__doc__)
        return 2

    verdict, reason = classify(run(argv[1], argv[2], argv[3:]))
    if verdict == PASS:
        print(f"pluginval: {reason}")
        return 0
    if verdict == KNOWN_HOST:
        annotate("warning", reason)
        return 0
    annotate("error", reason)
    return 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
