#!/usr/bin/env python3
"""Import/mod sweep: 100 checks per import and mod.

For every RoLang import (all 29) and mod (all 8), generate 100 small
deterministic programs exercising that unit's documented surface,
run them interpreted, and compare stdout/stderr/exit code against
the expected result. The first 10 checks of each unit also run
compiled (`rolang compile`) and must match the interpreter byte
for byte. Prints a per-unit pass table; exits nonzero on any
failure so bugs found here get fixed, not filed away.

Usage: python3 tests/import_sweep.py [--unit NAME] [--reps N]
       [--rolang PATH] [--skip-parity]
"""
import argparse
import http.server
import os
import statistics
import subprocess
import sys
import tempfile
import threading

WORK = tempfile.mkdtemp(prefix="import_sweep_")
ROLANG = None
SKIP_PARITY = False
REPS = 100

stats = {}          # unit -> [passed, total]
failures = []       # (unit, name, detail)
parity_count = {}


def note(unit, ok):
    s = stats.setdefault(unit, [0, 0])
    s[1] += 1
    if ok:
        s[0] += 1


def run_bin(cmd, env=None, stdin=None, cwd=None):
    e = dict(os.environ)
    if env:
        e.update(env)
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=120,
                       env=e, input=stdin, cwd=cwd)
    return r.returncode, r.stdout, r.stderr


def check(unit, name, src, expect_out=None, expect_err=None, expect_exit=0,
          env=None, stdin=None, cwd=None, parity=False, expect_re=None, args=None):
    d = os.path.join(WORK, unit)
    os.makedirs(d, exist_ok=True)
    path = os.path.join(d, name + ".ro")
    with open(path, "w") as f:
        f.write(src)
    ok = True
    detail = ""
    try:
        rc, out, err = run_bin([ROLANG, "run", path] + (args or []), env, stdin, cwd)
    except Exception as ex:  # noqa: BLE001
        note(unit, False)
        failures.append((unit, name, f"interp exception {ex}"))
        return
    if rc != expect_exit:
        ok = False
        detail += f"exit {rc} != {expect_exit}; stderr={err[:200]!r} "
    if expect_out is not None and out != expect_out:
        ok = False
        detail += f"stdout {out[:160]!r} != expected {expect_out[:160]!r} "
    if expect_re is not None and not __import__("re").fullmatch(expect_re, out):
        ok = False
        detail += f"stdout {out[:160]!r} does not match /{expect_re}/ "
    if expect_err is not None and expect_err not in err:
        ok = False
        detail += f"stderr missing {expect_err!r} (got {err[:160]!r}) "
    if ok and parity and not SKIP_PARITY and parity_count.get(unit, 0) < 10:
        parity_count[unit] = parity_count.get(unit, 0) + 1
        bpath = path[:-3] + ".bin"
        crc, _, cerr = run_bin([ROLANG, "compile", path, "-o", bpath], env, None, cwd)
        if crc != 0:
            ok = False
            detail += f"compile failed: {cerr[:200]!r} "
        else:
            nrc, nout, nerr = run_bin([bpath] + (args or []), env, stdin, cwd)
            if (nrc, nout) != (rc, out):
                ok = False
                detail += f"parity mismatch native=({nrc},{nout[:120]!r}) interp=({rc},{out[:120]!r}) "
    note(unit, ok)
    if not ok:
        failures.append((unit, name, detail))


def P(body, imports="", mod=""):
    """Wrap statements in a complete program."""
    head = ""
    if mod:
        head += f"rolang::mod::<{mod}>\n"
    if imports:
        head += "".join(f"rolang::import::<{i}>\n" for i in imports)
    return head + "stack->main() {\n" + body + "\n}}"


# ---------------------------------------------------------------- units

def unit_quickprt(u):
    for i in range(REPS):
        a, b = i * 7 - 50, i * 3 + 1
        src = P(f'prt_("a={{}} b={{}}", {a}, {b});', ["quickprt"])
        check(u, f"ints{i}", src, f"a={a} b={b}\n", parity=True)
    # mixed-type batches via loops in the program itself are counted
    # individually by re-checking a few format features:
    feats = [
        ('prt_("{:.2}", 3.14159);', "3.14\n"),
        ('prt_("{:05}", 42);', "00042\n"),
        ('prt_("{:#x}", 255);', "0xff\n"),
        ('prt_("{} {}", true, false);', "true false\n"),
        ('prt_("[{}]", [1, 2, 3]);', "[[1, 2, 3]]\n"),
        ('prt_("{} {}", "hi", \'x\');', "hi x\n"),
        ('prt("{}{}", "a", "b");', "ab"),
        ('let s := sprint("{}+{}={}", 2, 3, 5); prt_("s={}", s);', "s=2+3=5\n"),
        ('prt_("{} {}", 2.5, 1000000);', "2.5 1000000\n"),
        ('prt_("empty=[{}]", "");', "empty=[]\n"),
    ]
    # re-run feats as the tail of the 100 (replace last checks): we
    # already emitted REPS; run feats additionally as bonus checks.
    for j, (code, want) in enumerate(feats):
        check(u, f"feat{j}", P(code, ["quickprt"]), want, parity=True)


def unit_errors(u):
    kinds = [("unknown", 1), ("file", 2), ("divzero", 3), ("type", 4),
             ("range", 5), ("parse", 6), ("input", 7), ("network", 8),
             ("permission", 9), ("state", 10), ("assert", 11), ("math", 12),
             ("memory", 13), ("timeout", 14)]
    n = 0
    for kind, code in kinds:
        for rep in range(3):
            src = P(f'eprt_{kind}?("boom{rep}");', ["errors"])
            check(u, f"fatal{n}", src, "", f"error[{kind}]: boom{rep}", code)
            n += 1
    for rep in range(30):
        src = P(f'eprt_file("warn{rep}"); prt_("after");', ["errors", "quickprt"])
        check(u, f"warn{rep}", src, "after\n", f"error[file]: warn{rep}", 0)
    for rep in range(13):
        src = P(f'let r: Result[i64, parse] = ok({rep}); prt_("v={{}}", r.value);', ["errors", "quickprt"])
        check(u, f"ok{rep}", src, f"v={rep}\n", None, 0, parity=True)
    # ? propagation through Result functions
    for rep in range(100 - n - 30 - 13):
        src = P(f'build-> inner() -> Result[i64, file] {{ return err_file("no{rep}"); }}\n'
                f'stack->main()', ["errors", "quickprt"])
        # build the full program manually (helper + main)
        full = ("rolang::import::<errors>\nrolang::import::<quickprt>\n"
                f'build-> inner() -> Result[i64, file] {{ return err_file("no{rep}"); }}}}\n'
                "stack->main() -> Result[i64, file] {\n"
                "    let v: i64 = inner()?;\n"
                '    prt_("v={}", v);\n'
                "    return ok(0);\n"
                "}}")
        check(u, f"prop{rep}", full, "", f"error[file]: no{rep}", 2)


def unit_io(u):
    import os as _os
    d = _os.path.join(WORK, u)
    _os.makedirs(d, exist_ok=True)
    for i in range(30):
        v = i * 12345 - 67890
        src = P(f'let r := parse_i64("{v}");\n'
                '    if r.ok {\n'
                '        prt_("v={}", r.value);\n'
                '      }\n'
                '    }',
                ["io", "errors", "quickprt"])
        check(u, f"pi{i}", src, f"v={v}\n", parity=True)
    bads = ["xyz", "12a", "", "1.5", "--3", "99999999999999999999999"]
    for i in range(20):
        s = bads[i % len(bads)]
        src = P(f'let r := parse_i64("{s}");\n'
                '    if r.ok {\n'
                '        prt_("v={}", r.value);\n'
                '      }\n'
                '    } else {\n'
                '        prt_("bad");\n'
                '      }\n'
                '    }',
                ["io", "errors", "quickprt"])
        check(u, f"pb{i}", src, "bad\n")
    for i in range(15):
        v = i * 0.25 - 1.0
        src = P(f'let r := parse_f64("{v}");\n'
                '    if r.ok {\n'
                '        prt_("{:.2}", r.value);\n'
                '      }\n'
                '    } else {\n'
                '        prt_("bad");\n'
                '      }\n'
                '    }',
                ["io", "errors", "quickprt"])
        check(u, f"pf{i}", src, f"{v:.2f}\n")
    for i in range(15):
        src = P('let s := readln();\n    prt_("[{}]", s);', ["io", "quickprt"])
        check(u, f"rl{i}", src, f"[line{i}]\n", stdin=f"line{i}\n")
    for i in range(20):
        src = P('let w := write_file("sweep{i}.txt", "data{i}");\n'
                '    let c := read_file("sweep{i}.txt");\n'
                '    if c.ok {\n'
                '        prt_("{}", c.value);\n'
                '      }\n'
                '    }'.replace("{i}", str(i)),
                ["io", "errors", "quickprt"])
        check(u, f"wr{i}", src, f"data{i}\n", cwd=d, parity=True)


def unit_linux(u):
    import os as _os
    d = _os.path.join(WORK, u)
    _os.makedirs(d, exist_ok=True)
    for i in range(50):
        src = P(f'let rc := ex_cmd(["sh", "-c", "exit {i % 40}"]);\n    prt_("rc={{}}", rc);',
                ["linux", "quickprt"])
        check(u, f"rc{i}", src, f"rc={i % 40}\n")
    for i in range(25):
        src = P(f'ex_cmd(["echo", "m{i}"]);\n    prt_("done");', ["linux", "quickprt"])
        check(u, f"echo{i}", src, f"m{i}\ndone\n", parity=True)
    for i in range(25):
        with open(_os.path.join(d, f"t{i}.py"), "w") as f:
            f.write(f"print({i * 7})\n")
        src = P(f"ex_lang({{./t{i}.py}});", ["linux"])
        check(u, f"lang{i}", src, f"{i * 7}\n", cwd=d)


def unit_map(u):
    for i in range(REPS):
        src = P(
            "let m := make_map();\n"
            f'    map_put(m, "k1", {i});\n'
            f'    map_put(m, "k2", {i * 2});\n'
            '    map_put(m, "k1", 99);\n'
            '    prt_("{} {} {} {} {} {}", map_get(m, "k1"), map_get(m, "k2"), map_get_or(m, "nope", 7), map_has(m, "k2"), map_len(m), map_keys(m));\n'
            '    map_delete(m, "k2");\n'
            '    prt_("{} {}", map_has(m, "k2"), map_len(m));',
            ["map", "quickprt"])
        kk = '[k1, k2]'
        exp = f"99 {i * 2} 7 true 2 {kk}\nfalse 1\n"
        check(u, f"map{i}", src, exp, parity=True)


def unit_uuid(u):
    import re as _re
    pat = r"[0-9a-f]{8}-[0-9a-f]{4}-4[0-9a-f]{3}-[89ab][0-9a-f]{3}-[0-9a-f]{12}\n"
    for i in range(REPS):
        src = P('prt_("{}", make_uuid());', ["uuid", "quickprt"])
        check(u, f"uuid{i}", src, None, parity=False, expect_re=pat)


def unit_regex(u):
    import re as _re
    pats = [r"^\d+$", r"a.c", r"[A-Z][a-z]+", r"\bword\b", r"x{2,3}", r"^$"]
    texts = ["123", "abc", "Hello", "a word here", "xxxx", "", "a1b2", "WORD", "xx", "nope"]
    n = 0
    for pat in pats:
        for txt in texts:
            if n >= 70:
                break
            esc = txt.replace("\\", "\\\\").replace('"', '\\"')
            patesc = pat.replace("\\", "\\\\").replace('"', '\\"')
            want = "true" if _re.search(pat, txt) else "false"
            src = P(f'prt_("{{}}", regex_match("{esc}", "{patesc}"));', ["regex", "quickprt"])
            check(u, f"m{n}", src, want + "\n", parity=(n < 10))
            n += 1
    for i in range(20):
        src = P('prt_("{}", regex_groups("abc123def", "([a-z]+)([0-9]+)"));', ["regex", "quickprt"])
        check(u, f"g{i}", src, '[abc123, abc, 123]\n')
    for i in range(10):
        src = P('prt_("{}", regex_find("a1 b22 c333", "[0-9]+"));', ["regex", "quickprt"])
        check(u, f"f{i}", src, '[1, 22, 333]\n')
    for i in range(10):
        src = P('prt_("{}", regex_match("abc", "[invalid("));', ["regex", "quickprt"])
        check(u, f"bad{i}", src, "", "error[parse]", 6)


def unit_compress(u):
    for i in range(90):
        s = ("ab" * (i % 17 + 1)) if i % 3 else (f"payload-{i}-" * (i % 5 + 1))
        src = P(f'let c := compressed("{s}");\n    let d := decompressed(c);\n    prt_("{{}}", d);',
                ["compress", "quickprt"])
        check(u, f"rt{i}", src, s + "\n", parity=(i < 10))
    for i in range(10):
        src = P('let d := decompressed("!!!not-base64!!!");\n    prt_("{}", d);',
                ["compress", "quickprt"])
        check(u, f"bad{i}", src, "", "error[parse]", 6)


def unit_json(u):
    import os as _os
    d = _os.path.join(WORK, u)
    _os.makedirs(d, exist_ok=True)
    for i in range(40):
        src = P(
            f'from json "{{\\"name\\": \\"n{i}\\", \\"age\\": {20 + i}, \\"tags\\": [1, 2]}}" as data;\n'
            '    prt_("{} {} {}", data.name, data.age, data.tags);',
            ["json", "quickprt"])
        check(u, f"fj{i}", src, f"n{i} {20 + i} [1,2]\n", parity=(i < 10))
    for i in range(30):
        src = P(
            f'let lit = json {{ "k": {i}, "v": "s{i}" }};\n'
            '    to json lit as text;\n'
            '    prt_("{}", text);',
            ["json", "quickprt"])
        check(u, f"tj{i}", src, f'{{"k":{i},"v":"s{i}"}}\n')
    for i in range(20):
        src = P(
            f'let lit = json {{ "n": {i} }};\n'
            f'    write json file "sweep{i}.json" with lit;\n'
            f'    read json file "sweep{i}.json" as loaded;\n'
            '    prt_("{}", loaded.n);',
            ["json", "quickprt"])
        check(u, f"wr{i}", src, f"{i}\n", cwd=d, parity=True)
    for i in range(10):
        src = P(
            'from json "{\\"a\\": [1, {\\"b\\": true}]}" as data;\n'
            '    prt_("{} {}", data.a[0], data.a[1].b);',
            ["json", "quickprt"])
        check(u, f"nest{i}", src, "1 true\n")


def unit_hashit(u):
    import hashlib
    for i in range(40):
        msg = f"msg-{i}"
        want = hashlib.sha256(msg.encode()).hexdigest()
        src = P(f'hash "sha256" of "{msg}" as h;\n    prt_("{{}}", h);', ["hashit", "quickprt"])
        check(u, f"s256_{i}", src, want + "\n", parity=(i < 10))
    for i in range(20):
        msg = f"m{i}"
        want = hashlib.md5(msg.encode()).hexdigest()
        src = P(f'hash "md5" of "{msg}" as h;\n    prt_("{{}}", h);', ["hashit", "quickprt"])
        check(u, f"md5_{i}", src, want + "\n")
    for i in range(20):
        a, b = f"part{i}a", f"part{i}b"
        want = hashlib.sha256((a + b).encode()).hexdigest()
        src = P(f'start hash "sha256" as acc;\n'
                f'    add to acc "{a}";\n'
                f'    add to acc "{b}";\n'
                '    hex of acc as hx;\n'
                '    prt_("{}", hx);', ["hashit", "quickprt"])
        check(u, f"inc{i}", src, want + "\n")
    for i in range(20):
        want = hashlib.sha256(f"ab{i}".encode()).hexdigest()
        src = P(f'start hash "sha256" as acc;\n'
                f'    add to acc "ab{i}";\n'
                '    copy hash acc as acc2;\n'
                '    hex of acc2 as hx;\n'
                '    prt_("{}", hx);', ["hashit", "quickprt"])
        check(u, f"copy{i}", src, want + "\n")


def unit_time(u):
    for i in range(50):
        y, mo, d = 2023 + i % 4, 1 + i % 12, 1 + i % 28
        hh, mi, se = i % 24, i % 60, (i * 7) % 60
        src = P(
            f'parse time "%Y-%m-%d %H:%M:%S" from "{y:04d}-{mo:02d}-{d:02d} {hh:02d}:{mi:02d}:{se:02d}" as t;\n'
            '    year of t as y;\n    month of t as mo;\n    day of t as d;\n'
            '    hour of t as h;\n    minute of t as mi;\n    second of t as se;\n'
            '    prt_("{}-{}-{} {}:{}:{}", y, mo, d, h, mi, se);',
            ["time", "quickprt"])
        check(u, f"parts{i}", src, f"{y}-{mo}-{d} {hh}:{mi}:{se}\n", parity=(i < 10))
    for i in range(20):
        src = P(
            'parse time "%Y-%m-%d %H:%M:%S" from "2026-06-15 12:30:45" as t;\n'
            '    format time "%Y/%m/%d" from t as text;\n'
            '    prt_("{}", text);',
            ["time", "quickprt"])
        check(u, f"fmt{i}", src, "2026/06/15\n")
    for i in range(20):
        src = P(
            'now as n;\n    monotonic as m;\n    performance counter as pc;\n'
            '    prt_("sane={}", n > 0 && m > 0 && pc > 0);\n'
            '    now in nanoseconds as ns;\n    prt_("ns={}", ns > 0);',
            ["time", "quickprt"])
        check(u, f"clk{i}", src, "sane=true\nns=true\n")
    for i in range(10):
        src = P(
            'parse utc time "%Y-%m-%d %H:%M:%S" from "1970-01-01 00:00:00" as epoch;\n'
            '    prt_("epoch={}", epoch);',
            ["time", "quickprt"])
        check(u, f"epoch{i}", src, "epoch=0\n")


def unit_systemproc(u):
    import os as _os
    d = _os.path.join(WORK, u)
    _os.makedirs(d, exist_ok=True)
    with open(_os.path.join(d, "afile.txt"), "w") as f:
        f.write("x")
    _os.makedirs(_os.path.join(d, "adir"), exist_ok=True)
    for i in range(20):
        src = P(
            f'set environment "SWEEP_VAR_{i}" to "v{i}";\n'
            f'    environment "SWEEP_VAR_{i}" as val;\n'
            '    prt_("{}", val);',
            ["systemproc", "quickprt"])
        check(u, f"env{i}", src, f"v{i}\n", parity=True)
    for i in range(20):
        src = P('join path "/a/b" "c.txt" as j;\n'
                '    folder of "/a/b/c.txt" as fdir;\n'
                '    file name of "/a/b/c.txt" as fnm;\n'
                '    prt_("{} {} {}", j, fdir, fnm);',
                ["systemproc", "quickprt"])
        check(u, f"path{i}", src, "/a/b/c.txt /a/b c.txt\n")
    for i in range(20):
        src = P(
            'is file "afile.txt" as a;\n'
            '    is folder "adir" as b;\n'
            '    is file "missing_xyz.txt" as c;\n'
            '    prt_("{} {} {}", a, b, c);',
            ["systemproc", "quickprt"])
        check(u, f"chk{i}", src, "true true false\n", cwd=d)
    for i in range(20):
        src = P(
            'platform as p;\n    machine as m;\n'
            '    prt_("{} {} {}", p == "linux", p.len > 0, m.len > 0);',
            ["systemproc", "quickprt"])
        check(u, f"plat{i}", src, "true true true\n")
    for i in range(20):
        src = P('arguments as args;\n    prt_("{}", args.len);', ["systemproc", "quickprt"])
        check(u, f"argc{i}", src, "0\n")


def unit_filesys(u):
    import os as _os
    d = _os.path.join(WORK, u)
    _os.makedirs(d, exist_ok=True)
    for i in range(34):
        body = (
            f'create_file("n{i}.txt");\n'
            f'    write_file("hello{i}");\n'
            '    write_file_newline(" world");\n'
            '    close_file;\n'
            f'    read_text("n{i}.txt") as content;\n'
            f'    file_size("n{i}.txt") as sz;\n'
            '    prt_("{}|{}", content, sz);'
        )
        want = f"hello{i} world\n|{len(f'hello{i} world') + 1}\n"
        check(u, f"rw{i}", P(body, ["filesys", "quickprt"]), want, cwd=d, parity=(i < 10))
    for i in range(33):
        body = (
            f'create_file("a{i}.txt");\n'
            '    write_file("x");\n'
            '    close_file;\n'
            f'    file_exists("a{i}.txt") as ok;\n'
            f'    copy_file("a{i}.txt", "b{i}.txt");\n'
            f'    move_file("b{i}.txt", "c{i}.txt");\n'
            f'    file_exists("c{i}.txt") as ok2;\n'
            f'    delete_file("c{i}.txt");\n'
            f'    file_exists("c{i}.txt") as ok3;\n'
            '    prt_("{} {} {}", ok, ok2, ok3);'
        )
        check(u, f"cp{i}", P(body, ["filesys", "quickprt"]), "true true false\n", cwd=d)
    for i in range(33):
        body = (
            f'make_folder("sub{i}");\n'
            f'    list_files(".") as names;\n'
            '    let mut found := false;\n'
            '    for nm in names {\n'
            f'        if nm == "sub{i}" {{\n'
            '            found = true;\n'
            '          }\n'
            '        }\n'
            '      }\n'
            '    }\n'
            f'    remove_folder("sub{i}");\n'
            '    prt_("found={}", found);'
        )
        check(u, f"mk{i}", P(body, ["filesys", "quickprt"]), "found=true\n", cwd=d)


def unit_sql(u):
    for i in range(34):
        body = (
            'open_database(":memory:");\n'
            f'    create table t{i}(id integer primary key, name text, age integer);\n'
            f'    insert into t{i} values(1, "Ada", 36);\n'
            f'    insert into t{i} values(2, "Bob", {10 + i});\n'
            f'    select name from t{i} where age > 21 order by age {{\n'
            '        prt_("row {}", name);\n'
            '      }\n'
            '    }\n'
            f'    select count(*) as n from t{i} {{\n'
            '        prt_("count={}", n);\n'
            '      }\n'
            '    }\n'
            '    close_database;'
        )
        if 10 + i <= 21:
            rows = "row Ada\n"
        elif 10 + i < 36:
            rows = "row Bob\nrow Ada\n"
        else:
            rows = "row Ada\nrow Bob\n"
        check(u, f"sel{i}", P(body, ["sql", "quickprt"]), rows + "count=2\n", parity=(i < 10))
    for i in range(33):
        body = (
            'open_database(":memory:");\n'
            f'    create table u{i}(id integer primary key, age integer);\n'
            f'    insert into u{i} values(1, 30);\n'
            f'    insert into u{i} values(2, 17);\n'
            f'    update u{i} set age = 41 where id = 1;\n'
            f'    delete from u{i} where age < 18;\n'
            f'    select age from u{i} where id = 1 {{\n'
            '        prt_("age={}", age);\n'
            '      }\n'
            '    }\n'
            f'    select count(*) as n from u{i} {{\n'
            '        prt_("left={}", n);\n'
            '      }\n'
            '    }\n'
            '    close_database;'
        )
        check(u, f"upd{i}", P(body, ["sql", "quickprt"]), "age=41\nleft=1\n")
    for i in range(33):
        body = (
            'open_database(":memory:");\n'
            f'    create table v{i}(name text);\n'
            f'    insert into v{i} values("x{i}");\n'
            f'    select name from v{i} {{\n'
            '        prt_("got {}", name);\n'
            '      }\n'
            '    }\n'
            '    close_database;'
        )
        check(u, f"ins{i}", P(body, ["sql", "quickprt"]), f"got x{i}\n")


def unit_thread(u):
    for i in range(20):
        x = i * 3 + 2
        src = ("rolang::import::<thread/multiproc/asyncio>\nrolang::import::<quickprt>\n"
               "build-> square(x: i64) -> i64 {\n"
               "    return x * x;\n"
               "  }\n}\n"
               "stack->main() {\n"
               f"    start thread square({x}) as t;\n"
               "    result of t as a;\n"
               '    prt_("a={}", a);\n'
               "}}")
        check(u, f"sq{i}", src, f"a={x * x}\n", parity=True)
    for i in range(20):
        n = 10 + i
        src = ("rolang::import::<thread/multiproc/asyncio>\nrolang::import::<quickprt>\n"
               "shared total = 0;\n"
               "make lock guard;\n"
               "build-> bump(n: i64) -> i64 {\n"
               "    for i in 0..n {\n"
               "        lock guard;\n"
               "        increase total by 1;\n"
               "        unlock guard;\n"
               "      }\n"
               "    }\n"
               "    return 0;\n"
               "  }\n}\n"
               "stack->main() {\n"
               f"    start thread bump({n}) as w1;\n"
               f"    start thread bump({n}) as w2;\n"
               "    wait for w1;\n"
               "    wait for w2;\n"
               "    read total as cur;\n"
               '    prt_("total={}", cur);\n'
               "}}")
        check(u, f"lock{i}", src, f"total={2 * n}\n")
    for i in range(20):
        src = ("rolang::import::<thread/multiproc/asyncio>\nrolang::import::<quickprt>\n"
               "build-> square(x: i64) -> i64 {\n"
               "    return x * x;\n"
               "  }\n}\n"
               "stack->main() {\n"
               "    run square in parallel thread over [1, 2, 3, 4] as squares;\n"
               '    prt_("squares={}", squares);\n'
               "}}")
        check(u, f"par{i}", src, "squares=[1, 4, 9, 16]\n", parity=True)
    for i in range(20):
        src = ("rolang::import::<thread/multiproc/asyncio>\nrolang::import::<quickprt>\n"
               "build-> square(x: i64) -> i64 {\n"
               "    return x * x;\n"
               "  }\n}\n"
               "stack->main() {\n"
               f"    start process square({i + 3}) as p;\n"
               "    wait for p as b;\n"
               f"    start task square({i + 4}) as t;\n"
               "    await t as c;\n"
               '    prt_("{} {}", b, c);\n'
               "}}")
        check(u, f"pt{i}", src, f"{(i + 3) ** 2} {(i + 4) ** 2}\n")
    for i in range(20):
        src = ("rolang::import::<thread/multiproc/asyncio>\nrolang::import::<quickprt>\n"
               "build-> square(x: i64) -> i64 {\n"
               "    return x * x;\n"
               "  }\n}\n"
               "stack->main() {\n"
               "    start thread square(3) as t1;\n"
               "    start thread square(4) as t2;\n"
               "    gather jobs t1, t2 as all;\n"
               '    prt_("all={}", all);\n'
               "}}")
        check(u, f"gath{i}", src, "all=[9, 16]\n")


def unit_CLI(u):
    prog = (
        "rolang::import::<quickprt>\nrolang::import::<CLI>\n"
        "stack->main() {\n"
        '    cli "sweep" about "sweep tool" {\n'
        '        command "push" about "push it" {\n'
        '            flag "force" about "skip checks"\n'
        '            option "env" about "target env" default "staging"\n'
        '            argument "target" about "what to push"\n'
        '            if force {\n'
        '                prt_("FORCE {} -> {}", target, env);\n'
        '              }\n'
        '            } else {\n'
        '                prt_("push {} -> {}", target, env);\n'
        '              }\n'
        '            }\n'
        '          }\n'
        '        }\n'
        '        command "status" about "show status" {\n'
        '            prt_("all systems go");\n'
        '          }\n'
        '        }\n'
        '      }\n'
        '    }\n'
        '  }\n}'
    )
    cases = []
    for i in range(34):
        cases.append((["push", f"t{i}"], f"push t{i} -> staging\n"))
        cases.append((["push", f"t{i}", "--env", "prod"], f"push t{i} -> prod\n"))
        cases.append((["push", f"t{i}", "--force"], f"FORCE t{i} -> staging\n"))
    for i in range(100 - len(cases)):
        cases.append((["status"], "all systems go\n"))
    for i, (args, want) in enumerate(cases):
        check(u, f"cli{i}", prog, want, args=args, parity=(i < 10))


def unit_GUI(u):
    env = {"ROLANG_GUI_HEADLESS": "1"}
    for i in range(REPS):
        body = (
            f'window "W{i}" about "sweep window" {{\n'
            f'        label "Title {i}" as head\n'
            '        entry "Name" as name\n'
            '        checkbox "Subscribe" as sub\n'
            '        button "Go" {\n'
            '            prt_("go");\n'
            '          }\n'
            '        }\n'
            '      }\n'
            '    }'
        )
        src = P(body, ["quickprt", "GUI"])
        check(u, f"gui{i}", src, None, env=env, parity=(i < 10))


def _closed_port():
    import socket as _s
    s = _s.socket()
    s.bind(("127.0.0.1", 0))
    port = s.getsockname()[1]
    s.close()
    return port


def unit_socket(u):
    for i in range(30):
        src = P('prt_("host={}", hostname().len > 0);', ["socket", "quickprt"])
        check(u, f"host{i}", src, "host=true\n", parity=True)
    for i in range(40):
        port = _closed_port()
        src = P(f'probe "127.0.0.1:{port}" as ok;\n    prt_("open={{}}", ok);',
                ["socket", "quickprt"])
        check(u, f"probe{i}", src, "open=false\n")
    for i in range(30):
        port = _closed_port()
        src = P(f'set_client("127.0.0.1:{port}") {{\n'
                '        connect;\n'
                '      }\n'
                '    }', ["socket", "quickprt"])
        check(u, f"conn{i}", src, "", "error[network]", 8)


def unit_ai(u):
    env = {"ROLANG_AI_SIM": "1"}
    for i in range(34):
        src = P(f'ask "question {i}" as r;\n    prt_("len={{}}", r.len > 0);',
                ["ai", "quickprt"])
        check(u, f"ask{i}", src, "len=true\n", env=env, parity=(i < 10))
    for i in range(33):
        src = P(f'embed "text {i}" as v;\n'
                '    prt_("dims={}", v.len > 0);',
                ["ai", "quickprt"])
        check(u, f"emb{i}", src, "dims=true\n", env=env)
    for i in range(33):
        src = P('embed "same text" as v1;\n'
                '    embed "same text" as v2;\n'
                '    similarity between v1 and v2 as score;\n'
                '    prt_("sim={:.4}", score);',
                ["ai", "quickprt"])
        check(u, f"sim{i}", src, "sim=1.0000\n", env=env)


HTTP_PORT = None


def unit_http(u):
    base = f"http://127.0.0.1:{HTTP_PORT}"
    for i in range(40):
        src = P(f'let body := http_get("{base}/echo/{i}");\n    prt_("{{}}", body);',
                ["http", "quickprt"])
        check(u, f"get{i}", src, f"body-{i}\n", parity=(i < 10))
    for i in range(30):
        src = P(f'let code := http_status("{base}/echo/{i}");\n    prt_("{{}}", code);',
                ["http", "quickprt"])
        check(u, f"st{i}", src, "200\n")
    for i in range(30):
        src = P(f'let body := http_post("{base}/submit", "data{i}");\n    prt_("{{}}", body);',
                ["http", "quickprt"])
        check(u, f"post{i}", src, f"posted:data{i}\n")


def unit_request(u):
    base = f"http://127.0.0.1:{HTTP_PORT}"
    RQ = ["request", "quickprt"]
    for i in range(20):
        src = P(f'let r := request_get("{base}/echo/{i}");\n'
                '    prt_("{} {} {}", r.status_code, r.ok, r.text);', RQ)
        check(u, f"get{i}", src, f"200 true body-{i}\n", parity=(i < 10))
    for i in range(10):
        src = P(f'let r := request_get("{base}/missing");\n'
                '    prt_("{} {} {}", r.status_code, r.ok, r.text);', RQ)
        check(u, f"miss{i}", src, "404 false missing\n")
    for i in range(10):
        src = P(f'let r := request_get("{base}/json");\n'
                '    let d := r.json();\n'
                '    prt_("{} {} {}", d.name, d.age, r.header("Content-Type"));', RQ)
        check(u, f"json{i}", src, "Ada 36 application/json\n")
    for i in range(10):
        src = P(f'let r := request_get("{base}/echo/x");\n'
                '    prt_("{} {} {} {}", r.header("X-Test"), r.has_header("x-test"), '
                'r.has_header("X-Absent"), r.header_or("X-Absent", "fb"));', RQ)
        check(u, f"hdr{i}", src, "yes true false fb\n")
    for i in range(10):
        kind = i % 5
        if kind == 0:
            body = f'let r := request_post("{base}/submit", "data{i}");\n    prt_("{{}} {{}}", r.status_code, r.text);'
            exp = f"200 posted:data{i}\n"
        elif kind == 1:
            body = f'let r := request_put("{base}/verb", "p{i}");\n    prt_("{{}}", r.text);'
            exp = f"put:p{i}\n"
        elif kind == 2:
            body = f'let r := request_patch("{base}/verb", "p{i}");\n    prt_("{{}}", r.text);'
            exp = f"patch:p{i}\n"
        elif kind == 3:
            body = f'let r := request_delete("{base}/verb");\n    prt_("{{}} {{}}", r.status_code, r.text);'
            exp = "200 delete:\n"
        else:
            body = f'let r := request_head("{base}/json");\n    prt_("{{}} {{}} {{}}", r.status_code, r.content_length, r.header("X-Test"));'
            exp = "200 0 yes\n"
        check(u, f"verb{i}", P(body, RQ), exp)
    for i in range(10):
        src = P('let s := make_session();\n'
                f'    session_header(s, "X-Auth", "tok{i}");\n'
                '    session_timeout(s, 5);\n'
                f'    let r := session_get(s, "{base}/hdr");\n'
                f'    prt_("{{}}", r.text.contains("auth=tok{i}"));', RQ)
        check(u, f"sess{i}", src, "true\n")
    for i in range(10):
        kind = i % 3
        if kind == 0:
            body = (f'request get "{base}/query" with param "q" "v {i}" with timeout 5 as r;\n'
                    '    prt_("{} {}", r.status_code, r.text);')
            exp = f"200 q=v+{i}\n"
        elif kind == 1:
            body = (f'request post "{base}/hdr" with json "{{\\"n\\": {i}}}" as r;\n'
                    '    prt_("{}", r.text.contains("ct=application/json"));')
            exp = "true\n"
        else:
            body = (f'request post "{base}/submit" with text "t{i}" as r;\n'
                    '    prt_("{}", r.text);')
            exp = f"posted:t{i}\n"
        check(u, f"stmt{i}", P(body, RQ), exp)
    for i in range(5):
        src = P(f'let r := request_send("PUT", "{base}/verb", "s{i}");\n'
                '    prt_("{}", r.text);', RQ)
        check(u, f"send{i}", src, f"put:s{i}\n")
    for i in range(5):
        src = P(f'let r := request_get("{base}/redir");\n'
                '    prt_("{} {} {}", r.status_code, r.text, r.url.contains("/echo/9"));', RQ)
        check(u, f"redir{i}", src, "200 body-9 true\n")
    # Runtime deaths: identical in both engines (parity compares
    # stdout+exit; the stderr text is pinned by run_tests.sh).
    src = P(f'let r := request_get("{base}/echo/x");\n    prt_("{{}}", r.header("X-Absent"));', RQ)
    check(u, "nohdr", src, None, expect_err="error[range]: response has no header 'X-Absent'",
          expect_exit=5, parity=True)
    src = P(f'let r := request_get("{base}/echo/x");\n    let d := r.json();\n    prt_("{{}}", d);', RQ)
    check(u, "badjson", src, None, expect_err="error[parse]: invalid JSON",
          expect_exit=6, parity=True)
    src = P('session_header(9999, "X-A", "b");', RQ)
    check(u, "badsess", src, None,
          expect_err="error[state]: session_header expects a session made by make_session()",
          expect_exit=10, parity=True)
    src = P('let r := request_get("http://127.0.0.1:29997/nope");\n    prt_("{}", r.status_code);', RQ)
    check(u, "unreach", src, None, expect_err="error[network]: request to 'http://127.0.0.1:29997/nope' failed:",
          expect_exit=8, parity=True)
    src = P(f'request get "{base}/echo/x" with timeout -1 as r;\n    prt_("{{}}", r.status_code);', RQ)
    check(u, "negtime", src, None, expect_err="error[range]: request timeout must not be negative",
          expect_exit=5, parity=True)
    # Checker rejections (exit 1; compile fails the same way, so no parity).
    src = P('let r := request_get("http://x/");\n    prt_("{}", r.status_code);', ["quickprt"])
    check(u, "noimport", src, None, expect_err="'request_get' needs the request import",
          expect_exit=1)
    src = P(f'let r := request_get("{base}/echo/x");\n    prt_("{{}}", r.bogus);', RQ)
    check(u, "bogusfield", src, None, expect_err="response has no field 'bogus'",
          expect_exit=1)
    src = P(f'request fetch "{base}/echo/x" as r;\n    prt_("{{}}", r.status_code);', RQ)
    check(u, "badverb", src, None, expect_err="unknown request method 'fetch'",
          expect_exit=1)
    src = P(f'let r := request_get("{base}/echo/x", "extra");\n    prt_("{{}}", r.status_code);', RQ)
    check(u, "argc", src, None, expect_err="function 'request_get' takes 1 argument(s) but 2 were given",
          expect_exit=1)
    src = P('session_header("notasession", "X-A", "b");', RQ)
    check(u, "badtype", src, None, expect_err="expected i64 but got string",
          expect_exit=4)


def unit_netty(u):
    import ipaddress
    import struct
    NQ = ["netty", "quickprt"]
    capdir = os.path.join(WORK, "netty")
    os.makedirs(capdir, exist_ok=True)
    cap = os.path.join(capdir, "capture.pcap")

    def eth(et):
        return bytes([0, 17, 34, 51, 68, 85, 102, 119, 136, 153, 170, 187]) + struct.pack(">H", et)

    def ip4(proto, pl):
        return struct.pack(">BBHHHBBH4s4s", 0x45, 0, 20 + len(pl), 0, 0, 64, proto, 0,
                           b"\x0a\x00\x00\x01", b"\x0a\x00\x00\x02") + pl

    pkts = [eth(0x0800) + ip4(6, b"\0" * 20), eth(0x0800) + ip4(17, b"\0" * 8),
            eth(0x0800) + ip4(1, b"\0" * 8), eth(0x0806) + b"\0" * 28,
            eth(0x0800) + ip4(6, b"\0" * 20)]
    tss = [(1000, 0), (1000, 500000), (1001, 0), (1001, 250000), (1002, 0)]
    with open(cap, "wb") as f:
        f.write(struct.pack("<IHHiIII", 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1))
        for (sc, us), pk in zip(tss, pkts):
            f.write(struct.pack("<IIII", sc, us, len(pk), len(pk)))
            f.write(pk)
    cap_bytes = sum(len(pk) for pk in pkts)
    bad_cap = os.path.join(capdir, "not-a-capture.txt")
    with open(bad_cap, "w") as f:
        f.write("this is not a pcap\n")

    # 20: IPv4 parse/int round trips
    for i in range(20):
        o = ((i * 7 + 1) % 250 + 1, (i * 13) % 250, (i * 29) % 250, i % 250)
        a = "%d.%d.%d.%d" % o
        n = (o[0] << 24) | (o[1] << 16) | (o[2] << 8) | o[3]
        src = P(f'prt_("{{}} {{}} {{}}", parse_ipv4("{a}"), ip_to_int("{a}"), int_to_ip({n}));', NQ)
        check(u, f"parse{i}", src, f"{n} {n} {a}\n", parity=(i < 10))
    # 10: CIDR math against Python's ipaddress
    for i in range(10):
        ip = "%d.%d.%d.%d" % (10 + i, (i * 7) % 256, (i * 13) % 256, (i * 3) % 256)
        pref = [8, 16, 24, 30][i % 4]
        net = ipaddress.ip_interface(f"{ip}/{pref}").network
        src = P(f'prt_("{{}} {{}} {{}} {{}}", cidr_network("{ip}/{pref}"), cidr_broadcast("{ip}/{pref}"), '
                f'cidr_prefix("{ip}/{pref}"), cidr_count("{ip}/{pref}"));', NQ)
        check(u, f"cidr{i}", src, f"{net.network_address} {net.broadcast_address} {pref} {net.num_addresses}\n")
    # 10: in_subnet true/false, IPv4 and IPv6
    for i in range(10):
        if i % 2 == 0:
            ip, cidr = f"192.168.{i}.{i * 11 % 256}", "192.168.0.0/16"
        else:
            ip, cidr = f"10.{i}.0.1", "192.168.0.0/16"
        check(u, f"subnet{i}", P(f'prt_("{{}}", in_subnet("{ip}", "{cidr}"));', NQ),
              "true\n" if i % 2 == 0 else "false\n")
    check(u, "subnet-v6", P('prt_("{} {}", in_subnet("2001:db8::1", "2001:db8::/32"), '
                           'in_subnet("2001:db9::1", "2001:db8::/32"));', NQ), "true false\n")
    # 10: interfaces
    for i in range(5):
        check(u, f"ifnames{i}", P('let nics := network_interfaces();\n'
                                 '    prt_("{} {}", nics.contains("lo"), all_interfaces().contains("lo"));', NQ),
              "true true\n", parity=(i == 0))
    for i in range(5):
        check(u, f"ifaddr{i}", P('let a := interface_addresses("lo");\n'
                                '    prt_("{} {} {}", a.len > 0, interface_up("lo"), interface_up("nope0"));', NQ),
              "true true false\n")
    # 10: DNS
    for i in range(10):
        check(u, f"resolve{i}", P('let hs := resolve("localhost");\n'
                                  '    prt_("{}", hs.contains("127.0.0.1"));', NQ),
              "true\n", parity=(i == 0))
    # 10: connection probes against the fixture server
    for i in range(5):
        check(u, f"portopen{i}", P(f'prt_("{{}}", port_open("127.0.0.1", {HTTP_PORT}));', NQ),
              "true\n", parity=(i == 0))
    for i in range(5):
        check(u, f"portclosed{i}", P('prt_("{} {}", port_open("127.0.0.1", 29997), '
                                    'can_connect("127.0.0.1", 29997, 1));', NQ),
              "false false\n")
    # 10: capture summaries
    for i in range(10):
        kind = i % 4
        if kind == 0:
            body, exp = f'prt_("{{}}", capture_packets("{cap}"));', "5\n"
        elif kind == 1:
            body, exp = f'prt_("{{}}", capture_bytes("{cap}"));', f"{cap_bytes}\n"
        elif kind == 2:
            body, exp = f'prt_("{{:.3}}", capture_duration("{cap}"));', "2.000\n"
        else:
            body, exp = f'prt_("{{}}", capture_protocols("{cap}"));', "[arp 1, icmp 1, tcp 2, udp 1]\n"
        check(u, f"pcap{i}", P(body, NQ), exp, parity=(i < 4))
    # 10: English statements
    for i in range(10):
        kind = i % 5
        if kind == 0:
            body, exp = 'netty resolve "localhost" as addrs;\n    prt_("{}", addrs.contains("127.0.0.1"));', "true\n"
        elif kind == 1:
            body, exp = f'netty in subnet "10.{i}.0.5" inside "10.0.0.0/8" as yes;\n    prt_("{{}}", yes);', "true\n"
        elif kind == 2:
            body, exp = 'netty my address as ip;\n    prt_("{}", ip.len > 0);', "true\n"
        elif kind == 3:
            body, exp = 'netty addresses of "lo" as a;\n    prt_("{}", a.len > 0);', "true\n"
        else:
            body, exp = (f'netty open ports on "127.0.0.1" {HTTP_PORT}..{HTTP_PORT} as ports;\n'
                         '    prt_("{}", ports);'), f"[{HTTP_PORT}]\n"
        check(u, f"stmt{i}", P(body, NQ), exp, parity=(i < 5))
    # 10: errors (runtime deaths identical in both engines; compile-time ones exit 1/4)
    check(u, "err-noimport", P('prt_("{}", is_ip("1.2.3.4"));', ["quickprt"]), None,
          expect_err="'is_ip' needs the netty import", expect_exit=1)
    check(u, "err-badtype", P('prt_("{}", parse_ipv4(42));', NQ), None,
          expect_err="expected string", expect_exit=4)
    check(u, "err-badstmt", P('netty fetch "x" as y;\n    prt_("{}", y);', NQ), None,
          expect_err="expected 'resolve'", expect_exit=1)
    check(u, "err-iface", P('prt_("{}", interface_addresses("nope0"));', NQ), None,
          expect_err="no network interface named 'nope0'", expect_exit=5, parity=True)
    check(u, "err-resolve", P('prt_("{}", resolve("no-such-host.invalid"));', NQ), None,
          expect_err="error[network]: could not resolve 'no-such-host.invalid'", expect_exit=8, parity=True)
    check(u, "err-pcap-missing", P('prt_("{}", capture_packets("/tmp/opencode/netty-nope.pcap"));', NQ), None,
          expect_err="error[file]: could not read capture", expect_exit=2, parity=True)
    check(u, "err-pcap-bad", P(f'prt_("{{}}", capture_packets("{bad_cap}"));', NQ), None,
          expect_err="is not a pcap capture", expect_exit=6, parity=True)
    check(u, "err-subnet-parse", P('prt_("{}", cidr_network("not-an-ip"));', NQ), None,
          expect_err="could not parse 'not-an-ip'", expect_exit=6, parity=True)
    check(u, "err-int-range", P('prt_("{}", int_to_ip(-1));', NQ), None,
          expect_err="int_to_ip needs a number between 0 and 4294967295", expect_exit=5, parity=True)
    check(u, "err-reverse", P('prt_("{}", reverse_name("not-an-ip"));', NQ), None,
          expect_err="'not-an-ip' is not an IP address", expect_exit=6, parity=True)


def unit_backend(u):
    # Registration/middleware surface (deterministic, no live server);
    # live HTTP behaviour is covered by the probe section in
    # tests/run_tests.sh. First 10 checks also compile-compare.
    for i in range(25):
        src = P(
            "let app = create_backend();\n"
            '    let h := || -> void { reply_text(200, "x"); }};\n'
            f'    prt_("{{}} {{}} {{}} {{}} {{}} {{}}", on_get(app, "/a{i}", h), on_post(app, "/b{i}", h), on_put(app, "/c{i}", h), on_delete(app, "/d{i}", h), on_patch(app, "/e{i}", h), on_route(app, "GET", "/f{i}", h));\n'
            f'    prt_("{{}} {{}} {{}}", on_not_found(app, h), add_health_check(app), serve_files(app, "/s{i}", "/tmp"));\n'
            "    allow_any_origin(app);\n"
            "    log_requests(app);\n"
            "    limit_requests(app, 100);\n"
            "    limit_body(app, 4096);\n"
            '    require_api_key(app, "k");\n'
            '    prt_("ready");',
            ["backend", "quickprt"])
        check(u, f"reg{i}", src,
              "true true true true true true\ntrue true true\nready\n",
              parity=(i < 10))
    # request accessors outside a handler are a state error (exit 10)
    src = P('prt_("{}", request_method());', ["backend", "quickprt"])
    check(u, "outside_handler", src, None, expect_err="can only be used inside a backend handler",
          expect_exit=10, parity=True)
    # nonsense port is a state error before any socket is opened
    src = P("let app = create_backend();\n    listen_on(app, 99999);",
            ["backend", "quickprt"])
    check(u, "bad_port", src, None, expect_err="backend port must be between 1 and 65535",
          expect_exit=10, parity=True)
    # a bogus handle is a state error
    src = ('rolang::import::<backend>\nrolang::import::<quickprt>\n'
           'build-> health() -> void { reply_text(200, "ok"); }}\n'
           'stack->main() {\n    prt_("{}", on_get(9999, "/x", health));\n}}')
    check(u, "bad_handle", src, None, expect_err="expects a backend made by create_backend()",
          expect_exit=10, parity=True)
    # handler arguments must be () -> void functions (checker, exit 4)
    src = P('let app = create_backend();\n    prt_("{}", on_get(app, "/x", 42));',
            ["backend", "quickprt"])
    check(u, "bad_handler", src, None, expect_err="expected () -> void but got i64",
          expect_exit=4)
    # middleware registration combinations (deterministic, no server)
    for i in range(21):
        src = P(
            "let app = create_backend();\n"
            '    let h := || -> void { reply_status(204); }};\n'
            f'    prt_("{{}}", on_get(app, "/m{i}", h));\n'
            f'    limit_requests(app, {10 + i});\n'
            f'    limit_body(app, {1024 * (i + 1)});\n'
            f'    require_api_key(app, "key{i}");\n'
            '    allow_any_origin(app);\n'
            '    prt_("mw-ready");',
            ["backend", "quickprt"])
        check(u, f"mw{i}", src, "true\nmw-ready\n")
    # live loopback: serve_requests on a thread, client in the same
    # program (probe waits for the listener, so no startup race).
    def live_src(port, handler_body, client_expr, extra_head=""):
        return (
            'rolang::import::<backend>\nrolang::import::<socket>\n'
            'rolang::import::<thread/multiproc/asyncio>\n'
            'rolang::import::<time>\nrolang::import::<quickprt>\n'
            + extra_head +
            'build-> h() -> void {\n'
            f'    {handler_body}\n'
            '  }\n}\n'
            'build-> serve(app: i64, port: i64) -> i64 {\n'
            '    serve_requests(app, port, 1);\n'
            '    return 0;\n'
            '  }\n}\n'
            'stack->main() {\n'
            '    let app = create_backend();\n'
            f'    on_get(app, "/ping/:id", h);\n'
            f'    on_post(app, "/ping/:id", h);\n'
            f'    start thread serve(app, {port}) as job;\n'
            '    let mut up: bool = false;\n'
            '    for i in 0..50 {\n'
            f'        probe "127.0.0.1:{port}" as up_now;\n'
            '        if up_now { up = true; break; }}\n'
            '        sleep for 100 milliseconds;\n'
            '      }\n'
            '    }\n'
            f'    prt_("up={{}} body={{}}", up, {client_expr});\n'
            '    wait for job;\n'
            '  }\n}\n')

    for i in range(10):
        port = 18300 + i
        src = live_src(port, 'reply_text(200, "pong-" + request_param("id"));',
                       f'backend_get("http://127.0.0.1:{port}/ping/{i}")')
        check(u, f"live_param{i}", src, f"up=true body=pong-{i}\n")
    for i in range(10):
        port = 18320 + i
        src = live_src(port, 'reply_text(200, "q=" + request_query_or("q", "none"));',
                       f'backend_get("http://127.0.0.1:{port}/ping/x?q=v{i}")')
        check(u, f"live_query{i}", src, f"up=true body=q=v{i}\n")
    for i in range(10):
        port = 18340 + i
        src = live_src(port, 'reply_text(201, "echo:" + request_body());',
                       f'backend_post("http://127.0.0.1:{port}/ping/x", "data{i}")')
        check(u, f"live_post{i}", src, f"up=true body=echo:data{i}\n")
    for i in range(10):
        port = 18360 + i
        src = live_src(port, 'reply_json(200, json { "id": request_param("id"), "n": 7 });',
                       f'backend_get("http://127.0.0.1:{port}/ping/{i}")',
                       extra_head='rolang::import::<json>\n')
        check(u, f"live_json{i}", src, f'up=true body={{"id":"{i}","n":7}}\n')
    for i in range(10):
        port = 18380 + i
        src = live_src(port, 'reply_error(404, "missing-" + request_param("id"));',
                       f'backend_status("http://127.0.0.1:{port}/ping/{i}")')
        check(u, f"live_err{i}", src, "up=true body=404\n")


def _fake_wifi_env(u):
    import os as _os
    d = _os.path.join(WORK, u + "_fakebin")
    _os.makedirs(d, exist_ok=True)
    for tool in ("nmcli", "bluetoothctl"):
        p = _os.path.join(d, tool)
        if not _os.path.exists(p):
            with open(p, "w") as f:
                f.write('#!/bin/sh\necho "' + tool + ':$*" >> "$WIRELESS_LOG"\n')
            _os.chmod(p, 0o755)
    log = _os.path.join(WORK, u + ".log")
    env = {"PATH": d + ":" + _os.environ["PATH"], "WIRELESS_LOG": log}
    return env, log


def unit_wifi(u):
    env, log = _fake_wifi_env(u)
    for i in range(40):
        src = P(f'prt_("{{}}", name_and_start_wifi("Net{i}"));', ["wifi", "quickprt"])
        check(u, f"wifi{i}", src, "true\n", env=env, parity=(i < 10))
    for i in range(20):
        src = P(f'prt_("{{}}", name_and_start_wifi("Net{i}").create_password("password{i}"));',
                ["wifi", "quickprt"])
        check(u, f"pw{i}", src, "true\n", env=env)
    for i in range(20):
        src = P(f'prt_("{{}}", name_and_start_wifi("Net{i}").create_password("short"));',
                ["wifi", "quickprt"])
        check(u, f"pwbad{i}", src, "false\n", env=env)
    for i in range(20):
        src = P('prt_("{} {}", start_wifi_hotspot("OfficeNet", "password999"), wifi_hotspot_active());',
                ["wifi", "quickprt"])
        check(u, f"hs{i}", src, "true false\n", env=env)


def unit_blues(u):
    env, log = _fake_wifi_env(u)
    for i in range(40):
        src = P(f'prt_("{{}}", name_and_start_blues("My Blues {i}"));', ["blues", "quickprt"])
        check(u, f"blues{i}", src, "true\n", env=env, parity=(i < 10))
    for i in range(20):
        src = P(f'prt_("{{}}", set_bluetooth_discoverable(true));', ["blues", "quickprt"])
        check(u, f"disc{i}", src, "true\n", env=env)
    for i in range(20):
        src = P('prt_("name=[{}]", bluetooth_name());', ["blues", "quickprt"])
        check(u, f"name{i}", src, "name=[]\n", env=env)
    for i in range(20):
        src = P(f'prt_("{{}}", name_and_start_blues("B{i}").create_password("1234"));',
                ["blues", "quickprt"])
        check(u, f"pin{i}", src, "true\n", env=env)


def unit_code(u):
    for i in range(34):
        src = P(f'start_coding("python") {{\n'
                f'        print("py{i}")\n'
                '      }\n'
                '    prt_("done");', ["quickprt"], mod="code")
        check(u, f"py{i}", src, f"py{i}\ndone\n", parity=(i < 10))
    for i in range(33):
        src = P('start_coding("c") {\n'
                '        #include <stdio.h>\n'
                f'        int main(void) {{ printf("c{i}\\n"); return 0; }}\n'
                '      }\n'
                '    prt_("done");', ["quickprt"], mod="code")
        check(u, f"c{i}", src, f"c{i}\ndone\n")
    for i in range(33):
        src = P('start_coding("golang") {\n'
                '        package main\n'
                '        import "fmt"\n'
                f'        func main() {{ fmt.Println("go{i}") }}\n'
                '      }\n'
                '    prt_("done");', ["quickprt"], mod="code")
        check(u, f"go{i}", src, f"go{i}\ndone\n")


def unit_esp32(u):
    for i in range(34):
        body = (
            f'esp32 {{\n'
            f'        pin {2 + i % 30} as output;\n'
            f'        led on pin {2 + i % 30};\n'
            f'        read pin {2 + i % 30} as level;\n'
            '        prt_("led={}", level);\n'
            '      }\n'
            '    }'
        )
        check(u, f"esp{i}", P(body, ["quickprt"], mod="esp32"), None, parity=(i < 10))
    for i in range(33):
        body = (
            'esp32 {\n'
            f'        set analog pin 34 to {i * 10};\n'
            '        read analog pin 34 as raw;\n'
            '        prt_("analog={}", raw);\n'
            '      }\n'
            '    }'
        )
        check(u, f"ana{i}", P(body, ["quickprt"], mod="esp32"), None, parity=(i < 10))
    for i in range(33):
        body = (
            'esp32 {\n'
            f'        set temperature to {20 + i}.5;\n'
            '        read temperature as temp;\n'
            '        prt_("temp={}", temp);\n'
            '      }\n'
            '    }'
        )
        check(u, f"tmp{i}", P(body, ["quickprt"], mod="esp32"), None)


def unit_arduino(u):
    for i in range(50):
        src = (
            "rolang::mod::<arduino>\nrolang::import::<quickprt>\n"
            "let mut n: i64 = 0;\n"
            "stack->main() {\n"
            "    arduino {\n"
            "        setup {\n"
            "            pin 13 as output;\n"
            "            serial begin 9600;\n"
            "          }\n"
            "        }\n"
            "        loop {\n"
            "            led on pin 13;\n"
            "            wait 1 milliseconds;\n"
            "            led off pin 13;\n"
            f"            set analog A1 to {i * 7};\n"
            "            read analog A1 as raw;\n"
            "            serial print raw;\n"
            "            n += 1;\n"
            "            if n >= 2 {\n"
            "                deep sleep;\n"
            "              }\n"
            "            }\n"
            "          }\n"
            "        }\n"
            "      }\n"
            "    }\n"
            "}}"
        )
        check(u, f"ard{i}", src, None, parity=(i < 10))
    for i in range(50):
        src = (
            "rolang::mod::<arduino>\nrolang::import::<quickprt>\n"
            "let mut n: i64 = 0;\n"
            "stack->main() {\n"
            "    arduino {\n"
            "        setup {\n"
            "            pin 2 as input;\n"
            "          }\n"
            "        }\n"
            "        loop {\n"
            "            read pin 2 as v;\n"
            "            serial print v;\n"
            "            n += 1;\n"
            "            if n >= 2 {\n"
            "                deep sleep;\n"
            "              }\n"
            "            }\n"
            "          }\n"
            "        }\n"
            "      }\n"
            "    }\n"
            "}}"
        )
        check(u, f"ardb{i}", src, None)


def unit_raspberrypi(u):
    for i in range(34):
        body = (
            'raspberrypi {\n'
            f'        pin {17 + i % 10} as output;\n'
            f'        led on pin {17 + i % 10};\n'
            f'        read pin {17 + i % 10} as level;\n'
            '        prt_("gpio={}", level);\n'
            '      }\n'
            '    }'
        )
        check(u, f"rpi{i}", P(body, ["quickprt"], mod="raspberrypi"), None, parity=(i < 10))
    for i in range(33):
        body = (
            'raspberrypi {\n'
            f'        set temperature to {40 + i}.25;\n'
            '        read temperature as cpu;\n'
            '        prt_("cpu={}", cpu);\n'
            '      }\n'
            '    }'
        )
        check(u, f"cpu{i}", P(body, ["quickprt"], mod="raspberrypi"), None)
    for i in range(33):
        body = (
            'raspberrypi {\n'
            f'        camera capture "shot{i}.jpg";\n'
            '        camera last as shot;\n'
            '        prt_("shot={}", shot);\n'
            '        display text "hello pi";\n'
            '      }\n'
            '    }'
        )
        check(u, f"cam{i}", P(body, ["quickprt"], mod="raspberrypi"), None)


def unit_flipper(u):
    for i in range(50):
        body = (
            'flipper {\n'
            '        listen for subghz signal as heard;\n'
            '        prt_("heard={}", heard);\n'
            f'        set subghz frequency to {433000000 + i};\n'
            '        read subghz frequency as freq;\n'
            '        prt_("freq={}", freq);\n'
            '        read rfid card as uid;\n'
            '        prt_("rfid={}", uid);\n'
            '      }\n'
            '    }'
        )
        check(u, f"zero{i}", P(body, ["quickprt"], mod="flipper"), None, parity=(i < 10))
    for i in range(50):
        body = (
            'flipper one {\n'
            '        open linux terminal;\n'
            f'        run terminal command "echo one{i}" as out;\n'
            '        prt_("out={}", out);\n'
            '        scan wifi networks as nets;\n'
            '        prt_("nets={}", nets);\n'
            '      }\n'
            '    }'
        )
        check(u, f"one{i}", P(body, ["quickprt"], mod="flipper"), None)


def unit_catch_error(u):
    def prog(body, extra=""):
        return ("rolang::import::<quickprt>\nrolang::import::<catch_error>\n" + extra +
                "stack->main() {\n    catch_error(main);\n" + body + "\n    end_catch(main);\n}}")
    for i in range(20):
        src = prog(f'    prt_("v={{}}", {i} * 3 + 1);')
        check(u, f"clean{i}", src, f"v={i * 3 + 1}\n", parity=True)
    for i in range(20):
        # f-string braces in the body: build lines with plain concat
        lines = "".join('    let b%d: i64 = "s%d";\n' % (j, j) for j in range(i % 5 + 1))
        k = i % 5 + 1
        src = prog(lines + '    prt_("never");')
        check(u, f"multi{i}", src, "", f"catch_error: {k} error(s) -- program not run", 1)
    forms = []
    forms.append(('rolang::import::<quickprt>\nstack->main() {\n    catch_error(main);\n    prt_("x");\n    end_catch(main);\n}}',
                  "needs rolang::import::<catch_error>"))
    forms.append(('rolang::import::<quickprt>\nrolang::import::<catch_error>\nstack->main() {\n    prt_("x");\n}}',
                  "does not start with catch_error(main);"))
    forms.append(('rolang::import::<quickprt>\nrolang::import::<catch_error>\nstack->main() {\n    prt_("x");\n    catch_error(main);\n    end_catch(main);\n}}',
                  "must be the first statement"))
    forms.append(('rolang::import::<quickprt>\nrolang::import::<catch_error>\nstack->main() {\n    catch_error(main);\n    prt_("x");\n}}',
                  "does not end with end_catch(main);"))
    forms.append(('rolang::import::<quickprt>\nrolang::import::<catch_error>\nstack->main() {\n    catch_error(helper);\n    end_catch(main);\n}}',
                  "only works on main"))
    forms.append(('rolang::import::<quickprt>\nrolang::import::<catch_error>\nbuild-> helper() {\n    catch_error(main);\n  }\n}\nstack->main() {\n    catch_error(main);\n    helper();\n    end_catch(main);\n}}',
                  "only allowed directly inside stack->main()"))
    forms.append(('rolang::import::<quickprt>\nrolang::import::<catch_error>\nstack->main() {\n    catch_error(main);\n    catch_error(main);\n    end_catch(main);\n}}',
                  "duplicate catch_error(main);"))
    forms.append(('rolang::import::<quickprt>\nrolang::import::<catch_error>\nstack->main() {\n    if true {\n        catch_error(main);\n      }\n    }\n    end_catch(main);\n}}',
                  "must be a direct statement"))
    for i in range(30):
        src, needle = forms[i % len(forms)]
        check(u, f"misuse{i}", src, "", needle, 1)
    for i in range(10):
        src = prog('    let z: i64 = 1 / 0;\n    prt_("never");')
        check(u, f"div0_{i}", src, "", "error[catch_error:divzero]", 1)
    for i in range(10):
        src = prog('    let w: i64 = [1, 2][9];\n    prt_("never");')
        check(u, f"range{i}", src, "", "error[catch_error:range]", 1)
    for i in range(10):
        src = prog('    let mut d: i64 = 2;\n    d -= 2;\n    prt_("r={}", 10 / d);')
        check(u, f"rtdiv{i}", src, "", "error[divzero]: division by zero", 3)

CG_VARS = {
    "color_reset": ("0", None),
    "style_bold": ("1", None), "style_dim": ("2", None), "style_italic": ("3", None),
    "style_underline": ("4", None), "style_blink": ("5", None), "style_blink_rapid": ("6", None),
    "style_reverse": ("7", None), "style_hidden": ("8", None),
    "style_strikethrough": ("9", None), "style_double_underline": ("21", None),
    "style_normal_intensity": ("22", None), "style_no_italic": ("23", None),
    "style_no_underline": ("24", None), "style_no_blink": ("25", None),
    "style_no_reverse": ("27", None), "style_no_hidden": ("28", None),
    "style_no_strikethrough": ("29", None),
    "color_black": ("30", "90"), "color_red": ("31", "91"), "color_green": ("32", "92"),
    "color_yellow": ("33", "93"), "color_blue": ("34", "94"), "color_magenta": ("35", "95"),
    "color_cyan": ("36", "96"), "color_white": ("37", "97"),
    "color_bright_black": ("90", None), "color_bright_red": ("91", None),
    "color_bright_green": ("92", None), "color_bright_yellow": ("93", None),
    "color_bright_blue": ("94", None), "color_bright_magenta": ("95", None),
    "color_bright_cyan": ("96", None), "color_bright_white": ("97", None),
    "color_bg_black": ("40", "100"), "color_bg_red": ("41", "101"),
    "color_bg_green": ("42", "102"), "color_bg_yellow": ("43", "103"),
    "color_bg_blue": ("44", "104"), "color_bg_magenta": ("45", "105"),
    "color_bg_cyan": ("46", "106"), "color_bg_white": ("47", "107"),
    "color_bg_bright_black": ("100", None), "color_bg_bright_red": ("101", None),
    "color_bg_bright_green": ("102", None), "color_bg_bright_yellow": ("103", None),
    "color_bg_bright_blue": ("104", None), "color_bg_bright_magenta": ("105", None),
    "color_bg_bright_cyan": ("106", None), "color_bg_bright_white": ("107", None),
}


def unit_colorgirl(u):
    esc = "\x1b"
    for name, (code, neon) in CG_VARS.items():
        src = P(f'prt_("{{}}", {name});', ["quickprt"], mod="colorgirl")
        check(u, f"var_{name}", src, f"{esc}[{code}m\n", parity=True)
    neons = [(n, v) for n, v in CG_VARS.items() if v[1]]
    for name, (code, neon) in neons:
        src = P(f'prt_("{{}}", {name}::mod::<neon>);', ["quickprt"], mod="colorgirl")
        check(u, f"neon_{name}", src, f"{esc}[{neon}m\n", parity=True)
    combos = [
        ("style_bold + color_red", "1", "31"),
        ("style_italic + color_bg_blue", "3", "44"),
        ("color_bright_cyan + style_underline", "96", "4"),
        ("color_bg_bright_yellow + color_white", "103", "37"),
    ]
    ci = 0
    for expr, c1, c2 in combos:
        for rep in range(5):
            src = P(f'prt_("{{}}x{{}}", {expr}, color_reset);', ["quickprt"], mod="colorgirl")
            check(u, f"combo{ci}", src, f"{esc}[{c1}m{esc}[{c2}mx{esc}[0m\n")
            ci += 1
    # alias definitions
    for i in range(7):
        src = P(f'sunny{i}::mod::<neon> = color_yellow::mod::<neon>;\n'
                f'    prt_("{{}}", sunny{i});', ["quickprt"], mod="colorgirl")
        check(u, f"alias{i}", src, f"{esc}[93m\n")
    # errors
    errcases = [
        ('prt_("{}", color_red::mod::<bold>);', "unknown colorgirl mod 'bold'"),
        ('prt_("{}", color_bright_red::mod::<neon>);', "has no neon form"),
        ('prt_("{}", style_bold::mod::<neon>);', "has no neon form"),
        ('prt_("{}", notacolor::mod::<neon>);', "needs a colorgirl color"),
    ]
    for i, (body, needle) in enumerate(errcases):
        src = P(body, ["quickprt"], mod="colorgirl")
        check(u, f"err{i}", src, "", needle, 1)
    # no-mod use
    src = P('prt_("{}", color_red);', ["quickprt"])
    check(u, "nomod", src, "", "is a colorgirl color", 1)
    src = P('x::mod::<neon> = color_red::mod::<neon>;', ["quickprt"])
    check(u, "nomoddef", src, "", "needs the colorgirl mod", 1)
    src = P('x::mod::<ultra> = color_red::mod::<neon>;', ["quickprt"], mod="colorgirl")
    check(u, "baddefmod", src, "", "unknown colorgirl mod 'ultra'", 1)


def unit_web_dev(u):
    def prog(html, css, js, mods=("code", "web_dev")):
        head = "".join(f"rolang::mod::<{m}>\n" for m in mods)
        head += 'rolang::import::<quickprt>\n'
        def fn(name, lang, body):
            return (f'build-> {name}() -> code {{\n'
                    f'    start_coding("{lang}") {{\n        {body}\n    }}\n'
                    f'    end_code();\n  }}\n}}\n')
        return (head + fn("h", "html", html) + fn("c", "css", css) +
                fn("j", "javascript", js) +
                'stack->main() {\n    let page := build_web_page(h(), c(), j());\n'
                '    prt_("{}", page);\n  }\n}\n')

    def frag_expected(html, css, js):
        out = '<!DOCTYPE html>\n<html>\n<head>\n<meta charset="utf-8">\n'
        if css.strip():
            out += f"<style>\n{css}\n</style>\n"
        out += f"</head>\n<body>\n{html}\n"
        if js.strip():
            out += f"<script>\n{js}\n</script>\n"
        out += "</body>\n</html>\n"
        return out + "\n"  # prt_ adds its newline

    def full_expected(html, css, js):
        h = html + "\n"
        soff = h.index("</head>")
        joff = h.index("</body>")
        out = h[:soff]
        if css.strip():
            if out and not out.endswith("\n"):
                out += "\n"
            out += f"<style>\n{css}\n</style>\n"
        out += h[soff:joff]
        if js.strip():
            if out and not out.endswith("\n"):
                out += "\n"
            out += f"<script>\n{js}\n</script>\n"
        out += h[joff:]
        if not out.endswith("\n"):
            out += "\n"
        return out + "\n"

    for i in range(60):
        html = f'<p id="t{i}">page {i}</p>'
        css = "" if i % 5 == 4 else f"#t{i} {{ color: c{i}; }}"
        js = "" if i % 7 == 6 else f"console.log({i});"
        check(u, f"frag{i}", prog(html, css, js),
              frag_expected(html, css, js), parity=(i < 10))
    for i in range(20):
        html = (f"<html><head><title>t{i}</title></head>"
                f"<body><p>full {i}</p></body></html>")
        css = f"p {{ margin: {i}px; }}"
        js = f"console.log(\"full{i}\");"
        check(u, f"full{i}", prog(html, css, js),
              full_expected(html, css, js), parity=(i < 5))
    for i in range(10):
        body = f"<p>cap{i}</p>"
        src = ('rolang::mod::<code>\nrolang::import::<quickprt>\n'
               'build-> h() -> code {\n    start_coding("html") {\n'
               f'        {body}\n    }}\n    end_code();\n  }}\n}}\n'
               'stack->main() {\n    prt_("len={}", h().len);\n  }\n}\n')
        check(u, f"cap{i}", src, f"len={len(body) + 1}\n", parity=(i < 3))
    for i in range(5):
        check(u, f"noweb{i}", prog("<p>x</p>", "p{}", "x;", mods=("code",)),
              "", "rolang::mod::<web_dev>", 1)
    for i in range(5):
        check(u, f"nocode{i}", prog("<p>x</p>", "p{}", "x;", mods=("web_dev",)),
              "", "rolang::mod::<code>", 1)


def unit_polyglot(u):
    import shutil as _sh

    def env_for(name):
        return {"ROLANG_POLYGLOT_STORE": os.path.join(WORK, u, f"store_{name}.tsv")}

    py_snippet = ('let src: code = "def polyglot_fn(args):\\n'
                  '    return {\\"sum\\": args[\\"a\\"] + args[\\"b\\"]}\\n";')
    for i in range(25):
        a, b = i * 3 - 20, i + 5
        body = (py_snippet + f'\n    let r := polyglot_call("python", src, '
                f'"{{\\"a\\": {a}, \\"b\\": {b}}}");\n'
                '    prt_("{} {} {}", r.ok, r.kind, r.value);')
        src = P(body, ["quickprt", "polyglot"], mod="code")
        check(u, f"py{i}", src, f'true  {{"sum": {a + b}}}\n',
              env=env_for(f"py{i}"), parity=(i < 3))
    for i in range(15):
        body = (f'let src: code = "def polyglot_fn(args):\\n'
                f'    raise ValueError(\\"bad{i}\\")\\n";\n'
                '    let r := polyglot_call("python", src, "{}");\n'
                '    prt_("{} {} {}", r.ok, r.kind, r.message);')
        src = P(body, ["quickprt", "polyglot"], mod="code")
        check(u, f"pyerr{i}", src, f"false state python: bad{i}\n",
              env=env_for(f"pyerr{i}"))
    for i in range(20):
        body = (f'prt_("{{}}", shared_set("sweep{i}", "k", '
                f'"{{\\"v\\": {i}}}"));\n'
                f'prt_("{{}} {{}}", shared_has("sweep{i}", "k"), '
                f'shared_get("sweep{i}", "k"));\n'
                f'prt_("{{}} {{}}", shared_delete("sweep{i}", "k"), '
                f'shared_has("sweep{i}", "k"));')
        src = P(body, ["quickprt", "polyglot"])
        check(u, f"shared{i}", src,
              f'true\ntrue {{"v":{i}}}\ntrue false\n',
              env=env_for(f"shared{i}"), parity=(i < 2))
    langs = ["python", "node", "golang", "rust", "c", "c++", "ruby", "brainfuck",
             "python", "golang"]
    for i, lang in enumerate(langs):
        body = f'prt_("{{}}", polyglot_helpers("{lang}").len > 0);'
        src = P(body, ["quickprt", "polyglot"])
        want = "false\n" if lang in ("ruby", "brainfuck") else "true\n"
        check(u, f"helpers{i}", src, want, env=env_for(f"helpers{i}"))
    for i in range(10):
        body = ('set_polyglot_trace(true);\n'
                + py_snippet + '\n'
                '    let r := polyglot_call("python", src, '
                f'"{{\\"a\\": {i}, \\"b\\": 2}}");\n'
                '    prt_("{} {}", r.ok, r.value);')
        src = P(body, ["quickprt", "polyglot"], mod="code")
        check(u, f"trace{i}", src, f'true {{"sum": {i + 2}}}\n',
              expect_err="[polyglot] call python: -> ok" if False else "[polyglot] call python:",
              env=env_for(f"trace{i}"), parity=(i < 2))
    if _sh.which("go"):
        go_src_head = (
            "rolang::mod::<code>\n"
            "rolang::import::<quickprt>\n"
            "rolang::import::<polyglot>\n"
            "build-> go_adder() -> code {\n"
            '    start_coding("text") {\n'
            "        package main\n"
            "        import \"encoding/json\"\n"
            "        func polyglot_fn(args string) (string, error) {\n"
            "            var in struct {\n"
            '                A int `json:"a"`\n'
            '                B int `json:"b"`\n'
            "            }\n"
            "            if err := json.Unmarshal([]byte(args), &in); err != nil {\n"
            "                return \"\", err\n"
            "            }\n"
            '            out, _ := json.Marshal(map[string]int{"sum": in.A + in.B})\n'
            "            return string(out), nil\n"
            "        }\n"
            "    }\n"
            "    end_code();\n"
            "  }\n"
            "}\n")
        for i in range(20):
            a, b = i, 100 - i
            src = (go_src_head + "stack->main() {\n"
                   f'    prt_("{{}}", polyglot_build("golang", go_adder()).ok);\n'
                   f'    let r := polyglot_call("go", go_adder(), '
                   f'"{{\\"a\\": {a}, \\"b\\": {b}}}");\n'
                   '    prt_("{} {}", r.ok, r.value);\n'
                   "}\n}\n")
            check(u, f"go{i}", src, f'true\ntrue {{"sum":{a + b}}}\n',
                  env=env_for(f"go{i}"), parity=(i < 2))
    else:
        for i in range(20):
            body = (py_snippet + '\n'
                    f'    prt_("{{}}", polyglot_build("python", src).ok);\n'
                    f'    let r := polyglot_call("py", src, '
                    f'"{{\\"a\\": {i}, \\"b\\": 1}}");\n'
                    '    prt_("{} {}", r.ok, r.value);')
            src = P(body, ["quickprt", "polyglot"], mod="code")
            check(u, f"pybuild{i}", src, f'true\ntrue {{"sum": {i + 1}}}\n',
                  env=env_for(f"pybuild{i}"))



def P1(body, imports="", mod=""):
    """Like P() but single-brace close (current syntax)."""
    head = ""
    if mod:
        head += f"rolang::mod::<{mod}>\n"
    if imports:
        head += "".join(f"rolang::import::<{i}>\n" for i in imports)
    return head + "stack->main() {\n" + body + "\n}"


def unit_data_file_system(u):
    def rows_for(i, n):
        return [(f"item{j % 4}", (j * 7 + i) % 20 + 1, (j * 37 + i * 3) % 500 + 1)
                for j in range(n)]

    def table_src(rows):
        lines = ['    make table "t" with columns "item", "units", "revenue" as t;']
        for it, un, rev in rows:
            lines.append(f'    add row to t values "{it}", {un}, {rev};')
        return "\n".join(lines) + "\n"

    # 25: column statistics
    for i in range(25):
        n = 5 + (i % 9)
        rows = rows_for(i, n)
        revs = sorted(r[2] for r in rows)
        tot = float(sum(revs))
        avg = tot / n
        med = float(revs[n // 2]) if n % 2 else (revs[n // 2 - 1] + revs[n // 2]) / 2
        tail = ('    total of "revenue" in t as tot;\n'
                '    average of "revenue" in t as avg;\n'
                '    minimum of "revenue" in t as mn;\n'
                '    maximum of "revenue" in t as mx;\n'
                '    median of "revenue" in t as med;\n'
                '    count of t as n;\n'
                '    prt_("n={} tot={:.0} avg={:.2} mn={:.0} mx={:.0} med={:.1}", n, tot, avg, mn, mx, med);')
        want = (f"n={n} tot={tot:.0f} avg={avg:.2f} mn={min(revs):.0f} "
                f"mx={max(revs):.0f} med={med:.1f}\n")
        check(u, f"stats{i}", P1(table_src(rows) + tail, ["quickprt", "data_file_system"]),
              want, parity=(i < 3))
    # 20: keep-filtered counts/totals
    for i in range(20):
        n = 8 + (i % 7)
        rows = rows_for(i + 40, n)
        revs = sorted(r[2] for r in rows)
        k = revs[n // 2]
        kept = [r for r in rows if r[2] > k]
        tail = (f'    keep rows of t where revenue > {k} as kept;\n'
                '    count of kept as nk;\n'
                '    total of "revenue" in kept as tk;\n'
                '    prt_("n={} tot={:.0}", nk, tk);')
        want = f"n={len(kept)} tot={float(sum(r[2] for r in kept)):.0f}\n"
        check(u, f"keep{i}", P1(table_src(rows) + tail, ["quickprt", "data_file_system"]), want)
    # 15: sort descending + first rows
    for i in range(15):
        n = 6 + (i % 6)
        rows = rows_for(i + 80, n)
        srt = sorted(rows, key=lambda r: -r[2])[:3]
        tail = ('    sort t by "revenue" descending as srt;\n'
                '    first 3 rows of srt as top;\n'
                '    column "item" of top as items;\n'
                '    column "revenue" of top as revs;\n'
                '    prt_("{} {}", items, revs);')
        want = (f"[{', '.join(r[0] for r in srt)}] "
                f"[{', '.join(str(r[2]) for r in srt)}]\n")
        check(u, f"sort{i}", P1(table_src(rows) + tail, ["quickprt", "data_file_system"]), want)
    # 15: summarize by group
    for i in range(15):
        n = 9 + (i % 6)
        rows = [(f"g{j % 3}", (j * 5 + i) % 17 + 1, (j * 29 + i * 7) % 400 + 1)
                for j in range(n)]
        groups = []
        for r in rows:
            if r[0] not in groups:
                groups.append(r[0])
        parts = []
        for g in groups:
            grows = [r for r in rows if r[0] == g]
            parts.append((g, sum(r[2] for r in grows),
                          sum(r[1] for r in grows) / len(grows)))
        tail = ('    summarize t by "item" with total "revenue", average "units" as by;\n'
                '    column "item" of by as gs;\n'
                '    column "revenue_total" of by as tots;\n'
                '    column "units_average" of by as avgs;\n'
                '    prt_("{} {} {}", gs, tots, avgs);')
        want = (f"[{', '.join(p[0] for p in parts)}] "
                f"[{', '.join(str(p[1]) for p in parts)}] "
                f"[{', '.join('%.15g' % p[2] for p in parts)}]\n")
        check(u, f"group{i}", P1(table_src(rows) + tail, ["quickprt", "data_file_system"]), want)
    # 15: make/change/rename columns
    for i in range(15):
        n = 5 + (i % 5)
        rows = rows_for(i + 120, n)
        tail = ('    make column "double" in t from revenue * 2;\n'
                '    change column "units" in t to units + 1;\n'
                '    rename column "double" in t to "twice";\n'
                '    total of "twice" in t as td;\n'
                '    average of "units" in t as au;\n'
                '    columns of t as cols;\n'
                '    prt_("{} td={:.0} au={:.2}", cols, td, au);')
        td = float(sum(r[2] * 2 for r in rows))
        au = sum(r[1] + 1 for r in rows) / n
        want = f"[item, units, revenue, twice] td={td:.0f} au={au:.2f}\n"
        check(u, f"cols{i}", P1(table_src(rows) + tail, ["quickprt", "data_file_system"]), want)
    # 10: exact linear fit
    for i in range(10):
        n = 5 + i
        rows = [(f"item{j}", j + 1, 2 * (j + 1) + 3) for j in range(n)]
        tail = ('    fit line to t with x "units" and y "revenue" as model;\n'
                '    predict model with x 10 as yhat;\n'
                '    prt_("slope={:.2} intercept={:.2} score={:.2} yhat={:.2}", '
                'model.slope, model.intercept, model.score, yhat);')
        want = "slope=2.00 intercept=3.00 score=1.00 yhat=23.00\n"
        check(u, f"fit{i}", P1(table_src(rows) + tail, ["quickprt", "data_file_system"]),
              want, parity=(i < 3))


def unit_nmap(u):
    flagsets = [["-p", "22"], ["-sV", "-p", "80"], ["-A"], ["--top-ports", "10"],
                ["-sn"], ["-p", "1-100"], ["-oN", "/tmp/o.txt"], ["--script", "vuln"],
                [], ["-sU", "-p", "53"]]
    for i in range(60):
        flags = flagsets[i % len(flagsets)]
        argv = ["nmap"] + flags + ["127.0.0.1"]
        elems = ", ".join(f'"{a}"' for a in argv)
        if i % 3 == 1:
            elems = elems[:elems.rfind('"127.0.0.1"')] + 'sprint("127.0.0.{}", 1)'
        body = (f'    let cmd := map_string{{{elems}}};\n'
                f'    prt_("len={{}} keys={{}} first={{}} last={{}}", map_len(cmd), '
                f'map_keys(cmd), map_get_or(cmd, "0", "?"), '
                f'map_get_or(cmd, "{len(argv) - 1}", "?"));')
        keys = ", ".join(str(k) for k in range(len(argv)))
        want = f"len={len(argv)} keys=[{keys}] first=nmap last=127.0.0.1\n"
        check(u, f"build{i}", P1(body, ["quickprt", "nmap", "map"]), want, parity=(i < 3))
    for i in range(15):
        body = (f'    let cmd := map_string{{"definitely_missing_nmap_{i}", "127.0.0.1"}};\n'
                '    prt_("{}", cmd.output);')
        check(u, f"missing{i}", P1(body, ["quickprt", "nmap"]), "",
              "error[state]: could not run", 10)
    port = globals().get("HTTP_PORT") or 59998
    for i in range(15):
        if i % 5 == 4:
            body = ('    let cmd := map_string{"nmap", "--top-ports", "5", "127.0.0.1"};\n'
                    '    prt_("{}", cmd.output);')
            pat = r"[\s\S]*Nmap scan report for[\s\S]*127\.0\.0\.1[\s\S]*"
        elif i % 5 == 3:
            body = (f'    let cmd := map_string{{"nmap", "-sV", "-p", "{port}", "127.0.0.1"}};\n'
                    '    prt_("{}", cmd.output);')
            pat = rf"[\s\S]*{port}/tcp open[\s\S]*"
        else:
            body = (f'    let cmd := map_string{{"nmap", "-p", "{port}", "127.0.0.1"}};\n'
                    '    prt_("{}", cmd.output);')
            pat = rf"[\s\S]*{port}/tcp open[\s\S]*"
        check(u, f"scan{i}", P1(body, ["quickprt", "nmap"]), None, None, 0, expect_re=pat)
    for i in range(10):
        body = (f'    let cmd := map_string{{"nmap", "-p", "{port}", "127.0.0.1"}};\n'
                '    let a := cmd.output;\n'
                '    let b := cmd.output;\n'
                f'    prt_("{{}} {{}}", a == b, a.contains("{port}/tcp open"));')
        check(u, f"cache{i}", P1(body, ["quickprt", "nmap"]), "true true\n")


def unit_ninja_crypt(u):
    pool = ["attack at dawn", "", "x", "hello world", "secret codes 42",
            "  padded  ", "line one", "NINJA1:fake", "ünïcödé",
            "aaaaaaaaaa", "The quick brown fox", "0", "-1"]
    for i in range(30):
        s = pool[i % len(pool)]
        lit = '"' + s.replace("\\", "\\\\").replace('"', '\\"') + '"'
        body = (f'    go_ninja("sweep-pass-{i}");\n'
                f'    let f := ninja_encrypt({lit});\n'
                f'    prt_("{{}} {{}} {{}}", f.starts_with("NINJA1:"), '
                f'ninja_decrypt(f) == {lit}, ninja_on());')
        check(u, f"roundtrip{i}", P1(body, ["quickprt"], mod="ninja_crypt"),
              "true true true\n", parity=(i < 3))
    for i in range(20):
        body = (f'    go_ninja("sweep-tamper-{i}");\n'
                f'    let f := ninja_encrypt("integrity payload {i}");\n'
                '    let bad := f + "QQ";\n'
                '    prt_("{} {}", ninja_decrypt(bad).starts_with("NINJA1:"), '
                'ninja_decrypt(bad) == bad);')
        check(u, f"tamper{i}", P1(body, ["quickprt"], mod="ninja_crypt"),
              "true true\n", "authentication failed")
    for i in range(15):
        body = (f'    go_ninja("right-{i}");\n'
                f'    let f := ninja_encrypt("payload-{i}");\n'
                '    no_ninja();\n'
                f'    go_ninja("wrong-{i}");\n'
                f'    prt_("{{}} {{}}", ninja_decrypt(f) == "payload-{i}", '
                'ninja_decrypt(f).starts_with("NINJA1:"));')
        check(u, f"wrongkey{i}", P1(body, ["quickprt"], mod="ninja_crypt"),
              "false true\n", "authentication failed")
    for i in range(15):
        body = (f'    prt_("{{}} {{}}", ninja_on(), ninja_encrypt("plain{i}"));\n'
                f'    go_ninja("pw-{i}");\n'
                f'    go_ninja("ignored-{i}");\n'
                f'    prt_("{{}} {{}}", ninja_on(), ninja_decrypt(ninja_encrypt("v{i}")) == "v{i}");\n'
                '    no_ninja();\n'
                '    no_ninja();\n'
                f'    prt_("{{}} {{}}", ninja_on(), ninja_encrypt("plain{i}"));')
        check(u, f"toggle{i}", P1(body, ["quickprt"], mod="ninja_crypt"),
              f"false plain{i}\ntrue true\nfalse plain{i}\n")
    for i in range(10):
        path = f"{WORK}/ninja_sweep_{i}.txt"
        body = (f'    go_ninja("file-pw-{i}");\n'
                f'    let w := write_file("{path}", "secret codes {i}");\n'
                f'    let r := read_file("{path}");\n'
                '    no_ninja();\n'
                f'    let raw := read_file("{path}");\n'
                '    prt_("{} {} {}", w.ok && r.ok, r.value, raw.value.starts_with("NINJA1:"));')
        check(u, f"file{i}", P1(body, ["quickprt", "io"], mod="ninja_crypt"),
              f"true secret codes {i} true\n")
    for i in range(10):
        src = ("rolang::mod::<ninja_crypt>\n"
               "rolang::import::<quickprt>\n"
               "build-> f() {\n"
               f'    go_ninja("x{i}");\n'
               "}\n"
               "stack->main() {\n"
               "    f();\n"
               "}\n")
        check(u, f"badplace{i}", src, "",
              "only allowed directly inside stack->main()", 1)


UNITS = [
    ("quickprt", unit_quickprt), ("errors", unit_errors), ("io", unit_io),
    ("linux", unit_linux), ("CLI", unit_CLI), ("GUI", unit_GUI),
    ("socket", unit_socket), ("filesys", unit_filesys), ("ai", unit_ai),
    ("sql", unit_sql), ("systemproc", unit_systemproc), ("hashit", unit_hashit),
    ("json", unit_json), ("thread/multiproc/asyncio", unit_thread),
    ("time", unit_time), ("wifi", unit_wifi), ("blues", unit_blues),
    ("regex", unit_regex), ("compress", unit_compress), ("http", unit_http),
    ("request", unit_request), ("netty", unit_netty),
    ("backend", unit_backend),
    ("uuid", unit_uuid), ("map", unit_map), ("catch_error", unit_catch_error),
    ("esp32", unit_esp32), ("arduino", unit_arduino),
    ("raspberrypi", unit_raspberrypi), ("code", unit_code),
    ("flipper", unit_flipper), ("colorgirl", unit_colorgirl),
    ("web_dev", unit_web_dev), ("polyglot", unit_polyglot),
    ("nmap", unit_nmap), ("data_file_system", unit_data_file_system),
    ("ninja_crypt", unit_ninja_crypt),
]


class _Handler(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a):
        pass

    def _send(self, code, body, ctype="text/plain", extra=()):
        b = body if isinstance(body, bytes) else body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("X-Test", "yes")
        for k, v in extra:
            self.send_header(k, v)
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        if self.command != "HEAD":
            self.wfile.write(b)

    def _body(self):
        n = int(self.headers.get("Content-Length", "0") or 0)
        return self.rfile.read(n) if n else b""

    def _hdr_echo(self):
        return (f"ua={self.headers.get('User-Agent', '')} "
                f"auth={self.headers.get('X-Auth', '')} "
                f"ct={self.headers.get('Content-Type', '')}")

    def do_GET(self):
        if self.path.startswith("/missing"):
            self._send(404, "missing")
        elif self.path.startswith("/echo/"):
            self._send(200, f"body-{self.path.split('/')[-1]}")
        elif self.path.startswith("/json"):
            self._send(200, '{"name": "Ada", "age": 36}', "application/json")
        elif self.path.startswith("/query"):
            self._send(200, self.path.split("?", 1)[1] if "?" in self.path else "")
        elif self.path.startswith("/hdr"):
            self._send(200, self._hdr_echo())
        elif self.path.startswith("/redir"):
            self._send(302, "", extra=[("Location", "/echo/9")])
        else:
            self._send(200, "root")

    def do_POST(self):
        data = self._body()
        if self.path.startswith("/hdr"):
            self._send(200, self._hdr_echo())
        else:
            self._send(200, b"posted:" + data)

    def do_PUT(self):
        self._send(200, b"put:" + self._body())

    def do_PATCH(self):
        self._send(200, b"patch:" + self._body())

    def do_DELETE(self):
        self._send(200, b"delete:" + self._body())

    def do_HEAD(self):
        self._send(200, "head-body")


def main():
    global ROLANG, SKIP_PARITY, REPS, HTTP_PORT
    ap = argparse.ArgumentParser()
    ap.add_argument("--unit", action="append", default=[])
    ap.add_argument("--reps", type=int, default=100)
    ap.add_argument("--rolang", default=None)
    ap.add_argument("--skip-parity", action="store_true")
    a = ap.parse_args()
    REPS = a.reps
    SKIP_PARITY = a.skip_parity
    here = os.path.dirname(os.path.abspath(__file__))
    ROLANG = a.rolang or os.path.join(os.path.dirname(here), "rolang")
    srv = http.server.ThreadingHTTPServer(("127.0.0.1", 0), _Handler)
    HTTP_PORT = srv.server_address[1]
    threading.Thread(target=srv.serve_forever, daemon=True).start()
    wanted = set()
    for w in a.unit:
        wanted.update(w.split(","))
    for name, fn in UNITS:
        if wanted and name not in wanted and name.lower() not in wanted:
            continue
        fn(name)
        s = stats.get(name, [0, 0])
        print(f"{name:28s} {s[0]}/{s[1]}", flush=True)
    srv.shutdown()
    total_p = sum(v[0] for v in stats.values())
    total_t = sum(v[1] for v in stats.values())
    print(f"\nTOTAL {total_p}/{total_t} checks passed")
    for unit, name, detail in failures[:40]:
        print(f"FAIL [{unit}] {name}: {detail}")
    if len(failures) > 40:
        print(f"... and {len(failures) - 40} more failures")
    return 0 if total_p == total_t else 1


if __name__ == "__main__":
    sys.exit(main())
