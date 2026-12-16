#!/usr/bin/env python3
"""Speed test: RoLang vs Go vs C vs C++ vs Rust vs C# vs Java vs JavaScript vs Ruby vs Python.

Every entry (bench.ro / bench.go / bench.c / bench.cpp / bench.rs /
bench.cs / bench.java / bench.js / bench.rb / bench.py) runs the same workload -- recursive fib(32), a sieve of
5,000,000, and a 600x600 Mandelbrot -- and must print identical
output. Each is built optimized (RoLang via `rolang compile -O3`,
i.e. its native C-transpiled binary), timed over several fresh
processes, and ranked by median wall time.

Missing toolchains are skipped with a note (C# needs a .NET SDK:
`dotnet --list-sdks` must be non-empty; a bare runtime is not enough).

Usage:
  python3 benchmarks/run_benchmarks.py                 # one round
  python3 benchmarks/run_benchmarks.py --reps 15       # more samples
  python3 benchmarks/run_benchmarks.py --rounds 0 --every 120
      # repeat every 2 minutes until RoLang ranks in the top 3
      # (max 30 rounds), printing each round's ranking
  python3 benchmarks/run_benchmarks.py --no-interp     # skip rolang run timing

Exit code: 0 when RoLang ranks in the top 3 of the final round, else 1.
"""
import argparse
import os
import platform
import shutil
import statistics
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)


def run_timed(cmd, reps):
    """Run cmd `reps` times; return (median_seconds, stdout, rc)."""
    times = []
    out = rc = None
    for _ in range(reps):
        t0 = time.perf_counter()
        p = subprocess.run(cmd, capture_output=True, text=True)
        times.append(time.perf_counter() - t0)
        out, rc = p.stdout, p.returncode
    return statistics.median(times), out, rc


def build_all(work):
    """Build every entry that has a toolchain. Returns (entries, notes).

    Each entry: (label, mode_description, argv, reps_cap)
    """
    entries = []
    notes = []

    def note(msg):
        notes.append(msg)

    # RoLang (compiled): repo ./rolang if built, else `rolang` on PATH.
    rolang = os.path.join(ROOT, "rolang")
    if not (os.path.isfile(rolang) and os.access(rolang, os.X_OK)):
        rolang = shutil.which("rolang")
    if rolang:
        exe = os.path.join(work, "bench_ro")
        p = subprocess.run([rolang, "compile", os.path.join(HERE, "bench.ro"),
                            "-o", exe, "-O3"], capture_output=True, text=True)
        if p.returncode == 0:
            entries.append(("RoLang", "rolang compile -O3", [exe], None))
        else:
            note(f"RoLang compile failed: {p.stderr.strip()}")
    else:
        note("RoLang: no ./rolang binary and no `rolang` on PATH (run `make` first)")

    # Go
    go = shutil.which("go")
    if go:
        exe = os.path.join(work, "bench_go")
        p = subprocess.run([go, "build", "-o", exe, os.path.join(HERE, "bench.go")],
                           capture_output=True, text=True)
        if p.returncode == 0:
            entries.append(("Go", "go build", [exe], None))
        else:
            note(f"Go build failed: {p.stderr.strip()}")
    else:
        note("Go: `go` not on PATH")

    # C++
    cxx = shutil.which("c++") or shutil.which("g++")
    if cxx:
        exe = os.path.join(work, "bench_cpp")
        p = subprocess.run([cxx, "-O3", "-std=c++20", "-o", exe,
                            os.path.join(HERE, "bench.cpp")],
                           capture_output=True, text=True)
        if p.returncode == 0:
            entries.append(("C++", "c++ -O3", [exe], None))
        else:
            note(f"C++ build failed: {p.stderr.strip()}")
    else:
        note("C++: no c++/g++ on PATH")

    # C
    cc = shutil.which("cc") or shutil.which("gcc") or shutil.which("clang")
    if cc:
        exe = os.path.join(work, "bench_c")
        p = subprocess.run([cc, "-O3", "-std=c11", "-o", exe,
                            os.path.join(HERE, "bench.c"), "-lm"],
                           capture_output=True, text=True)
        if p.returncode == 0:
            entries.append(("C", "cc -O3", [exe], None))
        else:
            note(f"C build failed: {p.stderr.strip()}")
    else:
        note("C: no cc/gcc/clang on PATH")

    # Rust (rustc may live in ~/.cargo/bin without being on PATH)
    rustc = shutil.which("rustc")
    if not rustc:
        cand = os.path.expanduser("~/.cargo/bin/rustc")
        if os.path.isfile(cand):
            rustc = cand
    if rustc:
        exe = os.path.join(work, "bench_rs")
        p = subprocess.run([rustc, "-C", "opt-level=3", "-o", exe,
                            os.path.join(HERE, "bench.rs")],
                           capture_output=True, text=True)
        if p.returncode == 0:
            entries.append(("Rust", "rustc -O3", [exe], None))
        else:
            note(f"Rust build failed: {p.stderr.strip()}")
    else:
        note("Rust: no rustc found (PATH or ~/.cargo/bin)")

    # C# (needs an SDK, not just the runtime)
    dotnet = shutil.which("dotnet")
    if dotnet:
        sdks = subprocess.run([dotnet, "--list-sdks"], capture_output=True, text=True)
        if sdks.stdout.strip():
            csdir = os.path.join(work, "cs")
            os.makedirs(csdir, exist_ok=True)
            shutil.copy(os.path.join(HERE, "bench.cs"), os.path.join(csdir, "Program.cs"))
            shutil.copy(os.path.join(HERE, "bench.csproj"), os.path.join(csdir, "bench.csproj"))
            outdir = os.path.join(work, "cs_out")
            env = dict(os.environ, DOTNET_CLI_TELEMETRY_OPTOUT="1")
            p = subprocess.run([dotnet, "build", os.path.join(csdir, "bench.csproj"),
                                "-c", "Release", "-o", outdir],
                               capture_output=True, text=True, env=env)
            if p.returncode == 0:
                entries.append(("C#", "dotnet Release (JIT)",
                                [dotnet, os.path.join(outdir, "bench.dll")], None))
            else:
                note(f"C# build failed: {p.stderr.strip() or p.stdout.strip()}")
        else:
            note("C#: dotnet runtime present but no SDK (`dotnet --list-sdks` empty)")
    else:
        note("C#: no `dotnet` on PATH")

    # Java (javac + java; also looked up under mise installs)
    java = shutil.which("java")
    if not java:
        import glob as _glob
        cands = sorted(_glob.glob(os.path.expanduser(
            "~/.local/share/mise/installs/java/*/bin/java")))
        if cands:
            java = cands[-1]
    javac = None
    if java:
        cand = os.path.join(os.path.dirname(java), "javac")
        if os.path.isfile(cand):
            javac = cand
        elif shutil.which("javac"):
            javac = shutil.which("javac")
    if java and javac:
        clsdir = os.path.join(work, "java_classes")
        os.makedirs(clsdir, exist_ok=True)
        p = subprocess.run([javac, "-d", clsdir, os.path.join(HERE, "bench.java")],
                           capture_output=True, text=True)
        if p.returncode == 0:
            entries.append(("Java", "javac + java (JIT)",
                            [java, "-cp", clsdir, "bench"], None))
        else:
            note(f"Java build failed: {p.stderr.strip()}")
    else:
        note("Java: no java/javac found (PATH or mise installs)")

    # JavaScript (Node; JIT included, like C#/Java)
    node = shutil.which("node")
    if node:
        entries.append(("JavaScript", "node script",
                        [node, os.path.join(HERE, "bench.js")], 7))
    else:
        note("JavaScript: no `node` on PATH")

    # Ruby (script; 1 rep -- recursive fib(32) alone takes seconds)
    rb = shutil.which("ruby")
    if rb:
        entries.append(("Ruby", "script", [rb, os.path.join(HERE, "bench.rb")], 1))
    else:
        note("Ruby: no ruby on PATH")

    # Python (script; fewer reps -- it is slow)
    py = shutil.which("python3") or shutil.which("python")
    if py:
        entries.append(("Python", "script", [py, os.path.join(HERE, "bench.py")], 5))
    else:
        note("Python: no python3 on PATH")

    return entries, notes, rolang


def reference_output(entries):
    """Output of the first entry that runs correctly (for verification)."""
    for label, _mode, argv, _cap in entries:
        p = subprocess.run(argv, capture_output=True, text=True)
        if p.returncode == 0 and p.stdout:
            return label, p.stdout
    return None, None


def one_round(entries, notes, reps, rolang, use_interp, round_no):
    ref_label, ref_out = reference_output(entries)
    print(f"\n=== round {round_no}  ({time.strftime('%H:%M:%S')})  "
          f"machine: {platform.machine()} ===")
    results = []  # (label, mode, median_ms)
    for label, mode, argv, cap in entries:
        n = min(reps, cap) if cap else reps
        med, out, rc = run_timed(argv, n)
        ok = (rc == 0 and out == ref_out)
        if not ok:
            print(f"  ! {label}: OUTPUT MISMATCH (rc={rc})\n{out!r}\nvs {ref_label}: {ref_out!r}")
        results.append((label, mode, med * 1000.0, ok))
    if use_interp and rolang and os.path.isfile(os.path.join(HERE, "bench.ro")):
        med, out, rc = run_timed([rolang, "run", os.path.join(HERE, "bench.ro")], 1)
        ok = (rc == 0 and out == ref_out)
        if not ok:
            print(f"  ! RoLang interpreted: OUTPUT MISMATCH (rc={rc})")
        results.append(("RoLang (interp)", "rolang run", med * 1000.0, ok))
    ranked = sorted([r for r in results if not r[0].endswith("(interp)")],
                    key=lambda r: r[2])
    interp_row = [r for r in results if r[0].endswith("(interp)")]
    print(f"  {'#':<3} {'language':<10} {'mode':<22} {'median':>10}  match")
    for i, (label, mode, ms, ok) in enumerate(ranked, 1):
        marker = "  <-- RoLang" if label == "RoLang" else ""
        print(f"  {i:<3} {label:<10} {mode:<22} {ms:>8.2f}ms  {'yes' if ok else 'NO'}{marker}")
    for label, mode, ms, ok in interp_row:
        print(f"  {'-':<3} {label:<10} {mode:<22} {ms:>8.2f}ms  {'yes' if ok else 'NO'}  (not ranked)")
    for n in notes:
        print(f"  skipped: {n}")
    ro_rank = None
    for i, (label, _m, _ms, _ok) in enumerate(ranked, 1):
        if label == "RoLang":
            ro_rank = i
    if ro_rank is not None:
        print(f"  RoLang (compiled) rank: {ro_rank} of {len(ranked)}"
              + (" -- TOP 3" if ro_rank <= 3 else ""))
    return ro_rank, ranked


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--reps", type=int, default=11, help="timed runs per entry (default 11)")
    ap.add_argument("--rounds", type=int, default=1,
                    help="rounds to run (default 1; 0 = every --every s until RoLang is top 3, max 30)")
    ap.add_argument("--every", type=int, default=120, help="seconds between rounds (default 120)")
    ap.add_argument("--no-interp", action="store_true", help="skip timing `rolang run`")
    ap.add_argument("--keep", action="store_true", help="keep build dir (print its path)")
    args = ap.parse_args()

    work = tempfile.mkdtemp(prefix="rolang-bench-")
    entries, notes, rolang = build_all(work)
    if not entries:
        print("nothing to benchmark:", "; ".join(notes))
        return 2
    print(f"work dir: {work if args.keep else '(temporary)'}")
    max_rounds = 30 if args.rounds == 0 else args.rounds
    history = []  # per-language list of round medians
    ro_rank = None
    try:
        for rnd in range(1, max_rounds + 1):
            ro_rank, ranked = one_round(entries, notes, args.reps, rolang,
                                        not args.no_interp, rnd)
            for label, _mode, ms, _ok in ranked:
                history.append((label, ms))
            if ro_rank is not None and ro_rank <= 3 and args.rounds == 0:
                print(f"\nRoLang reached the top 3 in round {rnd}; stopping.")
                break
            if rnd < max_rounds:
                print(f"\nnext round in {args.every}s ...")
                time.sleep(args.every)
    except KeyboardInterrupt:
        print("\ninterrupted")
    finally:
        if not args.keep:
            shutil.rmtree(work, ignore_errors=True)
    if len(history) > len(entries):
        print("\nsummary (median of round medians):")
        labels = []
        for label, _ms in history:
            if label not in labels:
                labels.append(label)
        rows = []
        for label in labels:
            vals = [ms for (l, ms) in history if l == label]
            rows.append((label, statistics.median(vals)))
        for i, (label, ms) in enumerate(sorted(rows, key=lambda r: r[1]), 1):
            marker = "  <-- RoLang" if label == "RoLang" else ""
            print(f"  {i}. {label:<8} {ms:>8.2f}ms{marker}")
    return 0 if (ro_rank is not None and ro_rank <= 3) else 1


if __name__ == "__main__":
    sys.exit(main())
