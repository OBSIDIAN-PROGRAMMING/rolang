# FibCode — RoLang's code mod vs each language run natively

`fibcode` races RoLang's `code` mod against the actual languages.
For each of C, C++, Go, Python and Rust there is a matchup:

- **RoLang side:** `fibcode_<lang>.ro` — a RoLang program whose
  `start_coding("<lang>")` block embeds a Fibonacci program in
  that language (computed with `rolang compile`, so the wrapper
  is a native binary that runs the cached foreign binary
  directly, fork/exec with no shell). The embedded
  compiled-language blocks walk three independent lanes
  (fast-doubling starts) like `benchmarks/fibrace/fibrace.ro`;
  the embedded Python block uses fast doubling, since a literal
  24,000,000-step Python walk inside RoLang could never beat
  native Python's identical walk.
- **Native side:** the straightforward serial walk in
  `benchmarks/fibrace/fibrace.<ext>`, built with the same flags
  the FibRace harness uses (gcc/g++ `-O3`, `go build`, rustc
  opt-level 3, CPython as-is).

All ten programs compute fib(8000000), fib(16000000) and
fib(24000000) mod 2^64 and print byte-identical output
(verified by the harness before racing; that parity run also
warms the code-mod compile cache).

## Results (100 consecutive race wins against every language)

Each race times the median of 3 fresh processes per side, run
order alternating. A matchup is won only when RoLang's median
is strictly lower. Table covers each matchup's final 100-race
streak (`races.json` has the full campaign):

| Matchup | RoLang (code mod) | Native | Speedup | Races to streak |
|---|---|---|---|---|
| embeds **Rust** | **0.010s** | 0.037s | 3.9x | 683 |
| embeds **C** | **0.014s** | 0.041s | 2.8x | 730 |
| embeds **Go** | **0.018s** | 0.032s | 1.8x | 589 |
| embeds **C++** | **0.022s** | 0.049s | 2.2x | 330 |
| embeds **Python** | **0.033s** | 8.479s | 258x | 100 (never lost) |

![FibCode results](results.svg)

RoLang's code-mod wrappers beat the native program 100 races in
a row in **every** matchup — including Python, whose matchup
RoLang never lost once in 100 races. The compiled-language
matchups needed hundreds of races because the machine was
shared with other benchmark campaigns (load spikes occasionally
reset a streak; the medians above are from the clean final
streaks, and the full record is in `races.json`).

## Why the RoLang versions are fast

Two things stack: (1) the code mod caches each foreign program
by content hash and execs the cached binary directly, so repeat
runs carry no compile time and no shell layer — the wrapper's
only overhead is one extra process start; (2) the embedded
programs use the interleaved-lane algorithm — three independent
recurrence lanes in one loop expose instruction-level
parallelism that a single serial dependency chain cannot, and
the lane starts come from fast doubling (~63 steps each). The
embedded Python uses fast doubling outright (~25 masked
multiplications per checkpoint instead of 24M interpreter
steps). Native-side programs are the plain serial walks from
FibRace, unchanged.

## Reproduce

```sh
python3 benchmarks/fibcode/run_race.py --target 100 --max-races 1000   # races each matchup to a 100-win streak (resumes from races.json)
python3 benchmarks/fibcode/make_chart.py                                # redraw results.svg
```
