#!/usr/bin/env python3
"""RoLang torture suite: the 100 programs a hostile reviewer would run.

For every case in cases/ this times BOTH engines on the same program
(interpreter via `rolang run`, native code via `rolang compile -O2`),
requires byte-identical stdout and the same exit code, and flags any
case that crosses its time budget. The cases are sized so a naive
implementation (rescanning strings, copying on every append, linear
name lookup per call) is obviously, embarrassingly slow; the fixed
engines should finish the whole suite in well under two minutes.

Usage:
  python3 benchmarks/torture100/run_torture.py [--only 054,011] [--strict]
  python3 benchmarks/torture100/run_torture.py --timeout 60 --json out.json
"""
import argparse
import glob
import json
import os
import subprocess
import sys
import tempfile
import time

HERE = os.path.dirname(os.path.abspath(__file__))
CASES = os.path.join(HERE, "cases")
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))


def timed(cmd, timeout, cwd=None):
    t0 = time.time()
    try:
        r = subprocess.run(cmd, capture_output=True, timeout=timeout, cwd=cwd)
        return time.time() - t0, r.returncode, r.stdout, r.stderr, False
    except subprocess.TimeoutExpired as e:
        return time.time() - t0, -1, e.stdout or b"", e.stderr or b"", True


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--rolang", default=os.path.join(ROOT, "rolang"))
    ap.add_argument("--only", default="", help="comma-separated case-number substrings")
    ap.add_argument("--timeout", type=float, default=30.0, help="per-run seconds")
    ap.add_argument("--skip-compile", action="store_true",
                    help="interpreted only (no parity check)")
    ap.add_argument("--strict", action="store_true",
                    help="also fail when a case exceeds 5s in either engine")
    ap.add_argument("--json", default="", help="write results JSON here")
    args = ap.parse_args()

    files = sorted(glob.glob(os.path.join(CASES, "*.ro")))
    if args.only:
        wanted = [w.strip() for w in args.only.split(",") if w.strip()]
        files = [f for f in files if any(w in os.path.basename(f) for w in wanted)]
    if not files:
        print("no cases selected")
        return 1

    results = []
    failures = []
    with tempfile.TemporaryDirectory(prefix="rolang-torture-") as td:
        for path in files:
            name = os.path.basename(path)
            it_s, irc, iout, ierr, ito = timed(
                [args.rolang, "run", path], args.timeout)
            row = {"case": name, "interp_s": round(it_s, 3), "interp_rc": irc}
            status = "OK"
            if ito:
                status = "INTERP-TIMEOUT"
            if args.skip_compile:
                if status == "OK" and irc != 0:
                    status = f"INTERP-RC{irc}"
                row["status"] = status
                print(f"{name:38s} interp {it_s:7.3f}s  {status}")
                results.append(row)
                if status != "OK":
                    failures.append(name)
                    print("  stderr:", ierr.decode(errors="replace")[:400])
                continue

            binpath = os.path.join(td, name[:-3])
            cres = subprocess.run(
                [args.rolang, "compile", path, "-o", binpath, "-O2"],
                capture_output=True, timeout=300)
            if cres.returncode != 0:
                status = "COMPILE-FAIL"
                row.update(status=status, comp_s=None)
                print(f"{name:38s} interp {it_s:7.3f}s  {status}")
                print("  ", cres.stdout.decode(errors="replace")[-400:],
                      cres.stderr.decode(errors="replace")[-400:])
                results.append(row)
                failures.append(name)
                continue
            ct_s, crc, cout, cerr, cto = timed([binpath], args.timeout)
            row.update(comp_s=round(ct_s, 3), comp_rc=crc)
            if cto:
                status = "COMP-TIMEOUT"
            elif cout != iout or crc != irc:
                status = "OUTPUT-DIFF"
            elif args.strict and (it_s > 5.0 or ct_s > 5.0):
                status = "BUDGET"
            row["status"] = status
            ratio = (it_s / ct_s) if ct_s > 0.0005 else float("inf")
            print(f"{name:38s} interp {it_s:7.3f}s  comp {ct_s:7.3f}s  "
                  f"x{ratio:6.0f}  {status}")
            if status != "OK":
                failures.append(name)
                if status == "OUTPUT-DIFF":
                    print("  interp out:", iout[:300])
                    print("  comp   out:", cout[:300])
                    print("  interp err:", ierr.decode(errors="replace")[:300])
                    print("  comp   err:", cerr.decode(errors="replace")[:300])
            results.append(row)

    total_i = sum(r["interp_s"] for r in results)
    ranked = sorted(results, key=lambda r: -r["interp_s"])[:10]
    print("\n--- summary ---")
    print(f"cases: {len(results)}  failures: {len(failures)}  "
          f"total interpreted: {total_i:.1f}s")
    if any(r.get("comp_s") is not None for r in results):
        print(f"total compiled:    {sum(r['comp_s'] or 0 for r in results):.1f}s")
    print("slowest interpreted:")
    for r in ranked:
        print(f"  {r['case']:38s} {r['interp_s']:7.3f}s ({r['status']})")
    if failures:
        print("FAILED:", ", ".join(failures))
    if args.json:
        with open(args.json, "w") as fh:
            json.dump(results, fh, indent=2)
    return 1 if failures else 0


if __name__ == "__main__":
    sys.exit(main())
