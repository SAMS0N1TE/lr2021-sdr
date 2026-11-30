#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Run LakeShark LR bridge streams and log host and board results as CSV rows.

    python bridge_runs.py OUT.csv LABEL RUNS SECS [bridge_test.py args...]
    e.g. python bridge_runs.py runs.csv s0_576k_starts 30 3 --hz 910525000 --route 1 --gain 13

Each run streams through LakeShark's bench/lr2021sdr/bridge_test.py over TCP,
then reads the board's `lrbridge status` over USB serial with LakeShark's
tools/ls_console.py: drain steps, wake lateness, and the task that held the
capture core at the worst wake.

LakeShark is GPL-3.0 and separate from this MIT repository. This script holds
none of its code: it starts those two LakeShark tools as separate programs
from a LakeShark checkout and parses the text they print.

Settings by environment:
  LAKESHARK_REPO   LakeShark firmware checkout (bridge_test.py, ls_console.py)
  BOARD_HOST       the board's address (default 169.254.77.3, its RJ45)
  BOARD_SERIAL     USB serial number of the board's console
  CONSOLE_PYTHON   a Python with pyserial for ls_console.py
  STUB_PATH        a folder holding a stub `serial` module, when the Python
                   running bridge_test.py lacks pyserial (TCP mode needs none)
"""
import csv
import os
import re
import subprocess
import sys
import time

# The columns of ../data/runs.csv.
COLUMNS = ["label", "run", "secs", "args", "t", "ok", "capture", "recovery", "reason", "flags", "fifo_peak", "dropped",
           "pairs", "elapsed_s", "max_gap_us", "rate", "drain_max_us", "level_us", "read_us", "busy_us", "publish_us",
           "agc_us", "drain_gap_us", "polls", "wakes", "late_us", "timer_late_us", "resume_late_us", "holder",
           "late_resumes", "level_at_wake_max"]

REPO = os.environ.get("LAKESHARK_REPO", ".")
HOST = os.environ.get("BOARD_HOST", "169.254.77.3")
CONSOLE_PY = os.environ.get("CONSOLE_PYTHON", sys.executable)
STUB = os.environ.get("STUB_PATH", "")
SERIAL = os.environ.get("BOARD_SERIAL", "")


def nums(pattern, text, names, cast=float):
    m = re.search(pattern, text)
    return {n: cast(v) for n, v in zip(names, m.groups())} if m else {}


def run_once(secs, extra):
    env = dict(os.environ, PYTHONPATH=STUB) if STUB else dict(os.environ)
    cmd = [sys.executable, "bench/lr2021sdr/bridge_test.py", "0", "--tcp", HOST, "--secs", str(secs)] + extra
    out = subprocess.run(cmd, cwd=REPO, env=env, capture_output=True, text=True, timeout=secs + 60).stdout
    r = nums(r"RX_END: capture=(-?\d+) recovery=(-?\d+) reason=(\d+) flags=0x([0-9A-F]+) fifo_peak=(\d+) "
             r"dropped_pairs=(\d+) gain_changes=\d+ pairs_checked=(\d+) elapsed=([\d.]+)s max_gap=(\d+)us", out,
             ["capture", "recovery", "reason", "flags", "fifo_peak", "dropped", "pairs", "elapsed_s", "max_gap_us"], str)
    for k in ["capture", "recovery", "reason", "fifo_peak", "dropped", "pairs", "max_gap_us"]:
        if k in r:
            r[k] = int(r[k])
    if "elapsed_s" in r:
        r["elapsed_s"] = float(r["elapsed_s"])
    if "flags" in r:
        r["flags"] = int(r["flags"], 16)
    m = re.search(r"SET_RX .*rate=(\d+)", out)
    if m:
        r["rate"] = int(m.group(1))
    r["ok"] = r.get("capture") == 0
    return r


def board_status():
    cmd = [CONSOLE_PY, "tools/ls_console.py", "--settle", "3", "lrbridge status"]
    if SERIAL:
        cmd[2:2] = ["--serial", SERIAL]
    out = subprocess.run(cmd, cwd=REPO, capture_output=True, text=True, timeout=60).stdout
    b = nums(r"drain max=(-?\d+) us \(level (-?\d+) read (-?\d+) busy (-?\d+) publish (-?\d+) agc (-?\d+)\) "
             r"drain_gap=(-?\d+) us polls=(\d+)", out,
             ["drain_max_us", "level_us", "read_us", "busy_us", "publish_us", "agc_us", "drain_gap_us", "polls"], int)
    b.update(nums(r"wakes=(\d+) late max=(-?\d+) us \(timer (-?\d+) resume (-?\d+)", out,
                  ["wakes", "late_us", "timer_late_us", "resume_late_us"], int))
    m = re.search(r"while '([^']*)' ran; (\d+) resumes over 250 us\) level at wake max=(\d+)", out)
    if m:
        b["holder"], b["late_resumes"], b["level_at_wake_max"] = m.group(1), int(m.group(2)), int(m.group(3))
    return b


def main():
    if len(sys.argv) < 5:
        print(__doc__)
        return 2
    path, label, runs, secs = sys.argv[1], sys.argv[2], int(sys.argv[3]), float(sys.argv[4])
    extra = sys.argv[5:]
    new = not os.path.exists(path) or os.path.getsize(path) == 0
    with open(path, "a", newline="") as f:
        w = csv.DictWriter(f, fieldnames=COLUMNS, extrasaction="ignore")
        if new:
            w.writeheader()
        for i in range(runs):
            r = run_once(secs, extra)
            b = board_status()
            row = {"label": label, "run": i + 1, "secs": secs, "args": " ".join(extra), "t": round(time.time(), 1), **r, **b}
            w.writerow(row)
            f.flush()
            print("%s run %d: ok=%s elapsed=%s gap=%s peak=%s resume_late=%s holder=%s late_resumes=%s" % (
                label, i + 1, r.get("ok"), r.get("elapsed_s"), r.get("max_gap_us"), r.get("fifo_peak"),
                b.get("resume_late_us"), b.get("holder"), b.get("late_resumes")), flush=True)
    return 0


if __name__ == "__main__":
    sys.exit(main())
