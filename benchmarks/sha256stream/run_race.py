#!/usr/bin/env python3
"""Sha256stream race: RoLang vs Go, C, C++, Python and Rust on the same
Event dedupe shipper (events.csv).

Each language's program (same directory) parses every line,
aggregates per endpoint, and prints a JSON report + SHA-256.
A "race" times 5 fresh processes per language (median). RoLang
must beat ALL FIVE rivals by median to win a race; run order
rotates each race so no language always goes first. We race until
10 consecutive wins or 40 races, and record every race.

Usage: python3 run_race.py [--reps N] [--target N] [--max-races N]
No input file; programs take no arguments.
"""
import json
import os
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ROLANG = os.path.join(ROOT, "rolang")
LOG = os.environ.get("SHA256STREAM_LOG", "/tmp/opencode/sha_input.bin")
BIN = os.path.join(tempfile.gettempdir(), "sha256stream_bins")
NAMES = ["RoLang", "C", "C++", "Go", "Rust"]
RIVALS = [n for n in NAMES if n != "RoLang"]


def build_all(work):
    def run(cmd):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"build failed: {cmd}\n{r.stdout}\n{r.stderr}")

    run([ROLANG, "compile", os.path.join(HERE, "sha256stream.ro"), "-O2",
         "-o", os.path.join(work, "sha256stream_ro")])
    run(["go", "build", "-o", os.path.join(work, "sha256stream_go"),
         os.path.join(HERE, "sha256stream.go")])
    run(["gcc", "-O3", "-o", os.path.join(work, "sha256stream_c"),
         os.path.join(HERE, "sha256stream.c")])
    run(["g++", "-O3", "-o", os.path.join(work, "sha256stream_cpp"),
         os.path.join(HERE, "sha256stream.cpp")])
    run(["rustc", "-C", "opt-level=3", "-o", os.path.join(work, "sha256stream_rs"),
         os.path.join(HERE, "sha256stream.rs")])
    return {
        "RoLang": [os.path.join(work, "sha256stream_ro")],
        "Go": [os.path.join(work, "sha256stream_go")],
        "C": [os.path.join(work, "sha256stream_c")],
        "C++": [os.path.join(work, "sha256stream_cpp")],
        "Python": [sys.executable, os.path.join(HERE, "sha256stream.py")],
        "Rust": [os.path.join(work, "sha256stream_rs")],
    }


def timed(cmd, reps):
    samples = []
    out = None
    for _ in range(reps):
        t0 = time.perf_counter()
        r = subprocess.run(cmd + ([LOG] if LOG else []), capture_output=True, text=True, timeout=600)
        samples.append(time.perf_counter() - t0)
        if r.returncode != 0:
            raise RuntimeError(f"{cmd} exited {r.returncode}: {r.stderr[:300]}")
        out = r.stdout
    return statistics.median(samples), out


def main():
    reps = 5
    target = 15
    max_races = 40
    if "--reps" in sys.argv:
        reps = int(sys.argv[sys.argv.index("--reps") + 1])
    if "--target" in sys.argv:
        target = int(sys.argv[sys.argv.index("--target") + 1])
    if "--max-races" in sys.argv:
        max_races = int(sys.argv[sys.argv.index("--max-races") + 1])
    work = tempfile.mkdtemp(prefix="sha256stream_race_")
    cmds = build_all(work)
    # Output parity check (all six byte-identical).
    outs = {}
    for name in NAMES:
        r = subprocess.run(cmds[name] + ([LOG] if LOG else []), capture_output=True, text=True, timeout=600)
        if r.returncode != 0:
            raise RuntimeError(f"{name} exited {r.returncode}: {r.stderr[:300]}")
        outs[name] = r.stdout
    assert all(outs[n] == outs["RoLang"] for n in NAMES), "output mismatch!\n" + "\n".join(
        f"--- {n} ---\n{outs[n][:400]}" for n in NAMES)
    print(f"output parity OK (all six identical, {len(outs['RoLang'])} bytes)", flush=True)
    print(f"build dir: {work}", flush=True)

    races = []
    streak = 0
    best_streak = 0
    _prev_path = os.path.join(HERE, "races.json")
    if os.path.exists(_prev_path):
        try:
            _prev = json.load(open(_prev_path))
            if _prev.get("target") == target and _prev.get("races"):
                races = _prev["races"]
                streak = _prev.get("final_streak", 0)
                best_streak = _prev.get("best_streak", 0)
                print(f"resuming campaign at race {len(races) + 1} (streak {streak})", flush=True)
        except Exception:
            pass
    for race in range(len(races) + 1, max_races + 1):
        med = {}
        order = NAMES[(race - 1) % len(NAMES):] + NAMES[:(race - 1) % len(NAMES)]
        for name in order:
            med[name], _ = timed(cmds[name], reps)
        win = all(med["RoLang"] < med[r] for r in RIVALS)
        streak = streak + 1 if win else 0
        best_streak = max(best_streak, streak)
        rec = {"race": race, "win": win, "streak": streak}
        for n in NAMES:
            rec[n] = med[n]
        races.append(rec)
        parts = "  ".join(f"{n} {med[n]:.3f}s" for n in NAMES)
        print(f"race {race:2}: {parts}  {'WIN' if win else 'lose'} (streak {streak})", flush=True)
        with open(os.path.join(HERE, "races.json"), "w") as f:
            json.dump({"log": LOG, "reps_per_race": reps, "languages": NAMES,
                       "races": races, "final_streak": streak,
                       "best_streak": best_streak, "target": target}, f, indent=1)
        if streak >= target:
            break
    print(f"\ndone: best streak {best_streak}, final streak {streak} after {len(races)} races "
          f"(results in races.json)")
    return 0 if streak >= target else 1


if __name__ == "__main__":
    sys.exit(main())
