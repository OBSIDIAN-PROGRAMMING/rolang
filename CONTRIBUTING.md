# Contributing to RoLang

## Build

```sh
make            # builds ./rolang (C11; needs a C compiler, pthreads, libm)
make install    # installs to ~/.local/bin/rolang
```

On Windows, build under MSYS2/MinGW64 — see the Windows leg of
`.github/workflows/release.yml` for the exact recipe
(`make CC=gcc LDLIBS="-ldl -lws2_32"`).

## Test

```sh
make test       # full suite: tests/run_tests.sh (~320 checks, both engines)
```

For a sanitized run (catches memory/UB bugs the suite's output checks
cannot see):

```sh
cc -std=c11 -O1 -g -fsanitize=address,undefined -pthread \
  -o /tmp/rolang-asan src/rolang.c -lm -ldl
ASAN_OPTIONS=detect_leaks=0 bash tests/run_tests.sh /tmp/rolang-asan
```

`examples/` holds 57 runnable programs; most double as living
documentation and are exercised by the suite or the sweep scripts in
`tests/` (`import_sweep.py`, `fuzz_parity.py`, ...).

## Layout

- `src/rolang.c` — lexer, parser, checker, interpreter, and every
  import's interpreter-side runtime (including the backend HTTP server).
- `src/emit.c` — native code generator: walks the same AST and emits a
  self-contained C program whose prelude mirrors the interpreter
  runtime import by import. `src/rolang.c` `#include`s it, so the
  compiler is still one translation unit.
- `SPEC.md` — the normative language definition. `GUIDE.md` — tutorial.
- `editor/vscode`, `editor/neovim` — editor support shipped in-repo.
- `benchmarks/` — the fib/sieve/mandelbrot comparison bench.

## The parity rule

RoLang has two engines (interpreter and compiled) and they must agree
on every observable behaviour: output, error kinds/codes, and wrap
semantics for integer overflow. A language change therefore lands in
the parser/checker once, then in **both** runtimes, with a regression
test that runs both engines (`interp==native`) in `tests/run_tests.sh`.
New imports also need a SPEC/GUIDE entry — the import list in SPEC is
the contract (28 imports today).

Keep the C clean under `-Wall -Wextra`, and keep changes surgical:
prefer small, reviewable edits over refactors of untouched code.
