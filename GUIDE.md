# ![RoLang icon](assets/rolang.svg) RoLang Crash Course

Learn RoLang 1.12.1 by running tiny programs. Every snippet below is a
complete file you can copy, check, and run as-is — one snippet in the
mutability section (§3) is *intentionally* wrong and shows the real
compiler error, and one in §9 exits at runtime on purpose, because seeing
errors is part of learning. Everything else compiles clean.

**You need:** the `rolang` command (from `make install` in this repo).

```sh
rolang run hello.ro          # run a program (interpreted)
rolang check hello.ro        # parse + static type check (runs nothing)
rolang check hello.ro --json # machine-readable diagnostics for editors
rolang compile hello.ro -o hello && ./hello   # native binary
rolang preview site.ro                        # web_dev page -> site.html
```

> The formal rules live in [`SPEC.md`](SPEC.md). This guide is the fast path.

---

## 0. The language in 60 seconds

RoLang mixes three languages you may know:

| From | RoLang uses |
|---|---|
| Rust | immutable `let`, `let mut`, `fn`-style typed signatures with `->`, ranges `0..10`, `{}` placeholders |
| Go | `:=` short declarations, `defer`, `for init; cond; post`, the `string` type |
| C | semicolons, `++`/`--`, `+=`, operator precedence, `main`'s return value as exit code |
| RoLang itself | `build-> name(...)` for functions, `stack->main()` as the entry point, `class` + `build->class` (Rust `impl`, renamed), exactly forty-two imports |

### Your first program

```ro
rolang::import::<quickprt>

stack->main() {
    prt_("Hello, world!");
  }
```

```
Hello, world!
```

Rules baked into those 5 lines:

- `rolang::import::<quickprt>` is required before any printing.
- `stack->main()` is the only entry point. There is no `fn` keyword.
- `prt_(...)` prints a formatted line. `prt(...)` prints without a newline.
- `{...}` blocks are required; semicolons end statements.

---

## 1. Imports — there are only forty-two

```ro
rolang::import::<quickprt>  // prt_, prt, eprt_, eprt
rolang::import::<errors>    // eprt_<kind>, Result, ok(...), err_<kind>(...), ?
rolang::import::<io>        // readln, read_file, write_file, file_exists, parse_i64, parse_f64
rolang::import::<linux>     // ex_cmd / ex_lang / ex_cmd_&_lang executions
rolang::import::<CLI>       // cli/command/flag/option/argument blocks (§10b)
rolang::import::<GUI>       // window/label/button/entry/checkbox blocks (§10c)
rolang::import::<socket>    // set_client/set_server blocks, hostname() (§10d)
rolang::import::<filesys>   // create_file/write_file/write_file_newline and friends (§10f)
rolang::import::<ai>        // ask/stream/embed/similarity AI statements (§10g)
rolang::import::<sql>       // open_database/create table/insert/select... statements (§10i)
rolang::import::<systemproc> // exit with/arguments/platform/run command and friends (§10h)
rolang::import::<hashit>     // hash/start hash/add to/hex of/digest of statements (§10i)
rolang::import::<json>       // to json/from json/read json file/write json file statements (§10j)
rolang::import::<thread/multiproc/asyncio> // start thread/process/task, locks, queues, shared counters (§10k)
rolang::import::<time>       // now/monotonic/performance counter/format time statements (§10l)
rolang::import::<wifi>       // name_and_start_wifi/start_wifi_hotspot/stop_wifi_hotspot — this machine's Wi-Fi hotspot (§10.22)
rolang::import::<blues>      // name_and_start_blues/set_bluetooth_discoverable/bluetooth_name — this machine's Bluetooth (§10.22)
rolang::import::<regex>      // regex_match/regex_find/regex_groups (§10.24)
rolang::import::<compress>   // compressed/decompressed (§10.25)
rolang::import::<http>       // http_get/http_post/http_status (§10.26)
rolang::import::<request>    // Python requests in English: request get/post/... statements, request_get/make_session, response values (§10.33)
rolang::import::<data_file_system> // tables/charts/stats/models in English (§10.34)
rolang::import::<netty>      // interfaces, IP/subnet math, DNS, probes, pcap summaries in English (§10.35)
rolang::import::<uuid>       // make_uuid() (§10.27)
rolang::import::<map>        // make_map/map_put/map_get/map_keys (§10.28)
rolang::import::<backend>    // REST servers + microservice clients: create_backend/on_get/listen_on/request_*/reply_* (§10.31)
rolang::import::<catch_error> // catch_error(main); ... end_catch(main); — report EVERY error before running (§10.29)
rolang::import::<nmap>       // map_string{"nmap", ...} command maps; nmap.output runs the scan (§10.31)
rolang::import::<polyglot>   // polyglot_call/polyglot_build + shared_* cross-language store (§10.37)
rolang::import::<crypto>    // crypto_sha256/crypto_hmac_sha256/crypto_encrypt/crypto_decrypt/crypto_password_hash/... (§10.38)
rolang::import::<encoding>  // base64_encode/base64_decode, hex_encode/hex_decode — base64 is an alias (§10.38)
rolang::import::<random>    // random_int/random_float/random_uuid — rand is an alias (§10.38)
rolang::import::<path>      // path_join/path_base/path_dir/path_ext (§10.38)
rolang::import::<os>        // os_cwd/os_platform (§10.38)
rolang::import::<env>       // env_get/env_set (§10.38)
rolang::import::<csv>       // csv_parse_line/csv_join (§10.38)
rolang::import::<log>       // log_info/log_warn/log_error — to stderr (§10.38)
rolang::import::<test>      // assert_true/assert_eq (§10.38)
rolang::import::<bytes>     // bytes_len (§10.38)
rolang::import::<url>       // url_encode/url_decode (§10.38)
rolang::import::<process>   // process_run/process_exit (§10.38)
rolang::import::<datetime>  // now_iso/datetime_now, timestamp_ms/datetime_ts (§10.38)
rolang::import::<./lib>     // a module file (§11)
```

Each import goes on its own line at the top. Using a feature without its
import is a compile error that shows you the line to add. Importing
anything else (e.g. `rolang::import::<fmt>`) is rejected. Source files
are UTF-8; a leading BOM and CRLF line endings are accepted.

### `catch_error` — every error before anything runs

Separate from the `errors` import, `catch_error` brackets `main` so
the compiler reports **all** errors (syntax, types, undefined names,
literal division by zero, literal out-of-bounds indexes, ...) sorted
and categorized, then refuses to run if there is even one:

```ro
rolang::import::<quickprt>
rolang::import::<catch_error>

stack->main() {
    catch_error(main);
    prt_("checked, then run");
    end_catch(main);
  }
```

`catch_error(main);` must be the first statement in `stack->main()`
and `end_catch(main);` the last. Writing either without the import,
or importing without both markers, is an error. Between the markers
a signal guard also turns hard faults (division traps, null
dereferences, aborts) into `error[catch_error:<kind>]` messages.
Programs that don't import it behave exactly as before. Full rules:
SPEC §10.29.

---

## 2. Printing with `prt_`

```ro
rolang::import::<quickprt>

stack->main() {
    let name := "Ada";
    prt_("Hello, {}!", name);
    prt("no newline: ");
    prt_("{} + {} = {}", 2, 3, 5);
    eprt_("this goes to stderr");
  }
```

```
Hello, Ada!
no newline: 2 + 3 = 5
```

(The `eprt_` line goes to stderr.)

English-friendly aliases behave exactly like `prt_` (same
placeholders, all end the line — note `print` here ends the
line too, unlike `prt`): `say(...)`, `say_(...)`,
`print_(...)` and `println(...)`.

### Placeholders (Rust-style)

| Placeholder | Meaning |
|---|---|
| `{}` | default formatting |
| `{:.2}` | float precision / string truncation / int minimum digits |
| `{:x}` `{:X}` `{:b}` `{:o}` | hex / binary / octal |
| `{:#x}` | alternate form: `0xff` |
| `{:05}` `{:6}` | zero/space padded to width |
| `{{` `}}` | literal braces |

```ro
rolang::import::<quickprt>

stack->main() {
    prt_("pi={:.2} full={}", 3.14159265, 3.14159265);
    prt_("hex={:#x} bin={:b} oct={:o} bin8={:08b}", 255, 5, 8, 10);
    prt_("padded={:05} wide=[{:6}] braces={{{}}}", 42, 42, "{}");
  }
```

```
pi=3.14 full=3.14159265
hex=0xff bin=101 oct=10 bin8=00001010
padded=00042 wide=[    42] braces={{}}
```

Wrong placeholder counts are errors — statically, when the format is a
literal. Bad specs and spec/type mismatches (`{:x}` on a string) are
also caught statically with the same messages the runtime would give.
Precision on radix formats is a minimum digit count (`{:.4x}` → `00ff`),
and unsigned values render at full magnitude (`{:x}` of `u64` max is
`ffffffffffffffff`). Arrays and objects print whole: `[1, 2, 3]`, `Point{x: 3, y: 4}`.

---

## 3. Variables and types

```ro
rolang::import::<quickprt>

stack->main() {
    let name := "Ada";              // Go-style :=  → inferred string, mutable
    let version: string = "0.1.0";  // Rust let + explicit type, immutable
    let mut hp: i64 = 100;          // Rust let mut → mutable
    let pi: f64 = 3.14159265;
    let alive: bool = true;
    let grade: char = 'S';
    prt_("{} {} hp={} pi={} alive={} grade={}", name, version, hp, pi, alive, grade);
    // (void is the type of functions with no -> return type; it has no values — see §5.)
  }
```

Canonical types: `i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 bool string
char void`, any declared class name, arrays `[T]`, and `Result[T, K]`.
Aliases accepted: `int`/`isize` → `i64`, `usize` → `u64`,
`float` → `f64`, `str` → `string`. Since 0.7 widths are real: storage
wraps modulo 2^width (`let b: i8 = 127 + 1;` gives `-128`), binary
operations promote to the wider operand type, and `f32` rounds
through single precision.

### Mutability is the big rule

```ro
rolang::import::<quickprt>

stack->main() {
    let x: i64 = 1;
    x = 2;  // ✗ error: cannot assign to immutable variable 'x'
  }
```

```
mut.ro:1: error: cannot assign to immutable variable 'x' (declare it 'let mut x', use 'x := ...', or make it a 'mut' parameter)
```

Fix it one of three ways:

```ro
rolang::import::<quickprt>

build-> f(mut n: i64) { n++; }  // mut parameter

stack->main() {
    let mut x: i64 = 1;  // Rust-style mut
    x := 1;              // Go-style := (declares a new, mutable x)
    f(x);
    prt_("x={}", x);
  }
```

Numeric conversions are allowed where types are declared — all numeric
types convert, with **wrapping** modulo 2^width for narrower integer
targets (since 0.7). Everything else is a compile-time `error[type]`
(exit code 4):

```ro
rolang::import::<quickprt>

stack->main() {
    let a: i8 = 127;
    let b: i8 = a + 1;  // wraps: -128
    let c: u8 = 255;
    let d: u8 = c + 1;  // wraps: 0
    let e: i32 = 2000000000;
    let f: f32 = 0.1;                 // f32 rounds through single precision
    let g: u64 = 0xFFFFFFFFFFFFFFFF;  // hex reaches full u64 range
    prt_("i8 {} u8 {} i32 {} f32={} u64={}", b, d, e + e, f, g);
  }
```

```
i8 -128 u8 0 i32 -294967296 f32=0.100000001490116 u64=18446744073709551615
```

Decimal literals above `i64::MAX` saturate (use hex for full `u64`
range). Binary arithmetic promotes to the wider operand type
(unsigned wins ties; `char` counts as 1 byte), so `i8 + i8` is `i8`
and wraps, while `i8 + i64` is `i64`.

```ro
rolang::import::<quickprt>

stack->main() {
    let f: f64 = 1;  // OK: int widens to float
    prt_("f={}", f);
    // let s: i64 = "no";  // ✗ error[type]: type mismatch, expected i64 but got string
  }
```

Scoping is lexical and block-based. Redeclaring with `let` in the same
scope shadows. Top-level `let` statements declare **globals**, run in
source order before `main`, and are visible inside functions.

---

## 4. Operators and control flow

C precedence, C operators:

```ro
rolang::import::<quickprt>

stack->main() {
    let mut hp: i64 = 100;
    let a: i64 = 17;
    let b: i64 = 5;
    prt_("{} {} {} {} {}", a + b, a - b, a * b, a / b, a % b);  // 22 12 85 3 2
    prt_("2 + 3 * 4 = {}", 2 + 3 * 4);                          // 14
    hp -= 25; hp++; hp--;                                       // compound + ++/--
    prt_("hp={}", hp);                                          // 75
  }
```

Bitwise operators work on integers (C precedence, counts modulo
64): `a & b`, `a | b`, `a ^ b`, `~a`, `a << 2`, `a >> 2`, plus the
compound forms `&=`, `|=`, `^=`. Math builtins need no import:
`sqrt`, `pow`, `floor`, `ceil`, `abs`, `min`, `max`. Arrays have
`xs.sort()` (in place, ascending), `xs.reverse()` and
`xs.contains(v)`; strings have `s.repeat(n)`.

Strings: `+` concatenates, `== != < <= > >=` compare. Bools only support
`==`/`!=`. Objects and arrays support `==`/`!=` by identity.

```ro
rolang::import::<quickprt>

stack->main() {
    let mut hp: i64 = 100;
    let alive: bool = true;
    let greeting := "Hello, " + "Ada" + "!";
    if greeting == "Hello, Ada!" {
        prt_("match!");
      } else if hp > 0 {
        prt_("alive");
      } else {
        prt_("gone");
      }
    if alive && hp > 0 || !alive {  // &&  ||  !  (short-circuiting)
        prt_("still in the game");
      }
  }
```

Truthiness: `false`, `0`, `0.0`, `""` are falsy. Braces are required;
conditions need no parentheses.

### Loops — all four forms

```ro
rolang::import::<quickprt>

stack->main() {
    // Rust range-for (exclusive, and inclusive with ..=)
    for i in 1..4 { prt("{} ", i); }   // 1 2 3
    for i in 1..=3 { prt("{} ", i); }  // 1 2 3

    // C/Go three-part for
    let mut total: i64 = 0;
    for j := 0; j < 10; j++ {
        if j == 2 { continue; }  // skip
        if j == 5 { break; }     // stop
        total += j;
      }
    prt_("total={}", total);  // 8 (0+1+3+4)

    // Go condition-only for (= while)
    let mut k: i64 = 0;
    for k < 2 { prt_("k={}", k); k++; }

    // while
    let mut n: i64 = 3;
    while n > 0 { prt_("countdown {}", n); n--; }
  }
```

`break`/`continue` outside a loop, and `return` at top level, are compile
errors. Range bounds must be integers and are evaluated once.

---

## 5. Functions

```ro
rolang::import::<quickprt>

build-> factorial(n: i64) -> i64 {  // typed params, -> return type
    if n <= 1 {
        return 1;
      }
    return n * factorial(n - 1);  // recursion works
  }

build-> greet(name: string) {  // no -> type means void
    prt_("hello, {}!", name);
  }

stack->main() {
    prt_("6! = {}", factorial(6));  // 720
    greet("Ada");
  }
```

Rules:

- `build->main()` is rejected — the entry point is `stack->main()`.
- `stack->` with any name but `main` is rejected.
- `main` takes no arguments. If it declares `-> i64`, the value (mod 256)
  becomes the process exit code.
- A non-void function must return on **every** path — the checker proves
  it (an `if` without `else` that returns is not enough).
- Wrong argument counts, unknown functions, undefined variables: all
  compile errors, caught by `rolang check` before anything runs.

---

## 6. `defer` (Go semantics)

```ro
rolang::import::<quickprt>

stack->main() {
    defer prt_("A (registered first, runs last)");
    defer prt_("B (registered second, runs first)");
    prt_("body");
  }
```

```
body
B (registered second, runs first)
A (registered first, runs last)
```

The call's **arguments are evaluated immediately**; the call itself runs
when the enclosing function returns, LIFO — including on `return` and on
`?` propagation. Any call can be deferred (function, method, or `prt_`):

```ro
rolang::import::<quickprt>

build-> cleanup(tag: string) { prt_("cleanup: {}", tag); }

stack->main() {
    defer cleanup("main is done");
    prt_("working...");
  }
```

---

## 7. Classes and `build->class`

Rust splits a type into data + behavior. RoLang keeps the split and
renames `impl` to **`build->class`**:

```ro
rolang::import::<quickprt>

class Point {  // `class` = fields (data)
    x: i64;
    y: i64;
  }

build->class Point {  // `build->class` = methods (behavior)
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
  }

stack->main() {
    let p := Point(3, 4);      // positional, field order
    let q := Point.new(6, 8);  // Rust-style also works
    prt_("p dist2={} q dist2={}", p.dist2(), q.dist2());
  }
```

```
p dist2=25 q dist2=100
```

### Mutability, two levels

```ro
rolang::import::<quickprt>

class Counter {
    mut value: i64;  // a `mut` field
  }

build->class Counter {
    build-> inc(self) { self.value += 1; }  // mut field: plain self is fine
    build-> add(mut self, by: i64) { self.value += by; }
    build-> get(self) -> i64 { return self.value; }
  }

stack->main() {
    let c := Counter(10);
    c.inc();
    c.add(5);
    prt_("counter = {}", c.get());  // 16
  }
```

- A plain field (`x: i64;`) is immutable: `p.x = 9;` is a compile error.
- A `mut` field can be assigned anywhere: `c.value = 1;`, `c.value++;`.
- A `mut self` method may assign **any** field of its object.
- Field types can be scalars, arrays, or other classes (`a: Point`).
  Methods chain: `line.a.dist2()`, `self.b.x`.

### Object semantics (v1, pinned in the spec)

Objects are **reference-like**: `let p2 := p;` aliases the same object,
mutations show through every alias, and `==` compares identity.

```ro
rolang::import::<quickprt>

class Point { x: i64; y: i64; }

stack->main() {
    let p := Point(3, 4);
    let p2 := p;                       // aliases the same object
    prt_("same object: {}", p == p2);  // true
  }
```

Mistakes get friendly errors: methods in a `class` block point you to
`build->class`, unknown fields/methods list what the class actually has.

### Inheritance and interfaces (1.0)

```ro
rolang::import::<quickprt>

class Animal { name: string; mut legs: i64; }
build->class Animal {
    build-> describe(self) -> string { return self.name + " has legs"; }
  }

class Dog: Animal { good: bool; }  // inherits fields + methods
build->class Dog {
    build-> describe(self) -> string { return super.describe() + " (good dog)"; }
  }

interface Speaker { build-> speak(self) -> string; }
class Cat: Animal, Speaker { indoor: bool; }
build->class Cat {
    build-> speak(self) -> string { return "meow from " + self.name; }
  }

stack->main() {
    let d := Dog("Rex", 4, true);                 // parent fields first
    let a: Animal = d;                            // substitutable
    prt_("{} / {}", d.describe(), a.describe());  // virtual dispatch
    let s: Speaker = Cat("Milo", 4, true);
    prt_("speak={}", s.speak());
  }
```

```
Rex has legs (good dog) / Rex has legs (good dog)
speak=meow from Milo
```

A subclass value fits ancestor and interface types; `super.m()`
calls the parent implementation; missing interface methods are
compile errors.

### Closures (1.0)

```ro
rolang::import::<quickprt>

build-> apply(f: (i64) -> i64, x: i64) -> i64 { return f(x); }

stack->main() {
    let base := 10;
    let add := |x: i64| -> i64 { return x + base; };  // captures base
    let dbl := |x: i64| -> i64 { return x * 2; };
    let fs: [(i64) -> i64] = [dbl, add];
    prt_("add={} apply={} fs0={}", add(5), apply(add, 7), fs[0](3));

    let mut x := 1;
    let getx := || -> i64 { return x; };
    x = 42;  // snapshot!
    prt_("getx={} (captured 1)", getx());
  }
```

```
add=15 apply=17 fs0=6
getx=1 (captured 1)
```

Captures are by value (reassigning the outer variable later does not
change what the closure sees). Objects and arrays are shared, so
mutation *through* them is visible. A named function used as a value
(`let f := triple;`) lifts to a closure, which is how recursive
helpers pass themselves around.

If the body *assigns* to a captured `mut` variable, that capture
becomes the closure's own cell, initialized at creation — state
persists across calls without touching the outer variable. A lambda
can also call itself when it is the direct initializer of a `let`,
and parameter types can be left out in a typed context:

```ro
rolang::import::<quickprt>

stack->main() {
    let mut count := 0;
    let inc := || -> i64 { count += 1; return count; };
    prt_("{} {} {} outer={}", inc(), inc(), inc(), count);

    let fib := |n: i64| -> i64 {
        if n < 2 { return n; }
        return fib(n - 1) + fib(n - 2);
      };
    let inc2: (i64) -> i64 = |x| { return x + 1; };  // type inferred
    prt_("fib10={} inc2={}", fib(10), inc2(41));
  }
```

```
1 2 3 outer=0
fib10=55 inc2=42
```

### Generics (1.0)

```ro
rolang::import::<quickprt>

class Box<T> { mut value: T; }
build->class Box {
    build-> get(self) -> T { return self.value; }
  }

build-> first<T>(xs: [T]) -> T { return xs[0]; }

enum Option<T> { Some(T), None }

stack->main() {
    let b := Box(42);                   // inferred Box<i64>
    let s: Box<string> = Box("hello");  // or from the declaration
    prt_("{} {} {}", b.get(), s.get(), first([10, 20]));
    let o := Option::Some(123);
    consultate::(o) {
        Option::Some(v) => { prt_("some {}", v); }
        Option::None => { prt_("none"); }
      }
  }
```

```
42 hello 10
some 123
```

Type arguments are inferred from arguments, constructors, and enum
payloads — or written explicitly (`identity<i64>(7)`). Each
instantiation is checked and compiled separately. Generic classes
can subclass (`class Fancy<T> : Box<T>`) and generic functions can
return generic values. Interfaces can be generic too
(`interface Getter<T>`, implemented by `class Box<T> : Getter<T>`),
methods can carry their own type parameters
(`build-> wrap<U>(x: U) -> Box<U>`, called `b.wrap("hi")` or
`b.wrap<string>("hi")`), and any parameter can carry a bound
(`<T: Getter<i64>>`), checked at each instantiation. Lambdas can be
generic as well: `let id: (i64) -> i64 = |<T>|x: T| -> T { return x; };`,
a direct call `(|<T>|x: T| -> T { return x; })(42)`, or a plain
`|x: T|` inside a generic function/method/class that uses the
enclosing `T`. Generic lambdas are monomorphized from the expected
type or the direct call's arguments, like everything else.

---

## 8. Arrays and strings

```ro
rolang::import::<quickprt>

stack->main() {
    let mut scores := [10, 42, 7, 99, 23];  // inferred [i64]
    prt_("scores={} len={}", scores, scores.len);

    scores.push(100);                 // append (variable must be mutable)
    prt_("pop -> {}", scores.pop());  // 100
    scores[0] = 11; scores[1]++;      // element assignment
    prt_("mutated {}", scores);       // [11, 43, 7, 99, 23]

    let floats: [f64] = [1, 2.5, 3];      // declared: elements convert
    for x in scores { prt_("{} ", x); }  // iterate values
  }
```

- Element types must unify: `[1, "two"]` is a compile error. `[]` infers
  from context. Nesting works: `[[1, 2], [3, 4]]`.
- `xs[i]` is bounds-checked — out of bounds is a runtime `error[range]`
  (exit 5). Negative indices never wrap.
- `xs.len` / `xs.len()`, `xs.push(v)`, `xs.pop()`. Element assignment,
  `push`, and `pop` require a mutable root variable.
- Arrays are reference-like (assignment aliases), like objects.
- Arrays of objects work: `[Point(3, 4), Point(6, 8)]`, typed params
  `build-> sum(xs: [i64]) -> i64`.

### Strings

```ro
rolang::import::<quickprt>

stack->main() {
    let word := "RoLang";
    prt_("len={} first={} last={}", word.len, word[0], word[5]);  // 6 R g
    for ch in word { /* ch is a char */ }
    let s2 := "Hello, " + "Ada" + "!";  // concat with +
    prt_("{}", s2);
  }
```

`word[0]` returns a `char`. Strings are immutable (`s[0] = 'x';` is a
compile error) — build a new one with `+`.

### Unicode (0.8)

Strings are UTF-8, indexed by **codepoint**:

```ro
rolang::import::<quickprt>

stack->main() {
    let s := "héllo→🌍";
    prt_("len={} idx2={} idx5={} idx6={}", s.len, s[2], s[5], s[6]);
    for ch in s { prt("{} ", ch); }
    prt_("");
    prt_("trunc={:.3}", s);
  }
```

```
len=7 idx2=l idx5=→ idx6=🌍
h é l l o → 🌍
trunc=hél
```

`.len` counts codepoints (7, not 13 bytes), `[i]` and iteration yield
codepoints, `prt_` precision truncates by codepoint, and `char` values
print as their UTF-8 encoding. Invalid bytes (e.g. from `read_file`)
decode as U+FFFD and advance one byte, so indexing never traps
mid-sequence.

---

## 9. Errors: `eprt_<kind>` and `Result` + `?`

Two complementary models, both from the `errors` import.

### A. Print-and-exit (`eprt_<kind>`)

Start with `eprt_`, add the kind, then `("...")`. The optional trailing
`?` makes it fatal:

```ro
rolang::import::<quickprt>
rolang::import::<errors>

stack->main() {
    let name := "config";
    eprt_file("could not open '{}', using defaults", name);
    // warning → error[file]: ... on stderr, program keeps going
    prt_("still running");
  }
```

Uncommenting the fatal form below exits immediately (code 2):

```ro
rolang::import::<quickprt>
rolang::import::<errors>

stack->main() {
    let name := "config";
    eprt_file? ("could not open '{}'", name);
    // fatal → error[file]: ... on stderr, then exit with code 2
    prt_("never reached");
  }
```

| Kind | Exit | Use when… |
|---|---|---|
| `unknown` | 1 | general / catch-all (`eprt_?` is this kind) |
| `file` | 2 | missing/unreadable file |
| `divzero` | 3 | division or modulo by zero |
| `type` | 4 | wrong type |
| `range` | 5 | out of range (bad index…) |
| `parse` | 6 | text couldn't be parsed |
| `input` | 7 | input unavailable / EOF |
| `network` | 8 | connection failed |
| `permission` | 9 | operation not allowed |
| `state` | 10 | invalid state or order |
| `assert` | 11 | assertion failed |
| `math` | 12 | math domain error |
| `memory` | 13 | out of memory |
| `timeout` | 14 | operation took too long |

Unknown kinds are compile errors listing all 14. Division by zero and
type mismatches are also reported automatically with `error[divzero]` /
`error[type]` tags.

### B. Errors as values (`Result` + `?`)

```ro
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>

build-> double_value(s: string) -> Result[i64, parse] {
    let n := parse_i64(s)?;  // if err: return it from THIS function
    return ok(n * 2);
  }

stack->main() {
    let r := double_value("21");
    if r.ok {
        prt_("value={}", r.value);  // 42
      } else {
        eprt_parse("bad: {} [kind={}]", r.message, r.kind);
      }
  }
```

- Build: `ok(v)`, `err_<kind>("message")`.
- Inspect: `r.ok`, `r.kind`, `r.message`, `r.value`, `r.unwrap()`.
- Propagate with postfix `?`: on error, the enclosing function returns
  that error (defers still run). The checker requires the enclosing
  function to declare a matching `-> Result[T, K]` and the kinds to match.
- `stack->main() -> Result[T, K]` returning an error prints
  `error[<kind>]: ...` and exits with the kind's code. Returning
  `ok(i64)` sets the exit code like a plain `i64` return.

---

## 10. Input and files (the `io` import)

```ro
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>

stack->main() {
    prt("type a number, then Enter: ");
    let line := readln();  // "" at EOF
    let parsed := parse_i64(line);
    if parsed.ok {
        prt_("parsed {} (kind='{}')", parsed.value, parsed.kind);
      } else {
        eprt_parse? ("{}", parsed.message);  // fatal, exit 6
      }

    let w := write_file("/tmp/note.txt", "hello\n");
    if w.ok {
        let content := read_file("/tmp/note.txt");
        if content.ok {
            prt_("read back: '{}'", content.value);
          } else {
            eprt_file("{}", content.message);
          }
      }
  }
```

| Builtin | Returns |
|---|---|
| `readln()` | `string` (one line, no newline; `""` at EOF) |
| `read_file(path)` | `Result[string, file]` |
| `write_file(path, content)` | `Result[void, file]` |
| `file_exists(path)` | `bool` |
| `parse_i64(s)` / `parse_f64(s)` | `Result[i64, parse]` / `Result[f64, parse]` |

All path/content arguments must be strings; counts and types are checked
statically.

### Running commands and code files (the `linux` import)

```ro
rolang::import::<quickprt>
rolang::import::<linux>

stack->main() {
    ex_cmd = ["ls", "-l"];                           // run a linux command
    let rc := ex_cmd(["false"]);                     // -> 1 (the exit code)
    ex_lang({./hello.py});                           // run a code file by extension
    ex_lang = [{./main.go}];                        // ...any language, any filename
    ex_cmd_&_lang = ["echo", "hi", "{./hello.py}"];  // command, then file, in order
  }
```

- `ex_cmd` executes argv directly (`fork`/`execvp`, inherited
  stdin/stdout/stderr) and returns the exit code (`127` if the program
  cannot be executed). Both the `ex_cmd=[...];` statement form and
  the `ex_cmd([...])` call form work.
- `ex_lang` runs files with the interpreter for their extension —
  `.py` (python3/python), `.go` (`go run`), `.js` (node), `.sh`
  (bash), `.rb`, `.pl`, `.php`, `.lua`, `.java`, and `.c`/`.cpp`/`.rs`
  (compiled to a temp binary, run, removed). Braces around the path
  (`{./file.py}`) mark code files; quoted strings work too. Paths are
  relative to the working directory.
- `ex_cmd_&_lang` mixes both in one array: consecutive plain strings
  form a command, braced elements are code files, and everything
  runs one after another in order. All forms return an `i64` (first
  nonzero exit code, else the last unit's).

### Building command-line tools (the `CLI` import)

With `rolang::import::<CLI>` you describe a whole command-line tool in
English-like RoLang — no manual `argv` parsing:

```ro
rolang::import::<quickprt>
rolang::import::<CLI>

stack->main() {
    cli "deploy" about "ship things" {
        command "push" about "push to prod" {
            flag "force" about "skip checks"
            option "env" about "target env" default "staging"
            argument "target" about "what to push"
            if force {
                prt_("FORCE push {} to {}", target, env);
              }
             else {
                prt_("push {} to {}", target, env);
              }
          }
        command "status" about "show status" {
            prt_("all systems go");
          }
      }
  }
```

Run it interpreted or compiled — both behave identically:

```sh
rolang run examples/cli.ro push app --env prod   # push app to prod
rolang run examples/cli.ro push app --force      # FORCE push app to staging
rolang compile examples/cli.ro -o deploy && ./deploy status
rolang run examples/cli.ro --help                # app usage, exit 0
rolang run examples/cli.ro push --help           # command usage, exit 0
```

- `flag "name"` declares a `--name` switch seen as a `bool` variable
  (default `false`).
- `option "name"` declares `--name value` or `--name=value`, seen as a
  `string` variable (default `""`, or its `default "..."`).
- `argument "name"` declares a required positional `string`; give it a
  `default` to make it optional.
- `about "..."` text appears in the generated help.
- Unknown commands/options, missing values, and missing/extra arguments
  print a short error plus usage to stderr and exit `2`.

See [`examples/cli.ro`](examples/cli.ro) for the runnable version.

---

### Building windows (the `GUI` import)

With `rolang::import::<GUI>` you open a real window with widgets
declared in English, RoLang statements as button handlers:

```ro
rolang::import::<quickprt>
rolang::import::<GUI>

stack->main() {
    window "Counter" about "a tiny greeter" {
        label "Who are you?" as greeting
        entry "Name" as name
        checkbox "Subscribe" as subscribed
        button "Greet" {
            greeting = "Hello, " + name + "!";
            prt_("greeting={}", greeting);
          }
        button "Quit" {
            prt_("subscribed={} name={}", subscribed, name);
            close;
          }
      }
    prt_("window closed");
  }
```

- `label "text" as name` shows text; `name` is a mutable `string`
  you can reassign to update it.
- `entry "Prompt" as name` is a text box bound to the mutable
  `string` variable `name` (click it, type, Backspace erases;
  `default "..."` sets the starting text).
- `checkbox "Caption" as name` is a toggle bound to the mutable
  `bool` variable `name` (add `checked` to start ticked).
- `button "Caption" { ... }` runs its body on click, with widget
  variables and enclosing locals in scope. `close;` closes the
  window (the window-manager X works too); execution then continues
  after the `window` block.
- Headless? Set `ROLANG_GUI_HEADLESS=1` and no window opens — the
  program prints the window layout instead (identical interpreted
  and compiled), which is how CI runs it. With no display at all you
  get `error[state]: cannot open display ...` and exit code 10.

See [`examples/gui.ro`](examples/gui.ro).

---

### Talking over sockets (the `socket` import)

With `rolang::import::<socket>` you write a TCP (or UDP) client or
server as one English-like block — the address in the header, the
conversation in the body:

```ro
rolang::import::<quickprt>
rolang::import::<socket>

stack->main() {
    set_client("127.0.0.1:9000") {
        connect;
        send "hello";
        receive as reply;
        prt_("server said: {}", reply);
        close;
      }
  }
```

```ro
set_server("127.0.0.1:9000") {   // add `udp` for datagrams
    accept;                      // wait for a client
    receive as msg;
    send "pong";
    close;
  }
```

- `connect;` (client) / `accept;` (server, blocks until someone
  connects) — using one in the wrong block is a checker error.
- `send "text";` sends a string; `receive as reply;` declares a
  mutable `string` variable with the next chunk (a peer that closed
  reads as `""`).
- `timeout 5;` sets a 5-second send/receive timeout (a late reply
  is `error[timeout]`, exit 14); `close;` ends the block.
- `probe as open_now;` (client block, after an optional `timeout`)
  tests the connection without ever failing: `open_now` is a mutable
  `bool`, and on success the client stays connected — the building
  block for port scanners. `ask "ping" as reply;` sends a string and
  receives the answer in one statement.
- Outside any block, `probe "127.0.0.1:9000" as open_now;` does the
  same standalone test, and `scan "127.0.0.1" 9000..9010 as
  open_ports;` declares the open ports in the range as `[i64]`.
- Failures are `error[network]` (exit 8) — identical interpreted
  and compiled. `hostname()` returns this machine's name.

See [`examples/socket.ro`](examples/socket.ro) (a loopback demo
that starts its own client) and `examples/socket_client.ro`.

---

### Programming an ESP32 (the `esp32` mod)

Bring it in with `rolang::mod::<esp32>` (note: `mod`, not
`import`). Inside an `esp32 { ... }` block you drive the chip in
English — pins, PWM, sensors, buses, WiFi:

```ro
rolang::mod::<esp32>
rolang::import::<quickprt>

stack->main() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        wait 1 seconds;
        led off pin 2;
        set analog pin 34 to 2048;
        read analog pin 34 as raw;
        prt_("analog={}", raw);
        wifi connect "home" "secret";
        wifi status as ws;
        prt_("wifi={}", ws);
        every 1 seconds 3 times {
            led on pin 2;
            wait 100 milliseconds;
            led off pin 2;
          }
        deep sleep;
      }
  }
```

The everyday vocabulary: `pin N as output|input;`
`led on|off pin N;` `set pin N high|low;` `read pin N as name;`
`pwm pin N duty V;` `read analog pin N as name;`
`set dac pin N to V;` `read temperature as name;`
`serial print "...";` `i2c send to 104 "...";`
`wifi connect "SSID" "pass";` `bluetooth advertise "Name";`
`wait 1 seconds;` `deep sleep;` `restart;` `watchdog on;`
— see [`examples/esp32.ro`](examples/esp32.ro). On your computer
the block runs against a simulated chip (identical interpreted
and compiled, waits really sleep), which is how the test suite
exercises it; the source shape is the firmware shape.

---

### Arduino sketches (the `arduino` mod) and Raspberry Pi (the `raspberrypi` mod)

The same device vocabulary, two more boards — bring them in with
`rolang::mod::<arduino>` / `rolang::mod::<raspberrypi>` (mods are
separate from imports; there are seven: `esp32`, `arduino`,
`raspberrypi`, `code`, `flipper`, `colorgirl`, `web_dev`).

Arduino keeps its classic shape — `setup` runs once, `loop`
repeats, and analog pins go by their `A0` names:

```ro
rolang::mod::<arduino>
rolang::import::<quickprt>

let mut blinks: i64 = 0;

stack->main() {
    arduino {
        setup {
            pin 13 as output;
            serial begin 9600;
          }
        loop {
            led on pin 13;
            wait 1 seconds;
            led off pin 13;
            read analog A0 as raw;
            serial print raw;
            blinks += 1;
            if blinks >= 2 {
                deep sleep;
              }
          }
      }
  }
```

A Raspberry Pi block uses BCM GPIO numbers, has no analog pins
(the checker will tell you), and adds its camera and display:

```ro
raspberrypi {
    pin 17 as output;
    led on pin 17;
    read temperature as cpu;
    camera capture "photo.jpg";
    display text "hello from the Pi";
    deep sleep;
  }
```

See [`examples/arduino.ro`](examples/arduino.ro) and
[`examples/raspberrypi.ro`](examples/raspberrypi.ro). As with
ESP32, blocks run against the simulated device model on your
computer — identical interpreted and compiled.

---

### Files and folders (the `filesys` import)

With `rolang::import::<filesys>` you work with files in plain
English statements — create one, write lines into it, read it
back, list/copy/move/delete around the filesystem:

```ro
rolang::import::<filesys>
rolang::import::<quickprt>

stack->main() {
    create_file("/tmp/notes.txt");
    write_file("hello");
    write_file_newline(" world");
    write_file_newline("second line");
    close_file;
    read_text("/tmp/notes.txt") as content;
    prt_("content='{}'", content);
    list_files("/tmp") as names;
    prt_("files={}", names);
    copy_file("/tmp/notes.txt", "/tmp/notes2.txt");
    make_folder("/tmp/notes_dir");
    delete_file("/tmp/notes2.txt");
  }
```

- `create_file("path");` makes/truncates the file and makes it
  current; `open_file("path");` opens it for appending instead.
- `write_file("text");` appends raw text;
  `write_file_newline("text");` appends text plus a newline;
  `close_file;` finishes. Writing with nothing open is
  `error[state]` (exit 10).
- `read_text("path") as name;`, `list_files("dir") as name;`
  (sorted `[string]`), `file_exists("path") as name;`,
  `file_size("path") as name;`, `current_folder as here;`,
  `change_folder("dir");`, `make_folder("dir");` (parents too),
  `remove_folder("dir");`, `copy_file(a, b);`,
  `move_file(a, b);`, `delete_file("path");`.
- Failures are `error[file]` (exit 2), identical in both engines.

See [`examples/filesys.ro`](examples/filesys.ro). (The `io` import
still provides its `Result`-returning `read_file`/`write_file`
builtins alongside.)

---

### AI apps, AI CLIs, AI GUIs (the `ai` import)

With `rolang::import::<ai>` you talk to a local model (Ollama,
`http://127.0.0.1:11434` by default) in plain statements — no
Python, no SDK, in the interpreter and in compiled binaries alike:

```ro
rolang::import::<ai>
rolang::import::<quickprt>

stack->main() {
    set system "You are concise.";
    ask "Say hello in one word" as reply;
    prt_("AI: {}", reply);
    stream "Count to three" as tale;
    prt_("");
    embed "the cat sat" as v1;
    embed "the cat sat" as v2;
    similarity between v1 and v2 as score;
    prt_("similarity={:.2}", score);
  }
```

- `ask "prompt" as reply;` (remembers the conversation),
  `stream "prompt" as reply;` (prints tokens as they generate),
  `forget;` (clears memory), `set system "…";`,
  `model "name" at "http://host:port";`,
  `embed "text" as vec;` (`[f64]`), `embed model "…";`,
  `similarity between a and b as score;`, `status as s;`.
- It drops straight into the other DSLs: inside a `cli` command
  you have an AI CLI (`examples/ai_cli.ro`); inside a GUI button
  you have an AI window (`examples/ai_gui.ro`).
- No server handy? Set `ROLANG_AI_SIM=1` and the built-in
  simulated model answers deterministically (how the test suite
  and `examples/ai.ro` run in CI). Unreachable server is
  `error[network]` (exit 8).

See [`examples/ai.ro`](examples/ai.ro).

---

### OS, process and platform (the `systemproc` import)

`rolang::import::<systemproc>` gathers Python's `os`, `sys` and
`platform` into plain statements:

```ro
rolang::import::<systemproc>
rolang::import::<quickprt>

stack->main() {
    platform as p;
    machine as m;
    processor count as cpus;
    arguments as args;
    prt_("{} {} x{} args={}", p, m, cpus, args);
    set environment "GREETING" to "hello";
    environment "GREETING" as g;
    prt_("env={}", g);
    join path "/tmp" "notes.txt" as path;
    folder of path as dir;
    file name of path as base;
    prt_("path={} dir={} base={}", path, dir, base);
    run command "exit 3" as code;
    prt_("command code={}", code);
    sleep 1 seconds;
  }
```

Also: `system name`, `node name`, `kernel release`/`version`,
`process id`, `parent process id`, `home folder`,
`working folder`, `change folder to "…"`, `is file/folder … as ok;`,
`file modified "…" as t;`, `absolute path "…" as p;`,
`walk folder "…" as names;`, `rolang version`, `program path`,
`argument count as n;`, and `exit with <code>;` to leave.
See [`examples/systemproc.ro`](examples/systemproc.ro).

---

### Foreign code inside RoLang (the `code` mod)

Bring it in with `rolang::mod::<code>`. Name a language, write
that language's code verbatim between the braces, and `end_code()`
hands the captured source back as a `code` value:

```ro
rolang::mod::<code>
rolang::import::<quickprt>

build-> code_editor() -> code {
    start_coding("python") {
        x = 41
        print("hello from python", x + 1)
    }
    end_code();
  }
stack->main() {
    let src: code = code_editor();
    prt_("returned {} chars", src.len);
  }
```

Any language name works. With a toolchain installed the block runs
for real — `python`, `c`, `c++`, `c#`, `golang`, `rust`, `ruby`,
`perl`, `lua`, `node`, `typescript`, `bash`, `awk`, `guile`, `java`
and many more (aliases like `py`, `go`, `rs`, `rb`, `js`, `ts`,
`sh` are accepted) — write each snippet in its own syntax, in the
same RoLang function: `start_coding("go") { … }`,
`start_coding("rust") { … }` and so on. A language with no runner
(and every data/markup language) is simply captured, so
`start_coding("brainfuck") { … }` still yields the source as a
`code` value. A foreign program that fails gives `error[state]`
(exit 10). See [`examples/code.ro`](examples/code.ro) and
[`examples/code_random.ro`](examples/code_random.ro).

The code mod also captures the three web languages — `html`, `css`
and `javascript` (aliases `htm`, `js`) — without running anything:
they have no toolchain, so the block is simply remembered as the
`code` value that `end_code()` returns. That is exactly what the
`web_dev` mod builds on (next section).

---

### Building web pages (the `web_dev` mod)

Bring in **both** mods — `rolang::mod::<code>` (captures each
language block) and `rolang::mod::<web_dev>` (binds them into a
page). Write one function per part of the page, in that part's own
language, then bind the three in `stack->main()`:

```ro
rolang::mod::<code>
rolang::mod::<web_dev>
rolang::import::<quickprt>

build-> html() -> code {
    start_coding("html") {
        <h1 id="title">Hello</h1>
        <button id="btn">Click</button>
    }
    end_code();
  }
build-> css() -> code {
    start_coding("css") {
        #title { color: #e07a2f; }
    }
    end_code();
  }
build-> javascript() -> code {
    start_coding("javascript") {
        document.getElementById("btn").onclick = () => { };
    }
    end_code();
  }
stack->main() {
    let page := build_web_page(html(), css(), javascript());
    prt_("{}", page);
  }
```

`build_web_page(html, css, javascript)` is the binding feature: the
CSS becomes a `<style>` block, the JS a `<script>` block, and an
HTML fragment is wrapped in a full document — so the `prt_` above
prints one working page. (The third function can be any
backend language instead — a `start_coding("python")` function runs
when called and returns its source — but the page triple is
html/css/javascript.) Calling `build_web_page` without both mods is
a compile error naming the two lines to add.

To see the page, build the file instead of running it:
`rolang preview examples/web_dev.ro` writes `examples/web_dev.html`
(`-o` chooses the path, `--stdout` prints the page). In **RoStudio**,
the **Web Dev** button in the top bar (or Ctrl+Shift+W) opens a live
pane beside your code: it re-runs the preview on a debounce as you
type, so the rendered page updates while you code — you need both
mods in the file for the button to work, and it tells you so if
they're missing. See [`examples/web_dev.ro`](examples/web_dev.ro)
and SPEC §10.32.

---

### Backend services (the `backend` import)

`rolang::import::<backend>` builds real REST backends and
microservices in plain English: name a language-free route with
`on_get`/`on_post`/`on_put`/`on_delete`/`on_patch`, hand it a
plain `() -> void` handler, and `listen_on` serves it forever on a
thread-per-connection HTTP/1.1 server with keep-alive:

```ro
rolang::import::<backend>
rolang::import::<json>
rolang::import::<quickprt>

build-> get_user() -> void {
    let id = request_param("id");
    reply_json(200, json { "id": id, "name": "user-" + id });
  }
build-> echo() -> void {
    reply_header("Content-Type", "application/json");
    reply_text(201, request_body());
  }
stack->main() {
    let app = create_backend();
    on_get(app, "/users/:id", get_user);   // :id captures one segment
    on_post(app, "/echo", echo);
    add_health_check(app);                 // GET /health -> {"status":"ok"}
    allow_any_origin(app);                 // CORS + preflight
    listen_on(app, 8080);
  }
```

Inside a handler you read the current request with
`request_method()`, `request_path()`, `request_param("id")`,
`request_query("q")` / `request_query_or("q", "none")`,
`request_header("X-Token")`, `request_body()` and `request_ip()`,
and answer with `reply_text(status, text)`,
`reply_json(status, value)` (any JSON-serializable value),
`reply_error(status, message)`, `reply_status(status)`,
`reply_header(name, value)` or `reply_redirect(location)`.
Middleware is one call each: `require_api_key(app, "secret")`
(`X-API-Key` header), `limit_requests(app, 100)` (per IP per
minute, then 429), `limit_body(app, 1048576)` (413),
`log_requests(app)`, `serve_files(app, "/static", "./public")`
for static files, and `on_not_found(app, handler)` for your own
404s. Services call services with `backend_get(url)`,
`backend_post(url, data)` and `backend_status(url)`.
For tests and workers, `serve_requests(app, port, count)` serves
exactly `count` requests and returns. See
[`examples/backend.ro`](examples/backend.ro) for a self-running
demo and SPEC §10.31 for the full reference.

---

### Web requests (the `request` import)

`rolang::import::<request>` is Python's `requests` library in
English — one import to fetch the web the friendly way (the
older `http` import's bare `http_get` still works too):

```ro
rolang::import::<request>
rolang::import::<quickprt>

stack->main() {
    request get "https://api.example.com/users" with param "page" "2" with header "Accept" "application/json" with timeout 10 as reply;
    prt_("status={} ok={}", reply.status_code, reply.ok);
    let data := reply.json();
    prt_("first user: {}", data[0].name);
    request post "https://api.example.com/users" with json "{\"name\": \"Ada\"}" as created;
    prt_("created status={}", created.status_code);
  }
```

Clauses go before `as`, in any order: `with json <expr>` /
`with text <expr>` (one body; `with json` sends a string as-is,
serializes anything else, and sets the JSON content type),
`with header "<name>" <value>` and `with param "<key>" <value>`
(repeatable — params are URL-encoded for you), and
`with timeout <seconds>`. Verbs: `get`, `post`, `put`, `patch`,
`delete`, `head`.

Prefer function calls (they compose)? The Python shape works too,
and a **session** keeps your headers and timeout on every call:

```ro
rolang::import::<request>
rolang::import::<quickprt>

stack->main() {
    let s := make_session();
    session_header(s, "Authorization", "Bearer token123");
    session_timeout(s, 10);
    let r := session_get(s, "https://api.example.com/me");
    let p := request_post("https://api.example.com/echo", "hello");
    prt_("me={} echo={}", r.status_code, p.text);
  }
```

Every call returns a **`response`** value (declare it
`let r: response = ...` if you like):

| Part | Meaning |
|---|---|
| `r.status_code` | HTTP status (`404` is a normal reply, not a crash) |
| `r.ok` | `true` when status < 400 (Python's rule) |
| `r.text` | the body as text |
| `r.url` | the final URL after redirects |
| `r.content_length` | body bytes received |
| `r.json()` | the body parsed as JSON (bad JSON is `error[parse]`) |
| `r.header("Name")` / `r.header_or("Name", "fallback")` / `r.has_header("Name")` | response headers, case-insensitive |

Only real transport failures (no server, DNS, timeout) stop the
program, as `error[network]` — identical in both engines.
See [`examples/request.ro`](examples/request.ro) for a
self-running demo (it serves its own backend) and SPEC §10.33.

---

### The networking toolkit (the `netty` import)

`rolang::import::<netty>` gathers what Python spreads across
`netifaces`, `psutil`, `ipaddress`, `socket`, `scapy`,
`python-nmap`, `pcapy`/`dpkt`/`pyshark` and `construct` into one
import (it never sends crafted packets or intercepts traffic):

```ro
rolang::import::<netty>
rolang::import::<quickprt>

stack->main() {
    prt_("interfaces: {}", network_interfaces());
    prt_("wlan0: {} mac={}", interface_addresses("wlan0"), interface_mac("wlan0"));
    prt_("my ip: {}", local_ip());
    prt_("private: {} in subnet: {}", ip_is_private("10.0.0.1"), in_subnet("10.1.2.3", "10.0.0.0/8"));
    prt_("network {} broadcast {} hosts {}",
         cidr_network("192.168.1.77/24"), cidr_broadcast("192.168.1.77/24"), cidr_count("192.168.1.77/24"));
    prt_("dns: {}", resolve("localhost"));
    prt_("port open: {}", port_open("127.0.0.1", 8080));
    netty in subnet "10.1.2.3" inside "10.0.0.0/8" as tenish;
    prt_("statement subnet: {}", tenish);
    prt_("capture: {} packets, protocols {}",
         capture_packets("traffic.pcap"), capture_protocols("traffic.pcap"));
  }
```

- **Interfaces:** `network_interfaces()`, `all_interfaces()`,
  `interface_addresses(name)`, `interface_mac(name)`,
  `interface_up(name)`, `default_gateway()`.
- **System network state:** `connections()`, `bytes_sent()`,
  `bytes_received()`.
- **Addresses and subnets:** `parse_ipv4`/`ip_to_int`,
  `int_to_ip`, `ip_version`, `is_ip`, `ip_is_private`,
  `is_loopback`, `is_multicast`, `cidr_network`,
  `cidr_broadcast`, `cidr_prefix`, `cidr_count`, `hostmask`,
  `in_subnet(ip, cidr)`.
- **DNS and probes:** `resolve(host)`, `reverse_name(ip)`,
  `port_open(host, port)`, `can_connect(host, port, seconds)`,
  `banner_grab(host, port)`, `scan_parallel(host, first, last, workers)`,
  `local_ip()`.
- **Packets as bytes:** `craft_udp(src, dst, sport, dport, payload)`,
  `craft_icmp(src, dst, id, seq, payload)`,
  `packet_summary(hex)`, `packet_field(hex, "src")`,
  `hex_of(text)`, `text_of(hex)`.
- **Captures (classic pcap files):** `capture_packets`,
  `capture_bytes`, `capture_duration`,
  `capture_protocols` → e.g. `["arp 1", "tcp 2", "udp 1"]`,
  `packets_of_capture(path)`, `analyze_capture(path)`.
- **Scans:** `nmap_scan(target, "-p 22,80")` (runs the `nmap` binary).
- **English statements:** `netty resolve "host" as addrs;`,
  `netty addresses of "eth0" as addrs;`,
  `netty hardware address of "eth0" as mac;`,
  `netty my address as ip;`,
  `netty open ports on "host" 9000..9010 as ports;`,
  `netty inspect capture "t.pcap" as summary;`,
  `netty in subnet "ip" inside "cidr" as yes;`,
  `netty default gateway as gw;`,
  `netty connections as conns;`,
  `netty bytes sent as n;`,
  `netty packets of capture "t.pcap" matching "tcp" as lines;`,
  `netty analyze capture "t.pcap" as report;`,
  `netty nmap scan "127.0.0.1" with "-p 22" as out;`,
  `netty banner from "host" port 80 as text;`,
  `netty probe "host" 9000..9010 in parallel as ports;`.

Unreachable DNS or reverse lookups are `error[network]`; bad
address text is `error[parse]`; an unreadable capture is
`error[file]`. See [`examples/netty.ro`](examples/netty.ro) and
SPEC §10.35.

---

### Hashing (the `hashit` import)

`rolang::import::<hashit>` is Python's `hashlib` in English —
same OpenSSL-backed digests, friendlier sentences:

```ro
rolang::import::<hashit>
rolang::import::<quickprt>

stack->main() {
    hash "sha256" of "hello" as h;
    prt_("sha256={}", h);
    start hash "sha256" as acc;
    add to acc "hel";
    add to acc "lo";
    hex of acc as acchex;
    prt_("incremental match={}", acchex == h);
    derive key from "password" with salt "salt" for 100000 rounds as key;
    prt_("pbkdf2={}", key);
  }
```

Algorithms: `md5`, `sha1`, `sha224/256/384/512`, `sha3-*`,
`blake2b`, `blake2s`, `shake128/256`. Also `hash … of file "…"
as h;`, `digest of h as bytes;` (`[i64]`), `copy hash h as h2;`
and `derive scrypt key from … with salt … as k;`. Finishing a
hasher (`hex of`/`digest of`) closes it to further `add to`s.
See [`examples/hashit.ro`](examples/hashit.ro).

---

### JSON (the `json` import)

`rolang::import::<json>` is Python's `json` library in English:

```ro
rolang::import::<json>
rolang::import::<quickprt>

stack->main() {
    from json "{\"name\": \"Ada\", \"age\": 36}" as data;
    let name: string = data.name;
    let age: i64 = data.age;
    prt_("{} is {}", name, age);
    let lit = json {"name": "Bo", "age": 7};
    to pretty json lit as text;
    prt_("{}", text);
  }
```

Fields read with `data.name` or `data["name"]`, elements with
`data[0]`, counts with `.len`. Assign to a typed variable to
extract a number/text/bool. Also `read json file "x.json" as d;`
and `write json file "x.json" with d;`. Bad JSON is
`error[parse]`; a missing key is `error[range]`. See
[`examples/json.ro`](examples/json.ro).

### Threads, processes and async tasks (the `thread/multiproc/asyncio` import)

One import brings Python's `threading`, `multiprocessing` and
`asyncio` together as **jobs**:

```ro
rolang::import::<thread/multiproc/asyncio>
rolang::import::<quickprt>

build-> square(x: i64) -> i64 {
    return x * x;
  }
stack->main() {
    start thread square(7) as t;
    spawn square(7) as t0;            // shorthand for start thread
    start process square(9) as p;
    start task square(11) as a;
    result of t as x;
    wait for p as y;
    await a as z;
    prt_("{} {} {}", x, y, z);
    run square in parallel process over [1, 2, 3] as squares;
    prt_("{}", squares);
  }
```

Synchronize with `shared` counters (they also work across
processes), `make lock/event/semaphore/condition/barrier/queue`
plus `lock`/`unlock`, `signal`, `acquire`/`release`,
`wait at barrier`, `put ... into` / `take from ... as`, and
`sleep for 200 milliseconds;`. Gather with `gather jobs a, b as
results;`, time out with `wait for job within 2 seconds;`,
cancel tasks with `cancel job;`. See
[`examples/concurrency.ro`](examples/concurrency.ro).

### Time (the `time` import)

`rolang::import::<time>` is Python's `time` module in English:

```ro
rolang::import::<time>
rolang::import::<quickprt>

stack->main() {
    parse time "%Y-%m-%d %H:%M:%S" from "2026-06-15 12:30:45" as t;
    year of t as y;
    format time "%Y-%m-%d" from t as d;
    prt_("{} {}", y, d);
    now in nanoseconds as ns;
    prt_("ns sane={}", ns > 0);
  }
```

Clocks: `now`, `monotonic`, `performance counter`, `process
time`, `thread time` (each optionally `in nanoseconds`).
Broken-down fields: `year/month/day/hour/minute/second/
weekday/yearday/daylight of t as x;` (prefix `utc` for UTC).
Also `readable time from t as s;`, `timezone offset as s;`.
See [`examples/time.ro`](examples/time.ro).

---

### Wi-Fi and Bluetooth (the `wifi` and `blues` imports)

Name and start *this machine's* radios — a hotspot with your
SSID and Bluetooth under your own name:

```ro
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<quickprt>

stack->main() {
    prt_("hotspot={}", name_and_start_wifi("Home Net").create_password("password123"));
    prt_("bluetooth={}", name_and_start_blues("My Blues").create_password("1234"));
    prt_("still up={}", wifi_hotspot_active());
  }
```

`name_and_start_wifi(name)` starts an open hotspot;
`.create_password(pw)` chains on a WPA2 password (`""` keeps it
open). `start_wifi_hotspot(name, password)`, `stop_wifi_hotspot()`
and `wifi_hotspot_active()` manage the same hotspot directly.
`name_and_start_blues(name)` powers Bluetooth on, sets its alias
and makes it discoverable/pairable; `.create_password(pin)`
validates a 4-6 digit PIN (`""` = none). Also
`set_bluetooth_discoverable(on)` and `bluetooth_name()`.
Linux (NetworkManager/BlueZ) is fully supported — shared
hotspots need the `dnsmasq` package; macOS/Windows are
best-effort and say so when they cannot. See
[`examples/wifi_blues.ro`](examples/wifi_blues.ro).

---

### Flipper Zero and Flipper One (the `flipper` mod)

`rolang::mod::<flipper>` brings two device blocks. Like the
other device mods they run against an identical simulated
device on the host — same output in both engines, nothing real
transmitted:

```ro
rolang::mod::<flipper>
rolang::import::<quickprt>

stack->main() {
    flipper {
        listen for subghz signal as sig;
        create garage test signal as gsig;
        test garage door signal gsig as ok;
        replay subghz signal gsig;
        read rfid card as uid;
        read infrared signal as irsig;
        send universal remote "power" to tv;
        prt_("{} {} {} {}", sig, ok, uid, irsig);
      }
    flipper one {
        open linux terminal;
        run terminal command "echo hello-one" as out;
        scan wifi networks as nets;
        connect wireguard to "peer1" as tunnel;
        prt_("{} {} {}", out, nets, tunnel);
      }
  }
```

Flipper Zero covers Sub-GHz listen/record/replay/analyze and
frequency, garage/gate test signals, RFID and NFC
read/emulate/write, MIFARE analysis, infrared read/record,
universal TV and air-conditioner remotes, iButton
read/emulate, USB keyboard/BadUSB/automation (simulated),
BLE, GPIO/UART/SPI/I2C (shared esp32 vocabulary), sensors,
custom apps/firmware, games, storage, automation and
access-control tests. Flipper One covers the Linux terminal,
SSH, compiling and running Python/C/C++/Rust/Go programs,
Wi-Fi 6E scan/connect/monitor/capture/inject, gigabit
Ethernet, discovery, port/service scanning, traffic and
PCAP capture/analysis, DNS, DHCP, firewall, NAT, routing,
bridging, gateway, hotspots, sharing, WireGuard/OpenVPN/
IKEv2, load balancing, failover, segmentation, intrusion
and defensive monitoring, USB networking/serial/storage,
Bluetooth, M.2/SDR/5G/satellite/NVMe/AI-accelerator
expansion detection, embedded Linux images, drivers,
desktop/monitor/keyboard/mouse, Kodi/Plex playback and
power measurement. See [`examples/flipper_zero.ro`](examples/flipper_zero.ro)
and [`examples/flipper_one.ro`](examples/flipper_one.ro).

---

## Colorgirl — colors and styles (`rolang::mod::<colorgirl>`)

`rolang::mod::<colorgirl>` predefines string variables holding
ANSI escape codes. Foreground: `color_red` (31), `color_green`,
`color_yellow`, `color_blue`, `color_magenta`, `color_cyan`,
`color_white`, `color_black`, plus bright forms
`color_bright_red` (91) and friends. Backgrounds:
`color_bg_red` (41) … `color_bg_bright_red` (101). Effects:
`style_bold`, `style_dim`, `style_italic`, `style_underline`,
`style_blink`, `style_blink_rapid`, `style_reverse`,
`style_hidden`, `style_strikethrough`, `style_double_underline`
and their off-switches (`style_no_underline`, …). Everything ends
with `color_reset` (0).

The neon form of a plain color is its bright code, via
`::mod::<neon>`: `color_red::mod::<neon>` prints the same escape
as `color_bright_red`. Name your own variable the same way —
`sunny::mod::<neon> = color_yellow::mod::<neon>;` defines
`sunny`. Wrap spans of output and always reset afterwards:

```ro
rolang::import::<quickprt>
rolang::mod::<colorgirl>

stack->main() {
    prt_("{}-> yellow text here {}", color_yellow, color_reset);
    prt_("{}neon{} bold on blue", color_red::mod::<neon>, style_bold + color_bg_blue);
  }
```

See [`examples/colorgirl.ro`](examples/colorgirl.ro) and SPEC
§10.30 for the full table.

---

## Nmap — scans as command maps (`rolang::import::<nmap>`)

Build a command map with `map_string{...}` (the argument vector,
first element the program), bind it with `nmap = map_string;`,
and read `.output` to run it and capture everything it prints:

```ro
rolang::import::<nmap>
rolang::import::<quickprt>

stack->main() {
    map_string{"nmap", "-A", "192.168.1.0/24"};
    nmap = map_string;
    prt_("{}", nmap.output);
}
```

Any nmap flags work (`-sV` service detection, `-p 80,443`,
`--top-ports 100`, `-oN file`, `--script vuln`); arguments may be
computed strings, and there is no shell — `execvp` runs the
vector directly. The capture is cached, so reading `.output`
twice scans once. Needs the `nmap` binary on `PATH`; a missing
binary is `error[state]`. See [`examples/nmap.ro`](examples/nmap.ro)
and SPEC §10.32.

---

## Data file system — tables, charts, stats, models, dashboards (`rolang::import::<data_file_system>`)

One English import for the everyday Python data stack: load a
table, shape it, summarise it, chart it, fit a tiny model and
ship a dashboard — no library-per-job imports. See
[`examples/data_file_system.ro`](examples/data_file_system.ro)
and SPEC §10.34 for the full statement list.

```ro
rolang::import::<data_file_system>
rolang::import::<quickprt>

stack->main() {
    load csv "sales.csv" as sales;              // or: load table "data.json" as sales;
    prt_("{} rows x {} cols", sales.rows, sales.cols);
    show sales;                                  // first 10 rows, padded

    average of "revenue" in sales as avg;        // total/minimum/maximum/median also work
    keep rows of sales where revenue > 60 and region == "north" as big;
    summarize sales by "region" with total "revenue", average "units" as by_region;
    show by_region;

    make column "gross" in sales from revenue * 1.1;
    correlation between "units" and "revenue" in sales as r;

    fit line to sales with x "units" and y "revenue" as model;
    predict model with x 10 as yhat;

    bar chart sales by "region" and "revenue" to "by_region.svg";
    scatter chart sales by "units" and "revenue" to "scatter.html";   // .html = hover tooltips
    make dashboard from sales titled "Harbor Market" saved to "dash.html";
    save table by_region to "by_region.csv";     // .csv, .tsv or .json
  }
```

Things to know:

- Cells are text; a cell is *numeric* when it parses fully as a
  number. Statistics skip non-numeric cells (NumPy-style);
  `numbers of "<col>" in t` instead rejects them by name.
- In `where` / `from` expressions, column names are the
  variables (`revenue * 1.1`), and `and` / `or` / `not` work
  alongside `&&` / `||` / `!`. Columns named `and`, `or` or
  `not` are reserved inside data expressions.
- `load table "file"` sniffs the format by extension
  (`.csv`, `.tsv`, `.json`, `.jsonl`, text sniffing otherwise);
  CSV quoting (commas/newlines inside quotes) works. There is
  no `.xlsx` loader — convert spreadsheets to CSV first.
- Charts are self-contained files (720×460 SVG; `.html` adds
  hover tooltips) and dashboards are single HTML pages with
  KPI cards, the data table and auto-picked charts — nothing
  is fetched from a CDN, and interpreted/compiled output is
  byte-identical.
- Models are intentionally small: a least-squares line
  (`fit line … predict …`), a nearest-centroid classifier
  (`teach classifier … classify …`) and deterministic
  k-means (`clusters … into k`).

---

## Ninja crypt — encrypted traffic (`rolang::mod::<ninja_crypt>`)

`rolang::mod::<ninja_crypt>` (alias `ninja`) encrypts
everything your program sends — backend HTTP replies,
http/request client bodies, socket messages, and files it
writes through io/filesys — as ChaCha20-Poly1305 `NINJA1:`
frames. Turn it on in main, optionally off again:

```ro
rolang::mod::<ninja_crypt>
rolang::import::<quickprt>

stack->main() {
    go_ninja("correct horse battery staple");
    prt_("{}", ninja_encrypt("hello"));
    no_ninja();
    prt_("{}", ninja_on());
  }
```

- `go_ninja(passphrase)` derives the key with PBKDF2; without
  an argument it uses `$NINJA_CRYPT_KEY` (64 hex characters
  are the raw 32-byte key) or an ephemeral per-process key —
  peers cannot decrypt ephemeral traffic, so set the variable
  or pass a passphrase to talk to other programs.
- `ninja_encrypt(s)`, `ninja_decrypt(s)` and `ninja_on()` work
  in any function; while ninja is off they return their input
  unchanged.
- **Never-fail:** a frame that fails authentication (wrong
  key, tampered data, replayed counter) passes through
  unchanged with a one-line `ninja_crypt: warning:` on
  stderr. Nothing here terminates your program — check for
  the `NINJA1:` prefix if you need the guarantee.

See SPEC §10.36 for the full list of what is protected.

---

## Polyglot — call other languages, share data (`rolang::import::<polyglot>`)

Instead of only *executing* foreign code blocks, RoLang can *call
into* them. A snippet defines one function, `polyglot_fn`; RoLang
passes it a JSON string and gets a JSON string back as a
`Result[string,state]`. Capture snippets with `start_coding("text")`
so nothing runs until you call:

```ro
rolang::import::<polyglot>
rolang::mod::<code>
build-> adder() -> code {
    start_coding("text") {
        def polyglot_fn(args):
            return {"sum": args["a"] + args["b"]}
    }
    end_code();
  }
let r := polyglot_call("python", adder(), "{\"a\": 20, \"b\": 22}");
```

- **Cross-language calls:** `polyglot_call("python"|"node"|"golang"|
  "rust"|"c"|"c++", snippet, argsJson)` — Python/Node snippets take
  and return parsed JSON values; Go/Rust/C/C++ take and return raw
  JSON text with the signatures in SPEC §10.37. Any other script
  language uses the generic stdin/stdout JSON program protocol.
- **Shared data:** `shared_set(ns, key, json)`, `shared_get(ns, key)`,
  `shared_has`, `shared_delete` — one store file (see
  `$ROLANG_POLYGLOT_STORE`) that snippet code reads and writes too
  through generated helpers (`shared_set(...)` in Python/Node,
  `polySharedSet(...)` in Go, `poly_shared_set(...)` in Rust/C/C++).
  Python writes, Go reads, in the same run.
- **Unified errors:** every failure is `error[state]` with message
  `<lang>: <detail>` — a Python exception, a Go error, a Rust
  `Err`, a C++ throw all arrive in the same shape.
- **One debugger:** `set_polyglot_trace(true)` prints one
  `[polyglot] call <lang>: <args> -> ok` line per call to stderr.
- **One build system:** `polyglot_build(lang, snippet)` pre-compiles
  compiled-language snippets into the shared content-hash cache
  before the first call.
- **One project:** snippets are just `code`-returning functions
  sitting next to your RoLang code — see `examples/polyglot.ro`
  for the whole tour (Python, Go, Rust, C, C++, Node in one file).

See SPEC §10.37 for the per-language contracts and limits.

---

## 10a. Enums and `consultate::`

Enums (1.0) model a value that is one of several named variants,
optionally carrying payloads:

```ro
rolang::import::<quickprt>

enum Status { Operational, Warning, Offline }
enum Event { Hit(i64), Miss, Respawn(string) }

stack->main() {
    let st := Status::Warning;
    prt_("status={}", st);
    let ev := Event::Hit(42);
    consultate::(ev) {
        Event::Hit(n) => { prt_("hit for {}", n); }
        Event::Miss => { prt_("miss"); }
        Event::Respawn(at) => { prt_("respawn at {}", at); }
      }
    prt_("eq={}", Status::Warning == Status::Warning);
  }
```

```
status=Status::Warning
hit for 42
eq=true
```

- `consultate::(expr) { arms }` is RoLang's exhaustive dispatch
  (Rust's `match`, renamed): patterns are `Enum::Variant`, bare
  `Variant`, or `_`, with optional `(binding, …)` payload
  destructuring. Without `_`, **every variant must appear** —
  the checker rejects non-exhaustive consultates and names the
  missing variant.
- Enums compare structurally (`==`/`!=`) and print as
  `Enum::Variant` / `Enum::Variant(values…)`.

---

## 11. Modules and projects

Multi-file programs import other `.ro` files, relative to the importing
file (`.ro` is added when missing). Save these as two files side by side:

`main.ro`:

```ro
rolang::import::<quickprt>
rolang::import::<./lib>

stack->main() {
    prt_("greeting: {}", greeting("Ada"));
  }
```

`lib.ro`:

```ro
rolang::import::<quickprt>

pub let mut counter: i64 = 0;  // pub → visible to importers

build-> helper() { prt_("helper (private to lib.ro)"); }

pub build-> greeting(name: string) -> string {
    helper();  // fine: same file
    return "hello, " + name + "!";
  }
```

```sh
rolang run main.ro
```
```
helper (private to lib.ro)
greeting: hello, Ada!
```

- `pub build->`, `pub class`, `pub let` are visible across files;
  methods of a `pub` class are visible too (declaring `pub class`
  exposes its `build->class` methods). Everything else is private to its
  defining file — using it elsewhere is a compile error naming the fix.
- Files merge into **one flat namespace** (like C) and load once:
  diamond imports share the file. Cycles are rejected with the chain
  shown; missing files name the path looked for.
- Module top-level statements run before the entry file's, in import order.

Project workflow:

```sh
rolang new myapp                 # rolang.toml + src/main.ro + src/lib.ro
rolang run myapp/src/main.ro
rolang build myapp               # bundle → myapp/myapp.ro (one runnable file)
rolang compile myapp/src/main.ro -o myapp-bin   # native binary (§12)
```

`rolang.toml` is a minimal manifest (`name`, `version`, `entry`).
`rolang build` writes a `//!ro`-headed bundle that `rolang run` executes
without the module files.

---

## 12. Compiling to native binaries

```sh
rolang compile hello.ro -o hello
./hello
Hello, world!
```

`compile` runs the full pipeline (parse → merge → check), transpiles the
checked AST to C11, and links with `cc`. Compiled programs match the
interpreter exactly — same output, same `error[<kind>]` lines, same exit
codes (the test suite diffs them on every example).

```sh
rolang compile hello.ro --emit-c hello.c        # C source only
rolang compile hello.ro -o hello --keep-c hello.c --cc clang
```

Classes become structs, `build->class` methods free functions taking `self`,
arrays heap structs, `Result`s by-value structs, `defer` heap contexts
run at every exit path, and `?` a goto into cleanup. Objects and arrays
are reference counted in both engines (since 0.6), and compiled programs
carry the same 1000-deep recursion guard as the interpreter — infinite
recursion exits 1 with `call stack too deep` instead of crashing.
Modules and bundles compile like single files.

---

## 13. Checking and errors

Diagnostics carry **columns, source carets, and suggestions** (0.9):

```sh
$ rolang check bad.ro
bad.ro:7:41: error: class 'Point' has no method 'dist22' (methods: dist2)
        let p := Point(3, 4); prt_("d={}", p.dist22());
                                            ^
    = help: did you mean 'dist2'?
```

`rolang check bad.ro --json` prints one machine-readable object for
editors instead: `{"file":"bad.ro","line":6,"column":22,"code":1,
"message":"...","suggestion":"dist2"}` (and `{"file": "...", "ok": true}`
on success). Columns count codepoints, so carets align on lines with
multi-byte characters too.

`rolang check` statically verifies: import usage, undefined
names/functions/classes/fields/methods, argument counts and types,
mutability (variables *and* fields), `break`/`return` placement, loop
conditions, range bounds, literal `prt_` placeholder counts, constructor
arity/types, array homogeneity, index types, `Result`/`?` rules, io
signatures, and return coverage. The same checks run before `run`, so a
checked program cannot fail later for any of those reasons. Type errors
exit 4; other compile errors exit 1. Value-dependent failures (division
by a variable, non-literal formats) remain runtime backstops.

Two arithmetic rules worth knowing (0.8): division overflow **wraps**
instead of trapping — `INT64_MIN / -1 == INT64_MIN`, `% -1 == 0` — and
an empty array needs a declared element type (`let xs: [i64] = [];`;
bare `let xs := [];` is a compile error). The test suite also runs a
seeded parity fuzzer (`tests/fuzz_parity.py`) requiring interpreter,
`check`, and compiled output to agree on random programs.

## 14. Putting it together

[`examples/everything.ro`](examples/everything.ro) uses the whole language
in one program — run it both ways and compare:

```sh
rolang run examples/everything.ro
rolang compile examples/everything.ro -o everything && ./everything
```

For a larger practice project, see [`study/`](study/) (`rolang.toml` +
`main.ro` + `lib.ro` module): every feature in one program, runnable
interpreted, bundled (`rolang build study`), or compiled.

## 15. Debugging and editors

`rolang debug <file.ro>` runs the interpreter under the RoStudio
debugger protocol (§10.23 in [`SPEC.md`](SPEC.md)): breakpoints
(plain, conditional, temporary via `runTo`, and `log:` message
breakpoints that print without pausing), stepping, stack/variable
inspection, `eval`/`set` at a pause, and break-on-error — pause with
the stack when a runtime error is about to exit, inspect or fix a
value, then continue. The GUI front-end for it is
[RoStudio](https://github.com/Rolang-Programmimg/rostudio) (download
from its Releases page, or build with CMake against Qt 6); it also
drives `rolang run/check/fmt` for you, including feeding stdin to
programs that `readln`.

In Neovim, copy `editor/neovim/` into `~/.config/nvim/` (ftdetect,
syntax, ftplugin brace-matching, `:RoRun`/`:RoCheck`/`:RoCompile`/
`:RoFmt`/`:RoDebug` commands, and the native `lsp/rolang.lua` config
for `rolang lsp` diagnostics/hover/completion). For tree-sitter
highlighting, build the bundled grammar
(`editor/tree-sitter/`: `tree-sitter generate`, compile
`src/parser.c` to `rolang.so`) into `~/.local/share/nvim/site/parser/`
and `queries/highlights.scm` into `~/.config/nvim/queries/rolang/`.

Further reading: [`SPEC.md`](SPEC.md) (the formal rules),
[`examples/`](examples/) (one runnable tour per feature),
[`README.md`](README.md) (build, commands, roadmap).
