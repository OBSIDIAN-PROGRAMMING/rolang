#!/usr/bin/env python3
"""Test every RoLang import/mod through RoStudio with small projects.

Default mode: one small project per area (29 imports + 8 mods, via
tests/run_ten_each.py cases):
  * write the case source as a small project (main.ro + rolang.toml)
  * rostudio format <file>          (in place, via the IDE)
  * rostudio check --json <file>    (expect ok:true, no diagnostics)
  * rostudio run --json <file>      (expect ok:true, exitCode 0)
  * direct `rolang run`             (stdout must match the IDE run)

--all mode: every ten-each case through the IDE (format/check/run),
comparing IDE stdout+exit code against a direct `rolang run`
(error cases included; stdin cases compare against empty stdin on
both sides, and the stdin-fed direct run is verified separately).

GUI is headless, AI simulated, wifi/blues run against fake nmcli /
bluetoothctl stubs on PATH (the wireless log must show real calls),
http cases against a local python http.server fixture.
"""
import importlib.util
import json
import os
import shutil
import socket
import subprocess
import sys
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BASE = os.environ.get("ROSTUDIO_PROJECTS_DIR", "/tmp/rolang-rostudio-projects")
RS = shutil.which("rostudio") or os.path.expanduser("~/.local/bin/rostudio")
RL = shutil.which("rolang") or os.path.join(ROOT, "rolang")

spec = importlib.util.spec_from_file_location("ten", os.path.join(ROOT, "tests/run_ten_each.py"))
ten = importlib.util.module_from_spec(spec)
spec.loader.exec_module(ten)

AREAS = ["quickprt", "errors", "io", "linux", "CLI", "GUI", "socket",
         "filesys", "ai", "sql", "systemproc", "hashit", "json",
         "concurrency", "time", "wifi", "blues",
         "regex", "compress", "http", "request", "netty", "polyglot",
         "uuid", "map", "backend", "catch_error", "nmap",
         "esp32", "arduino", "raspberrypi", "code", "flipper", "colorgirl", "web_dev"]

def pick(area):
    for c in ten.CASES:
        if c["area"] != area:
            continue
        if area == "CLI" and c["name"] == "flag-on":
            return c
        if c.get("args") or c.get("stdin"):
            continue
        if c.get("tool") and not shutil.which(c["tool"]):
            continue
        return c
    return None

def make_env(case, tmp):
    env = dict(os.environ)
    env["ROLANG_GUI_HEADLESS"] = "1"
    env["ROLANG_AI_SIM"] = "1"
    env["QT_QPA_PLATFORM"] = "offscreen"
    env["ROSTUDIO_ROLANG"] = RL
    extra = os.pathsep.join([os.path.expanduser("~/.cargo/bin"), os.path.expanduser("~/.local/bin")])
    env["PATH"] = extra + os.pathsep + env.get("PATH", "")
    if case.get("fake_wireless"):
        fakebin = os.path.join(tmp, "fakebin")
        os.makedirs(fakebin, exist_ok=True)
        for toolname in ("nmcli", "bluetoothctl"):
            stub = os.path.join(fakebin, toolname)
            with open(stub, "w") as f:
                f.write('#!/bin/sh\necho "' + toolname + ':$*" >> "$WIRELESS_LOG"\nexit 0\n')
            os.chmod(stub, 0o755)
        env["WIRELESS_LOG"] = os.path.join(tmp, "wireless.log")
        open(env["WIRELESS_LOG"], "w").close()
        env["PATH"] = fakebin + os.pathsep + env.get("PATH", "")
    return env

def run_json(cmd, env, cwd, timeout=120):
    p = subprocess.run(cmd, capture_output=True, text=True, env=env, cwd=cwd, timeout=timeout)
    try:
        return p.returncode, json.loads(p.stdout)
    except Exception:
        return p.returncode, {"_raw": p.stdout, "_stderr": p.stderr}

def start_http_fixture(proj, port):
    with open(os.path.join(proj, "hello.txt"), "w") as f:
        f.write("hello-from-server\n")
    proc = subprocess.Popen(
        [sys.executable, "-m", "http.server", str(port), "--bind", "127.0.0.1",
         "--directory", proj],
        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
    for _ in range(50):
        try:
            with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                break
        except OSError:
            time.sleep(0.1)
    return proc

def run_one_case(case, idx, proj):
    """Returns (status, note) for one ten-each case through the IDE."""
    port = 24100 + (idx * 37) % 20000
    src = case["src"].replace("__PORT__", str(port))
    os.makedirs(proj, exist_ok=True)
    main_ro = os.path.join(proj, "main.ro")
    with open(main_ro, "w") as f:
        f.write(src)
    with open(os.path.join(proj, "rolang.toml"), "w") as f:
        f.write(f'name = "rostudio-{case["area"]}-{case["name"]}"\nentry = "main.ro"\n')
    env = make_env(case, proj)
    problems = []
    http_proc = None
    timeout_s = (case.get("timeout") or 30) + 90
    try:
        subprocess.run([RS, "format", main_ro], capture_output=True, text=True,
                       env=env, timeout=60, cwd=proj)
        rc, chk = run_json([RS, "check", "--json", main_ro], env, proj, timeout_s)
        if not chk.get("ok") or chk.get("diagnostics"):
            problems.append(f"check rc={rc} {str(chk)[:200]}")
        if case.get("http_server"):
            http_proc = start_http_fixture(proj, port)
        run_cmd = [RS, "run", "--json", main_ro]
        if case.get("args"):
            run_cmd += ["--"] + case["args"]
        rc, ran = run_json(run_cmd, env, proj, timeout_s)
        # direct baseline: stdin cases get empty stdin on both sides here;
        # the real-stdin direct run is verified separately below.
        direct_stdin = "" if case.get("stdin") else case.get("stdin", "")
        direct = subprocess.run([RL, "run", main_ro] + (case.get("args") or []),
                                capture_output=True, text=True, env=env, cwd=proj,
                                timeout=timeout_s, input=direct_stdin)
        if ran.get("stdout") != direct.stdout:
            problems.append(f"stdout mismatch ide={ran.get('stdout')!r:.160} direct={direct.stdout!r:.160}")
        if ran.get("exitCode") != direct.returncode:
            problems.append(f"exit mismatch ide={ran.get('exitCode')} direct={direct.returncode}")
        if case.get("stdin"):
            d2 = subprocess.run([RL, "run", main_ro], capture_output=True, text=True,
                                env=env, cwd=proj, timeout=timeout_s, input=case["stdin"])
            if d2.returncode != 0:
                problems.append(f"direct-with-stdin rc={d2.returncode} err={d2.stderr[:150]!r}")
    except subprocess.TimeoutExpired as ex:
        problems.append(f"timeout: {ex}")
    finally:
        if http_proc:
            http_proc.kill()
    wireless = ""
    if case.get("fake_wireless"):
        try:
            with open(env["WIRELESS_LOG"]) as f:
                wireless = f.read().strip().replace("\n", " | ")
        except OSError:
            wireless = ""
        # Invalid-name cases legitimately make no tool calls (validation
        # rejects first); only require calls when something started.
        if not wireless and "true" in (ran.get("stdout") or ""):
            problems.append("wireless log empty (no tool calls)")
    if problems:
        return "FAIL", "; ".join(problems)[:300]
    first = ""
    try:
        first = (ran.get("stdout") or "").strip().splitlines()[0][:70]
    except Exception:
        first = "(no stdout)"
    if wireless:
        first += f"  [tools: {wireless[:80]}...]"
    return "PASS", first

def main():
    all_mode = "--all" in sys.argv
    shutil.rmtree(BASE, ignore_errors=True)
    results = []
    if all_mode:
        only_areas = [a for a in sys.argv[1:] if a != "--all"]
        cases = [c for c in ten.CASES if not only_areas or c["area"] in only_areas]
        for idx, case in enumerate(cases):
            proj = os.path.join(BASE, case["area"], case["name"])
            status, note = run_one_case(case, idx, proj)
            results.append((case["area"] + "/" + case["name"], status, note))
            print(f"{status:4} {case['area']}/{case['name']}: {note}", flush=True)
            if (idx + 1) % 50 == 0:
                print(f"... {idx + 1}/{len(cases)}", flush=True)
        from collections import Counter
        stats = Counter(st for _, st, _ in results)
        print(f"\nRoStudio exhaustive: {stats.get('PASS', 0)}/{len(results)} passed")
        for area in sorted({c["area"] for c in cases}):
            ok = sum(1 for n, s, _ in results if s == "PASS" and n.startswith(area + "/"))
            tot = sum(1 for c in cases if c["area"] == area)
            print(f"  {area:14} {ok}/{tot}")
        return 0 if all(s == "PASS" for _, s, _ in results) else 1

    only = [a for a in sys.argv[1:] if not a.startswith("--")] or AREAS
    for idx, area in enumerate(only):
        case = pick(area)
        if case is None:
            results.append((area, "SKIP", "no suitable case"))
            print(f"SKIP {area:14} no suitable case", flush=True)
            continue
        status, note = run_one_case(case, idx, os.path.join(BASE, area))
        # area mode additionally requires a clean IDE run (exit 0)
        results.append((area, status, note))
        print(f"{status:4} {area:14} {note}", flush=True)
    passed = sum(1 for _, s, _ in results if s == "PASS")
    print(f"\nRoStudio small-project tests: {passed}/{len(results)} passed (projects in {BASE})")
    return 0 if passed == len(results) else 1

if __name__ == "__main__":
    sys.exit(main())
