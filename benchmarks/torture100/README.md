# RoLang torture suite — 100 ways to make a language look slow

The attacks a hostile reviewer (usually on YouTube, usually comparing
against C/Rust/Python) runs in the first five minutes. Every case in
`cases/` is a small deterministic program sized so that a *naive*
implementation is embarrassingly slow — quadratic rescans, copy-per-call
arguments, linear name lookup per call — while a correct one finishes
in milliseconds. `run_torture.py` times **both** engines
(`rolang run` interpreted, `rolang compile -O2` native), requires
byte-identical stdout and exit codes, and fails on timeouts.

```sh
python3 benchmarks/torture100/gen_cases.py          # regenerate cases/
python3 benchmarks/torture100/run_torture.py        # all 100, both engines
python3 benchmarks/torture100/run_torture.py --only 054,047
python3 benchmarks/torture100/run_torture.py --strict --json out.json
```

Latest full run (this machine): **100/100 pass**, 37.5 s interpreted
total, 1.3 s compiled total, slowest interpreted case 1.84 s
(`044_matmul`) — the remaining interpreter/native gap on pure compute
loops is the expected tree-walking overhead, not an algorithmic cliff.

## What the attacks exploit, and the general fix for each class

1. **String indexing rescans from the start** (`s[i]` in a loop walked
   the whole string per access, plus a full-length recount for bounds):
   O(n²) on a 50k string — 17 s interpreted / 8 s compiled.
   *Fix:* boxed strings carry byte length + cached codepoint length in
   a header (both engines); all-ASCII strings (codepoint length ==
   byte length) index by byte in O(1); bounds checks are O(1).
2. **Building a string with `+=` recopies it every iteration** (and
   every string *variable read* strdup'ed). *Fix:* interpreter strings
   are refcounted boxes like the emitter's — reads retain, `.len` is
   O(1), literals are shared — and a sole-owner `+=` (plain variable,
   field, or element) appends in place with doubling growth in both
   engines. Aliased appends fall back to concat, preserving semantics.
3. **Passing an array to a function deep-copied it element-by-element**
   in the interpreter (`value_convert`), so `search(big, …)` in a loop
   was O(n·m) — and made callee writes invisible, diverging from the
   compiled engine. *Fix:* identity conversion when elements already
   match the target element type (verified once per array, cached on
   the array object), matching the documented "arrays alias" rule and
   compiled behavior exactly.
4. **Linear name lookup per call/access**: function, class, method
   (virtual dispatch re-mangled + rescanned per call), and field
   lookups scanned definition tables with `strcmp` on every use.
   *Fix:* per-call-site resolution caches in the interpreter (indices
   into the append-only tables, verified with one `strcmp`); field
   index cached per class.
5. **Closure capture read the destination variable's stale slot**: in
   compiled code, `let f := |x| …` inside a loop captured `f` itself by
   reading `v_f` *before* assignment — the previous iteration's freed
   box — a use-after-free segfault (pre-existing at HEAD). *Fix:* when
   the lambda body doesn't reference the declared name, capture NULL;
   self-referencing closures keep the existing NULL-then-patch flow.
6. **Startup/parse/check on every `rolang run`** is inherent, but must
   stay linear: long comments, 100k literals, 4000-term expressions,
   1500-function files (cases 001–010) all parse/check in linear time.

Honest leftovers, by design: random-access indexing into non-ASCII
strings still walks to the codepoint (like most UTF-8 languages;
sequential iteration uses a cursor in both engines), and
`s = s + "x"` keeps immutable-string concat semantics — `s += "x"` is
the linear building idiom in both engines.

## The 100 attacks

Startup & parsing (001–010): hello-world startup · 1500 functions,
each called · 400 locals · 80-deep nested blocks · 20 000 comment
lines · 100k-char literal · 4000-term expression · 50k-element array
literal · 200-branch else-if ladder ×200k calls · 100 nested bare
blocks.

Integer arithmetic (011–020): 10M sum loop · 1500² nested loops ·
div/mod 2M · bitwise/shift 3M · mixed int/float 1M · i64 wraparound
LCG · i8/u16/u32 wrapping · Collatz to 30k · Euclid gcd ×100k ·
trial-division primes to 5000.

Float & math (021–030): Mandelbrot 350² · sqrt ×1M · pow ×200k ·
floor/ceil/abs/min/max ×1M · Leibniz π 2M terms · harmonic ×1M ·
float growth ×2M · float mat-vec 250² · sprint-float ×100k · f32
accumulator ×1M.

Recursion & calls (031–040): naive fib(26) · iterative fib 3M ·
Ackermann(3,6) · depth-900 recursion · mutual recursion ×100k ·
tiny-call loop 2M · 12-argument calls ×300k · f(f(f(x))) ×300k ·
last-of-800-functions lookup ×500k · recursive method ×20k.

Arrays (041–050): push 1M + indexed sum · push 1M + for-in sum ·
index-assign 2M · 160³ matmul · bubble sort 2500 · string sort 3000 ·
binary search ×100k probes · contains() probes · pop-drain 1M ·
sort/reverse 200k.

Strings (051–060): `s = s + "x"` ×60k · `s += "x"` ×300k · chr-build
×200k · index loop over 50k chars · `.len` in a 200k loop · for-char
over ~100k chars · long-string compares ×50k · slice loop ×100k ·
split/join/replace pipeline · palindrome build + two-pointer check.

Objects (061–070): create 200k objects + method · field access 2M ·
method call loop 1M · open-addressing hash table via array ·
nested-object method ×200k · array of 50k objects · inheritance
virtual dispatch ×100k · identity compares 1M · string-field `+=`
×300k · ring traversal 500k steps.

Closures, generics, enums (071–080): closure call 1M · closure
creation in loop ×200k · recursive closure fib(20) · higher-order
twice/apply ×200k · generic `first<T>` ×200k · generic `Box<T>`
×300k · enum `consultate` 1M · `Option<T>` loop · generic lambda
×200k · mutable-capture counter ×500k.

Data (081–090): map same-key ×300k · map 100k distinct keys ·
map_keys+sort · word-frequency over 100k tokens · JSON parse +
100k accesses · JSON serialize ×20k · regex_match ×100k ·
regex_groups ×20k · SHA-256 ×3000 · compress roundtrip ×5000.

Control flow & formatting (091–100): short-circuit 3M · nested
break/continue · defer ×200k calls · `?` Result propagation ×200k ·
sprint int ×200k · format-spec torture ×100k · prt_ ×30k lines ·
complex while 5M · C-style for 5M · grand mixed workload.

Notable finds while building this suite (both fixed, both would have
been video titles): compiled **segfault** on closures created in a
loop (case 072, pre-existing), and interpreter **>30 s hang → parity
break** on binary search over a large array (case 047, caused by the
per-call array deep-copy in fix 3 above).
