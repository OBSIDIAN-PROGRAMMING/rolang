# netty_speed -- the same tight loop in six languages

One loop (`total += (i % 1000)^2` for 30,000,000 iterations, i64) written
in RoLang, C, C++, Go, Python and Rust. Every program prints the same
value (9985005000000), so the timing compares equal work.

Run on 2026-12-14, this machine, best of 3 runs:

| Language | Best | Median |
|---|---|---|
| Rust (`rustc -O`) | 0.028s | 0.028s |
| RoLang (compiled native) | 0.032s | 0.032s |
| C (`gcc -O2`) | 0.032s | 0.033s |
| Go | 0.033s | 0.034s |
| C++ (`g++ -O2`) | 0.033s | 0.035s |
| Python 3 | 6.131s | 6.151s |
| RoLang (interpreter) | 7.183s | 7.193s |

Compiled RoLang lands with C, C++ and Go (differences are inside run-to-run
noise); Rust's LLVM backend vectorizes this loop slightly better. The
interpreter is the reference implementation and is not optimized for
tight arithmetic loops -- compile for speed.

Reproduce:

```sh
gcc -O2 bench.c -o bench_c && g++ -O2 bench.cpp -o bench_cpp
go build -o bench_go bench.go && rustc -O bench.rs -o bench_rs
rolang compile bench.ro -o bench_ro
for p in ./bench_c ./bench_cpp ./bench_go ./bench_rs ./bench_ro; do $p; done
python3 bench.py
rolang run bench.ro
```
