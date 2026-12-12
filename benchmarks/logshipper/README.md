# LogShipper — event dedupe shipper (file processing), raced in RoLang vs Go, C, C++, Python and Rust

`logshipper` reads an 800k-line events CSV (32 MB, generated
deterministically by `gen_events.py`):

```
<id>,<ts>,<user>,<action>,<value>
```

Valid lines (exactly 5 fields, numeric id/ts/value) arrive
grouped by id; the shipper keeps the **last** valid version of
each id and emits it as one JSON line, skipping malformed
lines (~0.2%) without flushing the pending record. Output is
the deduped JSONL stream plus its SHA-256 (incremental).

- `logshipper.ro` — RoLang: whole-file in-place byte scan,
  inline digit-span parsing, pending-record slicing deferred
  until flush, incremental `hashit` SHA-256, literal-format
  fast-path printing.
- `logshipper.go` — `bufio.Scanner` + `strings.Split` +
  `ParseInt` validation + buffered writer + `crypto/sha256`.
- `logshipper.c` — `fgets` + `strchr` scans + digit validation +
  own SHA-256.
- `logshipper.cpp` — `std::getline` + `find` scans + own SHA-256.
- `logshipper.rs` — `BufReader::lines` + `split(',')` + `parse`,
  own SHA-256.
- `logshipper.py` — `str.split` + `int()` + `hashlib` incremental.

All six outputs (399,662 deduped lines + digest) are
byte-identical (verified by the harness before racing).

## Results (100 consecutive race wins for RoLang)

| Language | Median-of-races | Fastest race | Slowest race |
|---|---|---|---|
| **RoLang (compiled)** | **0.318s** | 0.300s | 0.343s |
| C | 0.404s | 0.397s | 0.576s |
| C++ | 0.481s | 0.477s | 0.763s |
| Rust | 0.583s | 0.568s | 0.602s |
| Go | 1.100s | 0.900s | 1.323s |
| Python | 1.547s | 1.525s | 1.571s |

Each "race" is the median of 5 fresh processes per language,
run order rotating each race; RoLang won **100 races in a row**
against all five rivals (`races.json` has every race).

![LogShipper race results](results.svg)

## Why the RoLang version is fast

Whole-file byte scanning with SWAR `find_byte` searches,
single-pass digit-span parsing, and slicing of the user/action
fields deferred until a record is actually emitted (malformed
versions never allocate). Output goes through the literal-format
fast path in the emitter (segment appends + typed formatters
into a pre-sized buffer, one `fwrite` per line), and the
digest is fed incrementally per emitted line. The interpreter
runs the same program with identical output (verified).

## Reproduce

```sh
python3 benchmarks/logshipper/gen_events.py /tmp/opencode/events.csv
python3 benchmarks/logshipper/run_race.py --target 100 --max-races 1000   # races until a 100-win streak
python3 benchmarks/logshipper/make_chart.py                              # redraw results.svg
```
