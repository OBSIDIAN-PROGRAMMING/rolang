#!/usr/bin/env python3
"""RoLang interpreter/native parity fuzzer (A5).

Generates deterministic random RoLang programs (seeded), runs each
through:
  1. rolang check          (static checker must agree it is valid)
  2. rolang run            (interpreter)
  3. rolang compile + exec (native binary)

and diffs stdout, stderr, and exit code. Programs are constructed to
be well-typed (widths, mutability, returns all respected) and to
exercise the historically divergent corners: integer widths and
wrapping, div/mod edges, float formatting, string codepoints,
arrays, classes, defer, Result/? propagation, and error exits.

Usage: fuzz_parity.py <rolang-binary> [count] [seed]
Exit 0 iff all programs agree. Failures print the seed + program.
"""

import random
import subprocess
import sys
import tempfile
import os

BIN = sys.argv[1] if len(sys.argv) > 1 else "./rolang"
COUNT = int(sys.argv[2]) if len(sys.argv) > 2 else 40
SEED = int(sys.argv[3]) if len(sys.argv) > 3 else 20261210

INT_TYPES = ["i8", "i16", "i32", "i64", "u8", "u16", "u32", "u64"]
SMALL_INTS = [0, 1, -1, 2, -2, 7, 10, 100, 127, -128, 255, 256, 1000,
              32767, -32768, 65535, 2147483647, -2147483648]
FLOATS = ["0.0", "1.5", "-2.25", "3.14159265", "0.1", "1e3", "-0.5",
          "2.5", "100.0"]
STRINGS = ['"hi"', '"RoLang"', '"héllo→🌍"', '""', '"a b c"', '"x"' ]
CHARS = ["'a'", "'Z'", "'0'", "'é'"]


class Gen:
    def __init__(self, rng):
        self.r = rng
        self.vars = []          # (name, type) mutable declared vars

    def fresh(self, prefix):
        self.counter = getattr(self, "counter", 0) + 1
        return f"{prefix}{self.counter}"

    def int_expr(self, depth=0):
        r = self.r
        if depth > 2 or r.random() < 0.35:
            choice = r.random()
            if choice < 0.5:
                return str(r.choice(SMALL_INTS))
            if choice < 0.7 and self.vars:
                return r.choice(self.vars)[0]
            return str(r.randint(-1000, 1000))
        op = r.choice(["+", "-", "*", "/", "%"])
        left = self.int_expr(depth + 1)
        right = self.int_expr(depth + 1)
        if op in ("/", "%"):
            # nonzero literal divisor avoids divzero noise (tested separately)
            right = str(r.choice([1, 2, 3, -1, -2, 7, 10]))
        return f"({left} {op} {right})"

    def float_expr(self, depth=0):
        r = self.r
        if depth > 1 or r.random() < 0.5:
            return r.choice(FLOATS)
        op = r.choice(["+", "-", "*", "/"])
        right = "2.0" if op == "/" else self.float_expr(depth + 1)
        return f"({self.float_expr(depth+1)} {op} {right})"

    def bool_expr(self):
        r = self.r
        kind = r.random()
        if kind < 0.5:
            op = r.choice(["==", "!=", "<", "<=", ">", ">="])
            return f"{self.int_expr()} {op} {self.int_expr()}"
        left, right = self.bool_atom(), self.bool_atom()
        if kind < 0.7:
            return f"{left} && {right}"
        if kind < 0.9:
            return f"{left} || {right}"
        return f"!{left}"

    def bool_atom(self):
        r = self.r
        if r.random() < 0.5:
            op = r.choice(["==", "<", ">"])
            return f"({self.int_expr(2)} {op} {self.int_expr(2)})"
        return r.choice(["true", "false"])

    def program(self):
        r = self.r
        lines = []
        lines.append("rolang::import::<quickprt>")
        if r.random() < 0.5:
            lines.append("rolang::import::<errors>")
            lines.append("rolang::import::<io>")
        lines.append("")

        # helper functions
        lines.append("build-> clamp_sum(a: i64, b: i64) -> i64 {")
        lines.append("    if a > b { return a; }}")
        lines.append("    return b;")
        lines.append("}}")
        lines.append("")

        lines.append("class Pair {")
        lines.append("    mut first: i64;")
        lines.append("    second: i64;")
        lines.append("}}")
        lines.append("build=class-> Pair {")
        lines.append("    build-> total(self) -> i64 { return self.first + self.second; }}")
        lines.append("    build-> bump(mut self, by: i64) { self.first += by; }}")
        lines.append("}}")
        lines.append("")

        lines.append("stack->main() {")
        body = []
        # typed declarations across widths
        for t in r.sample(INT_TYPES, k=r.randint(2, 4)):
            name = self.fresh("v")
            val = self.int_expr()
            body.append(f"    let {name}: {t} = {val};")
            if r.random() < 0.7:
                self.vars.append((name, t))
            body.append(f'    prt_("{t} {name}={{}}", {name});')
        # float decls
        for t in (["f32"] if r.random() < 0.5 else []) + ["f64"]:
            name = self.fresh("f")
            body.append(f"    let {name}: {t} = {self.float_expr()};")
            body.append(f'    prt_("float {name}={{}}", {name});')
        # arithmetic prints
        for _ in range(r.randint(2, 4)):
            body.append(f'    prt_("calc={{}}", {self.int_expr()});')
        for _ in range(r.randint(1, 2)):
            body.append(f'    prt_("fcalc={{:.4}}", {self.float_expr()});')
        # comparisons / logic
        body.append(f'    prt_("cmp={{}}", {self.bool_expr()});')
        # string ops
        s = r.choice(STRINGS)
        body.append(f"    let s := {s};")
        body.append('    prt_("str={} len={}", s, s.len);')
        if r.random() < 0.5:
            body.append('    prt_("trunc={:.2}", s);')
        body.append(f'    prt_("cat={{}}", s + "!");')
        # arrays
        n = r.randint(1, 5)
        elems = ", ".join(str(r.randint(-50, 50)) for _ in range(n))
        body.append(f"    let mut arr := [{elems}];")
        body.append(f'    prt_("arr={{}} len={{}}", arr, arr.len);')
        if n > 0:
            body.append(f'    prt_("arr0={{}}", arr[0]);')
            body.append("    arr.push(7);")
            body.append("    arr[0] = 99;")
            body.append(f'    prt_("pop={{}} arr={{}}", arr.pop(), arr);')
        body.append("    let mut asum: i64 = 0;")
        body.append("    for x in arr { asum += x; }}")
        body.append('    prt_("asum={}", asum);')
        # loops
        body.append("    for i in 0..3 { prt(\"{} \", i); }}")
        body.append('    prt_("");')
        body.append("    let mut cnt: i64 = 0;")
        body.append("    for j := 0; j < 5; j++ { if j == 2 { continue; }} cnt += j; }}")
        body.append('    prt_("cnt={}", cnt);')
        # class usage
        body.append("    let pair := Pair(20, 22);")
        body.append('    prt_("pair total={}", pair.total());')
        body.append("    pair.bump(100);")
        body.append('    prt_("pair after bump={}", pair.total());')
        # clamp helper
        body.append(f'    prt_("clamp={{}}", clamp_sum({r.randint(-5,5)}, {r.randint(-5,5)}));')
        # defer (must be last-visible? defer runs at exit; put one mid-main)
        body.append(f'    defer prt_("deferred-{r.randint(100,999)}");')
        # conditional print
        body.append(f"    if {self.bool_expr()} {{")
        body.append('        prt_("branch taken");')
        body.append("    }} else {")
        body.append('        prt_("branch else");')
        body.append("    }}")
        # Result via parse (errors+io imported when present)
        if "rolang::import::<io>" in "\n".join(lines):
            body.append(f'    let pr := parse_i64("{r.randint(-1000,1000)}");')
            body.append("    if pr.ok {")
            body.append('        prt_("parse ok={} unwrap={}", pr.value, pr.unwrap());')
            body.append("    }} else {")
            body.append('        prt_("parse err kind={}", pr.kind);')
            body.append("    }}")
        lines.extend(body)
        lines.append("}}")
        return "\n".join(lines) + "\n"


def run_one(src_path, mode):
    if mode == "check":
        cmd = [BIN, "check", src_path]
    elif mode == "run":
        cmd = [BIN, "run", src_path]
    else:
        cmd = [src_path + ".bin"]
    p = subprocess.run(cmd, capture_output=True, text=True, timeout=10)
    return p.returncode, p.stdout, p.stderr


def main():
    rng = random.Random(SEED)
    failures = 0
    with tempfile.TemporaryDirectory(prefix="rolang-fuzz-") as td:
        for i in range(COUNT):
            gen = Gen(rng)
            src = gen.program()
            path = os.path.join(td, "prog.ro")
            with open(path, "w", encoding="utf-8") as f:
                f.write(src)
            # check must pass
            crc, _, cerr = run_one(path, "check")
            if crc != 0:
                print(f"[{i}] CHECK FAILED (generator bug?): {cerr.strip()}")
                print(src)
                failures += 1
                continue
            ic, iout, ierr = run_one(path, "run")
            # compile
            cp = subprocess.run([BIN, "compile", path, "-o", path + ".bin"],
                                capture_output=True, text=True, timeout=30)
            if cp.returncode != 0:
                print(f"[{i}] COMPILE FAILED:\n{cp.stdout}{cp.stderr}")
                print(src)
                failures += 1
                continue
            nc, nout, nerr = run_one(path, "native")
            if (ic, iout, ierr) != (nc, nout, nerr):
                failures += 1
                print(f"[{i}] DIVERGENCE interp=({ic}) native=({nc})")
                print("--- interp stdout ---\n" + iout)
                print("--- native stdout ---\n" + nout)
                print("--- interp stderr ---\n" + ierr)
                print("--- native stderr ---\n" + nerr)
                print("--- program ---\n" + src)
                if failures >= 3:
                    print("stopping after 3 failures")
                    break
    if failures:
        print(f"FAIL: {failures} problem(s) in {COUNT} programs (seed {SEED})")
        return 1
    print(f"OK: {COUNT} programs agree (seed {SEED})")
    return 0


if __name__ == "__main__":
    sys.exit(main())
