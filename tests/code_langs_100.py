#!/usr/bin/env python3
"""The code mod against EVERY language: 100 different programs each.

For every language with a real toolchain on this machine the suite
generates 100 unique programs, then checks them three ways:

  direct        the language's own toolchain runs the snippet
  rolang run    the same snippet through the code mod (interpreter)
  rolang native one compiled RoLang program with all 100 blocks

The direct run is also the speed baseline: RoLang's time is compared
with running each language "by itself". Compiled languages are cached
by content hash, so a second native run skips every compile - that is
the warm number.

Capture-only languages (html, css, javascript, json, xml, yaml, toml,
markdown, sql) have no toolchain: the suite checks that all 100 blocks
round-trip through end_code() exactly, in both the interpreter and a
compiled binary.

Safety checks assert that foreign code never reaches a shell, that a
hostile language name cannot escape the temp directory, that a TMPDIR
with spaces and quotes still works (no shell), and that the compile
cache is a private directory under the user's cache home.

Run from the repo root: python3 tests/code_langs_100.py
"""
import os
import shutil
import subprocess
import sys
import tempfile
import time

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
RL = os.environ.get("ROLANG_BIN") or os.path.join(ROOT, "rolang")
WORK = tempfile.mkdtemp(prefix="code_langs_100_", dir="/tmp/opencode")

N = 100


def _java_bin():
    base = os.path.expanduser("~/.local/share/mise/installs/java")
    if not os.path.isdir(base):
        return None
    for d in sorted(os.listdir(base)):
        p = os.path.join(base, d, "bin")
        if os.access(os.path.join(p, "java"), os.X_OK):
            return p
    return None


# PATH for everything this suite spawns (Java is a mise install here).
ENV = dict(os.environ)
_jb = _java_bin()
if _jb:
    ENV["PATH"] = _jb + os.pathsep + ENV.get("PATH", "")


# ---------------------------------------------------------------- snippets
# Each entry: (snippet(i), expected stdout, direct argv builder)
def S(name, ext, code, direct):
    return dict(name=name, ext=ext, code=code, direct=direct)


EXEC = [
    S("python", "py", lambda i: f'a = {i}\nprint("python", a * 3 + 1)',
      lambda p, b: [["python3", p]]),
    S("c", "c",
      lambda i: ('#include <stdio.h>\n'
                 'int main(void) {\n'
                 f'    int a = {i};\n'
                 '    printf("c %d\\n", a * 3 + 1);\n'
                 '    return 0;\n'
                 '}'),
      lambda p, b: [["cc", "-O2", "-o", b, p, "-lm"], [b]]),
    S("c++", "cpp",
      lambda i: ('#include <iostream>\n'
                 'int main() {\n'
                 f'    int a = {i};\n'
                 '    std::cout << "c++ " << (a * 3 + 1) << std::endl;\n'
                 '    return 0;\n'
                 '}'),
      lambda p, b: [["c++", "-O2", "-std=c++17", "-o", b, p], [b]]),
    S("rust", "rs",
      lambda i: ('fn main() {\n'
                 f'    let a: i64 = {i};\n'
                 '    println!("rust {}", a * 3 + 1);\n'
                 '}'),
      lambda p, b: [["rustc", "-O", "-o", b, p], [b]]),
    S("golang", "go",
      lambda i: ('package main\n\nimport "fmt"\n\n'
                 'func main() {\n'
                 f'    a := {i}\n'
                 '    fmt.Println("golang", a*3+1)\n'
                 '}'),
      lambda p, b: [["go", "build", "-o", b, p], [b]]),
    S("ruby", "rb", lambda i: f'a = {i}\nputs "ruby #{{a * 3 + 1}}"',
      lambda p, b: [["ruby", p]]),
    S("perl", "pl", lambda i: f'my $a = {i};\nprint "perl ", $a * 3 + 1, "\\n";',
      lambda p, b: [["perl", p]]),
    S("lua", "lua", lambda i: f'local a = {i}\nprint("lua " .. (a * 3 + 1))',
      lambda p, b: [["lua", p]]),
    S("node", "js", lambda i: f'const a = {i};\nconsole.log("node", a * 3 + 1);',
      lambda p, b: [["node", p]]),
    S("typescript", "ts",
      lambda i: f'const a: number = {i};\nconsole.log("typescript", a * 3 + 1);',
      lambda p, b: [["node", p]]),
    S("bash", "sh", lambda i: f'a={i}\necho "bash $((a * 3 + 1))"',
      lambda p, b: [["bash", p]]),
    S("awk", "awk", lambda i: f'BEGIN {{\n    a = {i}\n    print "awk", a * 3 + 1\n}}',
      lambda p, b: [["awk", "-f", p]]),
    S("guile", "scm",
      lambda i: (f'(let ((a {i}))\n'
                 '  (display "guile ")\n'
                 '  (display (+ (* a 3) 1))\n'
                 '  (newline))'),
      lambda p, b: [["guile", "--no-auto-compile", p]]),
    S("java", "java",
      lambda i: ('public class T {\n'
                 '    public static void main(String[] args) {\n'
                 f'        int a = {i};\n'
                 '        System.out.println("java " + (a * 3 + 1));\n'
                 '    }\n'
                 '}'),
      lambda p, b: [["java", p]]),
]

CAPTURE = [
    S("html", "html", lambda i: f'<section id="s{i}"><p>item {i}</p></section>', None),
    S("css", "css", lambda i: f'.card-{i} {{ width: {i}px; color: #0a0b0c; }}', None),
    S("javascript", "js",
      lambda i: f'const value{i} = {i};\nconsole.log("js", value{i});', None),
    S("json", "json", lambda i: '{"id": %d, "name": "item-%d"}' % (i, i), None),
    S("xml", "xml", lambda i: f'<item id="{i}">value</item>', None),
    S("yaml", "yaml", lambda i: f'id: {i}\nname: item-{i}', None),
    S("toml", "toml", lambda i: f'id = {i}\nname = "item-{i}"', None),
    S("markdown", "md", lambda i: f'# Item {i}\n\nSome *text* for {i}.', None),
    S("sql", "sql", lambda i: f"SELECT {i} AS id, 'item-{i}' AS name;", None),
]

UNAVAILABLE = {
    "c#": "no .NET SDK on this machine (dotnet runtime only)",
}


# ---------------------------------------------------------------- helpers
def run(cmd, cwd, env=None, timeout=180, inp=None):
    e = dict(ENV)
    if env:
        e.update(env)
    try:
        return subprocess.run(cmd, capture_output=True, text=True, cwd=cwd,
                              env=e, input=inp, timeout=timeout)
    except subprocess.TimeoutExpired as ex:
        out = ex.stdout or ""
        if isinstance(out, bytes):
            out = out.decode(errors="replace")
        return subprocess.CompletedProcess(cmd, -99, out, f"TIMEOUT after {timeout}s")


def indent(code, n=8):
    pad = " " * n
    return "\n".join(pad + line if line.strip() else "" for line in code.split("\n"))


def exec_program(lang, code, capture=False):
    """One RoLang program for one snippet."""
    body = indent(code)
    if capture:
        return ('rolang::mod::<code>\n'
                'rolang::import::<quickprt>\n'
                'build-> get() -> code {\n'
                f'    start_coding("{lang}") {{\n{body}\n    }}\n'
                '    end_code();\n'
                '  }\n'
                '}\n'
                'stack->main() {\n'
                '    let c := get();\n'
                '    prt_("{}", c);\n'
                '  }\n'
                '}\n')
    return ('rolang::mod::<code>\n'
            'stack->main() {\n'
            f'    start_coding("{lang}") {{\n{body}\n    }}\n'
            '    end_code();\n'
            '  }\n'
            '}\n')


def grouped_program(lang, codes, capture=False):
    if not capture:
        blocks = "".join(
            f'    start_coding("{lang}") {{\n{indent(c)}\n    }}\n' for c in codes)
        return ('rolang::mod::<code>\n'
                'stack->main() {\n' + blocks +
                '    end_code();\n'
                '  }\n'
                '}\n')
    fns, calls = [], []
    for i, c in enumerate(codes):
        fns.append(f'build-> g{i}() -> code {{\n'
                   f'    start_coding("{lang}") {{\n{indent(c)}\n    }}\n'
                   '    end_code();\n'
                   '  }\n'
                   '}\n')
        calls.append(f'    prt_("{{}}", g{i}());\n')
    return ('rolang::mod::<code>\n'
            'rolang::import::<quickprt>\n' + "".join(fns) +
            'stack->main() {\n' + "".join(calls) + '  }\n}\n')


def captured_expected(code):
    """What code_dedent_block produces: common indent stripped, one
    trailing newline per line, no leading/trailing blank lines."""
    lines = code.split("\n")
    while lines and not lines[0].strip():
        lines.pop(0)
    while lines and not lines[-1].strip():
        lines.pop()
    ind = min((len(l) - len(l.lstrip()) for l in lines if l.strip()), default=0)
    return "".join(l[ind:] + "\n" for l in lines)


# ---------------------------------------------------------------- per language
def test_language(spec):
    name = spec["name"]
    d = os.path.join(WORK, name.replace("+", "p").replace("#", "s"))
    os.makedirs(d, exist_ok=True)
    capture = spec["direct"] is None
    results = []
    direct_total = interp_total = 0.0
    expected_all = []
    snippets = []

    for i in range(1, N + 1):
        code = spec["code"](i)
        snippets.append(code)
        if capture:
            # prt_ adds the final newline; the captured value already
            # ends each of its lines with one.
            expected = captured_expected(code) + "\n"
        else:
            expected = None

        # ---- direct baseline
        if not capture:
            path = os.path.join(d, f"prog.{spec['ext']}")
            bindir = os.path.join(d, "prog.bin")
            with open(path, "w") as fh:
                fh.write(code + "\n")
            t0 = time.monotonic()
            ok = True
            out = err = ""
            for cmd in spec["direct"](path, bindir):
                r = run(cmd, d)
                if r.returncode != 0:
                    ok = False
                    out, err = r.stdout, r.stderr
                    break
                out, err = r.stdout, r.stderr
            direct_total += time.monotonic() - t0
            if not ok:
                results.append((i, f"direct failed: {err[:200]}"))
                continue
            expected = out
        expected_all.append(expected)

        # ---- rolang interpreter, one program per snippet
        main = os.path.join(d, f"case_{i:03d}.ro")
        with open(main, "w") as fh:
            fh.write(exec_program(name, code, capture))
        t0 = time.monotonic()
        r = run([RL, "run", main], d)
        interp_total += time.monotonic() - t0
        if r.returncode != 0 or r.stdout != expected:
            results.append((i, f"rolang run: exit {r.returncode} "
                               f"out={r.stdout[:120]!r} want={expected[:120]!r} "
                               f"err={r.stderr[:150]!r}"))
            continue
        results.append((i, None))

    # ---- compiled parity: one native program with all 100 blocks
    native_cold = native_warm = None
    native_note = ""
    grouped = os.path.join(d, "all.ro")
    with open(grouped, "w") as fh:
        fh.write(grouped_program(name, snippets, capture))
    binary = os.path.join(d, "all.bin")
    cc = run([RL, "compile", grouped, "-o", binary], d)
    if cc.returncode != 0:
        native_note = "compile failed: " + (cc.stdout + cc.stderr)[:300]
    else:
        want = "".join(expected_all)
        t0 = time.monotonic()
        r1 = run([binary], d)
        native_cold = time.monotonic() - t0
        if r1.returncode != 0 or r1.stdout != want:
            native_note = (f"native cold: exit {r1.returncode} "
                           f"out={r1.stdout[:120]!r} want={want[:120]!r} "
                           f"err={r1.stderr[:150]!r}")
        else:
            # Warm timing: the second run should be all cache hits. A
            # loaded machine can make a child fail to start, so retry
            # twice before calling the output wrong.
            for _ in range(3):
                t0 = time.monotonic()
                r2 = run([binary], d)
                dt = time.monotonic() - t0
                native_warm = dt if native_warm is None else min(native_warm, dt)
                if r2.returncode == 0 and r2.stdout == want:
                    break
            else:
                native_note = "native warm output differs after 3 runs"

    passed = sum(1 for _, p in results if p is None)
    failures = [(i, p) for i, p in results if p]
    return dict(name=name, passed=passed, failures=failures,
                direct=direct_total, interp=interp_total,
                cold=native_cold, warm=native_warm, note=native_note,
                capture=capture)


# ---------------------------------------------------------------- safety
def safety_checks():
    problems = []
    d = os.path.join(WORK, "safety")
    os.makedirs(d, exist_ok=True)
    marker = os.path.join(d, "pwned")

    # 1. Shell metacharacters in foreign code must stay data.
    cases = [
        ("python", f'print("$(touch {marker})")', f"$(touch {marker})\n"),
        ("ruby", f"puts '$(touch {marker})'", f"$(touch {marker})\n"),
        ("bash", f"echo '$(touch {marker})'", f"$(touch {marker})\n"),
        ("perl", f'print \'$(touch {marker})\', "\\n";', f"$(touch {marker})\n"),
    ]
    for lang, code, want in cases:
        main = os.path.join(d, f"quotes_{lang}.ro")
        with open(main, "w") as fh:
            fh.write(exec_program(lang, code))
        r = run([RL, "run", main], d)
        if r.returncode != 0 or r.stdout != want:
            problems.append(f"{lang}: metachar code not passed through literally: "
                            f"exit={r.returncode} out={r.stdout!r} err={r.stderr[:100]!r}")
        if os.path.exists(marker):
            problems.append(f"{lang}: shell injection created {marker}")
            os.unlink(marker)

    # 2. A hostile language name is sanitized and cannot escape.
    weird = f'../../evil; touch {marker}'
    main = os.path.join(d, "weird_lang.ro")
    with open(main, "w") as fh:
        fh.write(exec_program(weird, "just text", capture=True))
    r = run([RL, "run", main], d)
    if r.returncode != 0:
        problems.append(f"hostile language name failed: exit={r.returncode} {r.stderr[:150]!r}")
    if os.path.exists(marker):
        problems.append("hostile language name escaped the temp dir")
        os.unlink(marker)

    # 3. TMPDIR with spaces and a quote: argv execution must not care.
    odd = os.path.join(d, "odd tmp 'dir")
    os.makedirs(odd, exist_ok=True)
    main = os.path.join(d, "odd_tmpdir.ro")
    with open(main, "w") as fh:
        fh.write(exec_program("python", 'print("odd tmpdir ok")'))
    r = run([RL, "run", main], d, env={"TMPDIR": odd})
    if r.returncode != 0 or r.stdout != "odd tmpdir ok\n":
        problems.append(f"TMPDIR with spaces/quotes broke: exit={r.returncode} "
                        f"out={r.stdout!r} err={r.stderr[:150]!r}")

    # 4. The compile cache is private and under the user's cache home.
    cdir = os.path.join(ENV.get("XDG_CACHE_HOME") or os.path.expanduser("~/.cache"),
                        "rolang_code_cache")
    main = os.path.join(d, "cachecheck.ro")
    with open(main, "w") as fh:
        fh.write(exec_program("c", 'int main(void) { return 0; }'))
    run([RL, "run", main], d)
    if not os.path.isdir(cdir):
        problems.append(f"compile cache {cdir} was not created")
    else:
        mode = os.stat(cdir).st_mode & 0o777
        if mode & 0o077:
            problems.append(f"compile cache {cdir} is not private (mode {mode:o})")

    # 5. No leftover temp dirs from the runs above.
    left = [p for p in os.listdir("/tmp/opencode") if p.startswith("rolang_code_")]
    if left:
        problems.append(f"temp dirs left behind: {left[:5]}")
    return problems


# ---------------------------------------------------------------- main
def main():
    if not os.access(RL, os.X_OK):
        print(f"rolang binary not found: {RL}")
        return 2
    print(f"rolang: {RL}")
    print(f"work:   {WORK}\n")
    want = set(sys.argv[1:])
    specs = [s for s in EXEC + CAPTURE if not want or s["name"] in want]
    rows = []
    total_pass = total_tests = 0
    any_fail = False
    for spec in specs:
        res = test_language(spec)
        rows.append(res)
        total_pass += res["passed"]
        total_tests += N
        status = "PASS" if res["passed"] == N and not res["note"] else "FAIL"
        if status == "FAIL":
            any_fail = True
        extra = ""
        if not res["capture"] and res["direct"] > 0:
            extra = (f" direct={res['direct']:.2f}s rolang={res['interp']:.2f}s "
                     f"({res['interp'] / res['direct']:.2f}x)")
            if res["cold"] is not None:
                extra += (f" native cold={res['cold']:.2f}s warm={res['warm']:.2f}s"
                          f" (warm {res['direct'] / max(res['warm'], 1e-9):.1f}x vs direct)")
        print(f"{status} {res['name']:<11} {res['passed']:3d}/{N}{extra}")
        for i, p in res["failures"][:3]:
            print(f"     ! case {i}: {p}")
        if res["note"]:
            print(f"     ! native: {res['note']}")
    for name, why in UNAVAILABLE.items():
        if not want or name in want:
            print(f"SKIP {name:<11} {why}")
    print(f"\ncode mod: {total_pass}/{total_tests} programs passed "
          f"({len(rows)} languages x {N})")
    print("\nsafety checks:")
    problems = safety_checks()
    if problems:
        any_fail = True
        for p in problems:
            print("  FAIL", p)
    else:
        print("  PASS  shell metachars are data, hostile names are sanitized, "
              "odd TMPDIR works, cache is private, no temp leftovers")
    if any_fail:
        print("\nfailed languages:", ", ".join(r["name"] for r in rows
                                               if r["passed"] != N or r["note"]))
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
