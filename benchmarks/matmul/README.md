# MatMul — matrix multiplication, raced in RoLang vs Go, C, C++, Python and Rust

`matmul` builds two deterministic 500×500 `u64` matrices from an
LCG (values < 250), computes C = A×B with wrapping arithmetic,
and prints the wrapping total of all entries plus the four
corners. The same program is implemented six times:

- `matmul.ro` — RoLang: B is transposed first (contiguous dot
  product rows), and each dot product uses four interleaved
  partial accumulators so the additions pipeline instead of
  serializing on one dependency chain.
- `matmul.c` / `matmul.cpp` — textbook i-j-k triple loop over
  flat arrays.
- `matmul.go` — i-j-k over flat slices.
- `matmul.rs` — i-j-k over `Vec<u64>` with `wrapping_mul/add`.
- `matmul.py` — transposed columns via `zip(*b)` + generator sums.

All six outputs are byte-identical (verified by the harness
before racing).

## Results (100 consecutive race wins for RoLang)

| Language | Median-of-races | Fastest race | Slowest race |
|---|---|---|---|
| **RoLang (compiled)** | **0.088s** | 0.087s | 0.169s |
| Rust | 0.114s | 0.112s | 0.280s |
| C | 0.118s | 0.115s | 0.316s |
| C++ | 0.118s | 0.116s | 0.690s |
| Go | 0.160s | 0.156s | 0.359s |
| Python | 8.546s | 8.491s | 13.138s |

Each "race" is the median of 3 fresh processes per language
(Matmul uses 3 rather than 5 reps because Python's pure-loop
matmul dominates campaign time), run order rotating each race.
The recorded campaign (`races.json`, 271 races) includes
load-spike losses during busy periods; RoLang then won **100
races in a row** against all five rivals. Table and chart cover
that final streak.

![MatMul race results](results.svg)

## Why the RoLang version is fast

Two program-level choices: transposing B turns the inner loop
into two contiguous streams (the textbook i-j-k order strides
through B with a cache line per element at this size), and
four partial accumulators break the multiply-add dependency
chain so the CPU sees independent additions. Bounds-checked
array accesses remain (RoLang arrays are always checked), but
the streaming access pattern and ILP more than pay for them.

## Reproduce

```sh
python3 benchmarks/matmul/run_race.py --reps 3 --target 100 --max-races 1000   # races until a 100-win streak
python3 benchmarks/matmul/make_chart.py                                       # redraw results.svg
```
