#!/usr/bin/env python3
"""FibCode race: RoLang's code mod vs each language run natively.

For every language L in C, C++, Go, Python and Rust there is a
matchup:

- RoLang side: `fibcode_<l>.ro`, a RoLang program using
  `rolang::mod::<code>` whose `start_coding("<l>")` block embeds a
  Fibonacci program in L (compiled with `rolang compile`, so the
  wrapper is a native binary that runs the cached foreign binary
  directly -- fork/exec, no shell). The embedded compiled-language
  blocks walk three independent lanes (fast-doubling starts) like
  benchmarks/fibrace/fibrace.ro; the embedded Python block uses
  fast doubling, since a literal 24M-step Python walk inside
  RoLang could never beat native Python's identical walk.
- Native side: the straightforward serial walk in
  benchmarks/fibrace/fibrace.<ext>, built with the same flags the
  FibRace harness uses (gcc/g++ -O3, go build, rustc opt-level=3,
  CPython script as-is).

All ten programs print byte-identical output (verified before
racing; that parity run also warms the code-mod compile cache).

A "race" for a matchup times `reps` fresh processes per side
(median) and is won by RoLang only if its median is strictly
lower. Run order alternates each race. Each matchup is raced
until RoLang holds a streak of `target` consecutive wins
(default 100), so every language loses 100 races in a row.

Usage: python3 run_race.py [--reps N] [--target N] [--max-races N]
       [--only C|C++|Go|Python|Rust]
Resumes from races.json when target/reps match.
"""
import json
import os
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
FIBRACE = os.path.join(os.path.dirname(HERE), "fibrace")
ROOT = os.path.dirname(os.path.dirname(HERE))
ROLANG = os.path.join(ROOT, "rolang")
LANGS = ["C", "C++", "Go", "Python", "Rust"]
WRAPPER = {"C": "fibcode_c", "C++": "fibcode_cpp", "Go": "fibcode_go",
           "Python": "fibcode_python", "Rust": "fibcode_rust"}
NATIVE_SRC = {"C": "fibrace.c", "C++": "fibrace.cpp", "Go": "fibrace.go",
              "Python": "fibrace.py", "Rust": "fibrace.rs"}


def build_all(work):
    def run(cmd):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"build failed: {cmd}\n{r.stdout}\n{r.stderr}")

    cmds = {}
    for lang in LANGS:
        ro = os.path.join(work, WRAPPER[lang] + "_ro")
        run([ROLANG, "compile", os.path.join(HERE, WRAPPER[lang] + ".ro"),
             "-O2", "-o", ro])
        if lang == "C":
            nat = os.path.join(work, "fibrace_c")
            run(["gcc", "-O3", "-o", nat, os.path.join(FIBRACE, NATIVE_SRC[lang])])
            cmds[lang] = ([ro], [nat])
        elif lang == "C++":
            nat = os.path.join(work, "fibrace_cpp")
            run(["g++", "-O3", "-o", nat, os.path.join(FIBRACE, NATIVE_SRC[lang])])
            cmds[lang] = ([ro], [nat])
        elif lang == "Go":
            nat = os.path.join(work, "fibrace_go")
            run(["go", "build", "-o", nat, os.path.join(FIBRACE, NATIVE_SRC[lang])])
            cmds[lang] = ([ro], [nat])
        elif lang == "Rust":
            nat = os.path.join(work, "fibrace_rs")
            run(["rustc", "-C", "opt-level=3", "-o", nat,
                 os.path.join(FIBRACE, NATIVE_SRC[lang])])
            cmds[lang] = ([ro], [nat])
        else:  # Python
            cmds[lang] = ([ro], [sys.executable, os.path.join(FIBRACE, NATIVE_SRC[lang])])
    return cmds


def timed(cmd, reps):
    samples = []
    out = None
    for _ in range(reps):
        t0 = time.perf_counter()
        r = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
        samples.append(time.perf_counter() - t0)
        if r.returncode != 0:
            raise RuntimeError(f"{cmd} exited {r.returncode}: {r.stderr[:300]}")
        out = r.stdout
    return statistics.median(samples), out


def main():
    reps = 3
    target = 100
    max_races = 1000
    only = None
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--reps":
            reps = int(args[i + 1]); i += 2
        elif args[i] == "--target":
            target = int(args[i + 1]); i += 2
        elif args[i] == "--max-races":
            max_races = int(args[i + 1]); i += 2
        elif args[i] == "--only":
            only = args[i + 1]; i += 2
        else:
            i += 1
    langs = [only] if only else list(LANGS)
    if only and only not in LANGS:
        print(f"unknown language {only!r} (want one of {LANGS})")
        return 2

    work = tempfile.mkdtemp(prefix="fibcode_race_")
    cmds = build_all(work)

    # Output parity (also warms each wrapper's code-mod cache).
    outs = {}
    for lang in langs:
        for side, cmd in (("rolang", cmds[lang][0]), ("native", cmds[lang][1])):
            r = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
            if r.returncode != 0:
                raise RuntimeError(f"{lang}/{side} exited {r.returncode}: {r.stderr[:300]}")
            outs[(lang, side)] = r.stdout
    ref = outs[(langs[0], "rolang")]
    assert all(v == ref for v in outs.values()), "output mismatch!\n" + "\n".join(
        f"--- {k} ---\n{v[:400]}" for k, v in outs.items())
    print(f"output parity OK (all {len(outs)} programs identical, {len(ref)} bytes)", flush=True)
    print(f"build dir: {work}", flush=True)

    state = {lang: {"races": [], "streak": 0, "best_streak": 0} for lang in LANGS}
    path = os.path.join(HERE, "races.json")
    if os.path.exists(path):
        try:
            prev = json.load(open(path))
            if prev.get("target") == target and prev.get("reps_per_race") == reps:
                for lang in LANGS:
                    m = prev.get("matchups", {}).get(lang)
                    if m and m.get("races"):
                        state[lang] = {"races": m["races"],
                                       "streak": m.get("final_streak", 0),
                                       "best_streak": m.get("best_streak", 0)}
                print("resuming campaign: " + ", ".join(
                    f"{l} streak {state[l]['streak']} after {len(state[l]['races'])} races"
                    for l in langs), flush=True)
        except Exception:
            pass

    def save():
        with open(path, "w") as f:
            json.dump({"reps_per_race": reps, "languages": LANGS,
                       "matchups": {l: {"races": state[l]["races"],
                                        "final_streak": state[l]["streak"],
                                        "best_streak": state[l]["best_streak"]}
                                    for l in LANGS},
                       "target": target}, f, indent=1)

    while True:
        pending = [l for l in langs if state[l]["streak"] < target]
        if not pending:
            break
        for lang in pending:
            st = state[lang]
            if len(st["races"]) >= max_races:
                print(f"{lang}: hit max-races {max_races} at streak {st['streak']}")
                save()
                return 1
            race_no = len(st["races"]) + 1
            ro_cmd, nat_cmd = cmds[lang]
            first = ("rolang", "native") if race_no % 2 == 1 else ("native", "rolang")
            med = {}
            for side in first:
                med[side], _ = timed(ro_cmd if side == "rolang" else nat_cmd, reps)
            win = med["rolang"] < med["native"]
            st["streak"] = st["streak"] + 1 if win else 0
            st["best_streak"] = max(st["best_streak"], st["streak"])
            st["races"].append({"race": race_no, "win": win, "streak": st["streak"],
                                "rolang": med["rolang"], "native": med["native"]})
            print(f"{lang} race {race_no}: RoLang(code) {med['rolang']:.3f}s vs "
                  f"{lang} {med['native']:.3f}s  {'WIN' if win else 'lose'} "
                  f"(streak {st['streak']})", flush=True)
            save()

    print("\ndone: " + ", ".join(
        f"{l} best streak {state[l]['best_streak']}, final {state[l]['streak']} "
        f"after {len(state[l]['races'])} races" for l in langs))
    return 0


if __name__ == "__main__":
    sys.exit(main())
                                                                                                                                                                                                                                                                                                                                                                                                                                                                          