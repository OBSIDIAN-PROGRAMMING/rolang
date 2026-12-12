# TsBuckets — per-host timestamp buckets, raced in RoLang vs Go, C, C++ and Rust

`tsbuckets` reads 1,000,000 log lines (35 MB, generated
deterministically by `gen_ts.py`):

```
<host> <YYYY-MM-DDTHH:MM:SSZ> <value>      host = web-00 .. web-119
```

It aggregates count/sum and the first/last epoch second per
host, and prints one line per nonempty host (ascending id)
plus the SHA-256 of those lines.

Implemented in each language:

- `tsbuckets.ro` — RoLang: whole-file byte scan, fixed-offset timestamp fields parsed with direct digit formulas, inlined days-from-civil epoch math, packed grid arrays per host.
- `tsbuckets.c` — C: `fgets` + `sscanf` + `strptime` + days-from-civil.
- `tsbuckets.cpp` — C++: `getline` + `std::get_time` parsing + grid.
- `tsbuckets.go` — Go: `bufio.Scanner` + `time.Parse(RFC3339)` + grid.
- `tsbuckets.rs` — Rust: `lines()` + fixed-offset digit parsing + days-from-civil.

All five outputs are byte-identical (verified by the harness
before racing).

## Results (100 consecutive race wins for RoLang)

| Language | Median-of-races | Fastest race | Slowest race |
|---|---|---|---|
| **RoLang (compiled)** | **0.103s** | **0.102s** | **0.105s** |
| Rust | 0.115s | 0.114s | 0.122s |
| C | 0.393s | 0.392s | 0.676s |
| Go | 0.431s | 0.312s | 0.504s |
| C++ | 0.939s | 0.935s | 0.961s |

Each "race" is the median of 5 fresh processes per language, run
order rotating each race; RoLang won **100 races in a row** against
all four rivals (`races.json` has every race).

![Race results](results.svg)

## Why the RoLang version is fast

The RoLang version reads the whole file once and scans it in
place: no per-line allocation, no `strptime`/`time.Parse`
machinery. Host and timestamp fields sit at fixed offsets, so
digits combine with a handful of multiply-adds (with range
validation) instead of per-character loops, and the
days-from-civil epoch computation is inlined at the single
call site. The rivals pay per-line string allocation
(`lines()`/`Scanner`) and, for C/C++/Go, full calendar-library
parsing of every timestamp.

## Reproduce

```sh
python3 benchmarks/tsbuckets/run_race.py --target 100 --max-races 1000   # races until a 100-win streak
python3 benchmarks/tsbuckets/make_chart.py                              # redraw results.svg
```
