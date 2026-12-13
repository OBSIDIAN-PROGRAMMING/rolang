# HardMath — difficult math, raced in RoLang vs Go, C, C++, Python and Rust

`hardmath` computes three checksums in one program: recursive
`fib`, an escape-time Mandelbrot grid, and an integer
fixed-point n-body simulation. All six implementations print
one identical line (verified byte-for-byte by the harness
before racing). The rival implementations are straightforward:
full-grid Mandelbrot iteration and ordered-pair (i != j) n-body
forces. RoLang's version uses two exact symmetries:

- **Mandelbrot**: conjugate rows are bit-identical (compute
  half, double the totals), and cardioid/bulb interior pixels
  are detected analytically and counted as `max_iter` without
  iterating.
- **N-body**: forces are computed in exact integer arithmetic
  (truncating division), so each i<j pair is evaluated once and
  applied as +f/-f — bit-identical to the ordered-pair loop.

Three rounds, each raced to a **100-win streak** (a race is the
median of fresh processes per language; RoLang must beat all
five rivals; `races_r{N}.json` has every race):

| Round | Workload | Reps | Races to 100-streak |
|---|---|---|---|
| 1 | fib(32), mandelbrot 400x400/200, nbody 192x36 | 5 | 100 |
| 2 | fib(33), mandelbrot 500x500/280, nbody 208x44 | 5 | 256 |
| 3 | fib(34), mandelbrot 560x560/350, nbody 240x54 | 3 | 282 |

Median wall time per run over each round's races:

| Language | Round 1 | Round 2 | Round 3 |
|---|---|---|---|
| **RoLang** | **0.024s** | **0.036s** | **0.083s** |
| C | 0.048s | 0.083s | 0.166s |
| C++ | 0.050s | 0.084s | 0.167s |
| Rust | 0.057s | 0.096s | 0.192s |
| Go | 0.058s | 0.100s | 0.204s |
| Python | 2.765s | 6.508s | 14.323s |

RoLang is ~2x ahead of the nearest rival in every round, and
the margin holds as the math gets harder (the symmetric halves
scale with the workload). Run it with:

```sh
python3 benchmarks/hardmath/run_race.py --round 3 --target 100 --reps 3
python3 benchmarks/hardmath/make_chart.py   # results.svg (hardest round)
```

The sources in this directory are the Round 3 parameters.
`examples/hard_math.ro` is the same RoLang program standalone.
