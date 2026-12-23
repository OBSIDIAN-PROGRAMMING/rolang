#!/usr/bin/env python3
"""Neovim sweep: 100 generated programs per import/mod, all inside Neovim.

The twin of tests/ide_sweep_100.py for Neovim: the same generators
from tests/import_sweep.py produce their 100 deterministic programs
per import/mod, and each program is opened in a headless Neovim with
this repo's editor/neovim runtime (ftdetect, syntax, ftplugin,
plugin). A case passes only if:

  * Neovim detects it as filetype=rolang (with :RoRun/:RoCheck
    commands from the bundled plugin available), and
  * running it under Neovim job control produces byte-identical
    stdout/stderr/exit to a direct `rolang run` of the same file
    (pattern cases like clocks/uuids must match the sweep's
    expected pattern instead).

Usage:
  python3 tests/nvim_sweep_100.py [--rolang PATH] [--workers N]
                                  [--unit NAME ...]
Env: SWEEP_PATH overrides the import_sweep.py to load generators from.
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
NVIM_RUNTIME = os.path.join(ROOT, "editor", "neovim")

ROLANG = None
CASES = []

DRIVER = r"""
local result_path = vim.env.NVIM_CASE_RESULT
local stdin_file = vim.env.NVIM_CASE_STDIN_FILE
local out = {
  ft = vim.bo.filetype,
  syntax = vim.bo.syntax,
  rocmd = vim.fn.exists(":RoRun") == 2 and vim.fn.exists(":RoCheck") == 2,
}
local f = vim.fn.expand("%:p")
local argv = { "rolang", "run", f }
local argstr = vim.env.NVIM_CASE_ARGS
if argstr ~= nil and argstr ~= "" then
  for a in argstr:gmatch("%S+") do
    argv[#argv + 1] = a
  end
end
local buf_out, buf_err = "", ""
local function feed(is_out, data)
  local joined = table.concat(data, "\n")
  if is_out then buf_out = buf_out .. joined else buf_err = buf_err .. joined end
end
local chan = vim.fn.jobstart(argv, {
  on_stdout = function(_, data) feed(true, data) end,
  on_stderr = function(_, data) feed(false, data) end,
})
if chan <= 0 then
  out.exit = -9
  out.stdout = ""
  out.stderr = "jobstart failed"
else
  if stdin_file ~= nil and stdin_file ~= "" then
    local fh = io.open(stdin_file, "r")
    if fh then
      local data = fh:read("*a")
      fh:close()
      if data and data ~= "" then
        vim.fn.chansend(chan, data)
      end
    end
  end
  out.exit = vim.fn.jobwait({ chan }, 170000)[1]
  out.stdout = buf_out
  out.stderr = buf_err
end
local fh = io.open(result_path, "w")
fh:write(vim.json.encode(out))
fh:close()
vim.cmd("qa!")
"""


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


def nvim_case(case):
    unit, name = case["unit"], case["name"]
    try:
        return _nvim_case(case)
    except subprocess.TimeoutExpired:
        return (unit, name, False, "timeout")
    except Exception as ex:  # noqa: BLE001
        return (unit, name, False, f"exception {ex!r}")


def _nvim_case(case):
    unit, name = case["unit"], case["name"]
    workdir = case["cwd"] or tempfile.mkdtemp(prefix="nvim_sweep_")
    os.makedirs(workdir, exist_ok=True)
    path = os.path.join(workdir, name + ".ro")
    with open(path, "w") as f:
        f.write(case["src"])

    env = dict(os.environ)
    env["ROLANG_GUI_HEADLESS"] = "1"
    env["ROLANG_AI_SIM"] = "1"
    # The Neovim plugin invokes plain `rolang`; point PATH at our binary.
    bindir = os.path.join(workdir, ".bin")
    os.makedirs(bindir, exist_ok=True)
    link = os.path.join(bindir, "rolang")
    try:
        os.symlink(ROLANG, link)
    except FileExistsError:
        pass
    env["PATH"] = bindir + os.pathsep + env.get("PATH", "")
    env.update(case["env"])
    # Re-point PATH after case env (case env may carry its own fakebin
    # PATH for wifi; keep our rolang first, theirs appended by update
    # above would replace — restore ours in front).
    if not env["PATH"].startswith(bindir):
        env["PATH"] = bindir + os.pathsep + env["PATH"]

    result_path = os.path.join(workdir, name + ".nvim_result.json")
    stdin_file = ""
    if case["stdin"]:
        stdin_file = os.path.join(workdir, name + ".stdin")
        with open(stdin_file, "w") as f:
            f.write(case["stdin"])
    driver = os.path.join(workdir, name + ".driver.lua")
    with open(driver, "w") as f:
        f.write(DRIVER)
    nvim_env = dict(env)
    nvim_env["NVIM_CASE_RESULT"] = result_path
    # Sweep program args are simple tokens (no spaces/quotes).
    nvim_env["NVIM_CASE_ARGS"] = " ".join(case["args"])
    nvim_env["NVIM_CASE_STDIN_FILE"] = stdin_file

    subprocess.run(
        ["nvim", "--headless", "-n", "-i", "NONE",
         "--cmd", f"set runtimepath+={NVIM_RUNTIME}",
         path, "-S", driver],
        capture_output=True, text=True, env=nvim_env, cwd=workdir,
        timeout=240)

    if not os.path.exists(result_path):
        return (unit, name, False, "nvim produced no result file")
    with open(result_path) as f:
        res = json.load(f)
    if res.get("ft") != "rolang":
        return (unit, name, False,
                f"filetype={res.get('ft')!r} syntax={res.get('syntax')!r}")
    if res.get("rocmd") is not True:
        return (unit, name, False, ":RoRun/:RoCheck commands missing")
    nvim_out = res.get("stdout") or ""
    nvim_err = res.get("stderr") or ""
    nvim_exit = res.get("exit")

    d = subprocess.run([ROLANG, "run", path] + case["args"],
                       capture_output=True, text=True, env=env,
                       cwd=workdir, timeout=240, input=case["stdin"])
    if nvim_exit != d.returncode:
        return (unit, name, False,
                f"exit mismatch nvim={nvim_exit} direct={d.returncode} "
                f"direct_err={d.stderr[:160]!r}")
    if norm_err(nvim_err) != norm_err(d.stderr):
        return (unit, name, False,
                f"stderr mismatch nvim={nvim_err[:200]!r} "
                f"direct={d.stderr[:200]!r}")
    if case["expect_re"] is not None:
        if not re.fullmatch(case["expect_re"], nvim_out):
            return (unit, name, False,
                    f"nvim stdout does not match pattern: {nvim_out[:160]!r}")
        if not re.fullmatch(case["expect_re"], d.stdout):
            return (unit, name, False,
                    f"direct stdout does not match pattern: {d.stdout[:160]!r}")
    elif nvim_out != d.stdout:
        return (unit, name, False,
                f"stdout mismatch nvim={nvim_out[:200]!r} "
                f"direct={d.stdout[:200]!r}")
    return (unit, name, True, "")


def main():
    global ROLANG
    ap = argparse.ArgumentParser()
    ap.add_argument("--rolang", default=None)
    ap.add_argument("--workers", type=int, default=4)
    ap.add_argument("--unit", action="append", default=[])
    ap.add_argument("--sweep", default=None)
    a = ap.parse_args()

    ROLANG = a.rolang or shutil.which("rolang") or os.path.join(ROOT, "rolang")
    ROLANG = os.path.abspath(ROLANG)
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

    print(f"nvim sweep: {len(CASES)} cases, rolang={ROLANG}, "
          f"runtime={NVIM_RUNTIME}, workers={a.workers}", flush=True)

    results = []
    with ThreadPoolExecutor(max_workers=a.workers) as ex:
        for res in ex.map(nvim_case, CASES):
            results.append(res)
    # The HTTP server must stay up until every case has run: units
    # like nmap/netty scan the recorded HTTP_PORT for real.
    srv.shutdown()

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
    print(f"\nTOTAL {passed}/{total} Neovim cases passed")
    for unit, name, detail in failures[:40]:
        print(f"FAIL [{unit}] {name}: {detail}")
    if len(failures) > 40:
        print(f"... and {len(failures) - 40} more failures")
    return 0 if passed == total else 1


if __name__ == "__main__":
    sys.exit(main())
