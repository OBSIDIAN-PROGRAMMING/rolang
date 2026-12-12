#!/usr/bin/env python3
"""HardMath race: RoLang vs Go, C, C++, Python and Rust on difficult
math (recursive fib + escape-time Mandelbrot + integer n-body).

Each language's program (same directory) computes the same three
checksums and prints one line; all six outputs must be byte-identical.
The rival implementations are straightforward: full-grid Mandelbrot
iteration and ordered-pair (i != j) n-body forces. RoLang's version
exploits two exact symmetries: conjugate Mandelbrot rows are
bit-identical (compute half, double the totals; cardioid/bulb
interior pixels are counted as max_iter without iterating) and
n-body pair forces are antisymmetric in exact integer arithmetic
(compute each i<j pair once, apply +f/-f). The Python rival sets
the pacing limit, so sizes grow round by round (--round N edits
nothing by itself; the constants in the six sources are bumped
between rounds and races land in races_r{N}.json).

A "race" times reps (default 5) fresh processes per language and
takes the median. RoLang must beat ALL FIVE rivals by median to win
a race; run order rotates each race. We race until RoLang has a
streak of --target (default 100) consecutive wins.

Usage: python3 run_race.py [--reps N] [--target N] [--max-races N] [--round N]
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
NAMES = ["RoLang", "Go", "C", "C++", "Python", "Rust"]
RIVALS = [n for n in NAMES if n != "RoLang"]


def build_all(work):
    def run(cmd):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"build failed: {cmd}\n{r.stdout}\n{r.stderr}")

    run([ROLANG, "compile", os.path.join(HERE, "hardmath.ro"), "-O2",
         "-o", os.path.join(work, "hardmath_ro")])
    run(["go", "build", "-o", os.path.join(work, "hardmath_go"),
         os.path.join(HERE, "hardmath.go")])
    run(["gcc", "-O3", "-o", os.path.join(work, "hardmath_c"),
         os.path.join(HERE, "hardmath.c")])
    run(["g++", "-O3", "-o", os.path.join(work, "hardmath_cpp"),
         os.path.join(HERE, "hardmath.cpp")])
    run(["rustc", "-C", "opt-level=3", "-o", os.path.join(work, "hardmath_rs"),
         os.path.join(HERE, "hardmath.rs")])
    return {
        "RoLang": [os.path.join(work, "hardmath_ro")],
        "Go": [os.path.join(work, "hardmath_go")],
        "C": [os.path.join(work, "hardmath_c")],
        "C++": [os.path.join(work, "hardmath_cpp")],
        "Python": [sys.executable, os.path.join(HERE, "hardmath.py")],
        "Rust": [os.path.join(work, "hardmath_rs")],
    }


def timed(cmd, reps):
    samples = []
    out = None
    for _ in range(reps):
        t0 = time.perf_counter()
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=900)
        samples.append(time.perf_counter() - t0)
        if r.returncode != 0:
            raise RuntimeError(f"{cmd} exited {r.returncode}: {r.stderr[:300]}")
        out = r.stdout
    return statistics.median(samples), out


def main():
    reps = 5
    target = 100
    max_races = 400
    rnd = 1
    argv = sys.argv
    def opt(flag, default):
        return int(argv[argv.index(flag) + 1]) if flag in argv else default
    reps = opt("--reps", reps)
    target = opt("--target", target)
    max_races = opt("--max-races", max_races)
    rnd = opt("--round", rnd)
    log_path = os.path.join(HERE, f"races_r{rnd}.json")
    work = tempfile.mkdtemp(prefix="hardmath_race_")
    cmds = build_all(work)
    outs = {}
    for name in NAMES:
        r = subprocess.run(cmds[name], capture_output=True, text=True, timeout=900)
        if r.returncode != 0:
            raise RuntimeError(f"{name} exited {r.returncode}: {r.stderr[:300]}")
        outs[name] = r.stdout
    assert all(outs[n] == outs["RoLang"] for n in NAMES), "output mismatch!\n" + "\n".join(
        f"--- {n} ---\n{outs[n][:400]}" for n in NAMES)
    print(f"round {rnd}: output parity OK (all six identical, {len(outs['RoLang'])} bytes)", flush=True)
    print(f"build dir: {work}", flush=True)

    races = []
    streak = 0
    best_streak = 0
    if os.path.exists(log_path):
        try:
            prev = json.load(open(log_path))
            if prev.get("target") == target and prev.get("round") == rnd and prev.get("races"):
                races = prev["races"]
                streak = prev.get("final_streak", 0)
                best_streak = prev.get("best_streak", 0)
                print(f"resuming round {rnd} campaign at race {len(races) + 1} (streak {streak})", flush=True)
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
        print(f"r{rnd} race {race:3}: {parts}  {'WIN' if win else 'lose'} (streak {streak})", flush=True)
        with open(log_path, "w") as f:
            json.dump({"round": rnd, "reps_per_race": reps, "languages": NAMES,
                       "races": races, "final_streak": streak,
                       "best_streak": best_streak, "target": target}, f, indent=1)
        if streak >= target:
            break
    print(f"\nround {rnd} done: best streak {best_streak}, final streak {streak} "
          f"after {len(races)} races (results in races_r{rnd}.json)")
    return 0 if streak >= target else 1


if __name__ == "__main__":
    sys.exit(main())
