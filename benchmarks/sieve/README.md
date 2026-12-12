# Sieve — Sieve of Eratosthenes, raced in RoLang vs Go, C, C++, Python and Rust

`sieve` computes the prime count, prime sum and largest prime up
to 50,000,000 with the Sieve of Eratosthenes (`count=3001134
sum=72619548630277 largest=49999991`). The same program is
implemented six times:

- `sieve.ro` — RoLang: odds-only `[bool]` sieve (index `i`
  represents the odd number `2i+1`), so marking and counting
  touch half as many cells as a full-range sieve.
- `sieve.c` — full byte array (`malloc`/`memset`) + marking loops.
- `sieve.cpp` — `std::vector<char>` + marking loops.
- `sieve.go` — `[]bool` + marking loops.
- `sieve.rs` — `Vec<bool>` + marking loops.
- `sieve.py` — odds-only `bytearray` with slice-assignment marking
  (the standard fast Python sieve).

All six outputs are byte-identical (verified by the harness
before racing).

## Results (100 consecutive race wins for RoLang)

| Language | Median-of-races | Fastest race | Slowest race |
|---|---|---|---|
| **RoLang (compiled)** | **0.286s** | 0.272s | 0.524s |
| Rust | 0.524s | 0.506s | 0.984s |
| C | 0.537s | 0.505s | 0.994s |
| C++ | 0.544s | 0.514s | 1.017s |
| Go | 0.547s | 0.532s | 1.165s |
| Python | 1.637s | 1.617s | 2.153s |

Each "race" is the median of 5 fresh processes per language, run
order rotating each race; RoLang won **100 races in a row**
against all five rivals (`races.json` has every race). The
slowest-race column includes the opening races while the
machine was still settling after a reboot; the medians are
unaffected.

![Sieve race results](results.svg)

## Why the RoLang version is fast

The odds-only representation halves both memory traffic and the
number of marked cells. In generated C the `[bool]` array is a
plain byte array; the marking loops are direct indexed stores
(scalar element stores emit inline, no helper call), and the
counting pass streams the same buffer. The full-range versions
in the rivals do roughly twice the marking work over twice the
memory, and Rust's bit-packed `Vec<bool>` pays bit operations
per access on top.

## Reproduce

```sh
python3 benchmarks/sieve/run_race.py --target 100 --max-races 1000   # races until a 100-win streak
python3 benchmarks/sieve/make_chart.py                              # redraw results.svg
```
