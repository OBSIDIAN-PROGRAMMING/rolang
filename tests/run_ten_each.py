#!/usr/bin/env python3
"""Ten programs for every import and mod, checked for exact
interpreter/native parity (stdout, stderr, exit code) and timed.

Run from the repo root:  python3 tests/run_ten_each.py
GUI cases run headless and AI cases against the built-in simulator
(ROLANG_GUI_HEADLESS=1 / ROLANG_AI_SIM=1 are set for every case), so
the whole tour is deterministic and needs no display or server.
Cases needing a missing foreign toolchain (go/rustc/dotnet/c++)
are reported as SKIP instead of failing.
"""
import os
import shutil
import socket
import subprocess
import sys
import tempfile
import time
from concurrent.futures import ThreadPoolExecutor

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
BIN = os.environ.get("ROLANG_BIN") or os.path.join(ROOT, "rolang")

CASES = []


def add(area, name, src, args=None, stdin="", tool=None, timeout=30, fake_wireless=False, http_server=False):
    CASES.append({
        "area": area, "name": name, "src": src,
        "args": args or [], "stdin": stdin, "tool": tool,
        "timeout": timeout, "fake_wireless": fake_wireless,
        "http_server": http_server,
    })


def qp(body, extra_imports="", ret=""):
    return (f"{extra_imports}rolang::import::<quickprt>\n"
            f"stack->main(){ret} {{\n{body}\n  }}\n}}\n")


# ---------------------------------------------------------------- quickprt
add("quickprt", "basic", qp('    prt_("hello {} {}", "world", 42);'))
add("quickprt", "no-newline", qp('    prt("a");\n    prt("b");\n    prt_("c");'))
add("quickprt", "floats", qp('    prt_("{:.2} {:.1} {}", 3.14159, 2.5, 0.125);'))
add("quickprt", "padding", qp('    prt_("[{:04}] [{:#x}] [{:x}]", 42, 255, 255);'))
add("quickprt", "bools chars", qp("    prt_(\"{} {} {}\", true, false, 'x');"))
add("quickprt", "expressions", qp('    let a := 20;\n    prt_("sum={} prod={}", a + 1, a * 2);'))
add("quickprt", "stderr", qp('    prt_("out");\n    eprt_("to stderr");\n    prt_("back");'))
add("quickprt", "escapes", qp(r'    prt_("tab\tnewline\nend");'))
add("quickprt", "unicode", qp('    prt_("héllo wörld ☃");'))
add("quickprt", "many args", qp('    prt_("{} {} {} {} {} {}", 1, 2.5, "three", true, \'x\', -7);'))
add("quickprt", "sprint-format", qp(
    '    let s := sprint("n={} s={} f={:.2} hex={:#x}", 42, "hi", 3.14159, 255);\n'
    '    prt_("sprint={}", s);'))
add("quickprt", "sprint-plain", qp(
    '    prt_("got={}", sprint("plain"));'))
add("quickprt", "match-int", qp(
    '    match 2 {\n'
    '        1 => {\n            prt_("one");\n          }\n        }\n'
    '        2 => {\n            prt_("two");\n          }\n        }\n'
    '        _ => {\n            prt_("other");\n          }\n        }\n'
    '      }\n'
    '    }\n'
    '    prt_("after");'))
add("quickprt", "match-binding", qp(
    '    match "go" {\n'
    '        "stop" => {\n            prt_("stop");\n          }\n        }\n'
    '        word => {\n            prt_("word={}", word);\n          }\n        }\n'
    '      }\n'
    '    }'))
add("quickprt", "byte-methods", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    let s := "hello world";\n'
    '    prt_("blen={} at={} find={} slice={}", s.byte_len(), s.byte_at(6), s.find_byte("wor", 0), s.byte_slice(6, 11));\n'
    '  }\n}\n'))
add("quickprt", "bitwise-ops", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    let a: i64 = 60;\n'
    '    prt_("{} {} {} {} {} {}", a & 13, a | 13, a ^ 13, ~a, a << 1, a >> 2);\n'
    '  }\n}\n'))
add("quickprt", "math-builtins", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    prt_("{} {} {} {} {} {}", sqrt(144), pow(3, 4), floor(9.9), ceil(9.1), abs(-7), max(2, 9));\n'
    '  }\n}\n'))
add("quickprt", "array-sort", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    let mut xs: [i64] = [5, 2, 9, 1];\n'
    '    xs.sort();\n'
    '    xs.reverse();\n'
    '    prt_("{} {} {}", xs, xs.contains(9), xs.contains(4));\n'
    '  }\n}\n'))
add("quickprt", "string-repeat", (
    'rolang::import::<quickprt>\n'
    'stack->main() {\n'
    '    prt_("{} {}", "ab".repeat(3), "x".repeat(0).len);\n'
    '  }\n}\n'))
add("quickprt", "const-basic", (
    'rolang::import::<quickprt>\n'
    'const LIMIT: i64 = 3;\n'
    'stack->main() {\n'
    '    prt_("limit={}", LIMIT);\n'
    '  }\n}\n'))

# ---------------------------------------------------------------- errors
add("errors", "warn-state", qp(
    '    eprt_state("careful now");\n    prt_("continued");',
    'rolang::import::<errors>\n'))
add("errors", "warn-file", qp(
    '    eprt_file("missing thing");\n    prt_("still here");',
    'rolang::import::<errors>\n'))
add("errors", "result-ok", qp(
    '    let r := ok(41);\n    prt_("ok={} v={}", r.ok, r.value + 1);',
    'rolang::import::<errors>\n'))
add("errors", "result-err-fields", qp(
    '    let r := err_state("broken");\n'
    '    prt_("ok={} kind={} msg={}", r.ok, r.kind, r.message);',
    'rolang::import::<errors>\n'))
add("errors", "propagate-ok", (
    'rolang::import::<errors>\nrolang::import::<io>\nrolang::import::<quickprt>\n'
    'build-> twice(s: string) -> Result[i64, parse] {\n'
    '    let n := parse_i64(s)?;\n'
    '    return ok(n * 2);\n'
    '  }\n}\n'
    'stack->main() {\n'
    '    let r := twice("21");\n'
    '    prt_("v={}", r.value);\n'
    '  }\n}\n'))
add("errors", "propagate-err", (
    'rolang::import::<errors>\nrolang::import::<io>\nrolang::import::<quickprt>\n'
    'build-> twice(s: string) -> Result[i64, parse] {\n'
    '    let n := parse_i64(s)?;\n'
    '    return ok(n * 2);\n'
    '  }\n}\n'
    'stack->main() -> Result[i64, parse] {\n'
    '    let n := twice("nope")?;\n'
    '    prt_("v={}", n);\n'
    '    return ok(0);\n'
    '  }\n}\n'))
add("errors", "fatal", qp(
    '    eprt_state?("giving up");\n    prt_("unreachable");',
    'rolang::import::<errors>\n'))
add("errors", "branch-on-ok", qp(
    '    let r := err_file("nope");\n'
    '    if r.ok { prt_("good"); }\n'
    '    } else { prt_("bad kind={}", r.kind); }\n'
    '    }',
    'rolang::import::<errors>\n'))
add("errors", "unwrap-ok", qp(
    '    let v := ok("hi").unwrap();\n    prt_("v={}", v);',
    'rolang::import::<errors>\n'))
add("errors", "main-result-err", qp(
    '    return err_range("out of bounds");',
    'rolang::import::<errors>\n', ret=' -> Result[i64, range]'))

# ---------------------------------------------------------------- io
add("io", "write-read", qp(
    '    let w := write_file("note.txt", "hello io");\n'
    '    let rc := read_file("note.txt");\n    let c := rc.value;\n'
    '    prt_("wrote={} read={} len={}", w.ok, c, c.len);',
    'rolang::import::<errors>\nrolang::import::<io>\n'))
add("io", "exists", qp(
    '    let _w := write_file("x.txt", "data");\n'
    '    prt_("{} {}", file_exists("x.txt"), file_exists("missing.txt"));',
    'rolang::import::<io>\n'))
add("io", "parse-i64", qp(
    '    let r := parse_i64("-123");\n'
    '    prt_("ok={} v={}", r.ok, r.value);',
    'rolang::import::<errors>\nrolang::import::<io>\n'))
add("io", "parse-i64-bad", qp(
    '    let r := parse_i64("12x");\n'
    '    prt_("ok={} kind={}", r.ok, r.kind);',
    'rolang::import::<errors>\nrolang::import::<io>\n'))
add("io", "parse-f64", qp(
    '    let r := parse_f64("2.5");\n'
    '    prt_("ok={} v={:.1}", r.ok, r.value);',
    'rolang::import::<errors>\nrolang::import::<io>\n'))
add("io", "readln", qp(
    '    let line := readln();\n    prt_("got={}", line);',
    'rolang::import::<io>\n'), stdin="typed hello\n")
add("io", "readln-two", qp(
    '    let a := readln();\n    let b := readln();\n    prt_("{}+{}", a, b);',
    'rolang::import::<io>\n'), stdin="one\ntwo\n")
add("io", "read-missing", qp(
    '    let r := read_file("nope.txt");\n'
    '    prt_("ok={} kind={}", r.ok, r.kind);',
    'rolang::import::<errors>\nrolang::import::<io>\n'))
add("io", "overwrite", qp(
    '    let _a := write_file("o.txt", "first");\n'
    '    let _b := write_file("o.txt", "second longer");\n'
    '    let rc := read_file("o.txt");\n    let c := rc.value;\n'
    '    prt_("{} len={}", c, c.len);',
    'rolang::import::<errors>\nrolang::import::<io>\n'))
add("io", "empty-file", qp(
    '    let _w := write_file("e.txt", "");\n'
    '    let rc := read_file("e.txt");\n    let c := rc.value;\n'
    '    prt_("len={} empty={}", c.len, c == "");',
    'rolang::import::<errors>\nrolang::import::<io>\n'))

# ---------------------------------------------------------------- linux
add("linux", "run-statement", qp(
    '    run "true";\n    prt_("done");',
    'rolang::import::<linux>\n'))
add("linux", "ex-cmd-true", qp(
    '    ex_cmd("true");\n    prt_("done");',
    'rolang::import::<linux>\n'))
add("linux", "ex-cmd-false-code", qp(
    '    let code := ex_cmd("false");\n    prt_("code={}", code);',
    'rolang::import::<linux>\n'))
add("linux", "ex-cmd-output", qp(
    '    ex_cmd = ["printf", "hi-from-cmd"];\n    prt_(" after");',
    'rolang::import::<linux>\n'))
add("linux", "ex-cmd-shell", qp(
    '    ex_cmd = ["sh", "-c", "printf computed=$((20+22))"];\n    prt_(" done");',
    'rolang::import::<linux>\n'))
add("linux", "exit-code-math", qp(
    '    let a := ex_cmd("exit 3");\n    let b := ex_cmd("exit 0");\n'
    '    prt_("{} {}", a, b);',
    'rolang::import::<linux>\n'))
add("linux", "ex-lang-python", qp(
    '    create_file("s.py");\n    write_file("print(6*7)");\n    close_file;\n'
    '    ex_lang({./s.py});\n    prt_(" ran");',
    'rolang::import::<linux>\nrolang::import::<filesys>\n'))
add("linux", "ex-lang-list", qp(
    '    create_file("t.py");\n    write_file_newline("print(1+2)");\n    close_file;\n'
    '    ex_lang = [{./t.py}];\n    prt_(" ran");',
    'rolang::import::<linux>\nrolang::import::<filesys>\n'))
add("linux", "cmd-and-lang", qp(
    '    create_file("u.py");\n    write_file_newline("print(9)");\n    close_file;\n'
    '    ex_cmd_&_lang = ["printf", "A"];\n'
    '    ex_lang({./u.py});\n'
    '    prt_(" done");',
    'rolang::import::<linux>\nrolang::import::<filesys>\n'))
add("linux", "sh-script", qp(
    '    create_file("run.sh");\n'
    '    write_file_newline("#!/bin/sh");\n'
    '    write_file_newline("printf shell-script-ok");\n'
    '    close_file;\n'
    '    ex_lang({./run.sh});\n    prt_(" done");',
    'rolang::import::<linux>\nrolang::import::<filesys>\n'))
add("linux", "missing-cmd", qp(
    '    let code := ex_cmd("rolang_missing_cmd_xyz");\n'
    '    prt_("code nonzero={}", code != 0);',
    'rolang::import::<linux>\n'))

# ---------------------------------------------------------------- CLI
CLI_HEAD = 'rolang::import::<CLI>\n'


def cli_prog(commands):
    return (CLI_HEAD + 'rolang::import::<quickprt>\nstack->main() {\n'
            '    cli "tool" about "ten tour tool" {\n' + commands +
            '      }\n    }\n  }\n}\n')


add("CLI", "help", cli_prog(
    '        command "go" about "go now" {\n'
    '            prt_("went");\n'
    '          }\n'
    '        }\n'), args=["--help"])
add("CLI", "flag-on", cli_prog(
    '        command "go" about "go now" {\n'
    '            flag "fast" about "go fast"\n'
    '            prt_("fast={}", fast);\n'
    '          }\n'
    '        }\n'), args=["go", "--fast"])
add("CLI", "flag-off", cli_prog(
    '        command "go" about "go now" {\n'
    '            flag "fast" about "go fast"\n'
    '            prt_("fast={}", fast);\n'
    '          }\n'
    '        }\n'), args=["go"])
add("CLI", "option-default", cli_prog(
    '        command "go" about "go now" {\n'
    '            option "env" about "target" default "staging"\n'
    '            prt_("env={}", env);\n'
    '          }\n'
    '        }\n'), args=["go"])
add("CLI", "option-given", cli_prog(
    '        command "go" about "go now" {\n'
    '            option "env" about "target" default "staging"\n'
    '            prt_("env={}", env);\n'
    '          }\n'
    '        }\n'), args=["go", "--env", "prod"])
add("CLI", "argument", cli_prog(
    '        command "echo" about "say it" {\n'
    '            argument "words" about "text"\n'
    '            prt_("said {}", words);\n'
    '          }\n'
    '        }\n'), args=["echo", "hello"])
add("CLI", "two-commands", cli_prog(
    '        command "a" about "first" {\n'
    '            prt_("A");\n'
    '          }\n'
    '        }\n'
    '        command "b" about "second" {\n'
    '            prt_("B");\n'
    '          }\n'
    '        }\n'), args=["b"])
add("CLI", "unknown-command", cli_prog(
    '        command "go" about "go now" {\n'
    '            prt_("went");\n'
    '          }\n'
    '        }\n'), args=["nope"])
add("CLI", "missing-argument", cli_prog(
    '        command "echo" about "say it" {\n'
    '            argument "words" about "text"\n'
    '            prt_("said {}", words);\n'
    '          }\n'
    '        }\n'), args=["echo"])
add("CLI", "all-params", cli_prog(
    '        command "ship" about "ship it" {\n'
    '            flag "force" about "force it"\n'
    '            option "env" about "target" default "staging"\n'
    '            argument "what" about "item"\n'
    '            prt_("ship {} to {} force={}", what, env, force);\n'
    '          }\n'
    '        }\n'), args=["ship", "box", "--env", "qa", "--force"])

# ---------------------------------------------------------------- GUI (headless)
def gui_prog(widgets, title="Tour"):
    return ('rolang::import::<GUI>\nrolang::import::<quickprt>\n'
            'stack->main() {\n'
            f'    window "{title}" about "tour window" {{\n' + widgets +
            '      }\n    }\n    prt_("closed");\n  }\n}\n')


add("GUI", "label", gui_prog('        label "just text"\n'))
add("GUI", "entry", gui_prog('        entry "Name" as name\n'))
add("GUI", "checkbox", gui_prog('        checkbox "Agree" as agree\n'))
add("GUI", "button", gui_prog(
    '        button "Go" {\n'
    '            close;\n'
    '          }\n'
    '        }\n'))
add("GUI", "full-house", gui_prog(
    '        label "Who?" as greeting\n'
    '        entry "Name" as name\n'
    '        checkbox "Subscribe" as sub\n'
    '        button "Greet" {\n'
    '            close;\n'
    '          }\n'
    '        }\n'
    '        button "Quit" {\n'
    '            close;\n'
    '          }\n'
    '        }\n', title="Greeter"))
add("GUI", "two-labels", gui_prog(
    '        label "one"\n'
    '        label "two" as second\n'))
add("GUI", "entry-default", gui_prog(
    '        entry "City" as city default "Lisbon"\n'))
add("GUI", "many-buttons", gui_prog(
    '        button "A" {\n            close;\n          }\n        }\n'
    '        button "B" {\n            close;\n          }\n        }\n'
    '        button "C" {\n            close;\n          }\n        }\n'))
add("GUI", "about-text", gui_prog('        label "x"\n', title="About Box"))
add("GUI", "after-window", gui_prog(
    '        label "bye"\n') .replace('prt_("closed");', 'prt_("after window");'))

# ---------------------------------------------------------------- socket
def sock_prog(server_body, client_body, udp=False, server_first=True):
    u = " udp" if udp else ""
    return ('rolang::import::<quickprt>\nrolang::import::<socket>\n'
            'rolang::import::<thread/multiproc/asyncio>\n'
            'make event listening;\n'
            'build-> serve() -> i64 {\n'
            f'    set_server("127.0.0.1:__PORT__"){u} {{\n'
            '        signal listening;\n' + server_body +
            '      }\n    }\n'
            '    return 0;\n  }\n}\n'
            'stack->main() {\n'
            '    start thread serve() as srv;\n'
            '    wait for signal listening;\n'
            f'    set_client("127.0.0.1:__PORT__"){u} {{\n' + client_body +
            '      }\n    }\n'
            '    wait for srv;\n'
            '    prt_("done");\n'
            '  }\n}\n')


# ---------------------------------------------------------------- nmap
def nmp(body):
    return qp(body, 'rolang::import::<nmap>\n')


add("nmap", "scan-port22", nmp(
    '    map_string { "nmap", "-p", "22", "127.0.0.1" };\n'
    '    nmap = map_string;\n'
    '    let out := nmap.output;\n'
    '    prt_("scanned={} p22={}", out.len > 0, out.contains("22/tcp"));'),
    tool="nmap")
add("nmap", "scan-closed-port", nmp(
    '    map_string { "nmap", "-p", "1", "127.0.0.1" };\n'
    '    nmap = map_string;\n'
    '    let out := nmap.output;\n'
    '    prt_("p1={} closed={}", out.contains("1/tcp"), out.contains("closed"));'),
    tool="nmap")
add("nmap", "scan-two-ports", nmp(
    '    map_string { "nmap", "-p", "22,80", "127.0.0.1" };\n'
    '    nmap = map_string;\n'
    '    let out := nmap.output;\n'
    '    prt_("p22={} p80={}", out.contains("22/tcp"), out.contains("80/tcp"));'),
    tool="nmap")
add("nmap", "rebind-command", nmp(
    '    map_string { "nmap", "-p", "22", "127.0.0.1" };\n'
    '    nmap = map_string;\n'
    '    let first := nmap.output;\n'
    '    map_string { "nmap", "-p", "1", "127.0.0.1" };\n'
    '    nmap = map_string;\n'
    '    let second := nmap.output;\n'
    '    prt_("first22={} second1={}", first.contains("22/tcp"), second.contains("1/tcp"));'),
    tool="nmap")

# ---------------------------------------------------------------- regex
def rxp(body):
    return qp(body, 'rolang::import::<regex>\n')

add("regex", "match-basic", rxp(
    '    prt_("{}", regex_match("abc123def", "[0-9]+"));'))
add("regex", "match-anchor-false", rxp(
    '    prt_("{}", regex_match("abc", "^z"));'))
add("regex", "match-empty-pattern", rxp(
    '    prt_("{}", regex_match("abc", ""));'))
add("regex", "find-numbers", rxp(
    '    let all := regex_find("a1 b22 c333", "[0-9]+");\n'
    '    prt_("{} n={}", all, all.len);'))
add("regex", "find-empty-matches", rxp(
    '    let all := regex_find("abc", "z*");\n'
    '    prt_("n={}", all.len);'))
add("regex", "groups-date", rxp(
    '    let g := regex_groups("2026-12-11", "([0-9]+)-([0-9]+)-([0-9]+)");\n'
    '    prt_("{} {} {}", g[1], g[2], g[3]);'))
add("regex", "groups-optional-missing", rxp(
    '    let g := regex_groups("a", "(a)(b)?");\n'
    '    prt_("g1={} g2len={}", g[1], g[2].len);'))
add("regex", "groups-nomatch", rxp(
    '    let g := regex_groups("xyz", "([0-9]+)");\n'
    '    prt_("n={}", g.len);'))
add("regex", "find-words", rxp(
    '    let w := regex_find("the quick brown fox", "[a-z]+");\n'
    '    prt_("{} first={}", w.len, w[0]);'))
add("regex", "invalid-pattern", rxp(
    '    prt_("{}", regex_match("x", "(["));'))

# ---------------------------------------------------------------- compress
def czp(body):
    return qp(body, 'rolang::import::<compress>\n')

add("compress", "roundtrip-small", czp(
    '    let m := "hello hello hello";\n'
    '    prt_("{}", decompressed(compressed(m)) == m);'))
add("compress", "roundtrip-empty", czp(
    '    prt_("len={} back={}", decompressed(compressed("")).len, decompressed(compressed("")) == "");'))
add("compress", "roundtrip-single", czp(
    '    prt_("{}", decompressed(compressed("x")) == "x");'))
add("compress", "roundtrip-unicode", czp(
    '    let m := "héllo wörld ☃ 日本語";\n'
    '    prt_("{}", decompressed(compressed(m)) == m);'))
add("compress", "double-compress", czp(
    '    let m := "pack me twice please";\n'
    '    prt_("{}", decompressed(decompressed(compressed(compressed(m)))) == m);'))
add("compress", "packed-is-text", czp(
    '    let p := compressed("aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa");\n'
    '    prt_("len={} has_space={}", p.len > 0, p.contains(" "));'))
add("compress", "roundtrip-long", czp(
    '    let mut m := "";\n    let mut i: i64 = 0;\n'
    '    while i < 200 {\n        m += "abc123";\n        i += 1;\n      }\n    }\n'
    '    prt_("{}", decompressed(compressed(m)) == m);'))
add("compress", "corrupt-data", czp(
    '    prt_("{}", decompressed("aGVsbG8gd29ybGQ="));'))
add("compress", "invalid-base64", czp(
    '    prt_("{}", decompressed("!!!bad!!!"));'))
add("compress", "packed-deterministic", czp(
    '    prt_("{}", compressed("same input") == compressed("same input"));'))

# ---------------------------------------------------------------- http
def httpp(body):
    return qp(body, 'rolang::import::<http>\n')

add("http", "get-file", httpp(
    '    prt_("body={}", http_get("http://127.0.0.1:__PORT__/hello.txt").trim());'),
    http_server=True)
add("http", "status-ok", httpp(
    '    prt_("status={}", http_status("http://127.0.0.1:__PORT__/hello.txt"));'),
    http_server=True)
add("http", "status-404", httpp(
    '    prt_("status={}", http_status("http://127.0.0.1:__PORT__/missing.txt"));'),
    http_server=True)
add("http", "get-404-body", httpp(
    '    let b := http_get("http://127.0.0.1:__PORT__/missing.txt");\n'
    '    prt_("has404={}", b.contains("404"));'),
    http_server=True)
add("http", "get-root-listing", httpp(
    '    let b := http_get("http://127.0.0.1:__PORT__/");\n'
    '    prt_("lists={}", b.contains("hello.txt"));'),
    http_server=True)
add("http", "post-rejected-501", httpp(
    '    let b := http_post("http://127.0.0.1:__PORT__/hello.txt", "a=1");\n'
    '    prt_("has501={}", b.contains("501"));'),
    http_server=True)
add("http", "get-query-string", httpp(
    '    prt_("body={}", http_get("http://127.0.0.1:__PORT__/hello.txt?x=1").trim());'),
    http_server=True)
add("http", "unreachable-error", httpp(
    '    prt_("{}", http_get("http://127.0.0.1:29998/nope"));'))

# ---------------------------------------------------------------- request
def rqp(body):
    return qp(body, 'rolang::import::<request>\n')

add("request", "get-status", rqp(
    '    let r := request_get("http://127.0.0.1:__PORT__/hello.txt");\n'
    '    prt_("{} {} {}", r.status_code, r.ok, r.content_length);'),
    http_server=True)
add("request", "get-text", rqp(
    '    let r := request_get("http://127.0.0.1:__PORT__/hello.txt");\n'
    '    prt_("body={} hasct={}", r.text.trim(), r.header("Content-Type").contains("text/plain"));'),
    http_server=True)
add("request", "missing-404", rqp(
    '    let r := request_get("http://127.0.0.1:__PORT__/missing.txt");\n'
    '    prt_("{} {} hasloc={}", r.status_code, r.ok, r.has_header("Location"));'),
    http_server=True)
add("request", "statement-get", rqp(
    '    request get "http://127.0.0.1:__PORT__/hello.txt" with timeout 10 as r;\n'
    '    prt_("{} {}", r.status_code, r.text.trim());'),
    http_server=True)
add("request", "statement-params", rqp(
    '    request get "http://127.0.0.1:__PORT__/hello.txt" with param "x" "1" as r;\n'
    '    prt_("url-has-x={}", r.url.contains("x=1"));'),
    http_server=True)
add("request", "head", rqp(
    '    let r := request_head("http://127.0.0.1:__PORT__/hello.txt");\n'
    '    prt_("{} {} len={}", r.status_code, r.ok, r.content_length);'),
    http_server=True)
add("request", "post-501", rqp(
    '    let r := request_post("http://127.0.0.1:__PORT__/hello.txt", "a=1");\n'
    '    prt_("{} {}", r.status_code, r.ok);'),
    http_server=True)
add("request", "statement-post-json", rqp(
    '    request post "http://127.0.0.1:__PORT__/hello.txt" with json "{\\"a\\": 1}" as r;\n'
    '    prt_("{}", r.status_code);'),
    http_server=True)
add("request", "session", rqp(
    '    let s := make_session();\n'
    '    session_header(s, "X-Demo", "ten");\n'
    '    let r := session_get(s, "http://127.0.0.1:__PORT__/hello.txt");\n'
    '    prt_("{} {}", r.status_code, r.text.trim());'),
    http_server=True)
add("request", "json-error", rqp(
    '    let r := request_get("http://127.0.0.1:__PORT__/hello.txt");\n'
    '    let d := r.json();\n'
    '    prt_("{}", d);'),
    http_server=True)

# ---------------------------------------------------------------- netty
def nqp(body):
    return qp(body, 'rolang::import::<netty>\n')

add("netty", "parse-ipv4", nqp('    prt_("{}", parse_ipv4("10.1.2.3"));'))
add("netty", "int-roundtrip", nqp('    prt_("{}", int_to_ip(ip_to_int("192.168.0.7")));'))
add("netty", "cidr", nqp('    prt_("{} {} {}", cidr_network("192.168.1.77/24"), cidr_broadcast("192.168.1.77/24"), cidr_count("192.168.1.77/24"));'))
add("netty", "in-subnet", nqp('    prt_("{} {}", in_subnet("10.1.2.3", "10.0.0.0/8"), in_subnet("11.0.0.1", "10.0.0.0/8"));'))
add("netty", "private", nqp('    prt_("{} {} {}", ip_is_private("10.0.0.1"), ip_is_private("8.8.8.8"), ip_is_private("fe80::1"));'))
add("netty", "ip-version", nqp('    prt_("{} {} {}", ip_version("1.2.3.4"), ip_version("::1"), ip_version("nope"));'))
add("netty", "interfaces", nqp('    prt_("{}", network_interfaces().contains("lo"));'))
add("netty", "port-open", nqp('    prt_("{}", port_open("127.0.0.1", __PORT__));'), http_server=True)
add("netty", "statement-subnet", nqp('    netty in subnet "10.1.2.3" inside "10.0.0.0/8" as yes;\n    prt_("{}", yes);'))
add("netty", "resolve", nqp('    netty resolve "localhost" as addrs;\n    prt_("{}", addrs.contains("127.0.0.1"));'))

# ---------------------------------------------------------------- polyglot
def pqp(body):
    return qp(body, 'rolang::import::<polyglot>\n')

_PY_SUM = ('let src: code = "def polyglot_fn(args):\\n'
           '    return {\\"sum\\": args[\\"a\\"] + args[\\"b\\"]}\\n";')

add("polyglot", "py-sum", pqp(
    '    ' + _PY_SUM + '\n'
    '    let r := polyglot_call("python", src, "{\\"a\\": 20, \\"b\\": 22}");\n'
    '    prt_("{} {}", r.ok, r.value);'), tool="python3")
add("polyglot", "py-error", pqp(
    '    let src: code = "def polyglot_fn(args):\\n'
    '    raise ValueError(\\"boom7\\")\\n";\n'
    '    let r := polyglot_call("python", src, "{}");\n'
    '    prt_("{} {} {}", r.ok, r.kind, r.message);'), tool="python3")
add("polyglot", "py-trace", pqp(
    '    set_polyglot_trace(true);\n'
    '    ' + _PY_SUM + '\n'
    '    let r := polyglot_call("python", src, "{\\"a\\": 1, \\"b\\": 2}");\n'
    '    set_polyglot_trace(false);\n'
    '    prt_("{} {}", r.ok, r.value);'), tool="python3")
add("polyglot", "shared-basic", pqp(
    '    shared_delete("ten_basic", "k");\n'
    '    prt_("{} {} {}", shared_set("ten_basic", "k", "{\\"v\\": 7}"), '
    'shared_has("ten_basic", "k"), shared_get("ten_basic", "k"));\n'
    '    prt_("{} {}", shared_delete("ten_basic", "k"), shared_has("ten_basic", "k"));'))
add("polyglot", "py-shared", pqp(
    '    let src: code = "def polyglot_fn(args):\\n'
    '    shared_set(\\"ten_py\\", \\"k\\", {\\"v\\": 9})\\n'
    '    return {\\"done\\": True}\\n";\n'
    '    let r := polyglot_call("python", src, "{}");\n'
    '    prt_("{} {} {}", r.ok, r.value, shared_get("ten_py", "k"));'), tool="python3")
add("polyglot", "helpers", pqp(
    '    prt_("{} {} {}", polyglot_helpers("python").len > 0, '
    'polyglot_helpers("golang").len > 0, polyglot_helpers("brainfuck").len > 0);'))
add("polyglot", "unsupported", pqp(
    '    let r := polyglot_call("brainfuck", "+++", "{}");\n'
    '    prt_("{} {}", r.ok, r.kind);'))
add("polyglot", "py-build", pqp(
    '    ' + _PY_SUM + '\n'
    '    prt_("{} {}", polyglot_build("python", src).ok, '
    'polyglot_call("py", src, "{\\"a\\": 3, \\"b\\": 4}").ok);'), tool="python3")
add("polyglot", "node-sum", pqp(
    '    let src: code = "function polyglot_fn(args) { return { sum: args.a + args.b }; }";\n'
    '    let r := polyglot_call("node", src, "{\\"a\\": 5, \\"b\\": 6}");\n'
    '    prt_("{} {}", r.ok, r.value);'), tool="node")
add("polyglot", "go-build-call", (
    'rolang::mod::<code>\n'
    'rolang::import::<quickprt>\n'
    'rolang::import::<polyglot>\n'
    'build-> go_adder() -> code {\n'
    '    start_coding("text") {\n'
    '        package main\n'
    '        import "encoding/json"\n'
    '        func polyglot_fn(args string) (string, error) {\n'
    '            var in struct {\n'
    '                A int `json:"a"`\n'
    '                B int `json:"b"`\n'
    '            }\n'
    '            if err := json.Unmarshal([]byte(args), &in); err != nil {\n'
    '                return "", err\n'
    '            }\n'
    '            out, _ := json.Marshal(map[string]int{"sum": in.A + in.B})\n'
    '            return string(out), nil\n'
    '        }\n'
    '    }\n'
    '    end_code();\n'
    '  }\n'
    '}\n'
    'stack->main() {\n'
    '    prt_("{}", polyglot_build("golang", go_adder()).ok);\n'
    '    let r := polyglot_call("go", go_adder(), "{\\"a\\": 1, \\"b\\": 2}");\n'
    '    prt_("{} {}", r.ok, r.value);\n'
    '  }\n'
    '}\n'), tool="go", timeout=120)

# ---------------------------------------------------------------- uuid
def uup(body):
    return qp(body, 'rolang::import::<uuid>\n')

add("uuid", "len36", uup(
    '    prt_("{}", make_uuid().len);'))
add("uuid", "dashes", uup(
    '    let u := make_uuid();\n'
    '    prt_("{}", u[8] == \'-\' && u[13] == \'-\' && u[18] == \'-\' && u[23] == \'-\');'))
add("uuid", "version4", uup(
    '    prt_("{}", make_uuid()[14] == \'4\');'))
add("uuid", "variant-bits", uup(
    '    let c := make_uuid()[19];\n'
    '    prt_("{}", c == \'8\' || c == \'9\' || c == \'a\' || c == \'b\');'))
add("uuid", "two-differ", uup(
    '    prt_("{}", make_uuid() != make_uuid());'))
add("uuid", "prefix-len", uup(
    '    let u := make_uuid();\n    prt_("{}", u[0..8].len);'))
add("uuid", "suffix-len", uup(
    '    let u := make_uuid();\n    prt_("{}", u[24..36].len);'))
add("uuid", "no-spaces", uup(
    '    prt_("{}", !make_uuid().contains(" "));'))
add("uuid", "many-unique", uup(
    '    let a := make_uuid();\n    let b := make_uuid();\n    let c := make_uuid();\n'
    '    prt_("{}", a != b && b != c && a != c);'))
add("uuid", "lowercase-hex", uup(
    '    let u := make_uuid();\n'
    '    prt_("{}", u == u.to_lower());'))

# ---------------------------------------------------------------- map
def mpp(body):
    return qp(body, 'rolang::import::<map>\n')

add("map", "put-get", mpp(
    '    let m := make_map();\n'
    '    map_put(m, "a", 41);\n'
    '    prt_("{} {}", map_get(m, "a"), map_has(m, "a"));'))
add("map", "overwrite", mpp(
    '    let m := make_map();\n'
    '    prt_("{} {} {}", map_put(m, "k", 1), map_put(m, "k", 2), map_len(m));\n'
    '    prt_("v={}", map_get(m, "k"));'))
add("map", "get-or-missing", mpp(
    '    let m := make_map();\n'
    '    prt_("{}", map_get_or(m, "zz", -1));'))
add("map", "get-or-present", mpp(
    '    let m := make_map();\n'
    '    map_put(m, "x", 9);\n'
    '    prt_("{}", map_get_or(m, "x", -1));'))
add("map", "has-delete", mpp(
    '    let m := make_map();\n'
    '    map_put(m, "a", 1);\n'
    '    prt_("{} {} {}", map_has(m, "a"), map_delete(m, "a"), map_has(m, "a"));'))
add("map", "len-ops", mpp(
    '    let m := make_map();\n'
    '    map_put(m, "a", 1);\n    map_put(m, "b", 2);\n    map_delete(m, "a");\n'
    '    prt_("len={}", map_len(m));'))
add("map", "keys-sorted", mpp(
    '    let m := make_map();\n'
    '    map_put(m, "c", 3);\n    map_put(m, "a", 1);\n    map_put(m, "b", 2);\n'
    '    prt_("keys={}", map_keys(m));'))
add("map", "missing-key-error", mpp(
    '    let m := make_map();\n'
    '    prt_("{}", map_get(m, "missing"));'))
add("map", "typed-values", mpp(
    '    let m := make_map();\n'
    '    map_put(m, "n", 41);\n    map_put(m, "s", "text");\n    map_put(m, "f", 2.5);\n'
    '    let n: i64 = map_get(m, "n");\n'
    '    let s: string = map_get(m, "s");\n'
    '    let f: f64 = map_get(m, "f");\n'
    '    prt_("{} {} {}", n, s, f);'))
add("map", "many-keys", mpp(
    '    let m := make_map();\n'
    '    let mut i: i64 = 0;\n'
    '    while i < 200 {\n'
    '        map_put(m, sprint("k{}", i), i);\n'
    '        i += 1;\n'
    '      }\n'
    '    }\n'
    '    prt_("len={} k137={}", map_len(m), map_get(m, "k137"));'))

add("socket", "tcp-echo", sock_prog(
    '        accept;\n        receive as msg;\n        send "pong";\n        close;\n',
    '        connect;\n        send "ping";\n        receive as reply;\n        prt_("got {}", reply);\n        close;\n'))
add("socket", "tcp-two-rounds", sock_prog(
    '        accept;\n        receive as a;\n        send "one";\n        receive as b;\n        send "two";\n        close;\n',
    '        connect;\n        send "first";\n        receive as r1;\n        send "second";\n        receive as r2;\n        prt_("{} {}", r1, r2);\n        close;\n'))
add("socket", "udp-echo", sock_prog(
    '        receive as msg;\n        send "udp-pong";\n        close;\n',
    '        send "udp-ping";\n        receive as reply;\n        prt_("got {}", reply);\n        close;\n', udp=True))
add("socket", "server-sees-text", sock_prog(
    '        accept;\n        receive as msg;\n        prt_("server got {}", msg);\n        send "ok";\n        close;\n',
    '        connect;\n        send "hello server";\n        receive as reply;\n        prt_("client got {}", reply);\n        close;\n'))
add("socket", "long-message", sock_prog(
    '        accept;\n        receive as msg;\n        send "pong-long-message-0123456789";\n        close;\n',
    '        connect;\n        send "ping-long-message-0123456789";\n        receive as reply;\n        prt_("len={}", reply.len);\n        close;\n'))
add("socket", "hostname", qp(
    '    prt_("host nonempty={}", hostname().len > 0);',
    'rolang::import::<socket>\n'))
add("socket", "tcp-reply-fresh", sock_prog(
    '        accept;\n        receive as msg;\n        send "fresh";\n        close;\n',
    '        connect;\n        send "x";\n        receive as reply;\n        prt_("reply={}", reply);\n        close;\n'))
add("socket", "udp-text", sock_prog(
    '        receive as msg;\n        prt_("udp server {}", msg);\n        send "udp-ok";\n        close;\n',
    '        send "datagram";\n        receive as reply;\n        prt_("udp client {}", reply);\n        close;\n', udp=True))
add("socket", "two-clients-seq", (
    'rolang::import::<quickprt>\nrolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\n'
    'make event listening;\n'
    'make event ready2;\n'
    'build-> serve() -> i64 {\n'
    '    set_server("127.0.0.1:__PORT__") {\n'
    '        signal listening;\n'
    '        accept;\n        receive as m;\n        send "r1";\n        close;\n'
    '      }\n    }\n'
    '    set_server("127.0.0.1:__PORT__") {\n'
    '        signal ready2;\n'
    '        accept;\n        receive as m2;\n        send "r2";\n        close;\n'
    '      }\n    }\n'
    '    return 0;\n  }\n}\n'
    'stack->main() {\n'
    '    start thread serve() as srv;\n'
    '    wait for signal listening;\n'
    '    set_client("127.0.0.1:__PORT__") {\n'
    '        connect;\n        send "a";\n        receive as r;\n        prt_("c1 {}", r);\n        close;\n'
    '      }\n    }\n'
    '    wait for signal ready2;\n'
    '    set_client("127.0.0.1:__PORT__") {\n'
    '        connect;\n        send "b";\n        receive as r;\n        prt_("c2 {}", r);\n        close;\n'
    '      }\n    }\n'
    '    wait for srv;\n'
    '  }\n}\n'))
add("socket", "probe-open-closed", (
    'rolang::import::<quickprt>\nrolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\n'
    'make event listening;\n'
    'build-> serve() -> i64 {\n'
    '    set_server("127.0.0.1:__PORT__") {\n'
    '        signal listening;\n'
    '        accept;\n        close;\n'
    '      }\n    }\n'
    '    return 0;\n  }\n}\n'
    'stack->main() {\n'
    '    start thread serve() as srv;\n'
    '    wait for signal listening;\n'
    '    set_client("127.0.0.1:__PORT__") {\n'
    '        timeout 1;\n        probe as open_now;\n'
    '        prt_("open={}", open_now);\n        close;\n'
    '      }\n    }\n'
    '    wait for srv;\n'
    '    set_client("127.0.0.1:__PORT__") {\n'
    '        timeout 1;\n        probe as open_later;\n'
    '        prt_("after_close={}", open_later);\n        close;\n'
    '      }\n    }\n'
    '    prt_("done");\n'
    '  }\n}\n'))
add("socket", "probe-statement", (
    'rolang::import::<quickprt>\nrolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\n'
    'make event listening;\n'
    'build-> serve() -> i64 {\n'
    '    set_server("127.0.0.1:__PORT__") {\n'
    '        signal listening;\n'
    '        accept;\n        close;\n'
    '      }\n    }\n'
    '    return 0;\n  }\n}\n'
    'stack->main() {\n'
    '    start thread serve() as srv;\n'
    '    wait for signal listening;\n'
    '    probe "127.0.0.1:__PORT__" as open_now;\n'
    '    prt_("open={}", open_now);\n'
    '    wait for srv;\n'
    '    probe "127.0.0.1:__PORT__" as open_later;\n'
    '    prt_("after_close={}", open_later);\n'
    '  }\n}\n'))
add("socket", "flipper-scan-coexists", (
    'rolang::import::<quickprt>\nrolang::import::<socket>\nrolang::mod::<flipper>\n'
    'stack->main() {\n'
    '    flipper {\n'
    '        scan for bluetooth devices as ble_devices;\n'
    '        prt_("ble={}", ble_devices);\n'
    '      }\n    }\n'
    '  }\n}\n'))
add("socket", "ask-echo", (
    'rolang::import::<quickprt>\nrolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\n'
    'make event listening;\n'
    'build-> serve() -> i64 {\n'
    '    set_server("127.0.0.1:__PORT__") {\n'
    '        signal listening;\n'
    '        accept;\n        receive as m;\n        send "pong";\n        close;\n'
    '      }\n    }\n'
    '    return 0;\n  }\n}\n'
    'stack->main() {\n'
    '    start thread serve() as srv;\n'
    '    wait for signal listening;\n'
    '    set_client("127.0.0.1:__PORT__") {\n'
    '        timeout 2;\n        connect;\n        ask "ping" as reply;\n'
    '        prt_("reply={}", reply);\n        close;\n'
    '      }\n    }\n'
    '    wait for srv;\n'
    '  }\n}\n'))
add("socket", "scan-ports", (
    'rolang::import::<quickprt>\nrolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\n'
    'make event listening;\n'
    'build-> serve() -> i64 {\n'
    '    set_server("127.0.0.1:__PORT__") {\n'
    '        signal listening;\n'
    '        accept;\n        close;\n'
    '      }\n    }\n'
    '    return 0;\n  }\n}\n'
    'stack->main() {\n'
    '    start thread serve() as srv;\n'
    '    wait for signal listening;\n'
    '    scan "127.0.0.1" __PORT__ - 2..__PORT__ + 2 as open_ports;\n'
    '    prt_("count={} first={}", open_ports.len, open_ports[0]);\n'
    '    wait for srv;\n'
    '  }\n}\n'))
add("socket", "connect-order", sock_prog(
    '        accept;\n        receive as msg;\n        send msg;\n        close;\n',
    '        connect;\n        send "mirror";\n        receive as reply;\n        prt_("mirrored={}", reply == "mirror");\n        close;\n'))

# ---------------------------------------------------------------- filesys
def fs(body):
    return qp(body, 'rolang::import::<filesys>\n')


add("filesys", "create-write-read", fs(
    '    create_file("a.txt");\n    write_file("hello");\n    write_file_newline(" world");\n'
    '    close_file;\n    read_text("a.txt") as c;\n    prt_("{} len={}", c, c.len);'))
add("filesys", "exists-size", fs(
    '    create_file("b.txt");\n    write_file("12345");\n    close_file;\n'
    '    file_exists("b.txt") as ok;\n    file_size("b.txt") as sz;\n    prt_("{} {}", ok, sz);'))
add("filesys", "list", fs(
    '    create_file("one.txt");\n    close_file;\n'
    '    create_file("two.txt");\n    close_file;\n'
    '    list_files(".") as names;\n'
    '    let mut c: i64 = 0;\n'
    '    for n in names {\n'
    '        if n.ends_with(".txt") {\n'
    '            c += 1;\n'
    '          }\n        }\n      }\n    }\n'
    '    prt_("count={}", c);'))
add("filesys", "copy-move-delete", fs(
    '    create_file("c.txt");\n    write_file("copyme");\n    close_file;\n'
    '    copy_file("c.txt", "c2.txt");\n'
    '    move_file("c2.txt", "c3.txt");\n'
    '    file_exists("c3.txt") as moved;\n'
    '    delete_file("c3.txt");\n'
    '    file_exists("c3.txt") as gone;\n'
    '    prt_("{} {}", moved, gone);'))
add("filesys", "rename", fs(
    '    create_file("r.txt");\n    close_file;\n'
    '    rename_file("r.txt", "r2.txt");\n'
    '    file_exists("r2.txt") as ok;\n    prt_("renamed={}", ok);'))
add("filesys", "folders", fs(
    '    make_folder("sub");\n'
    '    file_exists("sub") as isdir;\n'
    '    change_folder("sub");\n'
    '    current_folder as here;\n'
    '    prt_("isdir={} cwdlen={}", isdir, here.len > 0);\n'
    '    change_folder("..");\n'
    '    remove_folder("sub");\n'
    '    prt_("removed");'))
add("filesys", "nested-path", fs(
    '    make_folder("deep");\n'
    '    create_file("deep/f.txt");\n'
    '    write_file("nested");\n'
    '    close_file;\n'
    '    read_text("deep/f.txt") as c;\n    prt_("{}", c);'))
add("filesys", "open-append", fs(
    '    create_file("log.txt");\n    write_file_newline("line1");\n    close_file;\n'
    '    open_file("log.txt");\n    write_file_newline("line2");\n    close_file;\n'
    '    read_text("log.txt") as c;\n    prt_("lines ok={}", c.len > 10);'))
add("filesys", "missing-read", fs(
    '    file_exists("nope.txt") as ok;\n    prt_("missing={}", !ok);'))
add("filesys", "cwd", fs(
    '    current_folder as here;\n    prt_("cwd nonempty={}", here.len > 2);'))

# ---------------------------------------------------------------- ai (simulated)
def ai(body):
    return qp(body, 'rolang::import::<ai>\n')


add("ai", "status", ai('    status as st;\n    prt_("status={}", st);'))
add("ai", "ask", ai('    ask "Say hello" as r;\n    prt_("len={}", r.len > 0);'))
add("ai", "ask-echo", ai('    ask "ping" as r;\n    prt_("reply={}", r);'))
add("ai", "stream", ai('    stream "Count" as r;\n    prt_("streamed={}", r.len > 0);'))
add("ai", "embed-self", ai(
    '    embed "the cat sat" as v1;\n'
    '    embed "the cat sat" as v2;\n'
    '    similarity between v1 and v2 as s;\n'
    '    prt_("dims={} sim={:.4}", v1.len, s);'))
add("ai", "embed-other", ai(
    '    embed "apples and oranges" as v1;\n'
    '    embed "quantum physics" as v2;\n'
    '    similarity between v1 and v2 as s;\n'
    '    prt_("dims={} range ok={}", v1.len, s >= -1.0 && s <= 1.0);'))
add("ai", "system-then-ask", ai(
    '    set system "Be terse.";\n    ask "hi" as r;\n    prt_("ok={}", r.len > 0);'))
add("ai", "forget", ai(
    '    ask "remember this" as a;\n'
    '    forget;\n'
    '    ask "what was that?" as b;\n'
    '    prt_("forgot ok={}", b.len > 0);'))
add("ai", "embed-model", ai(
    '    embed model "nomic-embed-text";\n'
    '    embed "hello" as v;\n'
    '    prt_("dims={}", v.len);'))
add("ai", "model-two-asks", ai(
    '    model "llama3.2" at "http://127.0.0.1:11434";\n'
    '    ask "one" as a;\n    ask "two" as b;\n'
    '    prt_("both={}", a.len > 0 && b.len > 0);'))

# ---------------------------------------------------------------- sql
def sql(body):
    return qp(body, 'rolang::import::<sql>\n')


add("sql", "create-insert-select", sql(
    '    open_database(":memory:");\n'
    '    create table t(id integer primary key, name text);\n'
    '    insert into t values(1, "Ada");\n'
    '    select name from t where id = 1 {\n'
    '        prt_("name={}", name);\n'
    '      }\n    }\n'
    '    close_database;'))
add("sql", "where-order", sql(
    '    open_database(":memory:");\n'
    '    create table u(name text, age integer);\n'
    '    insert into u(name, age) values("Ada", 36);\n'
    '    insert into u(name, age) values("Bo", 7);\n'
    '    select name from u where age > 20 order by age {\n'
    '        prt_("row {}", name);\n'
    '      }\n    }\n'
    '    close_database;'))
add("sql", "update", sql(
    '    open_database(":memory:");\n'
    '    create table t(id integer, v integer);\n'
    '    insert into t values(1, 10);\n'
    '    update t set v = 99 where id = 1;\n'
    '    select v from t {\n        prt_("v={}", v);\n      }\n    }\n'
    '    close_database;'))
add("sql", "delete-count", sql(
    '    open_database(":memory:");\n'
    '    create table t(id integer primary key);\n'
    '    insert into t values(1);\n'
    '    insert into t values(2);\n'
    '    delete from t where id = 1;\n'
    '    select count(*) as n from t {\n        prt_("n={}", n);\n      }\n    }\n'
    '    close_database;'))
add("sql", "variables-in-values", sql(
    '    open_database(":memory:");\n'
    '    create table t(name text, age integer);\n'
    '    let who := "Cid";\n'
    '    let yrs := 44;\n'
    '    insert into t(name, age) values(who, yrs);\n'
    '    select age from t where name = "Cid" {\n        prt_("age={}", age);\n      }\n    }\n'
    '    close_database;'))
add("sql", "raw-execute", sql(
    '    open_database(":memory:");\n'
    '    execute "create table r(a integer)";\n'
    '    execute "insert into r values(42)";\n'
    '    select a from r {\n        prt_("a={}", a);\n      }\n    }\n'
    '    close_database;'))
add("sql", "drop-table", sql(
    '    open_database(":memory:");\n'
    '    create table t(id integer);\n'
    '    drop table t;\n'
    '    prt_("dropped");\n'
    '    close_database;'))
add("sql", "many-rows", sql(
    '    open_database(":memory:");\n'
    '    create table t(id integer primary key, keep integer);\n'
    '    insert into t values(1, 1);\n    insert into t values(2, 0);\n    insert into t values(3, 1);\n'
    '    select id from t where keep = 1 order by id {\n        prt_("id={}", id);\n      }\n    }\n'
    '    close_database;'))
add("sql", "text-compare", sql(
    '    open_database(":memory:");\n'
    '    create table t(name text);\n'
    '    insert into t values("alpha");\n    insert into t values("beta");\n'
    '    select name from t where name = "beta" {\n        prt_("found {}", name);\n      }\n    }\n'
    '    close_database;'))
add("sql", "two-tables", sql(
    '    open_database(":memory:");\n'
    '    create table a(x integer);\n    create table b(y integer);\n'
    '    insert into a values(1);\n    insert into b values(2);\n'
    '    select x from a {\n        prt_("a={}", x);\n      }\n    }\n'
    '    select y from b {\n        prt_("b={}", y);\n      }\n    }\n'
    '    close_database;'))

# ---------------------------------------------------------------- systemproc
def sysp(body):
    return qp(body, 'rolang::import::<systemproc>\n')


add("systemproc", "platform", sysp(
    '    platform as p;\n    machine as m;\n    prt_("{} {}", p, m);'))
add("systemproc", "counts", sysp(
    '    processor count as c;\n    process id as pid;\n    parent process id as pp;\n'
    '    prt_("cpus={} pidpos={} parentpos={}", c > 0, pid > 0, pp > 0);')
    .replace('parent process id as pp;', 'parent process id as pp;'))
add("systemproc", "arguments", sysp(
    '    arguments as args;\n    argument count as n;\n    prt_("n={} args={}", n, args);'),
    args=["one", "two"])
add("systemproc", "env", sysp(
    '    set environment "ROLANG_TOUR" to "tour-value";\n'
    '    environment "ROLANG_TOUR" as v;\n    prt_("env={}", v);'))
add("systemproc", "paths", sysp(
    '    join path "/a" "b/c.txt" as j;\n'
    '    folder of "/a/b/c.txt" as d;\n'
    '    file name of "/a/b/c.txt" as b;\n'
    '    prt_("{} {} {}", j, d, b);'))
add("systemproc", "absolute", sysp(
    '    absolute path "rel.txt" as ap;\n'
    '    prt_("abs={}", ap.len > 7);\n'
    '    program path as pp;\n'
    '    prt_("prog nonempty={}", pp.len > 0);'))
add("systemproc", "home", sysp(
    '    home folder as h;\n    prt_("home={}", h.len > 0);'))
add("systemproc", "run-command", sysp(
    '    run command "exit 3" as code;\n    prt_("code={}", code);'))
add("systemproc", "sleep", sysp(
    '    sleep 1 milliseconds;\n    prt_("slept");'))
add("systemproc", "version-node", sysp(
    '    rolang version as v;\n    node name as nn;\n'
    '    prt_("v={} node={}", v, nn);'))

# ---------------------------------------------------------------- hashit
def hashp(body):
    return qp(body, 'rolang::import::<hashit>\n')


add("hashit", "sha256", hashp(
    '    hash "sha256" of "hello" as h;\n    prt_("{}", h);'))
add("hashit", "md5", hashp(
    '    hash "md5" of "hello" as h;\n    prt_("{}", h);'))
add("hashit", "sha512-trunc", hashp(
    '    hash "sha512" of "abc" as h;\n    prt_("len={}", h.len);'))
add("hashit", "incremental", hashp(
    '    start hash "sha256" as acc;\n    add to acc "hel";\n    add to acc "lo";\n'
    '    hex of acc as hx;\n    hash "sha256" of "hello" as one;\n'
    '    prt_("match={}", hx == one);'))
add("hashit", "digest-bytes", hashp(
    '    start hash "sha256" as acc;\n    add to acc "hello";\n'
    '    digest of acc as bytes;\n    prt_("len={} first={}", bytes.len, bytes[0]);'))
add("hashit", "copy", hashp(
    '    start hash "sha256" as acc;\n    add to acc "data";\n'
    '    copy hash acc as acc2;\n    hex of acc as h1;\n    hex of acc2 as h2;\n'
    '    prt_("same={}", h1 == h2);'))
add("hashit", "blake2s", hashp(
    '    hash "blake2s" of "hello" as h;\n    prt_("len={}", h.len);'))
add("hashit", "shake128", hashp(
    '    hash "shake128" of "hello" as h;\n    prt_("len={}", h.len);'))
add("hashit", "pbkdf2", hashp(
    '    derive key from "password" with salt "salt" for 1000 rounds as k;\n'
    '    prt_("len={}", k.len);'))
add("hashit", "scrypt", hashp(
    '    derive scrypt key from "password" with salt "salt" as k;\n'
    '    prt_("len={}", k.len);'))

# ---------------------------------------------------------------- json
def jsonp(body):
    return qp(body, 'rolang::import::<json>\n')


add("json", "parse-fields", jsonp(
    '    from json "{\\"name\\": \\"Ada\\", \\"age\\": 36}" as d;\n'
    '    let name: string = d.name;\n    let age: i64 = d.age;\n'
    '    prt_("{} {}", name, age);'))
add("json", "nested", jsonp(
    '    from json "{\\"a\\": {\\"b\\": {\\"c\\": 42}}}" as d;\n'
    '    let v: i64 = d.a.b.c;\n    prt_("v={}", v);'))
add("json", "array-access", jsonp(
    '    from json "[10, 20, 30]" as d;\n'
    '    let second: i64 = d[1];\n'
    '    prt_("{} len={}", second, d.len);'))
add("json", "literal-object", jsonp(
    '    let d = json {"ok": true, "n": 7};\n'
    '    prt_("{} {}", d.ok, d.n);'))
add("json", "literal-array", jsonp(
    '    let d = json [1, "two", 3.5, false];\n'
    '    to json d as text;\n    prt_("{}", text);'))
add("json", "to-json-array", jsonp(
    '    let xs = [1, 2, 3];\n    to json xs as text;\n    prt_("{}", text);'))
add("json", "pretty-print", jsonp(
    '    let d = json {"a": 1};\n'
    '    to pretty json d as text;\n    prt_("has newline={}", text.len > 10);'))
add("json", "file-roundtrip", jsonp(
    '    let d = json {"city": "Oslo", "pop": 700000};\n'
    '    write json file "data.json" with d;\n'
    '    read json file "data.json" as loaded;\n'
    '    let city: string = loaded.city;\n    prt_("city={}", city);'))
add("json", "escapes", jsonp(
    '    from json "{\\"s\\": \\"a\\\\nb\\\\u00e9\\"}" as d;\n'
    '    let s: string = d.s;\n    prt_("len={}", s.len);'))
add("json", "equality", jsonp(
    '    let a = json {"x": 1};\n    let b = json {"x": 1};\n'
    '    prt_("eq={} ne={}", a == b, a != b);'))

# ---------------------------------------------------------------- concurrency
def concp(body, helpers=""):
    return ('rolang::import::<thread/multiproc/asyncio>\n'
            'rolang::import::<quickprt>\n' + helpers +
            'stack->main() {\n' + body + '\n  }\n}\n')


SQ = ('build-> square(x: i64) -> i64 {\n    return x * x;\n  }\n}\n')
add("concurrency", "spawn-square", (
    'rolang::import::<quickprt>\nrolang::import::<thread/multiproc/asyncio>\n'
    'build-> work(x: i64) -> i64 {\n'
    '    return x * x;\n  }\n}\n'
    'stack->main() {\n'
    '    spawn work(9) as job;\n'
    '    result of job as r;\n'
    '    prt_("square={}", r);\n'
    '  }\n}\n'))
add("concurrency", "thread", concp(
    '    start thread square(7) as j;\n    result of j as r;\n    prt_("r={}", r);', SQ))
add("concurrency", "process", concp(
    '    start process square(9) as j;\n    wait for j as r;\n    prt_("r={}", r);', SQ))
add("concurrency", "task", concp(
    '    start task square(11) as j;\n    await j as r;\n    prt_("r={}", r);', SQ))
add("concurrency", "gather", concp(
    '    start thread square(2) as a;\n    start process square(3) as b;\n'
    '    gather jobs a, b as all;\n    prt_("all={}", all);', SQ))
add("concurrency", "parallel-thread", concp(
    '    run square in parallel thread over [1, 2, 3, 4, 5] as ys;\n    prt_("{}", ys);', SQ))
add("concurrency", "parallel-process", concp(
    '    run square in parallel process over [2, 4, 6] as ys;\n    prt_("{}", ys);', SQ))
add("concurrency", "go-statement", concp(
    '    go bump();\n'
    '    wait for signal done;\n'
    '    read total as cur;\n'
    '    prt_("total={}", cur);',
    ('shared total = 0;\nmake lock guard;\nmake event done;\n'
     'build-> bump() -> i64 {\n'
     '    lock guard;\n'
     '    increase total by 5;\n'
     '    unlock guard;\n'
     '    signal done;\n'
     '    return 0;\n  }\n}\n')))
add("concurrency", "shared-locked", concp(
    '    start thread bump(30) as a;\n    start thread bump(30) as b;\n'
    '    wait for a;\n    wait for b;\n'
    '    read total as cur;\n    prt_("total={}", cur);',
    ('shared total = 0;\nmake lock guard;\n'
     'build-> bump(n: i64) -> i64 {\n'
     '    for i in 0..n {\n'
     '        lock guard;\n'
     '        increase total by 1;\n'
     '        unlock guard;\n'
     '      }\n    }\n'
     '    return 0;\n  }\n}\n')))
add("concurrency", "queue", concp(
    '    start thread produce() as p;\n    wait for p;\n'
    '    take from jobs as first;\n    take from jobs as second;\n'
    '    prt_("{} {}", first, second);',
    ('make queue jobs;\n'
     'build-> produce() -> i64 {\n'
     '    put 10 into jobs;\n    put 20 into jobs;\n'
     '    return 0;\n  }\n}\n')))
add("concurrency", "event-sem", concp(
    '    start task setter() as s;\n'
    '    await s as done;\n'
    '    wait for signal ready within 1000 milliseconds as ok;\n'
    '    acquire permits;\n    release permits;\n'
    '    prt_("{} {} {}", ok, done, true);',
    ('make event ready;\nmake semaphore permits = 1;\n'
     'build-> setter() -> i64 {\n    signal ready;\n    return 1;\n  }\n}\n')))
add("concurrency", "timer-sleep", concp(
    '    start timer square(5) after 1 milliseconds as tm;\n'
    '    await tm as r;\n    prt_("timer={}", r);\n'
    '    sleep for 0.001 seconds;\n    prt_("slept");', SQ))

# ---------------------------------------------------------------- time
def timep(body):
    return qp(body, 'rolang::import::<time>\n')


add("time", "parse-parts", timep(
    '    parse time "%Y-%m-%d %H:%M:%S" from "2026-06-15 12:30:45" as t;\n'
    '    year of t as y;\n    month of t as mo;\n    day of t as d;\n'
    '    prt_("{}-{}-{}", y, mo, d);'))
add("time", "format-from", timep(
    '    parse utc time "%Y-%m-%d %H:%M:%S" from "1970-01-01 00:00:00" as t;\n'
    '    format utc time "%Y-%m-%d" from t as s;\n    prt_("epoch day={}", s);'))
add("time", "weekday-yearday", timep(
    '    parse time "%Y-%m-%d" from "2026-06-15" as t;\n'
    '    weekday of t as wd;\n    yearday of t as yd;\n'
    '    prt_("wd={} yd={}", wd, yd);'))
add("time", "readable", timep(
    '    parse utc time "%Y-%m-%d %H:%M:%S" from "1970-01-01 00:00:00" as t;\n'
    '    readable utc time from t as s;\n    prt_("read={}", s);'))
add("time", "now", timep(
    '    now as t;\n    prt_("now sane={} type={}", t > 0, t == t);'))
add("time", "monotonic", timep(
    '    monotonic as a;\n    monotonic as b;\n    prt_("mono ok={}", b >= a);'))
add("time", "perf-counter", timep(
    '    performance counter as a;\n'
    '    performance counter in nanoseconds as b;\n'
    '    prt_("perf ok={} ns={}", a > 0, b > 0);'))
add("time", "cpu-times", timep(
    '    process time as p;\n    thread time as th;\n'
    '    prt_("cpu ok={}", p >= 0 && th >= 0);'))
add("time", "sleep-fraction", timep(
    '    monotonic as a;\n    sleep for 0.005 seconds;\n'
    '    monotonic as b;\n    prt_("slept={}", b >= a);'))
add("time", "zones", timep(
    '    timezone offset as tz;\n'
    '    daylight saving offset as alt;\n'
    '    observes daylight as od;\n'
    '    prt_("tz type ok={}", tz == tz && alt == alt && od == od);'))

# ---------------------------------------------------------------- catch_error
def cep(body, extra=""):
    return qp('    catch_error(main);\n' + body + '\n    end_catch(main);',
              'rolang::import::<catch_error>\n' + extra)


add("catch_error", "clean-run", cep(
    '    prt_("sum={}", 20 + 22);'))
add("catch_error", "loop-checked", cep(
    '    let xs := [1, 2, 3, 4];\n'
    '    let mut total: i64 = 0;\n'
    '    for x in xs {\n'
    '        total += x;\n'
    '      }\n'
    '    }\n'
    '    prt_("total={}", total);'))
add("catch_error", "warning-inside", cep(
    '    eprt_file("missing \'{}\', using defaults", "x.txt");\n'
    '    prt_("continued");', 'rolang::import::<errors>\n'))
add("catch_error", "fatal-inside", cep(
    '    prt_("before");\n'
    '    eprt_?("boom");\n'
    '    prt_("unreached");', 'rolang::import::<errors>\n'))
add("catch_error", "with-function", (
    'rolang::import::<quickprt>\n'
    'rolang::import::<catch_error>\n'
    'build-> avg(xs: [i64]) -> i64 {\n'
    '    let mut t: i64 = 0;\n'
    '    for x in xs {\n'
    '        t += x;\n'
    '      }\n'
    '    }\n'
    '    return t / xs.len;\n'
    '  }\n'
    '}\n'
    'stack->main() {\n'
    '    catch_error(main);\n'
    '    prt_("avg={}", avg([10, 20, 30]));\n'
    '    end_catch(main);\n'
    '  }\n'
    '}\n'))

# ---------------------------------------------------------------- esp32
def esp(body):
    return ('rolang::mod::<esp32>\nrolang::import::<quickprt>\n'
            'stack->main() {\n    esp32 {\n' + body +
            '      }\n    }\n    prt_("done");\n  }\n}\n')


add("esp32", "led", esp(
    '        pin 2 as output;\n        led on pin 2;\n        read pin 2 as level;\n'
    '        prt_("led={}", level);\n'))
add("esp32", "analog", esp(
    '        set analog pin 34 to 3000;\n        read analog pin 34 as raw;\n'
    '        prt_("raw={}", raw);\n'))
add("esp32", "pwm-dac", esp(
    '        pwm pin 4 duty 128;\n        set dac pin 25 to 200;\n'
    '        prt_("pwm dac set");\n'))
add("esp32", "touch", esp(
    '        touch pin 4;\n        read touch pin 4 as th;\n'
    '        release touch pin 4;\n        read touch pin 4 as th2;\n'
    '        prt_("{} {}", th, th2);\n'))
add("esp32", "temp-hall", esp(
    '        set temperature to 31.5;\n        read temperature as temp;\n'
    '        set hall sensor to - 42;\n        read hall sensor as hall;\n'
    '        prt_("{} {}", temp, hall);\n'))
add("esp32", "wifi", esp(
    '        wifi connect "home" "secret";\n        wifi status as ws;\n'
    '        prt_("wifi={}", ws);\n        wifi disconnect;\n'
    '        wifi status as ws2;\n        prt_("wifi2={}", ws2);\n'))
add("esp32", "bluetooth", esp(
    '        bluetooth advertise "RoLangESP";\n        bluetooth name as bn;\n'
    '        prt_("bt={}", bn);\n'))
add("esp32", "serial", esp(
    '        serial begin 115200;\n        serial print "from serial";\n'
    '        prt_("serial done");\n'))
add("esp32", "i2c-spi", esp(
    '        simulate i2c 104 with "pong";\n        i2c begin;\n'
    '        i2c send to 105 "ping";\n        i2c receive from 104 as data;\n'
    '        prt_("i2c={}", data);\n'
    '        spi begin;\n        spi send "loopback";\n        spi receive as echoed;\n'
    '        prt_("spi={}", echoed);\n'))
add("esp32", "every", esp(
    '        watchdog on;\n        wait 1 milliseconds;\n'
    '        every 1 milliseconds 2 times {\n            prt_("tick");\n          }\n        }\n'
    '        deep sleep;\n        prt_("unreachable");\n'))

# ---------------------------------------------------------------- arduino
def ard(body, extra=""):
    return ('rolang::mod::<arduino>\nrolang::import::<quickprt>\n' + extra +
            'stack->main() {\n    arduino {\n        setup {\n'
            '            pin 13 as output;\n            serial begin 9600;\n'
            '          }\n        }\n        loop {\n' + body +
            '          }\n        }\n      }\n    }\n    prt_("stopped");\n  }\n}\n')


add("arduino", "blink-twice", ard(
    '            led on pin 13;\n            wait 1 milliseconds;\n'
    '            led off pin 13;\n            n += 1;\n'
    '            if n >= 2 {\n                deep sleep;\n              }\n            }\n',
    'let mut n: i64 = 0;\n'))
add("arduino", "analog-read", ard(
    '            set analog A1 to 777;\n            read analog A1 as raw;\n'
    '            serial print raw;\n            deep sleep;\n'))
add("arduino", "serial-print", ard(
    '            serial print "blink";\n            deep sleep;\n'))
add("arduino", "pin-modes", ard(
    '            pin 7 as input;\n            read pin 7 as v;\n'
    '            serial print v;\n            deep sleep;\n'))
add("arduino", "count-led", ard(
    '            led on pin 13;\n            n += 1;\n'
    '            if n >= 3 {\n                deep sleep;\n              }\n            }\n',
    'let mut n: i64 = 0;\n'))
add("arduino", "analog-a0", ard(
    '            set analog A0 to 123;\n            read analog A0 as raw;\n'
    '            serial print raw;\n            deep sleep;\n'))
add("arduino", "wait-loop", ard(
    '            wait 2 milliseconds;\n            n += 1;\n'
    '            if n >= 2 {\n                deep sleep;\n              }\n            }\n',
    'let mut n: i64 = 0;\n'))
add("arduino", "led-off-first", ard(
    '            led off pin 13;\n'
    '            read pin 13 as v;\n'
    '            serial print v;\n            deep sleep;\n'))
add("arduino", "serial-number", ard(
    '            serial print 42;\n            deep sleep;\n'))
add("arduino", "two-pins", ard(
    '            pin 8 as output;\n            led on pin 8;\n'
    '            read pin 8 as v;\n            serial print v;\n            deep sleep;\n'))

# ---------------------------------------------------------------- raspberrypi
def rpi(body):
    return ('rolang::mod::<raspberrypi>\nrolang::import::<quickprt>\n'
            'stack->main() {\n    raspberrypi {\n' + body +
            '      }\n    }\n    prt_("done");\n  }\n}\n')


add("raspberrypi", "gpio-out", rpi(
    '        pin 17 as output;\n        led on pin 17;\n        read pin 17 as v;\n'
    '        prt_("gpio={}", v);\n'))
add("raspberrypi", "gpio-in", rpi(
    '        pin 27 as input;\n        set pin 27 high;\n        read pin 27 as level;\n'
    '        prt_("gpio27={}", level);\n'))
add("raspberrypi", "temperature", rpi(
    '        read temperature as cpu;\n        prt_("cpu={}", cpu);\n'
    '        set temperature to 52.25;\n        read temperature as cpu2;\n'
    '        prt_("cpu2={}", cpu2);\n'))
add("raspberrypi", "camera", rpi(
    '        camera capture "shot1.jpg";\n        camera last as shot;\n'
    '        prt_("shot={}", shot);\n'))
add("raspberrypi", "display", rpi(
    '        display text "hello pi";\n        prt_("displayed");\n'))
add("raspberrypi", "pwm", rpi(
    '        pwm pin 18 duty 99;\n        prt_("pwm set");\n'))
add("raspberrypi", "wifi", rpi(
    '        wifi connect "home" "secret";\n        wifi status as ws;\n'
    '        prt_("wifi={}", ws);\n'))
add("raspberrypi", "bluetooth", rpi(
    '        bluetooth advertise "RoLangPi";\n        bluetooth name as bn;\n'
    '        prt_("bt={}", bn);\n'))
add("raspberrypi", "wait-sleep", rpi(
    '        wait 1 milliseconds;\n        prt_("waited");\n        deep sleep;\n'
    '        prt_("unreachable");\n'))
add("raspberrypi", "combo", rpi(
    '        pin 22 as output;\n        led on pin 22;\n'
    '        camera capture "a.jpg";\n        display text "combo";\n'
    '        prt_("combo done");\n'))

# ---------------------------------------------------------------- code mod
def codep(lang, body, ret_code=False):
    if ret_code:
        return ('rolang::mod::<code>\nrolang::import::<quickprt>\n'
                'build-> snippet() -> code {\n'
                f'    start_coding("{lang}") {{\n' + body + '\n    }\n'
                '    end_code();\n  }\n}\n'
                'stack->main() {\n'
                '    let src: code = snippet();\n'
                '    prt_("chars={}", src.len);\n'
                '  }\n}\n')
    return ('rolang::mod::<code>\nrolang::import::<quickprt>\n'
            'stack->main() {\n'
            f'    start_coding("{lang}") {{\n' + body + '\n    }\n'
            '    prt_("after");\n  }\n}\n')


add("code", "python-arith", codep("python",
                                 'print("py", 20 + 22)'), tool="python3")
add("code", "python-loop", codep("python",
                                 'for i in range(3):\n    print("n", i)'), tool="python3")
add("code", "c-program", codep("c",
    '#include <stdio.h>\nint main(void) { printf("c %d\\n", 41 + 1); return 0; }'),
    tool="cc")
add("code", "c-loop", codep("c",
    '#include <stdio.h>\nint main(void) { for (int i = 0; i < 3; i++) printf("%d", i); printf("\\n"); return 0; }'),
    tool="cc")
add("code", "cpp-program", codep("c++",
    '#include <iostream>\nint main() { std::cout << "cpp " << 6 * 7 << std::endl; return 0; }'),
    tool="c++")
add("code", "go-program", codep("golang",
    'package main\nimport "fmt"\nfunc main() { fmt.Println("go", 20+22) }'),
    tool="go")
add("code", "go-loop", codep("golang",
    'package main\nimport "fmt"\nfunc main() { for i := 0; i < 3; i++ { fmt.Print(i) }; fmt.Println() }'),
    tool="go")
add("code", "rust-program", codep("rust",
    'fn main() { println!("rust {}", 20 + 22); }'), tool="rustc", timeout=120)
add("code", "rust-loop", codep("rust",
    'fn main() { for i in 0..3 { print!("{}", i); } println!(); }'),
    tool="rustc", timeout=120)
add("code", "python-return-src", codep("python",
                                       'print("returned")', ret_code=True),
    tool="python3")


# ---------------------------------------------------------------- flipper mod
def flip_zero(body):
    return ('rolang::mod::<flipper>\nrolang::import::<quickprt>\n'
            'stack->main() {\n    flipper {\n' + body +
            '      }\n    }\n  }\n}\n')


def flip_one(body):
    return ('rolang::mod::<flipper>\nrolang::import::<quickprt>\n'
            'stack->main() {\n    flipper one {\n' + body +
            '      }\n    }\n  }\n}\n')


add("flipper", "subghz-listen", flip_zero(
    '        listen for subghz signal as sig;\n'
    '        prt_("sig={}", sig);\n'))
add("flipper", "garage-replay", flip_zero(
    '        create garage test signal as sig;\n'
    '        test garage door signal sig as ok;\n'
    '        replay subghz signal sig;\n'
    '        transmission count as tx;\n'
    '        prt_("ok={} tx={}", ok, tx);\n'))
add("flipper", "gate-and-freq", flip_zero(
    '        create gate test signal as sig;\n'
    '        test gate signal sig as ok;\n'
    '        set subghz frequency to 868350000;\n'
    '        read subghz frequency as f;\n'
    '        prt_("gate={} freq={}", ok, f);\n'))
add("flipper", "rfid-nfc", flip_zero(
    '        read rfid card as uid;\n'
    '        write rfid "05:66:77:88" to blank card;\n'
    '        read rfid card as uid2;\n'
    '        read nfc tag as data;\n'
    '        analyze mifare card as report;\n'
    '        prt_("{} {} {}", uid, uid2, report);\n'))
add("flipper", "infrared-ir", flip_zero(
    '        record infrared signal as sig;\n'
    '        send universal remote "volume-up" to tv;\n'
    '        control air conditioner at 24 degrees;\n'
    '        prt_("ir={}", sig);\n'))
add("flipper", "ibutton-access", flip_zero(
    '        read ibutton as bid;\n'
    '        emulate ibutton bid;\n'
    '        test access control with card bid as ok;\n'
    '        prt_("{} ok={}", bid, ok);\n'))
add("flipper", "usb-ble", flip_zero(
    '        emulate usb keyboard typing "lab";\n'
    '        test badusb script "STRING hi" as report;\n'
    '        scan for bluetooth devices as devices;\n'
    '        prt_("{} {}", report, devices);\n'))
add("flipper", "gpio-sensors", flip_zero(
    '        pin 3 as output;\n'
    '        led on pin 3;\n'
    '        set analog pin 34 to 1500;\n'
    '        measure voltage on pin 34 as v;\n'
    '        measure resistance on pin 3 as r;\n'
    '        read sensor "humidity" as h;\n'
    '        prt_("v={} r={} h={}", v, r, h);\n'))
add("flipper", "storage-apps", flip_zero(
    '        save data "payload" to file "a.txt";\n'
    '        read data from file "a.txt" as d;\n'
    '        make custom app "hello" as app;\n'
    '        run custom app app as result;\n'
    '        create game "snake" as game;\n'
    '        play game game as score;\n'
    '        prt_("{} {} score={}", d, result, score);\n'))
add("flipper", "one-linux-net", flip_one(
    '        open linux terminal;\n'
    '        run terminal command "echo tour" as out;\n'
    '        connect wifi to "HomeNet-5G" as ok;\n'
    '        connect wireguard to "peer1" as tunnel;\n'
    '        measure power consumption as watts;\n'
    '        prt_("{} {} {} {}", out, ok, tunnel, watts);\n'))
add("flipper", "one-compile-run", flip_one(
    '        write python program "hello.py" with "print(1)";\n'
    '        compile program "hello.py" as binary;\n'
    '        run program "hello.py" as output;\n'
    '        prt_("{} {}", binary, output);\n'))
add("flipper", "one-network-services", flip_one(
    '        discover network devices as devices;\n'
    '        scan ports on "labhost" as ports;\n'
    '        analyze dns for "example.com" as answer;\n'
    '        prt_("{} {} {}", devices, ports, answer);\n'))

# ---------------------------------------------------------------- colorgirl mod
def cgp(body):
    return qp(body, 'rolang::mod::<colorgirl>\n')


add("colorgirl", "plain-color", cgp(
    '    prt_("{}red{}", color_red, color_reset);'))
add("colorgirl", "neon-form", cgp(
    '    prt_("{}neon{}", color_red::mod::<neon>, color_reset);'))
add("colorgirl", "bg-and-style", cgp(
    '    prt_("{}bold on blue{}", style_bold + color_bg_blue, color_reset);'))
add("colorgirl", "bright-colors", cgp(
    '    prt_("{}magenta{} on {}cyan{}", color_bright_magenta, color_reset, '
    'color_bg_bright_cyan, color_reset);'))
add("colorgirl", "alias-def", cgp(
    '    sunny::mod::<neon> = color_yellow::mod::<neon>;\n'
    '    prt_("{}warm{}", sunny, color_reset);'))
add("colorgirl", "concat-var", cgp(
    '    let label := color_green + "go" + color_reset;\n'
    '    prt_("label={}", label);'))

# ---------------------------------------------------------------- web_dev mod
def webfn(name, lang, body):
    return (f'build-> {name}() -> code {{\n'
            f'    start_coding("{lang}") {{\n        {body}\n    }}\n'
            f'    end_code();\n  }}\n}}\n')


_WEB_HEAD = ('rolang::mod::<code>\nrolang::mod::<web_dev>\n'
             + webfn("wh", "html", "<p>ten each page</p>")
             + webfn("wc", "css", "p { color: teal; }")
             + webfn("wj", "javascript", "console.log(1);"))

add("web_dev", "bound-page", qp(
    '    let page := build_web_page(wh(), wc(), wj());\n'
    '    prt_("{}", page);', _WEB_HEAD))
add("web_dev", "styled-and-scripted", qp(
    '    let page := build_web_page(wh(), wc(), wj());\n'
    '    prt_("styled={} scripted={}", page.contains("<style>"), page.contains("<script>"));',
    _WEB_HEAD))
add("web_dev", "vars-then-bind", qp(
    '    let page_html := wh();\n    let page_css := wc();\n    let page_js := wj();\n'
    '    let page := build_web_page(page_html, page_css, page_js);\n'
    '    prt_("len={}", page.len);', _WEB_HEAD))
add("web_dev", "blank-css-js", qp(
    '    let page := build_web_page(wh(), "", "");\n'
    '    prt_("plain={}", page.contains("<style>") || page.contains("<script>"));',
    _WEB_HEAD))
add("web_dev", "capture-only-code-mod", qp(
    '    prt_("len={}", wh().len);',
    'rolang::mod::<code>\n' + webfn("wh", "html", "<p>captured</p>")))
add("web_dev", "full-document", qp(
    '    prt_("{}", build_web_page(fh(), wc(), wj()));',
    'rolang::mod::<code>\nrolang::mod::<web_dev>\n'
    + webfn("fh", "html", "<html><head><title>T</title></head><body><p>x</p></body></html>")
    + webfn("wc", "css", "p { margin: 0; }")
    + webfn("wj", "javascript", "console.log(2);")))

# ---------------------------------------------------------------- backend import
_BE_HEAD = ('rolang::import::<backend>\nrolang::import::<quickprt>\n'
            'build-> be_pong() -> void {\n'
            '    reply_text(200, "pong-" + request_param("id"));\n'
            '  }\n}\n')
add("backend", "register-all", qp(
    '    let app = create_backend();\n'
    '    prt_("{} {} {} {} {} {}", on_get(app, "/a", be_pong), on_post(app, "/b", be_pong), '
    'on_put(app, "/c", be_pong), on_delete(app, "/d", be_pong), on_patch(app, "/e", be_pong), '
    'on_route(app, "GET", "/f", be_pong));',
    _BE_HEAD))
add("backend", "middleware-and-health", qp(
    '    let app = create_backend();\n'
    '    prt_("{} {} {}", on_not_found(app, be_pong), add_health_check(app), serve_files(app, "/s", "/tmp"));\n'
    '    allow_any_origin(app);\n'
    '    log_requests(app);\n'
    '    limit_requests(app, 100);\n'
    '    limit_body(app, 4096);\n'
    '    require_api_key(app, "secret");\n'
    '    prt_("ready");',
    _BE_HEAD))
add("backend", "live-loopback", (
    'rolang::import::<backend>\n'
    'rolang::import::<socket>\n'
    'rolang::import::<thread/multiproc/asyncio>\n'
    'rolang::import::<time>\n'
    'rolang::import::<quickprt>\n'
    'build-> be_pong() -> void {\n'
    '    reply_text(200, "pong-" + request_param("id"));\n'
    '  }\n}\n'
    'build-> be_serve(app: i64, port: i64) -> i64 {\n'
    '    serve_requests(app, port, 1);\n'
    '    return 0;\n'
    '  }\n}\n'
    'stack->main() {\n'
    '    let app = create_backend();\n'
    '    on_get(app, "/ping/:id", be_pong);\n'
    '    start thread be_serve(app, __PORT__) as job;\n'
    '    let mut up: bool = false;\n'
    '    for i in 0..50 {\n'
    '        probe "127.0.0.1:__PORT__" as up_now;\n'
    '        if up_now { up = true; break; }}\n'
    '        sleep for 100 milliseconds;\n'
    '      }\n'
    '    }\n'
    '    prt_("up={} body={}", up, backend_get("http://127.0.0.1:__PORT__/ping/7"));\n'
    '    wait for job;\n'
    '    prt_("done");\n'
    '  }\n}\n'))
add("backend", "bad-handle", qp(
    '    prt_("{}", on_get(9999, "/x", be_pong));',
    _BE_HEAD))
add("backend", "outside-handler", qp(
    '    prt_("{}", request_method());',
    'rolang::import::<backend>\n'))

# ---------------------------------------------------------------- wifi imports
def wifip(body):
    return qp(body, 'rolang::import::<wifi>\n')


for _nm, _ssid in [
    ("basic", "Home Net"), ("spaces-dash", "Cafe-WiFi 5G"),
    ("exact-32", "A" * 32), ("twice", "LabNet"),
    ("unicode", "Café Net"), ("apostrophe", "Joe's Net"),
]:
    add("wifi", _nm, wifip(
        f'    prt_("started={{}}", name_and_start_wifi("{_ssid}"));',
    ), fake_wireless=True)
add("wifi", "twice-both", wifip(
    '    prt_("{} {}", name_and_start_wifi("One"), name_and_start_wifi("Two"));',
), fake_wireless=True)
add("wifi", "variable", wifip(
    '    let ssid := "LabNet";\n    prt_("started={}", name_and_start_wifi(ssid));',
), fake_wireless=True)
add("wifi", "empty-name", wifip(
    '    prt_("started={}", name_and_start_wifi(""));',
), fake_wireless=True)
add("wifi", "too-long", wifip(
    '    prt_("started={}", name_and_start_wifi("' + "B" * 33 + '"));',
), fake_wireless=True)
add("wifi", "control-char", wifip(
    r'    prt_("started={}", name_and_start_wifi("bad	name"));',
), fake_wireless=True)

# ---------------------------------------------------------------- blues imports
def bluesp(body):
    return qp(body, 'rolang::import::<blues>\n')


for _nm, _alias in [
    ("basic", "My Blues"), ("spaces", "Desk Speaker"),
    ("long-100", "C" * 100), ("exact-248", "B" * 248),
    ("unicode", "Bluëtöoth"),
]:
    add("blues", _nm, bluesp(
        f'    prt_("started={{}}", name_and_start_blues("{_alias}"));',
    ), fake_wireless=True)
add("blues", "twice-both", bluesp(
    '    prt_("{} {}", name_and_start_blues("One"), name_and_start_blues("Two"));',
), fake_wireless=True)
add("blues", "variable", bluesp(
    '    let alias := "Desk Speaker";\n    prt_("started={}", name_and_start_blues(alias));',
), fake_wireless=True)
add("blues", "empty-name", bluesp(
    '    prt_("started={}", name_and_start_blues(""));',
), fake_wireless=True)
add("blues", "too-long", bluesp(
    '    prt_("started={}", name_and_start_blues("' + "D" * 249 + '"));',
), fake_wireless=True)
add("blues", "control-char", bluesp(
    r'    prt_("started={}", name_and_start_blues("bad\nname"));',
), fake_wireless=True)


add("wifi", "chained-password", wifip(
    '    prt_("started={}", name_and_start_wifi("LabNet").create_password("password123"));',
), fake_wireless=True)
add("wifi", "start-stop-status", wifip(
    '    prt_("{} {} {}", start_wifi_hotspot("OfficeNet", "password999"), wifi_hotspot_active(), stop_wifi_hotspot());',
), fake_wireless=True)
add("blues", "chained-pin", bluesp(
    '    prt_("started={}", name_and_start_blues("My Blues").create_password("1234"));',
), fake_wireless=True)
add("blues", "discoverable-name", bluesp(
    '    prt_("{} {} name={}", set_bluetooth_discoverable(true), set_bluetooth_discoverable(false), bluetooth_name());',
), fake_wireless=True)

def free_port():
    s = socket.socket()
    s.bind(("127.0.0.1", 0))
    p = s.getsockname()[1]
    s.close()
    return p


def run_one(case, idx):
    tool = case["tool"]
    if tool and not shutil.which(tool, path=case.get("toolpath", os.environ["PATH"])):
        # common install spots
        for cand in (os.path.expanduser("~/.cargo/bin"), "/tmp/opencode/dotnet",
                     os.path.expanduser("~/.local/share/mise shims")):
            pass
        return (case, "SKIP", f"tool {tool} not found", 0.0, 0.0)
    src = case["src"]
    port = 24000 + idx * 13
    if "__PORT__" in src:
        src = src.replace("__PORT__", str(port))
    tmp = tempfile.mkdtemp(prefix="rolang_ten_")
    env = dict(os.environ)
    env["ROLANG_GUI_HEADLESS"] = "1"
    env["ROLANG_AI_SIM"] = "1"
    extra = os.pathsep.join([os.path.expanduser("~/.cargo/bin"),
                             os.path.expanduser("~/.local/bin")])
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
        env["PATH"] = fakebin + os.pathsep + env["PATH"]
    http_proc = None
    if case.get("http_server"):
        with open(os.path.join(tmp, "hello.txt"), "w") as f:
            f.write("hello-from-server\n")
        http_proc = subprocess.Popen(
            [sys.executable, "-m", "http.server", str(port), "--bind", "127.0.0.1",
             "--directory", tmp],
            stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        for _ in range(50):
            try:
                with socket.create_connection(("127.0.0.1", port), timeout=0.2):
                    break
            except OSError:
                time.sleep(0.1)
    prog = os.path.join(tmp, "prog.ro")
    with open(prog, "w") as f:
        f.write(src)
    t0 = time.time()
    try:
        i = subprocess.run([BIN, "run", prog] + case["args"], cwd=tmp, env=env,
                           input=case["stdin"], capture_output=True, text=True,
                           timeout=case["timeout"])
        interp = (i.returncode, i.stdout, i.stderr)
    except subprocess.TimeoutExpired:
        return (case, "FAIL", "interp timeout", 0.0, 0.0)
    t_interp = time.time() - t0
    binpath = os.path.join(tmp, "prog_bin")
    t0 = time.time()
    try:
        c = subprocess.run([BIN, "compile", prog, "-o", binpath], cwd=tmp, env=env,
                           capture_output=True, text=True, timeout=180)
    except subprocess.TimeoutExpired:
        return (case, "FAIL", "compile timeout", t_interp, 0.0)
    t_compile = time.time() - t0
    if c.returncode != 0:
        return (case, "FAIL", "compile: " + c.stderr.strip()[-400:], t_interp, t_compile)
    t0 = time.time()
    try:
        n = subprocess.run([binpath] + case["args"], cwd=tmp, env=env,
                           input=case["stdin"], capture_output=True, text=True,
                           timeout=case["timeout"])
        native = (n.returncode, n.stdout, n.stderr)
    except subprocess.TimeoutExpired:
        return (case, "FAIL", "native timeout", t_interp, t_compile)
    t_native = time.time() - t0

    def norm(s):
        return s.replace(tmp, "$TMP").replace(prog, "prog.ro")

    if (interp[0] == native[0] and interp[1] == native[1]
            and norm(interp[2]) == norm(native[2])):
        if http_proc:
            http_proc.kill()
        return (case, "ok", "", t_interp, t_native)
    detail = (f"exit i={interp[0]} n={native[0]}; "
              f"stdout i={interp[1][:200]!r} n={native[1][:200]!r}; "
              f"stderr i={norm(interp[2])[:200]!r} n={norm(native[2])[:200]!r}")
    if http_proc:
        http_proc.kill()
    return (case, "FAIL", detail, t_interp, t_native)


def main():
    only = sys.argv[1] if len(sys.argv) > 1 else None
    cases = [c for c in CASES if not only or c["area"] == only]
    print(f"rolang ten-each: {len(cases)} programs "
          f"({len(set(c['area'] for c in cases))} areas), bin={BIN}")
    results = []
    with ThreadPoolExecutor(max_workers=4) as ex:
        futs = [ex.submit(run_one, c, i) for i, c in enumerate(cases)]
        for f in futs:
            results.append(f.result())
    areas = {}
    for case, status, detail, ti, tn in results:
        a = areas.setdefault(case["area"], {"ok": 0, "fail": 0, "skip": 0,
                                            "ti": 0.0, "tn": 0.0, "worst": None})
        if status == "ok":
            a["ok"] += 1
        elif status == "SKIP":
            a["skip"] += 1
        else:
            a["fail"] += 1
            print(f"FAIL {case['area']}/{case['name']}: {detail}")
            print(f"  --- source ---\n{case['src']}")
        a["ti"] += ti
        a["tn"] += tn
        if status == "ok" and (a["worst"] is None or tn > a["worst"][1]):
            a["worst"] = (case["name"], tn)
    total_fail = 0
    for area in sorted(areas):
        a = areas[area]
        total_fail += a["fail"]
        w = a["worst"]
        print(f"{area:16s} ok={a['ok']:2d} fail={a['fail']} skip={a['skip']} "
              f"interp={a['ti']:.2f}s native={a['tn']:.2f}s"
              + (f" slowest={w[0]} {w[1] * 1000:.0f}ms" if w else ""))
    print(f"TOTAL fail={total_fail} skip={sum(a['skip'] for a in areas.values())}")
    return 1 if total_fail else 0


if __name__ == "__main__":
    sys.exit(main())
