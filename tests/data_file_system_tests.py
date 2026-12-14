#!/usr/bin/env python3
"""data_file_system import tests (SPEC 10.34), through RoStudio.

Every case is a small unique program run four ways:
  rostudio format/check/run --json, direct `rolang run`, and
  `rolang compile` + native run in a fresh directory. Stdout/exit
  codes must match across engines, and generated artifacts
  (charts, dashboards, saved tables) must be byte-identical
  between the interpreted and compiled runs.

Run from the repo root: python3 tests/data_file_system_tests.py
"""
import hashlib
import json
import math
import os
import statistics
import subprocess
import sys
import tempfile

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RL = os.environ.get("ROLANG_BIN") or os.path.join(ROOT, "rolang")
RS = os.environ.get("ROSTUDIO_BIN") or subprocess.run(
    ["sh", "-c", "command -v rostudio || echo ~/.local/bin/rostudio"],
    capture_output=True, text=True).stdout.strip().replace("~", os.path.expanduser("~"))
WORK = tempfile.mkdtemp(prefix="data_file_system_tests_", dir="/tmp/opencode")
FAILURES = []
PASSES = 0


def run(cmd, cwd, inp=None, timeout=120):
    env = dict(os.environ)
    env["ROLANG_GUI_HEADLESS"] = "1"
    env["ROLANG_AI_SIM"] = "1"
    return subprocess.run(cmd, capture_output=True, text=True, cwd=cwd,
                          env=env, input=inp, timeout=timeout)


def quantile(sorted_vals, q):
    n = len(sorted_vals)
    if n == 1:
        return sorted_vals[0]
    pos = q * (n - 1)
    lo, hi = math.floor(pos), math.ceil(pos)
    if lo == hi:
        return sorted_vals[lo]
    return sorted_vals[lo] + (sorted_vals[hi] - sorted_vals[lo]) * (pos - lo)


def fmt(v):
    return ("%.15g" % v)


SALES = """region,product,units,price,revenue
north,"lamps, large",12,9.5,114
south,lamps,7,9.5,66.5
north,cables,30,2,60
east,"lamps, large",3,9.5,28.5
south,cables,25,2,50
east,cables,11,2,22
north,"lamps, large",5,9.5,47.5
west,lamps,9,9.5,85.5
"""
REVS = [114.0, 66.5, 60.0, 28.5, 50.0, 22.0, 47.5, 85.5]
UNITS = [12, 7, 30, 3, 25, 11, 5, 9]

CASES = []


def case(name, src, expect_out=None, exit_code=0, files=None, artifacts=(),
         artifact_contains=None, stdin="", args=(), expect_out_contains=(), note=""):
    CASES.append(dict(name=name, src=src, expect_out=expect_out, exit=exit_code,
                      files=files or {}, artifacts=artifacts,
                      contains=artifact_contains or {}, stdin=stdin, args=list(args),
                      expect_out_contains=list(expect_out_contains), note=note))


def prog(body, extra_files=None):
    return ("rolang::import::<data_file_system>\nrolang::import::<quickprt>\n"
            "stack->main() {\n" + body + "\n  }\n}\n")


case("load-csv-basic", prog(
    '    load csv "sales.csv" as s;\n'
    '    prt_("{}x{} first={}", s.rows, s.cols, s);'),
    files={"sales.csv": SALES},
    expect_out="8x5 first=<table 8 rows x 5 cols>\n")
case("aggregates", prog(
    '    load csv "sales.csv" as s;\n'
    '    average of "revenue" in s as a;\n'
    '    total of "revenue" in s as t;\n'
    '    minimum of "revenue" in s as lo;\n'
    '    maximum of "revenue" in s as hi;\n'
    '    median of "revenue" in s as med;\n'
    '    standard deviation of "revenue" in s as sd;\n'
    '    quantile of "revenue" in s at 0.9 as q;\n'
    '    count of s as n;\n'
    '    prt_("a={:.2} t={} lo={} hi={} med={} sd={:.4} q={} n={}", a, t, lo, hi, med, sd, q, n);'),
    files={"sales.csv": SALES},
    expect_out=(f"a=59.25 t=474 lo=22 hi=114 med={fmt(statistics.median(REVS))} "
                f"sd={statistics.pstdev(REVS):.4f} q={fmt(quantile(sorted(REVS), 0.9))} n=8\n"))
case("keep-sort-pick", prog(
    '    load csv "sales.csv" as s;\n'
    '    keep rows of s where revenue >= 60 and region == "north" as big;\n'
    '    sort big by "units" descending as ranked;\n'
    '    pick columns "product", "units" from ranked as small;\n'
    '    value of small at row 0 column "product" as top;\n'
    '    value of small at row 0 column "units" as tu;\n'
    '    prt_("n={} top={} units={}", small.rows, top, tu);'),
    files={"sales.csv": SALES},
    expect_out="n=2 top=cables units=30\n")
case("summarize", prog(
    '    load csv "sales.csv" as s;\n'
    '    summarize s by "region" with total "revenue", average "units", count "region" as g;\n'
    '    show g;'),
    files={"sales.csv": SALES},
    expect_out_contains=["revenue_total", "units_average", "region_count",
                         "north", "221.5", "15.6666666666667", "south", "116.5",
                         "east", "50.5", "west", "85.5"])
case("make-change-columns", prog(
    '    load csv "sales.csv" as s;\n'
    '    make column "gross" in s from revenue * 1.1;\n'
    '    change column "units" in s to units + 1;\n'
    '    value of s at row 2 column "gross" as g;\n'
    '    column "gross" of s as grosses;\n'
    '    prt_("g2={} units={}", g, grosses[0]);'),
    files={"sales.csv": SALES},
    expect_out_contains=["g2=66", "units=125.4"], note="label units= prints grosses[0]")
case("rename-drop-addrow", prog(
    '    load csv "sales.csv" as s;\n'
    '    rename column "revenue" in s to "sales_usd";\n'
    '    add row to s values "north", "fans", 4, 12.5, 50;\n'
    '    drop column "price" from s;\n'
    '    columns of s as cols;\n'
    '    count of s as n;\n'
    '    prt_("n={} cols={}", n, cols);'),
    files={"sales.csv": SALES},
    expect_out="n=9 cols=[region, product, units, sales_usd]\n")
case("first-head-dedupe", prog(
    '    make table "t" with columns "a", "b" as t;\n'
    '    add row to t values "x", 1;\n'
    '    add row to t values "x", 1;\n'
    '    add row to t values "y", 2;\n'
    '    add row to t values "x", 1;\n'
    '    remove duplicate rows from t as u;\n'
    '    first 1 rows of u as one;\n'
    '    prt_("u={} one={}", u.rows, one.rows);\n'
    '    head u as h;\n'
    '    columns of h as hc;\n'
    '    prt_("h={}", hc);'),
    expect_out="u=2 one=1\nh=[a, b]\n")
case("json-and-jsonl", prog(
    '    load json "pts.json" as p;\n'
    '    load table "lines.jsonl" as l;\n'
    '    prt_("p={}x{} l={}x{}", p.rows, p.cols, l.rows, l.cols);\n'
    '    numbers of "v" in l as vs;\n'
    '    prt_("vs={}", vs);'),
    files={"pts.json": '[{"x": 1, "y": 2}, {"x": 3, "y": 4}]\n',
           "lines.jsonl": '{"k": "a", "v": 10}\n{"k": "b", "v": 20}\n'},
    expect_out="p=2x2 l=2x2\nvs=[10, 20]\n")
case("tsv-sniff", prog(
    '    load table "t.txt" as t;\n'
    '    value of t at row 1 column "name" as nm;\n'
    '    prt_("nm={} rows={}", nm, t.rows);'),
    files={"t.txt": "name\tv\nada\t1\nbo\t2\n"},
    expect_out="nm=bo rows=2\n")
case("describe", prog(
    '    load csv "sales.csv" as s;\n'
    '    describe "revenue" in s as d;\n'
    '    show d;\n'
    '    describe s as all_d;\n'
    '    show all_d;'),
    files={"sales.csv": SALES},
    expect_out_contains=["metric", "value", "mean", "59.25", "column", "count", "revenue"])
case("correlation-fit-predict", prog(
    '    load csv "sales.csv" as s;\n'
    '    correlation between "units" and "revenue" in s as r;\n'
    '    fit line to s with x "units" and y "revenue" as m;\n'
    '    predict m with x 10 as yhat;\n'
    '    prt_("r={:.4} slope={:.4} intercept={:.4} score={:.4} yhat={:.2}", r, m.slope, m.intercept, m.score, yhat);'),
    files={"sales.csv": SALES},
    expect_out_contains=["r=", "slope=", "predict" if False else "yhat="])
case("classifier-clusters", prog(
    '    load tsv "people.tsv" as p;\n'
    '    teach classifier from p with features "age", "income" and label "member" as m;\n'
    '    classify 50, 70000 with m as g1;\n'
    '    classify 25, 29000 with m as g2;\n'
    '    prt_("{} {}", g1, g2);'),
    files={"people.tsv": "name\tage\tincome\tmember\nada\t31\t52000\tyes\nbo\t45\t61000\tyes\ncy\t23\t28000\tno\ndi\t52\t72000\tyes\ned\t29\t31000\tno\nfi\t38\t45500\tno\n"},
    expect_out="yes no\n")
case("kmeans", prog(
    '    load json "cp.json" as cp;\n'
    '    clusters in cp by "x", "y" into 2 as labeled;\n'
    '    column "cluster" of labeled as cs;\n'
    '    prt_("clusters={}", cs);'),
    files={"cp.json": '[{"x":0,"y":0},{"x":1,"y":1},{"x":10,"y":10},{"x":11,"y":11}]\n'},
    expect_out="clusters=[0, 0, 1, 1]\n")
case("charts-svg", prog(
    '    load csv "sales.csv" as s;\n'
    '    bar chart s by "region" and "revenue" to "bar.svg";\n'
    '    line chart s by "units" and "revenue" to "line.svg";\n'
    '    scatter chart s by "units" and "revenue" titled "Units vs Revenue" to "scatter.svg";\n'
    '    pie chart s by "region" and "revenue" to "pie.svg";\n'
    '    histogram of s column "revenue" into 4 bins to "hist.svg";\n'
    '    box chart of s column "revenue" by "region" to "box.svg";\n'
    '    heat chart of s columns "units", "price", "revenue" to "heat.svg";\n'
    '    prt_("charts done");'),
    files={"sales.csv": SALES},
    expect_out="charts done\n",
    artifacts=["bar.svg", "line.svg", "scatter.svg", "pie.svg", "hist.svg", "box.svg", "heat.svg"],
    artifact_contains={"bar.svg": ["revenue by region", "north", "<rect"],
                       "scatter.svg": ["Units vs Revenue"],
                       "heat.svg": ["units", "1.00"]})
case("charts-html-dashboard", prog(
    '    load csv "sales.csv" as s;\n'
    '    bar chart s by "region" and "revenue" to "bar.html";\n'
    '    make dashboard from s titled "Harbor Market" saved to "dash.html";\n'
    '    prt_("html done");'),
    files={"sales.csv": SALES},
    expect_out="html done\n",
    artifacts=["bar.html", "dash.html"],
    artifact_contains={"bar.html": ['class="tip"', 'data-tip="north: 221.5"'],
                       "dash.html": ["Harbor Market", "Rows", "102", "north"]})
case("save-roundtrip", prog(
    '    load csv "sales.csv" as s;\n'
    '    keep rows of s where revenue > 60 as big;\n'
    '    save table big to "big.csv";\n'
    '    save table big to "big.json";\n'
    '    load table "big.json" as back;\n'
    '    prt_("back={} first_rev={}", back.rows, value_text(back));'),
    files={"sales.csv": SALES},
    artifacts=["big.csv", "big.json"],
    artifact_contains={"big.csv": ["north,\"lamps, large\",12,9.5,114"],
                       "big.json": ['"region": "north"']})
# value_text helper above is not RoLang; fix by using value statement instead
CASES[-1]["src"] = prog(
    '    load csv "sales.csv" as s;\n'
    '    keep rows of s where revenue > 60 as big;\n'
    '    save table big to "big.csv";\n'
    '    save table big to "big.json";\n'
    '    load table "big.json" as back;\n'
    '    value of back at row 0 column "revenue" as rv;\n'
    '    prt_("back={} first_rev={}", back.rows, rv);')
CASES[-1]["expect_out"] = "back=3 first_rev=114\n"
case("data-files", prog(
    '    data files in "data" as names;\n'
    '    prt_("files={}", names);'),
    files={"data/a.csv": "x\n1\n", "data/b.json": "[]\n", "data/sub/nested.csv": "x\n2\n"},
    expect_out="files=[a.csv, b.json]\n")
case("show-truncation", prog(
    '    make table "big" with columns "n" as t;\n'
    '    for i in 0..12 {\n'
    '        add row to t values i;\n'
    '      }\n'
    '    }\n'
    '    show t;'),
    expect_out_contains=["n\n0\n", "... 2 more rows"])
case("string-filter-methods", prog(
    '    load csv "sales.csv" as s;\n'
    '    keep rows of s where region.contains("or") and product.starts_with("lamps") as f;\n'
    '    count of f as n;\n'
    '    prt_("n={}", n);'),
    files={"sales.csv": SALES},
    expect_out="n=2\n", note="north rows with lamps products: 114 and 47.5")
case("err-missing-file", prog(
    '    load csv "nope.csv" as s;\n'
    '    prt_("never");'),
    exit_code=2)
case("err-missing-column", prog(
    '    load csv "sales.csv" as s;\n'
    '    average of "nope" in s as a;\n'
    '    prt_("never");'),
    files={"sales.csv": SALES}, exit_code=5)
case("err-no-numeric", prog(
    '    load csv "sales.csv" as s;\n'
    '    average of "region" in s as a;\n'
    '    prt_("never");'),
    files={"sales.csv": SALES}, exit_code=10)
case("err-quantile-range", prog(
    '    load csv "sales.csv" as s;\n'
    '    quantile of "revenue" in s at 1.5 as q;\n'
    '    prt_("never");'),
    files={"sales.csv": SALES}, exit_code=5)
case("err-add-row-count", prog(
    '    make table "t" with columns "a", "b" as t;\n'
    '    add row to t values 1;\n'
    '    prt_("never");'),
    exit_code=10)
case("err-no-import", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    load csv "sales.csv" as s;\n'
    '    prt_("never");\n'
    '  }\n}\n'),
    files={"sales.csv": SALES}, exit_code=1, artifacts=())


def write_files(base, files):
    for rel, content in files.items():
        dest = os.path.join(base, rel)
        os.makedirs(os.path.dirname(dest), exist_ok=True)
        with open(dest, "w") as f:
            f.write(content)


def check_case(c):
    global PASSES
    problems = []
    name = c["name"]
    d_interp = os.path.join(WORK, name, "interp")
    d_comp = os.path.join(WORK, name, "compiled")
    os.makedirs(d_interp, exist_ok=True)
    os.makedirs(d_comp, exist_ok=True)
    write_files(d_interp, c["files"])
    write_files(d_comp, c["files"])
    for d in (d_interp, d_comp):
        with open(os.path.join(d, "main.ro"), "w") as f:
            f.write(c["src"])
    main_i = os.path.join(d_interp, "main.ro")
    main_c = os.path.join(d_comp, "main.ro")
    try:
        # --- through RoStudio (format + check + run --json) ---
        rfmt = run([RS, "format", main_i, "--json"], d_interp, timeout=60)
        rchk = run([RS, "check", main_i, "--json"], d_interp, timeout=60)
        try:
            chk_ok = json.loads(rchk.stdout).get("ok")
        except Exception:
            chk_ok = None
        expect_check_ok = name != "err-no-import"
        if expect_check_ok and chk_ok is not True:
            problems.append(f"rostudio check not ok: {rchk.stdout[:300]} {rchk.stderr[:200]}")
        if not expect_check_ok and chk_ok is not False:
            problems.append(f"rostudio check unexpectedly ok for error case")
        rr = run([RS, "run", main_i, "--json"] + (["--"] + c["args"] if c["args"] else []),
                 d_interp, inp=c["stdin"] or None, timeout=120)
        try:
            rj = json.loads(rr.stdout)
        except Exception:
            problems.append(f"rostudio run not JSON: {rr.stdout[:200]!r} {rr.stderr[:200]!r}")
            rj = {}
        ide_out = rj.get("stdout", "")
        ide_exit = rj.get("exitCode")
        if rj.get("crashed") is not False:
            problems.append(f"rostudio crashed flag: {rj.get('crashed')}")
        if ide_exit != c["exit"]:
            problems.append(f"rostudio exit {ide_exit} != {c['exit']} stderr={rj.get('stderr','')[:300]!r}")
        if c["expect_out"] is not None and ide_out != c["expect_out"]:
            problems.append(f"stdout mismatch:\n got={ide_out!r}\n want={c['expect_out']!r}")
        for needle in c.get("expect_out_contains", []):
            if needle not in ide_out:
                problems.append(f"stdout missing {needle!r}: {ide_out[:300]!r}")
        # --- direct rolang (same formatted file) ---
        rd = run([RL, "run", main_i] + c["args"], d_interp, inp=c["stdin"] or None, timeout=120)
        if rd.stdout != ide_out or rd.returncode != ide_exit:
            problems.append(f"direct rolang mismatch: exit {rd.returncode} vs {ide_exit}, stdout {rd.stdout[:200]!r}")
        # --- compiled, in a fresh dir for artifact comparison ---
        rc = run([RL, "compile", main_c, "-o", os.path.join(d_comp, "prog")], d_comp, timeout=300)
        if rc.returncode != 0:
            if name == "err-no-import":
                pass  # checker correctly refuses to compile it either
            else:
                problems.append(f"compile failed rc={rc.returncode}: {(rc.stdout + rc.stderr)[:500]}")
        else:
            rn = run([os.path.join(d_comp, "prog")] + c["args"], d_comp,
                     inp=c["stdin"] or None, timeout=120)
            if rn.stdout != ide_out or rn.returncode != ide_exit:
                problems.append(f"compiled mismatch: exit {rn.returncode} vs {ide_exit}, stdout {rn.stdout[:200]!r} stderr={rn.stderr[:300]!r}")
            for art in c["artifacts"]:
                pi = os.path.join(d_interp, art)
                pc = os.path.join(d_comp, art)
                if not os.path.exists(pi):
                    problems.append(f"artifact missing (interp): {art}")
                    continue
                if not os.path.exists(pc):
                    problems.append(f"artifact missing (compiled): {art}")
                    continue
                bi = open(pi, "rb").read()
                bc = open(pc, "rb").read()
                if bi != bc:
                    problems.append(f"artifact differs interp vs compiled: {art} ({len(bi)} vs {len(bc)} bytes, sha {hashlib.sha256(bi).hexdigest()[:8]} vs {hashlib.sha256(bc).hexdigest()[:8]})")
                for needle in c["contains"].get(art, []):
                    if needle.encode() not in bi:
                        problems.append(f"artifact {art} missing {needle!r}")
        if c["expect_out"] is None and not c.get("expect_out_contains"):
            # error cases: stdout/stderr agreement already checked via exits
            pass
    except subprocess.TimeoutExpired as e:
        problems.append(f"timeout: {e}")
    if problems:
        FAILURES.append((name, problems))
        print(f"FAIL {name}")
        for p in problems:
            print("   !", p.replace("\n", " | ")[:400])
    else:
        PASSES += 1
        print(f"PASS {name}")


def main():
    # allow expect_out_contains via case() extra kwarg name mapping
    for c in CASES:
        c.setdefault("expect_out_contains", [])
    # cases defined with expect_out_contains= passed through case() **kw would
    # have failed; instead they were set after creation below.
    for c in CASES:
        check_case(c)
    print(f"\ndata_file_system: {PASSES}/{len(CASES)} passed (workdir {WORK})")
    return 1 if FAILURES else 0


if __name__ == "__main__":
    sys.exit(main())
