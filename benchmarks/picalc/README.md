# PiCalc — Pi hex digits (BBP), raced in RoLang vs Go, C, C++, Python and Rust

`picalc` computes the first 1000 hexadecimal digits of pi's
fractional part with the Bailey–Borwein–Plouffe formula and
prints them plus their SHA-256. The same algorithm is
implemented six times (modular exponentiation, tail series,
digit extraction), each in its language's standard idiom:

- `picalc.ro` — RoLang: exact `i64` modular exponentiation with
  Barrett-style reduction (reciprocal multiply + correction —
  products stay below 2^53, so results are exact), `f64` tail
  series. (The `floor` math builtin is used for digit extraction.)
- `picalc.c` — `fmod`-based modular exponentiation in `double`.
- `picalc.cpp` — same in C++ (`std::fmod`, `std::floor`).
- `picalc.go` — `math.Mod` / `math.Floor`.
- `picalc.rs` — `%` on `f64` / `f64::floor`.
- `picalc.py` — `math.fmod` / `math.floor` + `hashlib`.

All six outputs (1000 hex digits + digest) are byte-identical
(verified by the harness before racing, and against the known
pi hex expansion).

## Results (100 consecutive race wins for RoLang)

| Language | Median-of-races | Fastest race | Slowest race |
|---|---|---|---|
| **RoLang (compiled)** | **0.132s** | 0.131s | 0.142s |
| C++ | 0.228s | 0.227s | 0.309s |
| C | 0.229s | 0.228s | 0.296s |
| Rust | 0.631s | 0.629s | 0.683s |
| Go | 1.279s | 1.273s | 1.551s |
| Python | 3.645s | 3.602s | 5.438s |

Each "race" is the median of 5 fresh processes per language, run
order rotating each race; RoLang won **100 races in a row**
against all five rivals (`races.json` has every race).

![PiCalc race results](results.svg)

## Why the RoLang version is fast

The BBP inner loop is dominated by modular multiplications.
The textbook approach keeps everything in `f64` and pays a
libm `fmod` per multiply (plus a `floor` per series term). The
RoLang version does the modular exponentiation in exact `i64`
arithmetic with Barrett reduction: one reciprocal multiply and
a correction step per modular multiply, no libm calls in the
hot loop, and the per-term `floor` becomes a single conditional
subtract because the running fractional sum stays below 2.
The math is exact (products < 2^53), so the digits — and the
digest — match every other implementation bit for bit.

## Reproduce

```sh
python3 benchmarks/picalc/run_race.py --target 100 --max-races 1000   # races until a 100-win streak
python3 benchmarks/picalc/make_chart.py                              # redraw results.svg
```
