#!/usr/bin/env python3
"""IDE sweep: 100 generated programs per import/mod, all through RoStudio.

For every RoLang import (24) and mod (7), the generators in
tests/import_sweep.py produce their 100 deterministic programs (the
same sources the interp/native sweep runs). This harness captures
those programs and executes each one through the RoStudio IDE CLI:

  * `rostudio format <file>` (in place, as the IDE would)
  * `rostudio check <file> --json`  -> ok flag + diagnostics
  * `rostudio run <file> --json [-- args]` -> stdout/exitCode/stderr

and diffs the IDE results against a direct `rolang` run of the same
(formatted) file, including a direct `rolang check` for the
compile-ok boolean. A case passes only if the IDE and the direct run
agree exactly (or, for pattern cases like clocks/uuids, both match
the sweep's expected pattern).

Usage:
  python3 tests/ide_sweep_100.py [--rolang PATH] [--rostudio PATH]
                                 [--workers N] [--unit NAME ...]
Env: SWEEP_PATH overrides the import_sweep.py to load generators from
(the IDE run always uses --rolang for direct runs and ROSTUDIO_ROLANG).
"""
import argparse
import http.server
import importlib.util
import json
import os
import re
import shutil
import subprocess
import sys
import tempfile
import threading
from concurrent.futures import ThreadPoolExecutor

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(HERE)

ROLANG = None
ROSTUDIO = None
CASES = []


def load_sweep(path):
    spec = importlib.util.spec_from_file_location("sweep_gen", path)
    mod = importlib.util.module_from_spec(spec)
    spec.loader.exec_module(mod)
    return mod


def recorder(unit, name, src, expect_out=None, expect_err=None,
             expect_exit=0, env=None, stdin=None, cwd=None, parity=False,
             expect_re=None, args=None):
    CASES.append({
        "unit": unit, "name": name, "src": src,
        "expect_re": expect_re, "env": env or {}, "stdin": stdin,
        "cwd": cwd, "args": args or [],
    })


def norm_err(s):
    # curl timeout messages embed elapsed milliseconds (and two
    # phrasings: "Operation timed out ... with 0 bytes received" vs
    # "Connection timed out after ..."); normalize so run-to-run
    # timing jitter is not a diff.
    s = re.sub(r"timed out after \d+ milliseconds(?: with 0 bytes received)?",
               "timed out", s)
    return re.sub(r"(Operation|Connection) timed out", "timed out", s)


def run_cmd(cmd, env, cwd, timeout, inp=None):
    p = subprocess.run(cmd, capture_output=True, text=True, env=env,
                       cwd=cwd, timeout=timeout, input=inp)
    return p.returncode, p.stdout, p.stderr


def ide_case(case):
    unit, name = case["unit"], case["name"]
    try:
        return _ide_case(case)
    except subprocess.TimeoutExpired:
        return (unit, name, False, "timeout")
    except Exception as ex:  # noqa: BLE001
        return (unit, name, False, f"exception {ex!r}")


def _ide_case(case):
    unit, name = case["unit"], case["name"]
    workdir = case["cwd"] or tempfile.mkdtemp(prefix="ide_sweep_")
    os.makedirs(workdir, exist_ok=True)
    path = os.path.join(workdir, name + ".ro")
    with open(path, "w") as f:
        f.write(case["src"])

    env = dict(os.environ)
    env["ROLANG_GUI_HEADLESS"] = "1"
    env["ROLANG_AI_SIM"] = "1"
    env["ROSTUDIO_ROLANG"] = ROLANG
    extra = os.pathsep.join([os.path.expanduser("~/.cargo/bin"),
                             os.path.expanduser("~/.local/bin")])
    env["PATH"] = extra + os.pathsep + env.get("PATH", "")
    env.update(case["env"])

    # IDE format in place (may fail on syntax-error cases; the file is
    # then unchanged, which is fine — both runs see the same bytes).
    try:
        run_cmd([ROSTUDIO, "format", path], env, workdir, 60)
    except Exception:
        pass

    # IDE check.
    _, chk_out, _ = run_cmd([ROSTUDIO, "check", path, "--json"], env,
                            workdir, 120)
    try:
        ide_ok = bool(json.loads(chk_out).get("ok"))
    except Exception:
        ide_ok = False

    # Direct check (compile-ok boolean).
    drc, _, _ = run_cmd([ROLANG, "check", path], env, workdir, 120)
    direct_ok = drc == 0
    if ide_ok != direct_ok:
        return (unit, name, False,
                f"check ok mismatch ide={ide_ok} direct_rc={drc}")

    # IDE run.
    run_cmdline = [ROSTUDIO, "run", path, "--json"]
    if case["args"]:
        run_cmdline += ["--"] + case["args"]
    _, r_out, _ = run_cmd(run_cmdline, env, workdir, 180, inp=case["stdin"])
    try:
        ran = json.loads(r_out)
    except Exception:
        return (unit, name, False, f"ide run unparsable: {r_out[:160]!r}")

    # Direct run.
    drc, d_out, d_err = run_cmd([ROLANG, "run", path] + case["args"], env,
                                workdir, 180, inp=case["stdin"])

    if ran.get("exitCode") != drc:
        return (unit, name, False,
                f"exit mismatch ide={ran.get('exitCode')} direct={drc} "
                f"stderr={d_err[:160]!r}")
    if norm_err(ran.get("stderr") or "") != norm_err(d_err):
        return (unit, name, False,
                f"stderr mismatch ide={(ran.get('stderr') or '')[:200]!r} "
                f"direct={d_err[:200]!r}")
    if case["expect_re"] is not None:
        if not re.fullmatch(case["expect_re"], ran.get("stdout") or ""):
            return (unit, name, False,
                    f"ide stdout does not match pattern: {(ran.get('stdout') or '')[:160]!r}")
        if not re.fullmatch(case["expect_re"], d_out):
            return (unit, name, False,
                    f"direct stdout does not match pattern: {d_out[:160]!r}")
    elif ran.get("stdout") != d_out:
        return (unit, name, False,
                f"stdout mismatch ide={(ran.get('stdout') or '')[:200]!r} "
                f"direct={d_out[:200]!r}")
    return (unit, name, True, "")


def main():
    global ROLANG, ROSTUDIO
    ap = argparse.ArgumentParser()
    ap.add_argument("--rolang", default=None)
    ap.add_argument("--rostudio", default=None)
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--unit", action="append", default=[])
    ap.add_argument("--sweep", default=None,
                    help="import_sweep.py to load generators from")
    a = ap.parse_args()

    ROLANG = a.rolang or shutil.which("rolang") or os.path.join(ROOT, "rolang")
    ROLANG = os.path.abspath(ROLANG)
    ROSTUDIO = a.rostudio or shutil.which("rostudio") or \
        os.path.expanduser("~/.local/bin/rostudio")
    ROSTUDIO = os.path.abspath(ROSTUDIO)
    sweep_path = a.sweep or os.environ.get("SWEEP_PATH") or \
        os.path.join(HERE, "import_sweep.py")
    sweep = load_sweep(sweep_path)
    sweep.check = recorder

    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), sweep._Handler)
    sweep.HTTP_PORT = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()

    wanted = set()
    for w in a.unit:
        wanted.update(w.split(","))
    for name, fn in sweep.UNITS:
        if wanted and name not in wanted and name.lower() not in wanted:
            continue
        fn(name)

    print(f"ide sweep: {len(CASES)} cases, rolang={ROLANG}, "
          f"rostudio={ROSTUDIO}, workers={a.workers}", flush=True)

    results = []
    with ThreadPoolExecutor(max_workers=a.workers) as ex:
        for res in ex.map(ide_case, CASES):
            results.append(res)
    # The HTTP server must stay up until every case has run: units
    # like nmap/netty scan the recorded HTTP_PORT for real.
    srv.shutdown()

    from collections import Counter
    per_unit = {}
    failures = []
    for unit, name, ok, detail in results:
        tot, good = per_unit.get(unit, (0, 0))
        per_unit[unit] = (tot + 1, good + (1 if ok else 0))
        if not ok:
            failures.append((unit, name, detail))
    for unit in sorted(per_unit):
        tot, good = per_unit[unit]
        print(f"{unit:28s} {good}/{tot}")
    total = sum(t for t, _ in per_unit.values())
    passed = sum(g for _, g in per_unit.values())
    print(f"\nTOTAL {passed}/{total} IDE cases passed")
    for unit, name, detail in failures[:40]:
        print(f"FAIL [{unit}] {name}: {detail}")
    if len(failures) > 40:
        print(f"... and {len(failures) - 40} more failures")
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
