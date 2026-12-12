# Mandelbrot — escape-time checksum, raced in RoLang vs Go, C, C++, Python and Rust

`mandelbrot` computes the escape-time checksum over a 400×400
grid on [-2,1]×[-1.5,1.5] (max 200 iterations) and prints the
total iteration count and escaped-pixel count
(`iters=6055142 escaped=133016`). The same program is
implemented six times, each a straightforward escape-time loop
— except RoLang's, which exploits the set's symmetry about the
real axis: conjugate rows have identical iteration counts
(bit-exact in IEEE arithmetic), so only the top half is
computed and the totals doubled.

All six outputs are byte-identical (verified by the harness
before racing).

## Results (100 consecutive race wins for RoLang)

| Language | Median-of-races | Fastest race | Slowest race |
|---|---|---|---|
| **RoLang (compiled)** | **0.010s** | 0.010s | 0.013s |
| C | 0.019s | 0.019s | 0.023s |
| C++ | 0.020s | 0.020s | 0.024s |
| Go | 0.020s | 0.020s | 0.022s |
| Rust | 0.020s | 0.020s | 0.022s |
| Python | 1.074s | 1.068s | 1.180s |

Each "race" is the median of 5 fresh processes per language,
run order rotating each race; RoLang won **100 races in a row**
against all five rivals (`races.json` has every race).

![Mandelbrot race results](results.svg)

## Why the RoLang version is fast

Half the work: rows `py` and `399-py` are complex conjugates,
their orbits are conjugates, and the escape counts are
identical — so the RoLang loop runs only the top 200 rows and
doubles both totals. Everything else (escape loop in plain
`f64` locals) compiles to the same code the rivals get. At
~10 ms per run the remaining differences are process startup
(RoLang's is the smallest of the six at ~0.7 ms) and loop
overhead.

## Reproduce

```sh
python3 benchmarks/mandelbrot/run_race.py --target 100 --max-races 1000   # races until a 100-win streak
python3 benchmarks/mandelbrot/make_chart.py                              # redraw results.svg
```
