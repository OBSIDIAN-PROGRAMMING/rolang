#!/usr/bin/env python3
"""Generate the 100 torture cases for run_torture.py.

Each case is a small deterministic .ro program that prints a checksum.
Usage: python3 benchmarks/torture100/gen_cases.py
Cases land in benchmarks/torture100/cases/NNN_<name>.ro.
"""
import os

HERE = os.path.dirname(os.path.abspath(__file__))
OUT = os.path.join(HERE, "cases")

CASES = []  # (filename, source)


def case(name, src):
    CASES.append((name, src.rstrip() + "\n"))


QP = "rolang::import::<quickprt>\n"


def main_fn(body, imports=QP):
    return imports + "\nstack->main() {\n" + body + "\n}\n}\n"


# ---------------------------------------------------------------- A: startup
case("001_startup_hello.ro", main_fn(
    '    prt_("hello {} {}", "world", 42);'))

# 002: 1500 function definitions; call each once (parse + lookup breadth)
fns = "".join(f'build-> f{k}(x: i64) -> i64 {{ return x + {k}; }}}}'.replace("}}}}", "}}") + "\n"
              for k in range(1500))
calls = "".join(f"    s += f{k}(1);\n" for k in range(1500))
case("002_many_functions.ro",
     QP + "\n" + fns + "\nstack->main() {\n    let mut s: i64 = 0;\n" + calls +
     '    prt_("s={}", s);\n}\n}\n')

# 003: 400 locals in one scope
lets = "".join(f"    let mut v{k}: i64 = {k};\n" for k in range(400))
expr = "+".join(f"v{k}" for k in range(400))
case("003_many_locals.ro", main_fn(lets + f'    prt_("s={{}}", {expr});'))

# 004: 80-deep nested if blocks
depth = 80
lines = ["    let mut s: i64 = 0;"]
for _ in range(depth):
    lines.append("    if true {")
lines.append("        s += 1;")
for _ in range(depth):
    lines.append("    }")
    lines.append("    }")
lines.append('    prt_("s={}", s);')
case("004_deep_nesting.ro", main_fn("\n".join(lines)))

# 005: 20000 comment lines before the program
comments = "// filler line for the lexer to chew on\n" * 20000
case("005_long_comment.ro", comments + main_fn('    prt_("s={}", 7);'))

# 006: 100k-char string literal
big = "ab" * 50000
case("006_long_literal.ro", main_fn(
    f'    let s := "{big}";\n'
    '    prt_("len={} a={} b={}", s.len, ord(s[0]), ord(s[99999]));'))

# 007: one 4000-term expression
chain = "+".join(["1"] * 4000)
case("007_long_expr_chain.ro", main_fn(
    f"    let x: i64 = {chain};\n"
    '    prt_("x={}", x);'))

# 008: 50k-element array literal
arr = ",".join(str(i) for i in range(50000))
case("008_big_array_literal.ro", main_fn(
    f"    let xs := [{arr}];\n"
    "    let mut s: i64 = 0;\n"
    "    for x in xs {\n"
    "        s += x;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={} len={}", s, xs.len);'))

# 009: 200-branch else-if ladder inside a function, called in a loop
ladder = ["build-> grade(x: i64) -> i64 {"]
ladder.append("    if x == 0 {")
ladder.append("        return 0;")
ladder.append("      }")
for k in range(1, 200):
    ladder.append(f"    }} else if x == {k} {{")
    ladder.append(f"        return {k};")
    ladder.append("      }")
ladder.append("    }")
ladder.append("    return -1;")
ladder.append("  }")
ladder.append("}")
case("009_if_ladder.ro", QP + "\n" + "\n".join(ladder) + """

stack->main() {
    let mut s: i64 = 0;
    for i in 0..200000 {
        s += grade(i % 200);
      }
    }
    prt_("s={}", s);
}
}
""")

# 010: 100 nested bare blocks, one shadowed local each
lines = ["    let mut s: i64 = 0;"]
for k in range(100):
    lines.append("    {")
    lines.append(f"        let mut t{k}: i64 = {k};")
    lines.append(f"        s += t{k};")
lines.append("        s += 1;")
for _ in range(100):
    lines.append("    }")
    lines.append("    }")
lines.append('    prt_("s={}", s);')
case("010_deep_blocks.ro", main_fn("\n".join(lines)))

# ---------------------------------------------------------------- B: integers
case("011_int_sum_loop.ro", main_fn(
    "    let mut s: i64 = 0;\n"
    "    for i in 0..10000000 {\n"
    "        s += i;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("012_nested_loops.ro", main_fn(
    "    let mut s: i64 = 0;\n"
    "    for i in 0..1500 {\n"
    "        for j in 0..1500 {\n"
    "            s += (i * 31 + j * 17) % 1000;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("013_div_mod_loop.ro", main_fn(
    "    let mut s: i64 = 0;\n"
    "    for i in 1..2000000 {\n"
    "        s += (i * 7) % 1000 + i / 7;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("014_bitwise_loop.ro", main_fn(
    "    let mut x: i64 = 123456789;\n"
    "    let mut s: i64 = 0;\n"
    "    for i in 0..3000000 {\n"
    "        x = ((x << 1) ^ (x >> 3) ^ i) & 1048575;\n"
    "        s += x;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("015_mixed_int_float.ro", main_fn(
    "    let mut acc: f64 = 0.0;\n"
    "    for i in 0..1000000 {\n"
    "        acc += (i * 1.0) / 3.0 + (i % 7);\n"
    "      }\n"
    "    }\n"
    '    prt_("acc={:.4}", acc);'))

case("016_i64_wrap_lcg.ro", main_fn(
    "    let mut x: i64 = 88172645463325252;\n"
    "    let mut s: i64 = 0;\n"
    "    for i in 0..1000000 {\n"
    "        x = x * 6364136223846793005 + 1442695040888963407;\n"
    "        s += (x >> 11) % 1000003;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("017_narrow_types_wrap.ro", main_fn(
    "    let mut a: i8 = 100;\n"
    "    let mut b: u16 = 60000;\n"
    "    let mut c: u32 = 4000000000;\n"
    "    for i in 0..10000 {\n"
    "        a += 7;\n"
    "        b += 1234;\n"
    "        c += 999999937;\n"
    "      }\n"
    "    }\n"
    '    prt_("a={} b={} c={}", a, b, c);'))

case("018_collatz.ro", main_fn(
    "    let mut total: i64 = 0;\n"
    "    for n0 in 1..30001 {\n"
    "        let mut n: i64 = n0;\n"
    "        while n > 1 {\n"
    "            if n % 2 == 0 {\n"
    "                n = n / 2;\n"
    "              }\n"
    "            } else {\n"
    "                n = 3 * n + 1;\n"
    "              }\n"
    "            }\n"
    "            total++;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("total={}", total);'))

case("019_gcd_loop.ro", QP + """
build-> gcd(a0: i64, b0: i64) -> i64 {
    let mut a: i64 = a0;
    let mut b: i64 = b0;
    while b != 0 {
        let t: i64 = a % b;
        a = b;
        b = t;
      }
    }
    return a;
  }
}

stack->main() {
    let mut s: i64 = 0;
    for i in 0..100000 {
        s += gcd(1000003 - i % 1000, 999983 - i % 997);
      }
    }
    prt_("s={}", s);
}
}
""")

case("020_trial_division_primes.ro", main_fn(
    "    let mut sum: i64 = 0;\n"
    "    let mut cnt: i64 = 0;\n"
    "    for n in 2..5001 {\n"
    "        let mut prime: bool = true;\n"
    "        let mut d: i64 = 2;\n"
    "        while d * d <= n {\n"
    "            if n % d == 0 {\n"
    "                prime = false;\n"
    "                d = n;\n"
    "              }\n"
    "            }\n"
    "            d++;\n"
    "          }\n"
    "        }\n"
    "        if prime {\n"
    "            cnt++;\n"
    "            sum += n;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("cnt={} sum={}", cnt, sum);'))

# ---------------------------------------------------------------- C: floats
case("021_mandelbrot.ro", main_fn(
    "    let mut total: i64 = 0;\n"
    "    for y in 0..350 {\n"
    "        for x in 0..350 {\n"
    "            let cx: f64 = x * 3.5 / 350.0 - 2.5;\n"
    "            let cy: f64 = y * 3.5 / 350.0 - 1.75;\n"
    "            let mut zx: f64 = 0.0;\n"
    "            let mut zy: f64 = 0.0;\n"
    "            let mut iter: i64 = 0;\n"
    "            while zx * zx + zy * zy <= 4.0 && iter < 120 {\n"
    "                let nx: f64 = zx * zx - zy * zy + cx;\n"
    "                zy = 2.0 * zx * zy + cy;\n"
    "                zx = nx;\n"
    "                iter++;\n"
    "              }\n"
    "            }\n"
    "            total += iter;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("total={}", total);'))

case("022_sqrt_loop.ro", main_fn(
    "    let mut s: f64 = 0.0;\n"
    "    for i in 1..1000001 {\n"
    "        s += sqrt(i * 1.0);\n"
    "      }\n"
    "    }\n"
    '    prt_("s={:.4}", s);'))

case("023_pow_loop.ro", main_fn(
    "    let mut s: f64 = 0.0;\n"
    "    for i in 0..200000 {\n"
    "        s += pow(1.001, (i % 50) * 1.0);\n"
    "      }\n"
    "    }\n"
    '    prt_("s={:.4}", s);'))

case("024_math_builtins_loop.ro", main_fn(
    "    let mut sf: f64 = 0.0;\n"
    "    let mut si: i64 = 0;\n"
    "    for i in 0..1000000 {\n"
    "        let x: f64 = (i % 1000) * 0.37 - 100.0;\n"
    "        sf += floor(x) + ceil(x);\n"
    "        si += abs(i - 500000) + min(i, 999999) + max(i, 3);\n"
    "      }\n"
    "    }\n"
    '    prt_("sf={:.2} si={}", sf, si);'))

case("025_pi_leibniz.ro", main_fn(
    "    let mut s: f64 = 0.0;\n"
    "    for i in 0..2000000 {\n"
    "        let term: f64 = 1.0 / (2 * i + 1);\n"
    "        if i % 2 == 0 {\n"
    "            s += term;\n"
    "          }\n"
    "        } else {\n"
    "            s -= term;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("pi={:.6}", s * 4.0);'))

case("026_harmonic.ro", main_fn(
    "    let mut s: f64 = 0.0;\n"
    "    for i in 1..1000001 {\n"
    "        s += 1.0 / i;\n"
    "      }\n"
    "    }\n"
    '    prt_("h={:.6}", s);'))

case("027_float_growth.ro", main_fn(
    "    let mut x: f64 = 1.0;\n"
    "    for i in 0..2000000 {\n"
    "        x *= 1.000002;\n"
    "        x += 0.0000001;\n"
    "      }\n"
    "    }\n"
    '    prt_("x={:.6}", x);'))

case("028_float_matvec.ro", main_fn(
    "    let mut v: [f64] = [];\n"
    "    for i in 0..250 {\n"
    "        v.push(i * 0.5);\n"
    "      }\n"
    "    }\n"
    "    let mut total: f64 = 0.0;\n"
    "    for i in 0..250 {\n"
    "        let mut row: f64 = 0.0;\n"
    "        for j in 0..250 {\n"
    "            row += v[j] * (i - j) * 0.001;\n"
    "          }\n"
    "        }\n"
    "        total += row;\n"
    "      }\n"
    "    }\n"
    '    prt_("total={:.4}", total);'))

case("029_sprint_float_loop.ro", main_fn(
    "    let mut t: i64 = 0;\n"
    "    for i in 0..100000 {\n"
    "        let s := sprint(\"{:.3}\", i * 0.37);\n"
    "        t += s.len;\n"
    "      }\n"
    "    }\n"
    '    prt_("t={}", t);'))

case("030_f32_loop.ro", main_fn(
    "    let mut acc: f32 = 0.0;\n"
    "    for i in 0..1000000 {\n"
    "        acc += i * 0.001;\n"
    "      }\n"
    "    }\n"
    '    prt_("acc={:.4}", acc);'))

# ---------------------------------------------------------------- D: calls
case("031_fib_naive.ro", QP + """
build-> fib(n: i64) -> i64 {
    if n < 2 {
        return n;
      }
    }
    return fib(n - 1) + fib(n - 2);
  }
}

stack->main() {
    prt_("fib={}", fib(26));
}
}
""")

case("032_fib_iterative.ro", main_fn(
    "    let mut a: i64 = 0;\n"
    "    let mut b: i64 = 1;\n"
    "    for i in 0..3000000 {\n"
    "        let t: i64 = (a + b) % 1000000007;\n"
    "        a = b;\n"
    "        b = t;\n"
    "      }\n"
    "    }\n"
    '    prt_("fib={}", a);'))

case("033_ackermann.ro", QP + """
build-> ack(m: i64, n: i64) -> i64 {
    if m == 0 {
        return n + 1;
      }
    }
    if n == 0 {
        return ack(m - 1, 1);
      }
    }
    return ack(m - 1, ack(m, n - 1));
  }
}

stack->main() {
    prt_("ack={}", ack(3, 6));
}
}
""")

case("034_deep_recursion.ro", QP + """
build-> deep(n: i64) -> i64 {
    if n <= 0 {
        return 0;
      }
    }
    return deep(n - 1) + 1;
  }
}

stack->main() {
    prt_("deep={}", deep(900));
}
}
""")

case("035_mutual_recursion.ro", QP + """
build-> is_even(n: i64) -> bool {
    if n == 0 {
        return true;
      }
    }
    return is_odd(n - 1);
  }
}
build-> is_odd(n: i64) -> bool {
    if n == 0 {
        return false;
      }
    }
    return is_even(n - 1);
  }
}

stack->main() {
    let mut s: i64 = 0;
    for i in 0..100000 {
        if is_even(10) {
            s += 1;
          }
        }
      }
    }
    prt_("s={} deep={}", s, is_even(900));
}
}
""")

case("036_tiny_call_loop.ro", QP + """
build-> inc(x: i64) -> i64 {
    return x + 1;
  }
}

stack->main() {
    let mut s: i64 = 0;
    for i in 0..2000000 {
        s = inc(s);
      }
    }
    prt_("s={}", s);
}
}
""")

case("037_many_args_call.ro", QP + """
build-> w(a: i64, b: i64, c: i64, d: i64, e: i64, f: i64, g: i64, h: i64, i: i64, j: i64, k: i64, l: i64) -> i64 {
    return a + b * 2 + c * 3 + d * 4 + e * 5 + f * 6 + g * 7 + h * 8 + i * 9 + j * 10 + k * 11 + l * 12;
  }
}

stack->main() {
    let mut s: i64 = 0;
    for n in 0..300000 {
        s += w(n, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11);
      }
    }
    prt_("s={}", s);
}
}
""")

case("038_nested_calls.ro", QP + """
build-> f(x: i64) -> i64 {
    return x * 2 + 3;
  }
}

stack->main() {
    let mut s: i64 = 0;
    for n in 0..300000 {
        s += f(f(f(n % 100)));
      }
    }
    prt_("s={}", s % 1000000007);
}
}
""")

fns800 = "".join(f"build-> g{k}(x: i64) -> i64 {{ return x + {k}; }}}}\n" for k in range(800))
case("039_last_function_lookup.ro", QP + "\n" + fns800 + """
stack->main() {
    let mut s: i64 = 0;
    for i in 0..500000 {
        s += g799(i % 1000);
      }
    }
    prt_("s={}", s);
}
}
""")

case("040_recursive_method.ro", QP + """
class Down {
    base: i64;
  }
}
build->class Down {
    build-> go(self, n: i64) -> i64 {
        if n <= 0 {
            return self.base;
          }
        }
        return self.go(n - 1) + 1;
      }
    }
  }
}

stack->main() {
    let d := Down(100);
    let mut s: i64 = 0;
    for i in 0..20000 {
        s += d.go(50);
      }
    }
    prt_("s={}", s);
}
}
""")

# ---------------------------------------------------------------- E: arrays
case("041_push_index_sum.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    for i in 0..1000000 {\n"
    "        xs.push(i);\n"
    "      }\n"
    "    }\n"
    "    let mut s: i64 = 0;\n"
    "    for i in 0..xs.len {\n"
    "        s += xs[i];\n"
    "      }\n"
    "    }\n"
    '    prt_("s={} len={}", s, xs.len);'))

case("042_push_forin_sum.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    for i in 0..1000000 {\n"
    "        xs.push(i * 2);\n"
    "      }\n"
    "    }\n"
    "    let mut s: i64 = 0;\n"
    "    for x in xs {\n"
    "        s += x;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("043_index_assign_loop.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    for i in 0..200000 {\n"
    "        xs.push(0);\n"
    "      }\n"
    "    }\n"
    "    for i in 0..2000000 {\n"
    "        xs[i % 200000] += 1;\n"
    "      }\n"
    "    }\n"
    "    let mut s: i64 = 0;\n"
    "    for i in 0..xs.len {\n"
    "        s += xs[i] * (i + 1);\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s % 1000000007);'))

case("044_matmul.ro", main_fn(
    "    let mut a: [[i64]] = [];\n"
    "    let mut b: [[i64]] = [];\n"
    "    for i in 0..160 {\n"
    "        let mut ra: [i64] = [];\n"
    "        let mut rb: [i64] = [];\n"
    "        for j in 0..160 {\n"
    "            ra.push(i + j);\n"
    "            rb.push(j * 2 - i);\n"
    "          }\n"
    "        }\n"
    "        a.push(ra);\n"
    "        b.push(rb);\n"
    "      }\n"
    "    }\n"
    "    let mut s: i64 = 0;\n"
    "    for i in 0..160 {\n"
    "        for k in 0..160 {\n"
    "            let mut acc: i64 = 0;\n"
    "            for j in 0..160 {\n"
    "                acc += a[i][j] * b[j][k];\n"
    "              }\n"
    "            }\n"
    "            s += acc % 97;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("045_bubble_sort.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    for i in 0..2500 {\n"
    "        xs.push(2500 - i);\n"
    "      }\n"
    "    }\n"
    "    let n: i64 = xs.len;\n"
    "    for i in 0..n {\n"
    "        for j in 0..n - 1 - i {\n"
    "            if xs[j] > xs[j + 1] {\n"
    "                let t: i64 = xs[j];\n"
    "                xs[j] = xs[j + 1];\n"
    "                xs[j + 1] = t;\n"
    "              }\n"
    "            }\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("first={} last={} mid={}", xs[0], xs[n - 1], xs[n / 2]);'))

case("046_string_sort.ro", main_fn(
    "    let mut xs: [string] = [];\n"
    "    for i in 0..3000 {\n"
    "        xs.push(sprint(\"v{}\", (i * 7919) % 100000));\n"
    "      }\n"
    "    }\n"
    "    xs.sort();\n"
    "    let mut t: i64 = 0;\n"
    "    for i in 0..xs.len {\n"
    "        t += xs[i].len + ord(xs[i][0]);\n"
    "      }\n"
    "    }\n"
    '    prt_("t={} first={} last={}", t, xs[0], xs[xs.len - 1]);'))

case("047_binary_search.ro", QP + """
build-> bsearch(xs: [i64], target: i64) -> bool {
    let mut lo: i64 = 0;
    let mut hi: i64 = xs.len - 1;
    while lo <= hi {
        let mid: i64 = (lo + hi) / 2;
        if xs[mid] == target {
            return true;
          }
        }
        if xs[mid] < target {
            lo = mid + 1;
          }
        } else {
            hi = mid - 1;
          }
        }
      }
    }
    return false;
  }
}

stack->main() {
    let mut xs: [i64] = [];
    for i in 0..100000 {
        xs.push(i * 2);
      }
    }
    let mut found: i64 = 0;
    for i in 0..100000 {
        if bsearch(xs, (i * 37) % 200000) {
            found += 1;
          }
        }
      }
    }
    prt_("found={}", found);
}
}
""")

case("048_contains_probes.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    for i in 0..100000 {\n"
    "        xs.push(i * 3);\n"
    "      }\n"
    "    }\n"
    "    let mut found: i64 = 0;\n"
    "    for i in 0..40 {\n"
    "        if xs.contains(i * 97777) {\n"
    "            found += 1;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("found={}", found);'))

case("049_pop_drain.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    for i in 0..1000000 {\n"
    "        xs.push(i);\n"
    "      }\n"
    "    }\n"
    "    let mut s: i64 = 0;\n"
    "    for i in 0..1000000 {\n"
    "        s += xs.pop();\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("050_sort_reverse_builtin.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    let mut x: i64 = 424242;\n"
    "    for i in 0..200000 {\n"
    "        x = (x * 6364136223846793005 + 1442695040888963407) >> 12;\n"
    "        xs.push(x % 1000003);\n"
    "      }\n"
    "    }\n"
    "    xs.sort();\n"
    "    let mut s: i64 = 0;\n"
    "    for i in 0..xs.len {\n"
    "        if i % 997 == 0 {\n"
    "            s += xs[i];\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    "    xs.reverse();\n"
    '    prt_("s={} first={} last={}", s, xs[0], xs[xs.len - 1]);'))

# ---------------------------------------------------------------- F: strings
case("051_concat_plus_loop.ro", main_fn(
    "    let mut s := \"\";\n"
    "    for i in 0..60000 {\n"
    "        s = s + \"x\";\n"
    "      }\n"
    "    }\n"
    '    prt_("len={}", s.len);'))

case("052_concat_append_loop.ro", main_fn(
    "    let mut s := \"\";\n"
    "    for i in 0..300000 {\n"
    "        s += \"x\";\n"
    "      }\n"
    "    }\n"
    '    prt_("len={} last={}", s.len, ord(s[s.len - 1]));'))

case("053_chr_build_loop.ro", main_fn(
    "    let mut s := \"\";\n"
    "    for i in 0..200000 {\n"
    "        s += chr(97 + (i % 26));\n"
    "      }\n"
    "    }\n"
    '    prt_("len={} last={}", s.len, ord(s[s.len - 1]));'))

case("054_string_index_loop.ro", main_fn(
    "    let mut s := \"\";\n"
    "    for i in 0..5000 {\n"
    "        s += \"abcdefghij\";\n"
    "      }\n"
    "    }\n"
    "    let mut t: i64 = 0;\n"
    "    for i in 0..s.len {\n"
    "        t += ord(s[i]);\n"
    "      }\n"
    "    }\n"
    '    prt_("t={} len={}", t, s.len);'))

case("055_string_len_loop.ro", main_fn(
    "    let s := \"abcd\".repeat(2500);\n"
    "    let mut t: i64 = 0;\n"
    "    let mut k: i64 = 0;\n"
    "    while k < 200000 {\n"
    "        t += s.len;\n"
    "        k++;\n"
    "      }\n"
    "    }\n"
    '    prt_("t={}", t);'))

case("056_for_char_count.ro", main_fn(
    "    let s := \"hello world \".repeat(8000);\n"
    "    let mut cnt: i64 = 0;\n"
    "    let mut t: i64 = 0;\n"
    "    for ch in s {\n"
    "        t += ord(ch);\n"
    "        if ch == 'l' {\n"
    "            cnt++;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("cnt={} t={}", cnt, t);'))

case("057_string_compare_loop.ro", main_fn(
    "    let a := \"x\".repeat(2000) + \"a\";\n"
    "    let b := \"x\".repeat(2000) + \"b\";\n"
    "    let c := a;\n"
    "    let mut n1: i64 = 0;\n"
    "    let mut n2: i64 = 0;\n"
    "    for i in 0..50000 {\n"
    "        if a == b {\n"
    "            n1++;\n"
    "          }\n"
    "        }\n"
    "        if a == c {\n"
    "            n2++;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("n1={} n2={}", n1, n2);'))

case("058_slice_loop.ro", main_fn(
    "    let s := \"abcdefghij\".repeat(2000);\n"
    "    let mut t: i64 = 0;\n"
    "    for i in 0..100000 {\n"
    "        let k: i64 = i % 19990;\n"
    "        let p := s[k..k + 8];\n"
    "        t += p.len + ord(p[0]);\n"
    "      }\n"
    "    }\n"
    '    prt_("t={}", t);'))

case("059_split_join_replace.ro", main_fn(
    "    let base := \"alpha,beta,gamma,delta,\".repeat(200);\n"
    "    let mut t: i64 = 0;\n"
    "    for i in 0..2000 {\n"
    "        let parts := base.split(',');\n"
    "        let j := parts.join(\";\");\n"
    "        let r := j.replace(\"beta\", \"B\");\n"
    "        t += r.len;\n"
    "      }\n"
    "    }\n"
    '    prt_("t={}", t);'))

case("060_palindrome_index.ro", main_fn(
    "    let half := \"abcba\".repeat(2000);\n"
    "    let mut rev := \"\";\n"
    "    let mut i: i64 = half.len - 1;\n"
    "    while i >= 0 {\n"
    "        rev += chr(ord(half[i]));\n"
    "        i--;\n"
    "      }\n"
    "    }\n"
    "    let pal := half + rev;\n"
    "    let mut bad: i64 = 0;\n"
    "    let mut lo: i64 = 0;\n"
    "    let mut hi: i64 = pal.len - 1;\n"
    "    while lo < hi {\n"
    "        if pal[lo] != pal[hi] {\n"
    "            bad++;\n"
    "          }\n"
    "        }\n"
    "        lo++;\n"
    "        hi--;\n"
    "      }\n"
    "    }\n"
    '    prt_("bad={} len={}", bad, pal.len);'))

# ---------------------------------------------------------------- G: objects
OBJ = QP + """
class P {
    x: i64;
    y: i64;
  }
}
build->class P {
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
    }
  }
}

"""

case("061_create_objects_loop.ro", OBJ + """stack->main() {
    let mut s: i64 = 0;
    for i in 0..200000 {
        let p := P(i % 1000, i % 997);
        s += p.dist2();
      }
    }
    prt_("s={}", s);
}
}
""")

case("062_field_access_loop.ro", QP + """
class F {
    mut x: i64;
    y: i64;
  }
}
stack->main() {
    let o := F(0, 7);
    let mut s: i64 = 0;
    for i in 0..2000000 {
        o.x += 1;
        s += o.x + o.y;
      }
    }
    prt_("s={}", s);
}
}
""")

case("063_method_call_loop.ro", QP + """
class Counter {
    mut value: i64;
  }
}
build->class Counter {
    build-> inc(self) {
        self.value += 1;
      }
    }
    build-> get(self) -> i64 {
        return self.value;
      }
    }
  }
}

stack->main() {
    let c := Counter(0);
    let mut s: i64 = 0;
    for i in 0..1000000 {
        c.inc();
        s += c.get();
      }
    }
    prt_("s={}", s);
}
}
""")

case("064_open_addressing_hash.ro", main_fn(
    "    let mut xs: [i64] = [];\n"
    "    for i in 0..262144 {\n"
    "        xs.push(0);\n"
    "      }\n"
    "    }\n"
    "    let mut inserted: i64 = 0;\n"
    "    for i in 0..50000 {\n"
    "        let k: i64 = (i * 2654435761) % 900000 + 1;\n"
    "        let mut idx: i64 = (k * 2654435761) % 262144;\n"
    "        while xs[idx] != 0 && xs[idx] != k {\n"
    "            idx = (idx + 1) % 262144;\n"
    "          }\n"
    "        }\n"
    "        if xs[idx] == 0 {\n"
    "            xs[idx] = k;\n"
    "            inserted++;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    "    let mut found: i64 = 0;\n"
    "    for i in 0..50000 {\n"
    "        let k: i64 = (i * 2654435761) % 900000 + 1;\n"
    "        let mut idx: i64 = (k * 2654435761) % 262144;\n"
    "        while xs[idx] != 0 && xs[idx] != k {\n"
    "            idx = (idx + 1) % 262144;\n"
    "          }\n"
    "        }\n"
    "        if xs[idx] == k {\n"
    "            found++;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("inserted={} found={}", inserted, found);'))

case("065_nested_object_method.ro", QP + """
class P {
    x: i64;
    y: i64;
  }
}
class Line {
    a: P;
    b: P;
  }
}
build->class Line {
    build-> length2(self) -> i64 {
        let dx: i64 = self.b.x - self.a.x;
        let dy: i64 = self.b.y - self.a.y;
        return dx * dx + dy * dy;
      }
    }
  }
}

stack->main() {
    let mut s: i64 = 0;
    for i in 0..200000 {
        let ln := Line(P(i % 100, 0), P(0, i % 100));
        s += ln.length2();
      }
    }
    prt_("s={}", s);
}
}
""")

case("066_array_of_objects.ro", OBJ + """stack->main() {
    let mut pts: [P] = [];
    for i in 0..50000 {
        pts.push(P(i % 1000, i % 997));
      }
    }
    let mut s1: i64 = 0;
    for i in 0..pts.len {
        s1 += pts[i].dist2();
      }
    }
    let mut s2: i64 = 0;
    for p in pts {
        s2 += p.dist2();
      }
    }
    prt_("s1={} s2={}", s1, s2);
}
}
""")

case("067_inheritance_virtual.ro", QP + """
class Animal { name: string; mut legs: i64; }}
build->class Animal {
    build-> describe(self) -> string { return self.name + " has legs"; }}
  }
}
class Dog: Animal { good: bool; }}
build->class Dog {
    build-> describe(self) -> string { return super.describe() + " (good dog)"; }}
  }
}

stack->main() {
    let d := Dog("Rex", 4, true);
    let a: Animal = d;
    let mut t: i64 = 0;
    for i in 0..100000 {
        t += a.describe().len;
      }
    }
    prt_("t={}", t);
}
}
""")

case("068_object_identity_loop.ro", OBJ + """stack->main() {
    let p := P(1, 2);
    let p2 := p;
    let q := P(1, 2);
    let mut same: i64 = 0;
    let mut diff: i64 = 0;
    for i in 0..1000000 {
        if p == p2 {
            same++;
          }
        }
        if p != q {
            diff++;
          }
        }
      }
    }
    prt_("same={} diff={}", same, diff);
}
}
""")

case("069_string_field_append.ro", QP + """
class Bag {
    mut label: string;
  }
}
stack->main() {
    let b := Bag("x");
    for i in 0..300000 {
        b.label += "y";
      }
    }
    prt_("len={}", b.label.len);
}
}
""")

case("070_ring_traversal.ro", QP + """
class N {
    val: i64;
    next_idx: i64;
  }
}
stack->main() {
    let mut nodes: [N] = [];
    for i in 0..1000 {
        nodes.push(N(i, (i + 1) % 1000));
      }
    }
    let mut idx: i64 = 0;
    let mut s: i64 = 0;
    for step in 0..500000 {
        s += nodes[idx].val;
        idx = nodes[idx].next_idx;
      }
    }
    prt_("s={}", s);
}
}
""")

# ---------------------------------------------------------------- H: closures
case("071_closure_call_loop.ro", QP + """
stack->main() {
    let base := 10;
    let add := |x: i64| -> i64 { return x + base; }};
    let mut s: i64 = 0;
    for i in 0..1000000 {
        s += add(i % 1000);
      }
    }
    prt_("s={}", s);
}
}
""")

case("072_closure_create_loop.ro", QP + """
stack->main() {
    let mut s: i64 = 0;
    for i in 0..200000 {
        let f := |x: i64| -> i64 { return x + i; }};
        s += f(1);
      }
    }
    prt_("s={}", s);
}
}
""")

case("073_recursive_closure.ro", QP + """
stack->main() {
    let fib := |n: i64| -> i64 {
        if n < 2 { return n; }}
        return fib(n - 1) + fib(n - 2);
      }};
    prt_("fib={}", fib(20));
}
}
""")

case("074_higher_order_loop.ro", QP + """
build-> apply(f: (i64) -> i64, x: i64) -> i64 { return f(x); }}
build-> twice(f: (i64) -> i64, x: i64) -> i64 { return f(f(x)); }}
stack->main() {
    let add := |x: i64| -> i64 { return x + 3; }};
    let mut s: i64 = 0;
    for i in 0..200000 {
        s += twice(add, i % 1000) + apply(add, 1);
      }
    }
    prt_("s={}", s);
}
}
""")

case("075_generic_first_loop.ro", QP + """
build-> first<T>(xs: [T]) -> T { return xs[0]; }}
stack->main() {
    let nums: [i64] = [10, 20, 30];
    let words: [string] = ["aa", "bbb", "c"];
    let mut s: i64 = 0;
    for i in 0..100000 {
        s += first(nums);
      }
    }
    let mut t: i64 = 0;
    for i in 0..100000 {
        t += first(words).len;
      }
    }
    prt_("s={} t={}", s, t);
}
}
""")

case("076_generic_box_loop.ro", QP + """
class Box<T> { mut value: T; }}
build->class Box {
    build-> get(self) -> T { return self.value; }}
  }
}

stack->main() {
    let b := Box(7);
    let s2 := Box("hello");
    let mut t: i64 = 0;
    for i in 0..200000 {
        t += b.get();
      }
    }
    let mut u: i64 = 0;
    for i in 0..100000 {
        u += s2.get().len;
      }
    }
    prt_("t={} u={}", t, u);
}
}
""")

case("077_enum_consultate_loop.ro", QP + """
enum Event { Hit(i64), Miss, Respawn(i64) }
}
build-> pick(i: i64) -> Event {
    if i % 3 == 0 {
        return Event::Hit(i);
      }
    }
    if i % 3 == 1 {
        return Event::Miss;
      }
    }
    return Event::Respawn(i * 2);
  }
}

stack->main() {
    let mut s: i64 = 0;
    for i in 0..1000000 {
        let ev := pick(i);
        consultate::(ev) {
            Event::Hit(n) => { s += n; }}
            Event::Miss => { s += 1; }}
            Event::Respawn(at) => { s += at; }}
          }
        }
      }
    }
    prt_("s={}", s);
}
}
""")

case("078_option_enum_loop.ro", QP + """
enum Option<T> { Some(T), None }
}
stack->main() {
    let mut s: i64 = 0;
    for i in 0..200000 {
        let o := Option::Some(i);
        consultate::(o) {
            Option::Some(v) => { s += v % 7; }}
            _ => { s += 1; }}
          }
        }
      }
    }
    let none: Option<i64> = Option::None;
    consultate::(none) {
        Option::Some(v) => { s += v; }}
        _ => { s += 1000000; }}
      }
    }
    prt_("s={}", s);
}
}
""")

case("079_generic_lambda_loop.ro", QP + """
stack->main() {
    let bid := |<T>|x: T| -> T { return x; }};
    let mut s: i64 = 0;
    for i in 0..200000 {
        s += bid(i % 1000);
      }
    }
    prt_("s={}", s);
}
}
""")

case("080_mutable_capture_loop.ro", QP + """
stack->main() {
    let mut cnt: i64 = 0;
    let bump := || -> i64 { cnt += 1; return cnt; }};
    let mut s: i64 = 0;
    for i in 0..500000 {
        s += bump();
      }
    }
    prt_("s={}", s);
}
}
""")

# ---------------------------------------------------------------- I: data
case("081_map_same_key.ro", QP + 'rolang::import::<map>\n' + """
stack->main() {
    let m := make_map();
    let mut s: i64 = 0;
    for i in 0..300000 {
        map_put(m, "key", i);
        s += map_get_or(m, "key", -1);
      }
    }
    prt_("s={}", s);
}
}
""")

case("082_map_distinct_keys.ro", QP + 'rolang::import::<map>\n' + """
stack->main() {
    let m := make_map();
    for i in 0..100000 {
        map_put(m, sprint("key{}", i), i);
      }
    }
    let mut s: i64 = 0;
    for i in 0..100000 {
        s += map_get_or(m, sprint("key{}", i), -1);
      }
    }
    prt_("s={} len={}", s, map_len(m));
}
}
""")

case("083_map_keys_sort.ro", QP + 'rolang::import::<map>\n' + """
stack->main() {
    let m := make_map();
    for i in 0..20000 {
        map_put(m, sprint("k{:05}", i), i);
      }
    }
    let keys := map_keys(m);
    keys.sort();
    prt_("len={} joinedlen={} first={} last={}", keys.len, keys.join(",").len, keys[0], keys[keys.len - 1]);
}
}
""")

case("084_word_freq.ro", QP + 'rolang::import::<map>\n' + """
stack->main() {
    let mut words: [string] = [];
    for i in 0..100000 {
        words.push(sprint("w{}", i % 5000));
      }
    }
    let m := make_map();
    for w in words {
        map_put(m, w, map_get_or(m, w, 0) + 1);
      }
    }
    let mut s: i64 = 0;
    for w in words {
        s += map_get_or(m, w, 0);
      }
    }
    prt_("s={} distinct={}", s, map_len(m));
}
}
""")

case("085_json_parse_access.ro", QP + 'rolang::import::<json>\n' + """
stack->main() {
    let mut text := "{\\"nums\\":[";
    for i in 0..1000 {
        if i > 0 {
            text += ",";
          }
        }
        text += sprint("{}", i * 3);
      }
    }
    text += "]}";
    from json text as data;
    let mut s: i64 = 0;
    for i in 0..100000 {
        let v: i64 = data.nums[i % 1000];
        s += v;
      }
    }
    prt_("s={}", s);
}
}
""")

case("086_json_serialize_loop.ro", QP + 'rolang::import::<json>\n' + """
stack->main() {
    let mut arr: [i64] = [];
    for i in 0..100 {
        arr.push(i * 7);
      }
    }
    let mut t: i64 = 0;
    for i in 0..20000 {
        to json arr as text;
        t += text.len;
      }
    }
    prt_("t={}", t);
}
}
""")

case("087_regex_match_loop.ro", QP + 'rolang::import::<regex>\n' + """
stack->main() {
    let text := "abc123def456ghi";
    let mut hits: i64 = 0;
    for i in 0..100000 {
        if regex_match(text, "[0-9]+") {
            hits++;
          }
        }
      }
    }
    prt_("hits={}", hits);
}
}
""")

case("088_regex_groups_loop.ro", QP + 'rolang::import::<regex>\n' + """
stack->main() {
    let text := "2026-12-11";
    let mut t: i64 = 0;
    for i in 0..20000 {
        let g := regex_groups(text, "([0-9]+)-([0-9]+)-([0-9]+)");
        t += g[1].len + g[2].len + g[3].len;
      }
    }
    prt_("t={}", t);
}
}
""")

case("089_hash_loop.ro", QP + 'rolang::import::<hashit>\n' + """
stack->main() {
    let big := "x".repeat(1000);
    let mut t: i64 = 0;
    for i in 0..3000 {
        hash "sha256" of big as h;
        t += h.len + ord(h[0]);
      }
    }
    prt_("t={}", t);
}
}
""")

case("090_compress_roundtrip.ro", QP + 'rolang::import::<compress>\n' + """
stack->main() {
    let msg := "hello hello hello, compressible! ".repeat(15);
    let mut ok: i64 = 0;
    let mut tlen: i64 = 0;
    for i in 0..5000 {
        let packed := compressed(msg);
        tlen += packed.len;
        if decompressed(packed) == msg {
            ok++;
          }
        }
      }
    }
    prt_("ok={} tlen={}", ok, tlen);
}
}
""")

# ---------------------------------------------------------------- J: control
case("091_short_circuit.ro", main_fn(
    "    let mut s: i64 = 0;\n"
    "    for i in 0..3000000 {\n"
    "        if i % 2 == 0 && i % 3 == 0 || i % 5 == 0 && i % 7 == 0 {\n"
    "            s++;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("092_break_continue.ro", main_fn(
    "    let mut s: i64 = 0;\n"
    "    for i in 0..2000 {\n"
    "        for j in 0..2000 {\n"
    "            if j % 3 == 0 {\n"
    "                continue;\n"
    "              }\n"
    "            }\n"
    "            if j > 1000 {\n"
    "                break;\n"
    "              }\n"
    "            }\n"
    "            s += i + j;\n"
    "          }\n"
    "        }\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("093_defer_loop.ro", QP + """
build-> noop(x: i64) { }}
build-> work(n: i64) -> i64 {
    defer noop(1);
    defer noop(2);
    defer noop(3);
    return n * 2;
  }
}

stack->main() {
    let mut s: i64 = 0;
    for i in 0..200000 {
        s += work(i % 1000);
      }
    }
    prt_("s={}", s);
}
}
""")

case("094_result_question_loop.ro", QP + 'rolang::import::<errors>\nrolang::import::<io>\n' + """
build-> conv(s: string) -> Result[i64, parse] {
    let n := parse_i64(s)?;
    return ok(n * 2);
  }
}

stack->main() {
    let mut s: i64 = 0;
    for i in 0..200000 {
        let r := conv(sprint("{}", i));
        if r.ok {
            s += r.value;
          }
        }
      }
    }
    prt_("s={}", s);
}
}
""")

case("095_sprint_int_loop.ro", main_fn(
    "    let mut t: i64 = 0;\n"
    "    for i in 0..200000 {\n"
    "        let s := sprint(\"{}\", i);\n"
    "        t += s.len + ord(s[0]) + ord(s[s.len - 1]);\n"
    "      }\n"
    "    }\n"
    '    prt_("t={}", t);'))

case("096_format_specs_loop.ro", main_fn(
    "    let mut t: i64 = 0;\n"
    "    for i in 0..100000 {\n"
    "        let s := sprint(\"{:08}|{:x}|{:b}|{:.2}\", i, i, i, i * 0.5);\n"
    "        t += s.len;\n"
    "      }\n"
    "    }\n"
    '    prt_("t={}", t);'))

case("097_prt_loop.ro", main_fn(
    "    for i in 0..30000 {\n"
    "        prt_(\"i={} sq={}\", i, i * i);\n"
    "      }\n"
    "    }"))

case("098_while_complex.ro", main_fn(
    "    let mut i: i64 = 0;\n"
    "    let mut s: i64 = 0;\n"
    "    while i < 5000000 && s < 9000000000000000000 {\n"
    "        s += (i * 31) % 1000 - 500;\n"
    "        if i % 977 == 0 {\n"
    "            s += 1000;\n"
    "          }\n"
    "        }\n"
    "        i++;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={} i={}", s, i);'))

case("099_for_c_loop.ro", main_fn(
    "    let mut s: i64 = 0;\n"
    "    for i := 0; i < 5000000; i++ {\n"
    "        s += i % 13;\n"
    "      }\n"
    "    }\n"
    '    prt_("s={}", s);'))

case("100_grand_mixed.ro", QP + 'rolang::import::<map>\n' + """
class P {
    x: i64;
    y: i64;
  }
}
build->class P {
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
    }
  }
}

stack->main() {
    let m := make_map();
    let add := |x: i64, y: i64| -> i64 { return x + y; }};
    let mut label := "start";
    let mut s: i64 = 0;
    for i in 0..20000 {
        let p := P(i % 100, i % 90);
        s += p.dist2();
        map_put(m, sprint("k{}", i % 500), i);
        label += "x";
        s += add(i % 50, 1);
        if i % 5000 == 0 {
            label = "start";
          }
        }
      }
    }
    prt_("s={} maplen={} labellen={} last={}", s, map_len(m), label.len, map_get_or(m, "k499", -1));
}
}
""")


def main():
    os.makedirs(OUT, exist_ok=True)
    for name, src in CASES:
        with open(os.path.join(OUT, name), "w") as fh:
            fh.write(src)
    print(f"wrote {len(CASES)} cases to {OUT}")


if __name__ == "__main__":
    main()
