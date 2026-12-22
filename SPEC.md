# RoLang Language Specification

**Version 1.12.2** — this document is the definition of the language.
The syntax frozen here is the 1.0 series syntax: changing it requires
updating this file, the tests, and the examples together.

The 1.12.2 patch adds thirteen stdlib imports (§10.38) — `crypto`,
`encoding`, `random`, `path`, `os`, `env`, `csv`, `log`, `test`,
`bytes`, `url`, `process`, and `datetime` — taking the language to
forty-two imports, with identical semantics in the interpreter and
in compiled binaries. The 1.12.1 patch added a small-string
freelist allocator to compiled binaries (faster
regex/uuid/json/sprint-heavy programs; no syntax or semantics
change). The 1.12.0 line changes block closes from `}}` pairs to a single `}`
(like C, Rust and Go); pair-closed sources are still accepted.
The 1.11.0 line earlier added the `polyglot` import (§10.37) — cross-language
calls into code-mod snippets with JSON in/out, a shared data store
foreign code can read and write, unified `error[state]` reporting,
trace, and managed builds — taking the language to twenty-nine
imports. The 1.9.0 line earlier added the `request` import (§10.33)
and the `netty` import (§10.35). No existing syntax or semantics
changed.

The 1.3.1 bugfix release made no syntax or semantics changes:
lazy library initialization and string interning in generated
code are thread-safe (mutex-guarded), and compiled programs
flush `stdout` before running subprocesses, reading lines, or
emitting diagnostics, so combined output ordering matches the
interpreter exactly.

RoLang is a small, statically-checked, interpreted language mixing
C, Rust, and Go syntax. Its implementation (`src/rolang.c`, C11)
is a lexer → parser → static type checker → tree-walking interpreter.

---

## 1. Lexical structure

- Source files use the `.ro` extension (`.rolang` and `.rol` also work).
- Source encoding is UTF-8; a leading byte-order mark is skipped,
  and LF and CRLF line endings are both accepted.
- Comments: `//` line comments and `/* ... */` block comments.
- Identifiers: `[A-Za-z_][A-Za-z0-9_]*`.
- Keywords (reserved, cannot be identifiers):

  `let mut build stack class build->class pub enum interface consultate super
  return if else while for in break continue defer true false`

  (`fn` is **not** a keyword and using it as one is an error pointing
  at `build->` / `stack->`.)

- Literals:
  - integers: decimal or `0x` hex; `_` separators are ignored (`1_000_000`)
  - floats: `1.5`, `1e3`, `2.5e-2`
  - strings: `"..."` with C escapes (`\n \t \r \0 \\ \" \'`)
  - chars: `'a'`, `'\n'` (exactly one character)
  - booleans: `true`, `false`
- Operators: `+ - * / % == != < <= > >= && || ! = += -= *= /= %=
  ++ -- := -> :: .. ..= ? ( ) { } [ ] ; , : .`

## 2. Grammar (EBNF)

```ebnf
program      := { import | function | class_decl | build_class_block
                | ["pub"] statement }
import       := "rolang" "::" "import" "::<" import_name ">" [";"]
import_name  := "quickprt" | "errors" | "io" | "linux" | module_path
module_path  := "." "/" ident { "/" ident } [ "." "ro" ]   (* ./a/b, ../up *)
function     := ["pub"] "build->" name "(" params ")" ["->" type] block
              | "stack->main" "(" ")" ["->" type] block
params       := [ param { "," param } [","] ]
param        := ["mut"] name ":" type
class_decl   := ["pub"] "class" name "{" { field } "}"
field        := ["mut"] name ":" type ";"
build_class_block  := "build->class" name "{" { method } "}"
method       := "build->" name "(" method_params ")" ["->" type] block
method_params:= [ ["mut"] "self" [":" type] ] [ "," params ]
statement    := block
              | "let" ["mut"] name [":" type] ("=" | ":=") expr ";"
              | name ":=" expr ";"                       (* Go style *)
              | name assign_op expr ";"
              | target assign_op expr ";"                (* obj.field *)
              | name ("++" | "--") ";" | target ("++" | "--") ";"
              | "if" expr block ["else" (block | if_stmt)]
              | "while" expr block
              | "for" range_for | "for" each_for | "for" c_for | "for" expr block
              | "return" [expr] ";"
              | "break" ";" | "continue" ";"
              | "defer" call_expr ";"
              | expr ";"
              | ";"
range_for    := name "in" expr (".." | "..=") expr block
each_for     := name "in" expr block            (* array or string *)
c_for        := [simple_stmt ";"] [expr] ";" [simple_stmt] block
target       := expr "." name                            (* a field *)
block        := "{" { statement } "}"
expr         := or_expr
or_expr      := and_expr { "||" and_expr }
and_expr     := bitor_expr { "&&" bitor_expr }
bitor_expr   := bitxor_expr { "|" bitxor_expr }
bitxor_expr  := bitand_expr { "^" bitand_expr }
bitand_expr  := eq_expr { "&" eq_expr }
eq_expr      := cmp_expr { ("==" | "!=") cmp_expr }
cmp_expr     := shift_expr { ("<"|"<="|">"|">=") shift_expr }
shift_expr   := add_expr { ("<<"|">>") add_expr }
add_expr     := mul_expr { ("+"|"-") mul_expr }
mul_expr     := unary { ("*"|"/"|"%") unary }
unary        := ("-" | "!" | "~") unary | postfix
try_postfix  := postfix { "?" }            (* Result unwrapping, see §10.3 *)
postfix      := primary { "." name [ "(" args ")" ] | "[" expr "]" }
primary      := literal | name | name "(" args ")"
              | "[" [expr { "," expr } [","]] "]"       (* array literal *)
              | print_call | "(" expr ")"
print_call   := ("prt_" | "prt" | "eprt_" | "eprt") "(" args ")"
              | "eprt_" kind ["?"] "(" args ")"
args         := [ expr { "," expr } [","] ]
type         := scalar_type | class_name | "[" type "]"
              | "Result" "[" type "," ident "]"
              | "(" [type { "," type }] ")" "->" type        (* fn type *)
              | (class_name | enum_name) "<" type { "," type } ">"  (* generic *)
```

Amended by later sections (normative there): generic parameter lists
with optional bounds `build-> f<T: B>(...)`, `class Box<T> { ... }`,
`enum Option<T> { ... }`, `interface Getter<T> { ... }`, generic
methods `build-> m<T>(...)` (§6c); lambda literals
`|x: T| [-> R] { ... }` and generic lambdas
`|<T>|x: T| [-> R] { ... }`, postfix invoke
`expr(args)` on closure values, and `Enum<T>::Variant` construction
(§6b, §6c); `interface I { build-> m(...) -> T; ... }` and
`class B : A, I` lineage (§6a); `consultate::(expr) { Variant => {
... } _ => { ... } }` statements (§7a). `postfix` also includes
slices `x[a..b]` (§7) and the `?` Result postfix (§10.2).

Notes: braces are required for `if`/`while`/`for` bodies; conditions
need no parentheses. Semicolons terminate simple statements (C-style).
Every block closes with **one** closing brace (`}`), like C, Rust and
Go. Sources written in the pre-1.12 style (every block closed with a
pair, `}}`) are still accepted: the parser tries the current syntax
first and falls back to the legacy pair form per file. The formatter
always emits the single-brace form.
Precedence (low→high): `||`, `&&`, `|`, `^`, `&`, `== !=`,
`< <= > >=`, `<< >>`, `+ -`, `* / %`, unary, postfix `.`.
Compound assignment operators are `+= -= *= /= %= &= |= ^=` (there
are no `<<=`/`>>=` forms; write `x = x << n`).

## 3. Types and conversions

Canonical types (0.7): `i8 i16 i32 i64 u8 u16 u32 u64 f32 f64 bool
string char void`, and any declared class name. Aliases accepted and
normalized: `isize` → `i64`; `usize` → `u64`; `int` → `i64`;
`float` → `f64`; `str` → `string`; `unit` → `void`.

**Integer widths (0.7).** Each integer type has its width and
signedness. Converting a value to an integer type **wraps** modulo
2^width (signed types reinterpret the low bits as signed), so
`127i8 + 1 == -128` and `255u8 + 1 == 0`. Binary arithmetic promotes
both operands to the wider of the two types (unsigned wins ties at
equal width; `char` is 1 byte), computes, and wraps to the promoted
width. Literals are `i64`. `++`/`--` and compound assignment wrap to
the variable's type. `f32` values are rounded through single
precision on every store/computation; `f32 op f32` stays `f32`, any
`f64` operand promotes to `f64`. Decimal integer literals above
`i64::MAX` saturate to `i64::MAX` (use hex literals for full `u64`
range). Division/modulo by zero remains a fatal `error[divzero]`.
The one overflow case in division, `INT64_MIN / -1`, **wraps** to
`INT64_MIN` (and `INT64_MIN % -1 == 0`) instead of trapping; narrow
widths divide on the widened values and wrap the result, so
`-128i8 / -1` stored back to `i8` is `-128`. Float `%` follows C99
`fmod` (sign of the dividend). Negating `INT64_MIN` wraps to itself.
These rules are identical in the interpreter and compiled output.

Assignability (used for declarations, assignments, arguments, returns,
constructor/field values):

- identical types are assignable;
- array types `[A]` and `[B]` are assignable when `A` is assignable
  to `B` (elements are converted on assignment); the empty array
  literal has the special type `[unknown]`, assignable to any `[T]`
  in a typed context (declaration with a type, assignment, argument,
  return) — but a bare `let x := [];` with no declared type is a
  compile error, since the element type cannot be inferred (0.9);
- all numeric types (`i8`…`u64`, `f32`, `f64`, `char`) are mutually
  assignable with wrapping/truncating conversion as above;
- everything else is a compile-time `error[type]` (exit code 4).

`void` is the type of functions without `-> type`, of `prt_` calls,
and of a bare `return;` in such functions.

Operator typing mirrors the runtime: numeric arithmetic promotes as
described above, string `+` (concatenation) and
string comparisons, bool `==`/`!=` only, object `==`/`!=` by identity.
`&&`/`||` short-circuit. Truthiness: `false`, `0`, `0.0`, `""` are
falsy; every other scalar and every object is truthy; using a `void`
value as a condition is an error.

**Bitwise operators (1.3).** `&`, `|`, `^`, `<<`, `>>` and unary
`~` work on integer/`char` operands; a float operand is
`error[type]` (exit 4). `& | ^` promote both operands like
arithmetic and wrap to the promoted width. Shifts promote the
left operand (the result type), take the count modulo 64, and
shift logically for unsigned types, arithmetically for signed.
`&=`, `|=`, `^=` compound-assign like the other compound
operators. Identical in both engines.

**Math builtins (1.3).** No import needed (like `chr`/`ord`):
`sqrt(x)`, `floor(x)`, `ceil(x)` take one numeric argument and
return `f64`; `pow(x, y)` returns `f64`; `abs(x)` returns `f64`
for floats, `u64` for `u64`, else `i64` (`abs(INT64_MIN)` wraps
to `INT64_MIN`); `min(a, b)` / `max(a, b)` take two numeric
arguments and return the promoted common type (`f64` if either
is a float; NaN follows `fmin`/`fmax`). Wrong argument counts
are compile errors; non-numeric arguments are `error[type]`
(exit 4). Identical in both engines.

## 4. Variables, scope, and mutability

- `let x: T = e;` declares an **immutable** variable (Rust rule).
  `let mut x: T = e;` declares a mutable one. `x := e;` (Go style,
  also via `let x := e;`) infers the type and is mutable.
  Every variable must be initialized at declaration.
- Assigning to, `++`/`--` on, or compound-assigning an immutable
  variable is a compile error.
- Scope is lexical and block-based: each `{ }` block, each `for`
  statement, and each function call introduces a scope. Redeclaring
  (`let`) the same name in the same scope shadows the previous
  binding. Parameters are immutable unless declared `mut`.
  A range-for variable (`for i in 0..10`) is immutable.
- `const NAME: T = expr;` (optionally `pub const` at top level)
  declares an immutable constant, usable at top level and inside
  functions. It binds like an immutable `let` (assignment, `++`/`--`,
  and compound assignment are compile errors) and may be read
  anywhere a variable may.
- Top-level `let` statements declare **globals**, executed in source
  order before `stack->main` runs; functions may read and (if `mut`)
  assign them.
- A variable's type is its declared type, or the type of its
  initializer (*inferred variables keep that type*, with numeric
  conversion on assignment, e.g. an `f64` variable may be assigned
  an `i64`).

## 5. Functions and the entry point

- `build-> name(p: T, ...) -> R { ... }` defines a function.
  Without `-> R` the function returns `void`.
- `stack->main() { ... }` is the **only** entry point (`stack->` with
  any other name, and `build->main`, are errors). `main` takes no
  arguments. If it declares `-> i64`, its return value (mod 256)
  becomes the process exit code.
- A non-void function must return on every path: falling off the end
  without a `return` is a compile error. `return;` in a void
  function and `return expr;` in a void function are compile errors.
- Recursion works. Call depth is capped (1000) at runtime.
- Using an unknown function, or calling with the wrong number of
  arguments, is a compile error.

## 6. Classes and build->class

```ro
class Point { x: i64; y: i64; }            // fields (data)
build->class Point { build-> dist2(self) -> i64 {  // methods (behavior)
        return self.x * self.x + self.y * self.y;
      } }
```

- A `class` block declares fields only: `[mut] name: type;`.
  A `build->class` block adds methods to an **already declared** class
  (multiple `build->class` blocks for one class merge). Methods inside a
  `class` block, or fields inside a `build->class` block, are errors.
  Duplicate fields or methods are errors.
- Construction is positional, in field-declaration order
  (`Point(3, 4)`), or Rust-style associated (`Point.new(3, 4)`).
  Argument count/types are checked against the fields.
- `obj.field` reads a field; `obj.field = v;` / `+=` / `++` assign it
  **only if the field was declared `mut`**, or the assignment is
  inside a `mut self` method (`build-> m(mut self, ...)`), which may
  assign any field of its object. Reading/assigning an unknown field
  is a compile error.
- Methods receive the object as `self` (writable only via field
  assignment rules above); `self` may also be omitted from the
  parameter list (it is still available in the body). Calling an
  unknown method is a compile error listing the class's methods.
- Objects are **reference-like (v1 semantics)**: assigning an object
  variable aliases the same object; mutations are visible through all
  aliases; `==`/`!=` compare identity.
- A value of a class type must be an object of that class or a
  subclass of it (see §6a for inheritance and interfaces).

## 7. Arrays and strings

- **Arrays** are dynamic, length-unbounded `[T]` values (slices).
  `[1, 2, 3]` is an array literal; all elements must unify to one
  element type (numeric elements widen: `[1, 2.5]` is `[f64]` at
  check time, and a declared `[f64]` converts each element). A
  declared element type may be a scalar or a class (`[Point]`).
- Arrays are **reference-like**, like objects: assigning an array
  variable aliases the same array. `==`/`!=` compare identity.
- `xs[i]` indexes (the index must be `i64`/`char`); out-of-bounds
  indexing is a runtime `error[range]` (exit 5). Negative indices
  are errors, never wrap-around.
- `xs.len` and `xs.len()` give the length. `xs.push(v)` appends and
  `xs.pop()` removes/returns the last element (empty pop is
  `error[range]`). `xs.sort()` sorts in place ascending (numbers,
  bools `false < true`, strings bytewise; `f64` NaN sorts last),
  `xs.reverse()` reverses in place, and `xs.contains(v)` tests
  membership with `==` semantics — sort/reverse need a mutable
  root variable, and all three need a number/bool/string element
  type. Element assignment (`xs[i] = v;`, `+=`, `++`)
  and `push`/`pop` require the **root variable** of the access
  chain to be mutable (`let mut xs` or `xs := ...`); assigning to an
  element of an immutable array variable is a compile error.
- `for x in xs { ... }` iterates an array's elements (or a string's
  characters); the loop variable is immutable and typed as the
  element type.
- **Strings** are UTF-8 byte sequences (0.8) indexed by
  **codepoint**: `.len` / `.len()` count codepoints, `[index]`
  returns the `char` (codepoint) at that position (bounds are
  `error[range]`), `for ch in s` iterates codepoints, `+`
  concatenates bytes, comparisons are bytewise. Invalid UTF-8
  bytes decode as U+FFFD and advance one byte, so length/index/
  iteration are total. `prt_` precision (`{:.3}`) truncates by
  codepoint. Strings are immutable: assigning to `s[i]` is a
  compile error. Arrays and strings print with `prt_` as
  `[1, 2, 3]` / nested recursively; objects print as
  `Point{x: 3, y: 4}`. `char` values print as their UTF-8 encoding;
  out-of-range codepoints print as U+FFFD.
- **String methods & slicing (0.9, B11):**
  `s.trim()/trim_start()/trim_end()` (whitespace),
  `s.to_upper()/to_lower()` (ASCII case), `s.contains(sub)`,
  `s.starts_with(p)`, `s.ends_with(p)`, `s.replace(a, b)`,
  `s.split(sep: char) -> [string]`, `[string].join(sep)`,
  `chr(codepoint) -> string` (invalid → `error[range]`),
  `ord(char) -> i64`.
- **Byte methods** work on raw bytes instead of codepoints, so
  importing tools can scan a large text in place without copying
  per-field strings: `s.byte_len() -> i64` (byte length, unlike
  `len` which counts codepoints), `s.byte_at(i) -> i64` (the byte
  value 0–255 at byte index `i`), `s.find_byte(needle, from) -> i64`
  (byte index of the first match of the string `needle` at or after
  byte `from`, or -1), and `s.byte_slice(a, b) -> string` (the bytes
  `a..b` as a new string), and `s.repeat(n) -> string` (the
  string repeated `n` times; negative `n` is `error[range]`).
  Out-of-range indices/bounds are
  `error[range]: ...` (exit 5), identically in both engines. Slices `s[a..b]`, `s[a..]`, `s[..b]`, `s[..]`
  (and `..=` inclusive) work on strings (by codepoint) and arrays
  (by element, copied); bounds are checked (`error[range]`).

## 6a. Inheritance and interfaces (1.0, B8)

```ro
class Animal { name: string; mut legs: i64; }
build->class Animal { build-> describe(self) -> string { return self.name + " has legs"; } }

class Dog: Animal { good: bool; }  // subclass: inherits fields + methods
build->class Dog {
    build-> describe(self) -> string { return super.describe() + " (good dog)"; }
  }

interface Speaker { build-> speak(self) -> string; }
class Cat: Animal, Speaker { indoor: bool; }
build->class Cat { build-> speak(self) -> string { return "meow"; } }
```

- `class B : A` — B has A's fields first (constructor order), then
  its own. Method resolution is virtual: the most-derived
  definition wins, even through an `A`-typed variable.
  `super.m()` / `super.field` start lookup at the parent of the
  defining class (the class whose `build->class` block contains the code).
- `interface I { build-> m(self, ...) -> T; ... }` declares
  signatures only. `class C : A, I` (parent optional) must implement
  every interface method with a matching signature — checked
  statically. Interface-typed parameters dispatch virtually.
- Substitutability: a subclass value is assignable to ancestor
  class types and to any implemented interface type.
  `pub` methods in `build->class` blocks are visible to importers;
  otherwise methods follow their class's visibility.
- Cycles in the parent chain and unknown parents/interfaces are
  compile errors.

## 6b. Closures (1.0, B9)

```ro
let base := 10;
let add := |x: i64| -> i64 { return x + base; };  // capture-by-value
let fs: [(i64) -> i64] = [add, |x: i64| -> i64 { return x * 2; }];
build-> apply(f: (i64) -> i64, x: i64) -> i64 { return f(x); }
```

- Lambda literals `|name: T, ...| [-> R] { body }` (`||` for zero
  parameters, `| |` also accepted). The return type may be omitted
  for `void` bodies. A lambda may be called directly
  `(|x: i64| -> i64 { return x; })(5)`, stored in variables, fields,
  array elements, and enum payloads, passed as an argument, and
  returned. `fs[0](3)`, `obj.step(x)` (a closure-typed field), and
  `defer f(x)` all invoke closures.
- Function types are written `(T1, ...) -> R` and canonicalize to
  `fn(T1,...)->R`. Assignability between function types is exact
  signature equality; call arguments and returns convert to the
  declared types as usual.
- Captures are by value: at creation the closure snapshots the
  visible locals (innermost binding wins). Objects, arrays, enums,
  and closures are reference-like, so mutation through a captured
  object/array is visible; scalar and string captures do not observe
  later assignments to the outer variable. Inside functions,
  globals are read live (not captured); a lambda created at top
  level snapshots the globals bound so far.
- Mutable captures: if the body assigns to a captured variable that
  was declared `mut`, that capture becomes a per-closure cell,
  initialized from the variable's value at creation. Assignments
  persist across calls (counter closures work) but do not write
  back to the outer variable. Assigning to a capture of an
  immutable variable is a compile error.
- Recursive lambdas: `let f := |n: i64| -> i64 { ... f(n - 1) ... };`
  works when the lambda is the direct initializer of a `let` — the
  closure captures itself. Recursion also works through named
  functions: a plain function name used as a value lifts to a
  closure (`let f := fib;`), and named functions recurse normally.
- Lambda parameter types may be omitted (`|x| { ... }`) when an
  expected function type is available from a typed declaration,
  assignment, or return (`let f: (i64) -> i64 = |x| { ... };`);
  otherwise a type is required for every parameter.
- Closures support `==`/`!=` by identity, are truthy, and print as
  `<closure>`. Deferred closure calls capture the callee and
  arguments at the `defer` statement (the Go rule).

## 6c. Generics (1.0, B10)

```ro
build-> first<T>(xs: [T]) -> T { return xs[0]; }
class Box<T> { mut value: T; }
build->class Box { build-> get(self) -> T { return self.value; } }
enum Option<T> { Some(T), None }
```

- Generic functions (`build-> f<T, U>(...)`), generic methods
  (`build-> m<T>(...)`, called `obj.m<i64>(...)` or inferred),
  classes (`class Box<T> { ... }`, including `build->class` methods and
  generic superclasses `class Fancy<T> : Box<T>`), enums
  (`enum Option<T> { Some(T), None }`), and interfaces
  (`interface Getter<T> { ... }`, implemented as
  `class Box<T> : Getter<T>`; values typed `Getter<i64>` dispatch to
  the object's implementation) take type parameters (uppercase
  identifiers). Type arguments are written in type position:
  `Box<i64>`, `[Box<T>]`, `fn(T) -> T`, `Result[T, parse]`.
- Bounds: a parameter may carry `: Bound`, where Bound is a type
  (usually an interface application): `build-> f<T: Getter<i64>>(...)`,
  `class Hold<T: Getter<i64>> { ... }`, `enum Maybe<T: Getter<i64>>`,
  `interface Wrap<T: Getter<i64>>`, generic methods and lambdas
  likewise. Bounds are checked at each instantiation: the type
  argument must equal the bound or be a class subtype of it
  (subclass, or implementer of the bound interface). A later bound
  may mention earlier parameters.
- Instantiation is inferred from call, constructor (including
  `.new`), and enum-payload arguments, or given explicitly:
  `identity<i64>(7)`, `Box<string>("x")`, `first<i64>` as a lifted
  function value, `Option<i64>::Some(1)`. Expected types from
  declarations, assignments, and returns also complete inference
  (`let n: Option<string> = Option::None;`). Uninferred parameters
  and conflicting inferences are compile errors. A bare template
  name (`Box`) cannot be used as a value type.
- Semantics are monomorphizing: each distinct instantiation is
  checked and compiled separately, so operations inside a body are
  checked against the concrete types (`xs[0] + xs[1]` works for
  `[i64]` instantiations). Explicit type arguments must match the
  declared count. Generic values print with their instantiation
  (`Box<i64>{value: 42}`, `Option<i64>::Some(1)`).
- Generic lambdas (B10+): `|<T>|x: T| -> T { ... }` declares its own
  parameters (bounds allowed; the separator bar after `<...>` may be
  omitted, and `|<T>||` is the zero-parameter form). A lambda inside
  a generic function, method, or class may also use the enclosing
  parameters in its signature (`|x: T|`) and captures. Generic
  lambdas are monomorphized from an expected function type
  (`let f: (i64) -> i64 = |<T>|x: T| -> T { ... };`, assignment, or
  return), from a direct call (`(|<T>|x: T| -> T { ... })(42)`), or
  per call when stored untyped: `let f := |<T>|x: T| -> T { ... };`
  keeps the template and each call (`f(42)`, `f("hi")`,
  `f<i64>(7)`) instantiates a clone from the argument types (in
  compiled code via per-instantiation dispatchers). Passing or
  returning a stored generic closure where a concrete function
  type is expected converts it the same way. Capturing a generic
  closure inside another lambda, storing one in arrays/`Result`s,
  and generic-typed fields are compile errors.
- Generic entry point: `stack->main<T>(...)` is instantiated from
  the CLI: `rolang run|check|compile prog.ro --main-types i64`
  (comma-separated, top-level split; bounds are checked). Without
  `--main-types` it is a compile error naming the expected count.
  The REPL and LSP do not instantiate it.

## 7a. Enums and `consultate::` (1.0, B7)

```ro
enum Status { Operational, Warning, Offline }
enum Event { Hit(i64), Miss, Respawn(string) }

let st := Status::Warning;
consultate::(st) {
    Status::Operational => { prt_("ok"); }
    Status::Warning => { prt_("warn"); }
    Status::Offline => { prt_("down"); }
  }
consultate::(ev) {
    Event::Hit(n) => { prt_("hit {}", n); }  // payload bindings
    _ => { prt_("other"); }                  // wildcard
  }
```

- Variants are unit (`Warning`) or payload-carrying
  (`Hit(i64)`, multiple fields allowed). Construction is
  `Enum::Variant` / `Enum::Variant(args...)`, type-checked.
- `consultate::(expr) { arms }` dispatches on the variant; arm
  patterns are `Enum::Variant`, bare `Variant`, or `_`, with
  optional `(binding, ...)` payload destructuring (immutable
  bindings). Patterns execute first-match-wins.
- **Exhaustiveness is checked:** without a `_` arm, every variant
  must appear, else a compile error names the missing variant.
- Enums compare structurally with `==`/`!=` (same enum, variant,
  and payloads) and print as `Enum::Variant` / `Enum::Variant(v, …)`.
- `pub enum` and `pub` visibility follow §10.5 like classes.

## 8. Control flow

`if`/`else if`/`else`, `while`, and three `for` forms: Rust ranges
(`for i in 0..10`, `0..=10` inclusive; bounds are evaluated once and
must be integers), C/Go three-part (`for init; cond; post`), and
Go condition-only (`for cond { ... }`). `break`/`continue` are only
valid inside loops (compile error otherwise). `break`/`continue`
outside a loop, and `return` at top level, are compile errors.

- `match expr { pattern => { ... }` dispatches on the value of
  `expr` (evaluated once). A literal pattern (integer, float,
  string, char, bool) matches when it compares equal with `==`;
  a bare identifier pattern binds the whole value to that name
  (immutable) and always matches; `_` matches anything. Arms run
  first-match-wins; if no arm matches, `match` does nothing.
  Enum dispatch stays with `consultate::` (§7a).
- `go f(args);` is a fire-and-forget thread statement (Go style):
  it starts a new thread running the call and continues
  immediately, without a job handle. Results must be shared back
  through `shared` variables, locks, and events (§10.19).

## 9. defer

`defer call;` (Go semantics): the call's **arguments are evaluated
immediately**, the call itself runs when the enclosing function
returns, in last-in-first-out order. The deferred expression must be
a call (function, method, or printing builtin).

## 10. Imports: quickprt, errors, io, and modules

Three builtin imports exist — `quickprt`, `errors`, `io` — plus module
imports `rolang::import::<./path>` (§10.5). Imports appear at the top
level, each on its own line. Importing any other name is an error.
Any combination may be imported.

### 10.1 quickprt — printing

Requires `rolang::import::<quickprt>`:

- `prt_(fmt, args...)` — formatted print **with** newline (to stdout)
- `prt(fmt, args...)` — formatted print, no newline (stdout)
- `eprt_(fmt, args...)` / `eprt(fmt, args...)` — same, to stderr

Placeholders (Rust-style): `{}`, `{:.2}` (float precision / string
truncate / int min-digits), `{:x} {:X} {:b} {:o}`, `{:#x}` (0x/0b/0o
prefix), `{:05}`, `{:8}`, `{:8.2}`, and literal `{{` / `}}`.
Precision on radix formats is a minimum digit count (`{:.4x}` of
255 is `00ff`); unsigned values render their full unsigned magnitude
(`u64` max is `ffffffffffffffff` in hex). Width is a minimum field
width counted in bytes; zero-padding applies to numeric values
(after any sign/`0x` prefix). The format argument must be a string.
When the format is a string literal, placeholder count, spec syntax,
and spec/type applicability (radix needs an integer, `f`/`e`/`E`
needs a number) are checked **statically** with the same messages
the runtime produces; dynamic format strings are checked at
runtime, where both engines report `file:line: error: prt_: ...`
identically. `prt_`, `prt`, `eprt_`, `eprt` are reserved
names and cannot be used as variable/function/class names.

- `sprint(fmt, args...) -> string` formats exactly like `prt_`
  (same `{}` placeholders and specs) but returns the text instead
  of printing it. It requires the quickprt import.

### 10.2 errors — categorized error printing and Result

Requires `rolang::import::<errors>`. Pattern: `eprt_` + kind +
optional `?`:

- `eprt_<kind>(fmt, args...)` — **warning**: prints
  `error[<kind>]: ...` to stderr, execution continues.
- `eprt_<kind>?(fmt, args...)` — **fatal**: prints the same line,
  then exits immediately with the kind's exit code (pending `defer`s
  do not run).
- `eprt_?("...")` — fatal general error, kind `unknown`, exit 1.

| Kind | Exit | Meaning |
|------|------|---------|
| `unknown` | 1 | general / catch-all |
| `file` | 2 | missing/unreadable/unwritable file |
| `divzero` | 3 | division or modulo by zero |
| `type` | 4 | wrong type |
| `range` | 5 | value out of range |
| `parse` | 6 | text could not be parsed |
| `input` | 7 | input unavailable / EOF |
| `network` | 8 | connection failure |
| `permission` | 9 | operation not allowed |
| `state` | 10 | invalid state or order |
| `assert` | 11 | assertion failed |
| `math` | 12 | math domain error |
| `memory` | 13 | out of memory |
| `timeout` | 14 | operation took too long |

An unknown kind is a compile error listing all kinds. The runtime
itself uses two kinds: division by zero reports `error[divzero]`
(exit 3) and type mismatches detected at runtime report
`error[type]` (exit 4).

#### Result values and `?` propagation

`Result[T, K]` is a value type holding either a success payload of
type `T` or an error with kind `K` (one of the kinds above) and a
string message. It is built with `ok(v)` (type `Result[T, unknown]`)
and `err_<kind>("message")` (type `Result[unknown, <kind>]`, the
message must be a string), and inspected through the fields
`r.ok` (bool), `r.kind` (string; `""` when ok), `r.message`
(string; `""` when ok), `r.value` (the payload; accessing it on an
error is a fatal `error[<kind>]`), and the method `r.unwrap()`
(same as `.value`). Results print as their payload when ok, or as
`error[<kind>]: message` when err. `Result[A,P]` is assignable to
`Result[B,Q]` when `A` is assignable to `B` and the kinds match or
either is `unknown`. Results are value-copied (deep-copied payload)
on assignment. Using `ok`/`err_<kind>` requires the `errors` import.

The postfix `?` operator unwraps a `Result`: `expr?` yields the
payload if ok; if err, it **returns that error from the enclosing
function** (running its defers first). `?` is only legal inside a
function whose declared return type is a `Result` whose error kind
matches the propagated kind (or is `unknown`), and only on a
`Result`-typed expression — both are compile errors otherwise.
If `stack->main` returns `-> Result[T, K]` and the result is an
error, the driver prints `error[<kind>]: message` to stderr and
exits with the kind's code; `Result[i64, K]` ok values exit with
the payload (mod 256), like a plain `i64` return.

### 10.3 io — input, files, and parsing

Requires `rolang::import::<io>`:

- `readln() -> string` — reads one line from stdin (without the
  newline); returns `""` at EOF.
- `read_file(path) -> Result[string, file]` — reads a whole file;
  on failure, `err` with kind `file` and message
  `could not read file '<path>'`.
- `write_file(path, content) -> Result[void, file]` — writes
  (creating/truncating) a file; failure → kind `file`,
  `could not write file '<path>'`.
- `file_exists(path) -> bool`.
- `parse_i64(s) -> Result[i64, parse]` / `parse_f64(s) ->
  Result[f64, parse]` — strict whole-string parses; failure →
  kind `parse`, message `could not parse '<s>' as i64|f64`.

All path/content arguments must be strings. Wrong argument counts
or types are compile errors.

### 10.4 linux — executing commands and code files

Requires `rolang::import::<linux>`:

```ro
rolang::import::<linux>
ex_cmd = ["ls", "-l"];                   // run a command (argv array)
let rc := ex_cmd(["false"]);             // -> i64 exit code (1)
ex_lang({./scripts/hello.py});           // run a code file (by extension)
ex_lang = [{./main.go}];                // array form
ex_lang ={./run.sh};                     // bare-brace form
ex_cmd_&_lang = ["ls", "{./hello.py}"];  // command(s), then file(s), in order
```

- `run "<program>";` is the one-line statement form: it runs the
  program like a one-string `ex_cmd` (element 0 is the program —
  no shell splitting) and discards the exit code.
- `ex_cmd` takes an argv array (or varargs strings, or one string):
  element 0 is the program, the rest its arguments, executed via
  `fork`/`execvp` with inherited stdin/stdout/stderr. Returns the
  exit code (`128+signal` if killed, `127` if the program cannot be
  executed, with `ex_cmd: cannot execute '<prog>': <strerror>` on
  stderr).
- `ex_lang` takes a file path (braced `{./path}` in statement forms,
  or a quoted string) or an array of them, and runs each file with
  the interpreter for its extension, sequentially: `.py` →
  `python3` (falling back to `python`), `.go` → `go run`, `.js`/`.mjs`
  → `node`, `.sh`/`.bash` → `bash`, `.rb` → `ruby`, `.pl` → `perl`,
  `.php` → `php`, `.lua` → `lua`, `.java` → `java` (single-file
  source mode), and `.c`/`.cpp`/`.cc`/`.cxx`/`.rs` are compiled
  (`cc -O2` / `c++ -O2` / `rustc -O`) to a temp binary in `$TMPDIR`,
  run, and removed. An unknown extension is an error
  (`ex_lang: cannot determine interpreter for '<path>'`, exit 1).
- `ex_cmd_&_lang` takes an array mixing both: consecutive unbraced
  strings form one command (program + arguments); braced elements
  (`{./path}` or the string `"{./path}"`) are code files run with
  `ex_lang` semantics. Units run **in order**, one after another.
  All three forms return an `i64`: the first nonzero exit code
  encountered, else the last unit's code (0 if there are none).
- Paths are relative to the process's working directory. The braced
  `{path}` spelling is only parsed in these statement forms; quoted
  strings work everywhere the forms accept strings.

### 10.5 Modules (`rolang::import::<./path>`)

`rolang::import::<./path>` imports another `.ro` file as a module,
resolved relative to the importing file (`.ro` is appended when the
path has no extension; `../` and subdirectories are allowed).
Modules merge into one program with **one flat namespace** (like C):
all top-level functions, classes, methods, and globals are collected.

- **Visibility (`pub`):** without `pub`, an item is private to its defining file — other files referencing it is a compile error. `pub build->`, `pub class`, and `pub let` (also `pub` on a top-level statement is only valid before `let`) make it visible to importers. Within its own file anything is usable. Fields/methods follow their class's visibility.
- **Loading:** depth-first, in source order; each file loads once (diamond imports share it). Circular imports are an error with the chain shown. A missing module file is an error naming the path. Module top-level statements run before the entry file's, in import order.
- **Builtins:** the `quickprt`/`errors`/`io`/`linux` flags of every loaded file merge — a module's imports enable its tools (and the merged program's, because there is one namespace).
- **Projects:** `rolang new <name>` scaffolds `rolang.toml`
  (`name`, `version`, `entry`) with `src/main.ro`, an example
  module `src/lib.ro`, a project `README.md`, and a `.gitignore`.
  `run`/`check`/`compile` accept a project directory (or no file
  argument for `run`/`check` inside a project dir) and resolve its
  `entry`. `rolang build [target] [-o out.ro | --stdout]` (default
  `.`) reads `entry` from `rolang.toml` (or takes a `.ro` file
  directly) and writes one self-contained bundle — the entry and
  module sources concatenated under a `//!ro` header line — that
  `rolang run` executes without the module files. Bundles are
  verified (merged,
  then type-checked) before being written.

### 10.6 CLI — building command-line tools

Requires `rolang::import::<CLI>` (also accepted spelled `cli`).
A `cli` statement declares an app with subcommands, in English-like
syntax mixed with ordinary statements:

```ro
cli "deploy" about "ship things" {
    command "push" about "push to prod" {
        flag "force" about "skip checks"
        option "env" about "target env" default "staging"
        argument "target" about "what to push"
        if force {
            prt_("push {} to {}", target, env);
          }
      }
  }
```

- `flag "name"` is a boolean (`--name`, default false);
  `option "name"` is a `--name value` / `--name=value` string
  (default `""`, or its `default "..."`); `argument "name"` is a
  required positional string (a `default` makes it optional).
  `about "..."` clauses feed the generated help text. Parameters
  are in scope as immutable variables (`bool` for flags, `string`
  otherwise) throughout the command body.
- Dispatch is on the program's first real argument
  (`rolang run prog.ro push app --env prod`): no argument or
  `-h`/`--help` prints app usage to stdout and exits 0;
  `<cmd> --help` prints command usage and exits 0. Unknown
  commands/options, missing values, missing or extra arguments
  print a short error plus the relevant usage to stderr and exit 2.
  Usage text is identical in the interpreter and compiled binaries.
- Program arguments come from the process argv in both engines
  (the compiled binary's `main(argc, argv)`).

### 10.7 GUI — building windows

Requires `rolang::import::<GUI>` (also accepted spelled `gui`).
A `window` statement opens a window, runs its event loop until the
window is closed, and then execution continues after the statement:

```ro
window "Counter" about "a tiny greeter" {
    label "Who are you?" as greeting
    entry "Name" as name
    checkbox "Subscribe" as subscribed
    button "Greet" {
        greeting = "Hello, " + name + "!";
      }
    button "Quit" {
        close;
      }
  }
```

Widgets (top to bottom, in declaration order):

- `label "text" as name` — static text; with `as name` the text is a
  mutable `string` variable (assigning it redraws the label).
- `entry "Prompt" as name` — a one-line text field bound to the
  mutable `string` variable `name` (click to focus, type to edit,
  Backspace erases; optional `default "..."` initial text).
- `checkbox "Caption" as name` — a toggle bound to the mutable
  `bool` variable `name` (optional trailing `checked` starts ticked).
- `button "Caption" { ... }` — clicking runs the body with all
  widget variables (and enclosing locals) in scope. `close;` (also
  `close window;`) inside a button closes the window; `return` is
  not allowed inside a button (the checker rejects it).
  Closing the window via the window manager ends the loop too.

Rendering is a small X11 backend loaded at runtime (`dlopen` of
libX11, so non-GUI programs gain no dependency); both engines draw
the same layout. If `ROLANG_GUI_HEADLESS` is set to a non-empty
value, no window opens: the statement instead prints a transcript
(`window: <title>`, then one `label/button/entry/checkbox` line per
widget) and returns immediately — identical in the interpreter and
in compiled binaries, and handy in CI. With no display available
(and no headless override) both engines print
`error[state]: cannot open display (set ROLANG_GUI_HEADLESS=1 to run without a window)`
to stderr and exit 10.

### 10.8 Sockets — clients and servers

Requires `rolang::import::<socket>` (also `Socket`/`SOCKET`).
`set_client("host:port") { ... }` and
`set_server("host:port") { ... }` open a TCP socket (append `udp`
after the address — `set_server("127.0.0.1:9000") udp { ... }` —
for datagrams). A server binds and listens on entry
(`SO_REUSEADDR`); a client connects when its body says so.
Inside the block, English-like statements drive the connection:

```ro
set_client("127.0.0.1:9000") {
    connect;
    send "hello";
    receive as reply;
    close;
  }
set_server("127.0.0.1:9000") {
    accept;
    receive as msg;
    send "pong";
    close;
  }
```

- The address may be any `string` expression, evaluated on block
  entry (`set_client("127.0.0.1:" + port_text)`), not just a literal.
- `connect;` (clients) connects; `accept;` (servers) blocks until
  a client connects. Using either in the wrong block is a checker
  error.
- `send <expr>;` sends a string, looping until it is all sent
  (`send` on a connected UDP socket goes to the peer; a UDP server
  replies to whoever spoke last).
- `receive as <name>;` declares/updates a mutable `string`
  variable `name` with one received chunk (up to 4096 bytes; text
  is NUL-terminated, a closed peer reads as `""`).
- UDP needs no handshake: a UDP client sends to the block address
  and receives replies without `connect;`, and a UDP server may
  `receive` before `accept;` (its `send` then goes to the most
  recent sender). On TCP, `send`/`receive` before
  `connect;`/`accept;` is `error[state]`, exit 10.
- `timeout <seconds>;` sets send/receive timeouts; a timed-out
  receive is `error[timeout]` (exit 14).
- `probe as <name>;` (TCP clients) declares a mutable `bool`
  that is `true` when the peer accepts a connection within the
  socket timeout (default 1s; set with `timeout <seconds>;`) and
  `false` when it refuses or times out — it never errors, which
  makes port scanning possible; on success the client stays
  connected. Servers reject `probe` at check time.
- `ask <expr> as <name>;` sends a string and receives the reply
  into `name` in one statement (`send` + `receive`).
- `close;` closes the socket and leaves the block.
- Outside any socket block, `probe "<host:port>" as <name>;`
  declares a mutable `bool` with the same non-fatal connect test
  (1s timeout), and `scan "<host>" <first>..<last> as <name>;`
  declares a mutable `[i64]` of the open ports in the range
  (`..=` includes the last port; 200 ms per port).
- `hostname()` (no arguments) returns this machine's name as a
  `string`.
- Failures (`error[network]`, exit 8; `error[state]`, exit 10 for
  using an unconnected socket) print identical messages in the
  interpreter and in compiled binaries.
- `return` is not allowed inside a socket block (checker error;
  use `close;`).

### 10.9 ESP32 mod — programming an ESP32 in English

Requires `rolang::mod::<esp32>` (the `import::<esp32>` spelling is
also accepted). An `esp32 { ... }` block drives the chip with
English-like statements; widget-style read statements declare their
result variable in scope. On the host both engines run the block
against an identical simulated device model (pin/sensor/bus state
in memory; `wait` really sleeps) — the same source shape as a
firmware sketch, with deterministic output in tests.

```ro
esp32 {
    pin 2 as output;
    led on pin 2;
    wait 1 seconds;
    led off pin 2;
    set analog pin 34 to 2048;
    read analog pin 34 as raw;
  }
```

Device operations (inside `esp32 { ... }` only):

- GPIO: `pin N as output;` / `as input;` / `as input pullup;`
  `led on|off pin N;` `set pin N high|low;`
  `read pin N as name;` (bool). Pins are 0–39
  (`error[range]`, exit 5, outside).
- PWM: `pwm pin N duty V;` (V 0–255).
- Analog in: `set analog pin N to V;` (the simulated signal,
  0–4095) and `read analog pin N as name;` (i64 counts).
- DAC: `set dac pin N to V;` (0–255).
- Touch: `touch pin N;` / `release touch pin N;`
  `read touch pin N as name;` (bool).
- Internal sensors: `read temperature as name;` (f64 °C, default
  25.0) / `set temperature to V;` `read hall sensor as name;`
  (i64) / `set hall sensor to V;`.
- Serial: `serial begin 115200;` `serial print "text";`
  `serial read as name;` (one line from stdin, `""` at EOF).
- I2C: `i2c begin;` `i2c send to <addr> "data";`
  `i2c receive from <addr> as name;` and `simulate i2c <addr> with
  "data";` to model a device's reply (unknown addresses read `""`).
- SPI: `spi begin;` `spi send "data";` `spi receive as name;`
  (loopback: returns the last sent string).
- WiFi: `wifi connect "SSID" "password";`
  `wifi start hotspot "SSID" "password";` `wifi disconnect;`
  `wifi status as name;` (`"connected"`/`"hotspot"`/`"offline"`).
- Bluetooth: `bluetooth advertise "Name";`
  `bluetooth name as name;`.
- Timing/control: `wait N seconds|milliseconds;` (alias `sleep`),
  `every N seconds|milliseconds M times { ... }` (waits between
  runs), `deep sleep;` (ends the block), `restart;` (re-runs the
  block with fresh device state), `watchdog on|off;`.
  `return` is not allowed inside the block (checker error).

### 10.10 Arduino mod

Requires `rolang::mod::<arduino>`. Same device operations as the
ESP32 mod (§10.9), in the classic sketch shape — optional `setup
{ ... }` (runs once) and `loop { ... }` (repeats) sections inside
the `arduino { ... }` block; variables declared in `setup` stay
visible in `loop`. Differences from ESP32: pins are 0–19
(`error[range]` outside); analog pins may be written `A0`–`A5`
(= pins 14–19) with or without the word `pin` (`read analog A0 as
raw;`); `serial print` also accepts numbers/bools/chars; there are
no built-in touch pins, hall sensor, WiFi or Bluetooth, and no
camera (the checker rejects those operations with a pointer to
the right mod).

### 10.11 Raspberry Pi mod

Requires `rolang::mod::<raspberrypi>`. Same device operations,
with Pi differences: pins are BCM GPIO numbers 0–27
(`error[range]` outside); there are no analog or DAC pins (the
checker rejects `read analog`/`set analog`/`set dac` — use
`read pin` or `pwm pin`); the internal temperature sensor reads
the CPU temperature (default 45.0); `camera capture "file";` /
`camera last as name;` remember the last captured filename; and
`display text <expr>;` writes a line to the display. WiFi and
Bluetooth operations work as on ESP32.

Mods are intentionally few: seven exist — `esp32`, `arduino`,
`raspberrypi`, `code`, `flipper`, `colorgirl`, `web_dev` — and more
can be added later the same way. An unknown mod name is a checker
error listing all seven.

### 10.12 Filesys — files and folders in English

Requires `rolang::import::<filesys>`. Bare statements (like the
`linux` import's `ex_cmd`) manage files through a *current file*
session:

```ro
create_file("notes.txt");          // create/truncate, becomes current
write_file("hello");
write_file_newline(" world");      // appends text + newline
close_file;
read_text("notes.txt") as content; // string variable with the file
```

- `create_file("path");` creates/truncates and opens for writing;
  `open_file("path");` opens for appending (creating if needed).
  Opening a new file closes the previous current one.
- `write_file("text");` appends without a newline;
  `write_file_newline("text");` appends text plus a newline.
  Writing with nothing open is `error[state]` (exit 10).
  `close_file;` closes the current file (idempotent).
- Reading/querying (each declares its variable with `as`):
  `read_text("path") as name;` (string, whole file),
  `list_files("dir") as name;` (`[string]`, sorted entry names),
  `file_exists("path") as name;` (bool), `file_size("path") as
  name;` (i64 bytes), `current_folder as name;` (string cwd).
- Moving things: `copy_file("src", "dst");`
  `move_file("src", "dst");` (alias `rename_file`),
  `delete_file("path");`, `make_folder("path");` (parents too),
  `remove_folder("path");` (empty folders), `change_folder("path");`.
- Failures are `error[file]` (exit 2) with identical messages in
  both engines: `could not create/open/read/list/delete file …`,
  `could not copy/move file "…" to "…": …`, `could not create/
  remove folder …`, `could not change folder to …`,
  `could not get size of file …`, each followed by the OS error.

Note the disambiguation with the `io` import: its
`write_file(path, content)` builtin takes two arguments and returns
a `Result`; the filesys `write_file("text")` takes one and is a
statement. Both can be imported together.

### 10.13 AI — local models in English

Requires `rolang::import::<ai>`. Bare statements talk to a local
AI server (Ollama-compatible HTTP API, default
`http://127.0.0.1:11434`, model `llama3.2`):

```ro
model "llama3.2" at "http://127.0.0.1:11434";   // both optional
set system "You are concise.";
ask "Say hello in one word" as reply;
stream "Tell a story" as tale;      // prints as it generates
embed "some text" as vec;           // [f64] embedding
similarity between vec1 and vec2 as score;
forget;                             // clear the conversation
status as s;                        // "online"/"offline"/"simulated"
embed model "nomic-embed-text";     // separate embedding model
```

- `ask <expr> as <name>;` sends the conversation (system prompt
  plus history plus this prompt) and declares `name` as the reply;
  the exchange is remembered for the next `ask` (multi-turn).
  `stream` does the same but prints each generated fragment as it
  arrives. `forget;` clears the history (not the system prompt).
- `embed <expr> as <name>;` declares a `[f64]` embedding vector;
  `similarity between a and b as s;` declares the cosine
  similarity `s` (f64). Comparing different sizes is
  `error[state]` (exit 10).
- Generation speed is the server's (your model, your hardware);
  RoLang's overhead is one localhost HTTP request per call and,
  for `stream`, first-token latency with no buffering delay. No
  Python, no SDK installation — the interpreter and compiled
  binaries speak the HTTP API directly.
- Set `ROLANG_AI_SIM` (non-empty) to run against the built-in
  simulated model instead: replies are a deterministic function
  of the prompt (`simulated answer to: <prompt>`), embeddings are
  8-dimensional hashed vectors, and `status` reads
  `"simulated"`. Identical in both engines; this is how the test
  suite exercises the import with no server running.
- Unreachable server: `error[network]` (exit 8) `could not reach
  the AI server at <url>: …`; non-200 replies and unreadable
  bodies are the same kind with `AI server returned HTTP <code>` /
  `AI server gave an unreadable reply`. Only `http://` URLs are
  supported. Composes with the other imports: `ask` inside a
  `cli` command body builds an AI CLI; inside a GUI button it
  builds an AI window (see `examples/ai_cli.ro`, `ai_gui.ro`).

### 10.15 Systemproc — os/sys/platform in English

Requires `rolang::import::<systemproc>`. Bare statements cover
Python's `os`, `sys` and `platform` modules:

- Process: `exit with <code>;` / `exit;` (terminates with the
  code), `sleep <n> seconds|milliseconds;`,
  `run command "<shell string>" as code;` (i64 decoded exit code;
  signals report 128+n).
- Arguments: `arguments as args;` (`[string]` of program
  arguments, excluding the program itself),
  `argument count as n;` (i64).
- Platform (all declare string vars): `platform as s;`
  (`sys.platform()`, e.g. `"linux"`), `system name as s;`
  (`platform.system()`, e.g. `"Linux"`), `machine as s;`
  (`platform.machine()`), `node name as s;` (`platform.node()`),
  `kernel release as s;` / `kernel version as s;`
  (`platform.release()`/`version()`), `rolang version as s;`,
  `program path as s;` (`sys.executable` analogue).
- Machine/org: `processor count as n;` (`os.cpu_count()`),
  `process id as pid;` / `parent process id as ppid;` (i64),
  `home folder as h;`, `working folder as here;` (getcwd),
  `change folder to "dir";` (chdir; `error[file]` on failure).
- Environment: `environment "NAME" as val;` (`os.environ.get`,
  `""` if unset), `set environment "NAME" to "value";`.
- Paths/files: `is file "path" as ok;` / `is folder "path" as ok;`
  (bools), `file modified "path" as t;` (i64 epoch seconds;
  missing file is `error[file]` exit 2), `join path "a" "b" as p;`
  (`os.path.join`: an absolute second part wins),
  `folder of "path" as d;` (`dirname`, `"."` when none),
  `file name of "path" as n;` (`basename`),
  `absolute path "path" as p;` (joined onto the cwd if relative),
  `walk folder "dir" as names;` (`[string]` of every file path
  under dir, sorted depth-first).

### 10.16 Code mod — foreign languages inside a function

Requires `rolang::mod::<code>`. `start_coding("python") { ... }`
captures the block verbatim (brace/string/comment-aware, dedented
to the common indent), runs it with that language's real
toolchain, inheriting stdout/stderr, and remembers the source as
the current `code` value. `end_code();` then returns that `code`
value from the enclosing function when its return type is `code`
(otherwise it is a no-op marker).

**Any language name is accepted.** Known spellings have aliases
(`python`/`py`/`python3`, `c++`/`cpp`, `c#`/`cs`/`csharp`,
`golang`/`go`, `rust`/`rs`, `html`/`htm`, `javascript`/`js`,
`ruby`/`rb`, `typescript`/`ts`, `bash`/`sh`/`shell`, `guile`/
`scheme`, ...). Languages with a built-in runner are `python`, `c`,
`c++`, `c#`, `golang`, `rust`, `ruby`, `perl`, `php`, `lua`, `node`,
`typescript`, `bash`, `awk`, `guile`, `r`, `elixir`, `julia`,
`dart`, `swift`, `haskell`, `nim`, `zig`, `crystal`, `tcl`,
`racket`, `ocaml`, `scala`, `groovy`, `clojure`, `kotlin` and
`java`. A name that is not in that table is run as
`<name> <file>.<name>` when an executable of that name is on PATH;
data and markup languages (`html`, `css`, `javascript`, `json`,
`xml`, `yaml`, `toml`, `markdown`, `sql`, ...) are **capture-only**,
and so is any language with no runner: the block is remembered as
the current `code` value and nothing executes. The web triple
(`html`/`css`/`javascript`) is what the web_dev mod (§10.32) binds
into a page; their capture is web-aware: in HTML/CSS a `#` (selector
or hex color) and `//` (URLs) are plain text, HTML `<!-- ... -->`
comments and JavaScript backtick template literals and regex
literals carry their braces as text. `code` is a string-backed type:
it assigns to/from `string`, supports `.len`/indexing/printing like
a string, and a function may declare `-> code`.

```ro
build-> code_editor() -> code {
    start_coding("python") {
        x = 41
        print("hello from python", x + 1)
    }
    end_code();
  }
let src: code = code_editor();   // runs the Python, returns its source
```

Execution model (identical in the interpreter and compiled
binaries): compiled languages (c, c++, rust, golang, c#) are built
once per unique source and cached by content hash under
`$XDG_CACHE_HOME/rolang_code_cache` (default
`~/.cache/rolang_code_cache`, mode 0700), so repeat runs skip
recompiling (shared between the interpreter and native binaries)
and exec the cached binary directly, with no shell layer; the
captured source is written to a private `mkdtemp` directory (0700)
and built with fork/exec
— `python3`, `cc`, `c++`, `rustc`, `go build`, or `dotnet build`
on a generated project (script languages run their interpreter on
the file). Compile failures are `error[state]`
`could not compile <lang> code`; a nonzero foreign exit is
`error[state]` `<lang> code exited with <n>` (both exit 10).
The foreign block's own braces are balanced as written; the
closing brace of `start_coding { }` is a single `}` (as
elsewhere in the language now), and Python indentation is
recovered by dedent.

### 10.17 Hashit — hashlib in English

Requires `rolang::import::<hashit>`. Backed by OpenSSL EVP
(loaded at runtime), so digests match Python's `hashlib`
exactly. Algorithms: `md5`, `sha1`, `sha224`, `sha256`,
`sha384`, `sha512`, `sha3-224`, `sha3-256`, `sha3-384`,
`sha3-512`, `blake2b`, `blake2s`, `shake128`, `shake256`
(shake digests are 32 bytes). Unknown names are
`error[state]` (exit 10) listing them.

```ro
hash "sha256" of "hello" as h;          // one-shot hex string
hash "sha256" of file "data.bin" as fh; // stream a file
start hash "sha256" as acc;             // incremental hasher var
add to acc "hel";
add to acc "lo";
hex of acc as acchex;                   // finish -> hex string
digest of acc as bytes;                 // [i64] raw bytes
copy hash acc as acc2;                  // independent copy
derive key from "password" with salt "salt" for 100000 rounds as k;
derive scrypt key from "password" with salt "salt" as sk;
```

- Hasher variables have type `hasher` (declared by
  `start hash … as h;` / `copy hash … as h;`); `add to`,
  `hex of` and `digest of` check it statically. Computing
  `hex`/`digest` finishes the hasher — a later `add to` is
  `error[state]` (`hash is already finished (start a new hash
  to add more)`), in both engines. Printing a hasher with
  `prt_` shows `<hash <algo>>`.
- `derive key …` is PBKDF2-HMAC-SHA256 (32-byte key, hex);
  `derive scrypt key …` is scrypt (N=16384, r=8, p=1, 32-byte
  key, hex). Non-positive rounds are `error[state]`.

### 10.18 JSON — Python's `json` in English

Requires `rolang::import::<json>`. Values are `json` trees
(null/bool/int/float/string/array/object, mirroring Python's
`json` values), built by parsing, by literals, or by converting
RoLang values:

```ro
from json "{\"name\": \"Ada\", \"age\": 36}" as data;  // parse text
let lit = json {"name": "Bo", "age": 7, "ok": true};  // literal
let arr = json [1, 2.5, "three", true];              // mixed array
to json arr as text;                                 // compact text
to pretty json data as pretty;                       // 2-space indent
read json file "data.json" as loaded;                // parse a file
write json file "data.json" with data;               // write compact
```

- Reading fields: `data.name`, `data["name"]` (objects) and
  `data[0]` (arrays) return `json` subtrees; `.len` (and
  `.len()`) is the count for arrays/objects and the character
  count for strings. Extract typed values by assigning to a
  typed variable — conversion is dynamic:
  `let age: i64 = data.age;`, `let name: string = data.name;`,
  `let active: bool = data.active;`. A json string used as
  `string` is its text; any other kind becomes its compact JSON
  text. Wrong-kind extractions are `error[type]` (exit 4);
  missing keys are `error[range]` (exit 5); malformed JSON is
  `error[parse]` (exit 6) with the byte position; unreadable
  files are `error[file]` (exit 2).
- Operators: a json operand next to a scalar converts to that
  scalar's type (`data.age + 1`, `data.name == "Ada"`); two json
  values compare structurally (`==`, `!=`, `<`, ...). Printing
  a json value shows its compact JSON (a json string prints
  bare). `to json` accepts numbers, text, bools, chars and
  arrays thereof; json literals hold the same. Numbers round
  trip: integral floats serialize with `.0`. Duplicate object
  keys keep the last value (Python behavior).

### 10.19 Concurrency — threading, multiprocessing and asyncio, one import

Requires `rolang::import::<thread/multiproc/asyncio>` (all three
Python libraries in a single import). Work is described as
**jobs**: named functions started in the background, waited on,
and read results from. Threads and async tasks run on real
threads; processes run in forked child processes and return
their result over a pipe (number/text/bool/char/json results).

```ro
start thread square(7) as t1;        // background thread
spawn square(7) as t0;                // shorthand for start thread
start process square(9) as p1;       // child process
start task square(11) as a1;         // async task
result of t1 as a;                   // wait + collect
wait for p1 as b;                    // wait + collect
await a1 as c;                       // await a task
gather jobs t1, p1, a1 as all;       // asyncio.gather
run square in parallel process over [1, 2, 3, 4] as squares;
start timer nap() after 10 milliseconds as tm;
cancel a1;                           // tasks/timers/processes only
is a1 alive as running;
wait for a1 within 2 seconds as r;   // timed wait (error on timeout)
```

Shared state and synchronization (threading/asyncio names, one
set of primitives):

```ro
shared total = 0;                    // cross-process counter (i64)
increase total by 1;
decrease total by 1;
set total to 42;
read total as current;
make lock guard;                     // lock guard; ... unlock guard;
make event ready;                    // signal ready; wait for signal ready;
make semaphore permits = 2;          // acquire permits; release permits;
make condition changed with lock guard;
make barrier gate = 3;               // wait at barrier gate;
make queue jobs;                     // put 42 into jobs; take from jobs as x;
size of jobs as n;
sleep for 200 milliseconds;          // also fractional: sleep for 0.5 seconds;
worker count as cpus;
current worker as id;
```

Jobs have type `job`; handles are `lock`, `event`, `semaphore`,
`condition`, `barrier`, `queue`, `shared`. A job's result type
is known where it was started, so `result of`/`await`/`gather`
declare correctly typed variables. Canceling a task is
cooperative: it stops at the next statement or sleep slice, and
taking its result is `error[state]` ("task was canceled").
Canceling a thread is `error[state]`. Queues, locks, events,
semaphores, conditions and barriers synchronize threads and
tasks in-process; `shared` counters also work across processes
declared before `start process`. Process results are limited
to number/text/bool/char/json/void (checked statically);
threads and tasks may return anything.

### 10.20 Time — Python's `time` in English

Requires `rolang::import::<time>`. Times are `f64` epoch
seconds (like Python floats); nanosecond clocks are `i64`:

```ro
now as t;                            // time.time()
now in nanoseconds as ns;            // time.time_ns()
monotonic as m;                      // time.monotonic()
monotonic in nanoseconds as mns;
performance counter as pc;           // time.perf_counter()
process time as pt;                  // time.process_time()
thread time as tt;                   // time.thread_time()
sleep for 1 seconds;                 // time.sleep (fractions ok)
format time "%Y-%m-%d" from t as d;  // time.strftime (local)
format utc time "%H:%M" as d;        // ... in UTC, now
parse time "%Y-%m-%d" from "2026-01-02" as t;   // time.strptime
readable time from t as s;           // time.ctime
year of t as y;                      // broken-down fields (local)
utc month of t as mo;                // ... in UTC
weekday of t as wd;                  // Monday = 0, like Python
yearday of t as yd;                  // 1..366
daylight of t as dst;                // bool
timezone offset as secs;             // time.timezone
daylight saving offset as alt;       // time.altzone
observes daylight as flag;           // time.daylight
```

`format time` with no `from` formats the current time.
Unparseable text is `error[parse]` (exit 6). `sleep for` is
shared with the concurrency import (either import enables it).


### 10.21 Flipper mod — Flipper Zero and Flipper One in English

Requires `rolang::mod::<flipper>`. Two blocks share the mod:

```ro
flipper { ... }        // Flipper Zero
flipper one { ... }    // Flipper One (Linux)
```

Like the esp32/arduino/raspberrypi mods, the device is simulated
on the host by an identical device model in both engines: same
defaults, formats and errors, nothing is really transmitted,
emulated, written or flashed. Statements that exist on only one
device are a static type error on the other (`error[type]`,
exit 4). The shared device vocabulary (`pin`, `led`, `read pin`,
`pwm`, `serial`, `i2c`, `spi`, `wait`, `deep sleep`, `bluetooth
advertise/name`, `wifi connect/status` forms) works in both
blocks through the esp32-family statements (§10.9).

Flipper Zero (Sub-GHz / RFID / NFC / infrared / iButton / USB / BLE):

```ro
flipper {
    listen for subghz signal as sig;          // Sub-GHz reading
    analyze wireless signal as report;        // wireless analysis
    record subghz signal as sig2;             // recording
    replay subghz signal sig2;                // replay
    set subghz frequency to 433920000;        // Hz, 300000000-928000000
    read subghz frequency as f;
    create garage test signal as gsig;        // garage research
    test garage door signal gsig as ok;
    create gate test signal as gatesig;       // gate research
    test gate signal gatesig as gok;
    read rfid card as uid;                    // RFID reading
    emulate rfid card uid;                    // RFID emulation
    write rfid "04:11:22:33" to blank card;   // RFID writing
    read nfc tag as data;                     // NFC reading
    emulate nfc tag data;                     // NFC emulation
    write nfc "tag-data" to blank tag;        // NFC writing
    analyze mifare card as mreport;           // MIFARE research
    read infrared signal as irsig;            // IR reading
    record infrared signal as ir2;            // IR recording
    send universal remote "power" to tv;      // universal TV remote
    control air conditioner at 22 degrees;    // AC remote (16-30)
    read ibutton as bid;                      // iButton reading
    emulate ibutton bid;                      // iButton emulation
    emulate usb keyboard typing "hello";      // USB keyboard emulation
    test badusb script "STRING hi" as brep;   // BadUSB testing (simulated)
    automate usb task "open editor" as urep;  // USB automation
    scan for bluetooth devices as devices;    // BLE
    connect bluetooth device "FLIPPER-TEST";
    send bluetooth "hello" to device;
    read bluetooth message as bmsg;
    measure voltage on pin 34 as volts;       // electronics testing
    measure resistance on pin 3 as ohms;
    read sensor "temperature" as temp;        // sensor interfacing
    run hardware debug as drep;               // hardware debugging
    make custom app "hello" as app;           // custom applications
    run custom app app as aresult;
    experiment with firmware "blink" as frep; // firmware experiments
    install custom firmware "custom.fuf";     // custom firmware
    prototype circuit "led-matrix" as prep;   // hardware prototyping
    experiment with microcontroller "blink" as mrep;
    create game "snake" as game;              // game development
    play game game as score;
    save data "notes" to file "notes.txt";    // data storage
    read data from file "notes.txt" as saved;
    list data files as files;
    delete data file "notes.txt";
    run automation "morning" as arep;         // device automation
    test access control with card uid as aok; // access-control research
    analyze access control as acrep;
    transmission count as txs;
  }
```

Flipper One (Linux computer and networking):

```ro
flipper one {
    open linux terminal;
    run terminal command "echo hello" as out;   // simulated terminal
    connect ssh to "labhost" as session;
    run ssh command "uptime" as sout;
    run linux app "editor" as aresult;
    write python program "hello.py" with "print(41+1)";
    write c program "main.c" with "int main(void){return 0;}";
    write c++ program "app.cpp" with "int main(){return 0;}";
    write rust program "main.rs" with "fn main(){}";
    write go program "main.go" with "package main";
    compile program "hello.py" as binary;       // software compilation
    run program "hello.py" as output;           // application execution
    set wifi band to "6e";                      // Wi-Fi 6E
    read wifi band as band;
    scan wifi networks as nets;                 // wireless discovery
    connect wifi to "HomeNet-5G" as ok;
    monitor wifi traffic as wrep;               // Wi-Fi monitoring
    capture wifi packets as cap;                // packet capture
    analyze wifi packets cap as prep;
    inject wifi test packet as injected;        // packet injection
    connect ethernet as link;                   // gigabit Ethernet
    ethernet speed as speed;                    // Mbps
    discover network devices as devices;        // network discovery
    scan network as nrep;                       // network scanning
    scan ports on "labhost" as ports;           // port scanning
    detect services on "labhost" as services;   // service detection
    map network as mrep;                        // network mapping
    monitor network traffic as trep;
    capture packets as pcap;                    // PCAP capture
    analyze packet capture pcap as arep;
    analyze dns for "example.com" as answer;    // DNS analysis
    configure dhcp on "lan0" as drep;           // DHCP
    configure firewall rule "block 23" as frep; // firewall
    enable nat on "wan0" as nrep;               // NAT
    add route "10.0.0.0/8" via "192.168.1.1" as rrep;  // routing
    enable bridging between "lan0" and "wlan0" as brep;
    set gateway to "192.168.1.254";
    create wifi hotspot "FlipperNet" as hs;     // hotspot + sharing
    share internet connection as irep;
    connect wireguard to "peer1" as wg;         // VPN: wireguard/openvpn/ikev2
    connect openvpn to "peer2" as ovpn;
    connect ikev2 to "peer3" as ike;
    enable load balancing as lbrep;             // load balancing
    enable network failover as foreport;        // failover
    segment network "iot" as srep;              // segmentation
    monitor for intrusion as idsrep;            // intrusion research
    run defensive scan as defrep;               // defensive monitoring
    enable usb networking as unrep;             // USB networking
    open usb serial as port;                    // USB serial
    send usb serial "hello" as srep2;
    emulate usb storage with file "boot.iso" as usrep;
    detect m2 expansion as m2;                  // expansions
    scan sdr spectrum as sdrep;
    connect cellular as cell;                   // 5G
    connect satellite as sat;
    mount nvme storage as nvme;
    run ai accelerator task "vision" as airep;
    make embedded linux image as image;         // embedded Linux
    load hardware driver "wifi" as driver;      // drivers
    open desktop as screen;                     // desktop computing
    connect monitor as display;
    connect keyboard as kb;
    connect mouse as ms;
    play media "movie.mp4" on kodi as krep;     // media center
    play media "show.mp4" on plex as prep2;
    measure power consumption as watts;         // power monitoring
  }
```

Both blocks also share: BLE (`scan for bluetooth devices`,
`connect bluetooth device`, `send bluetooth`, `read bluetooth
message`), GPIO/UART/SPI/I2C through the esp32-family statements,
`measure voltage/resistance`, `read sensor`, hardware debug,
custom apps, games, storage, automation, access-control tests
and `transmission count`. Full tours:
`examples/flipper_zero.ro`, `examples/flipper_one.ro`.


### 10.22 Wireless imports — this machine's own Wi-Fi and Bluetooth

Requires `rolang::import::<wifi>` and/or `rolang::import::<blues>`.
These name/start the *host machine's* radios (unlike the embedded
`wifi`/`bluetooth` device statements for ESP32-class targets).
All functions return `bool` (`bluetooth_name` returns `string`)
and print the reason to stderr when they return `false`. Names
are validated before any tool runs: SSIDs are 1-32 bytes with no
control characters; Bluetooth names are 1-248 bytes. No shell is
involved on Linux/macOS (argv execution), so names with spaces
are single arguments.

```ro
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<quickprt>

stack->main() {
    // start an open hotspot, then chain a password onto it
    let open_ok: bool = name_and_start_wifi("Home Net");
    let secured: bool = name_and_start_wifi("Home Net").create_password("password123");
    let bt: bool = name_and_start_blues("My Blues").create_password("1234");
    prt_("{} {} {}", open_ok, secured, bt);
  }
```

- `name_and_start_wifi(name) -> bool` — delete any previous
  `rolang-hotspot` connection, create an AP with your SSID
  (NetworkManager, shared IPv4) and bring it up. The hotspot is
  open (no password).
- `start_wifi_hotspot(name, password) -> bool` — same, with a
  WPA2-PSK password (empty password = open; otherwise 8-63
  printable characters).
- `stop_wifi_hotspot() -> bool` — bring the hotspot down
  (the NM profile is kept; on macOS the radio is cycled).
- `wifi_hotspot_active() -> bool` — whether the RoLang hotspot
  connection is currently active.
- `name_and_start_blues(name) -> bool` — power on, set system
  alias, discoverable + pairable on (BlueZ `bluetoothctl`).
- `set_bluetooth_discoverable(on) -> bool` — toggle discoverable
  mode only (`bluetoothctl discoverable on|off`; macOS via
  `blueutil` if installed).
- `bluetooth_name() -> string` — current adapter alias/name,
  or `""` when unavailable.

Chained passwords: both `name_and_start_*` functions return
`bool`, and `bool` has one method, `.create_password(password)`:

- On a Wi-Fi result: `create_password("")` keeps the open
  hotspot and returns `true`; a valid password recreates the
  hotspot as WPA2-PSK and returns its result. An invalid
  password (not empty, not 8-63 printable) returns `false`
  without touching the hardware. If the hotspot did not start,
  `create_password` returns `false` immediately.
- On a Bluetooth result: `create_password("")` returns `true`
  (no PIN). A 4-6 digit PIN validates and re-enables
  discoverable + pairable modes, returning their result; other
  PINs return `false`. (BlueZ exposes no adapter-PIN-set
  operation; the PIN is validated for pairing use.)

Platforms: Linux is fully supported (NetworkManager + BlueZ;
shared hotspots also need the `dnsmasq` package). macOS uses
`networksetup -createadhocnetwork` (best effort: modern macOS
restricts ad-hoc networks) and `blueutil` for discoverable
mode. Windows uses `netsh wlan` hosted networking (many
modern adapters/drivers dropped hostednetwork support) and
reports Bluetooth discoverable toggling as unsupported. On
unsupported platforms every function prints why and returns
`false` (`bluetooth_name` returns `""`) — identical behavior
in the interpreter and compiled binaries.

### 10.23 Debugging — `rolang debug` and the RoStudio protocol

`rolang debug <file.ro>` runs the interpreter (debug mode is
interpreter-only) under the line protocol RoStudio's debugger
speaks. Events are single-line JSON objects on **stderr**,
prefixed with `@@RODEBUG `:

- `{"event":"stopped","reason":…,"file":…,"line":…,"stack":[…],"variables":[…]}` —
  `reason` is `breakpoint`, `step`, `pause` or `exception`
  (exceptions also carry `"error"`; breakpoint hits may carry the
  matched `"condition"`);
- `{"event":"log","message":…,"file":…,"line":…}` — a log
  breakpoint fired (execution continues);
- `{"event":"stack",…}`, `{"event":"variables",…}`,
  `{"event":"eval","ok":…}`, `{"event":"setResult",…}`,
  `{"event":"breakOnError","enabled":…}`.

Commands are read one per line from **stdin** while stopped:
`continue`, `next`, `stepIn`, `stepOut`, `stack`, `vars`,
`eval <expr>`, `set <name> = <expr>`, `breakOnError on|off`,
`break <path:line>[\t<condition>]`, `clear <path:line>`,
`runTo <path:line>` (temporary breakpoint, then continue), and
`quit`. The program's own stdin therefore comes from the same
channel only while running; front-ends are expected to multiplex.

Breakpoints and modes can also be supplied by environment:

- `ROSTUDIO_DEBUG_BREAKPOINTS` — newline-separated
  `path:line` entries, each optionally followed by a tab and a
  condition. A condition is an expression evaluated in the
  frame; a condition starting with `log:` does not pause — it
  emits a `log` event whose message formats `{name}`
  placeholders from the frame's variables.
- `ROSTUDIO_DEBUG_STOP_ON_ENTRY=1` — pause at the first statement.
- `ROSTUDIO_DEBUG_BREAK_ON_ERROR=1` — when a runtime error is
  about to exit, pause first with `reason:"exception"`, the
  innermost frame's stack/variables and the error text, so the
  front-end can inspect, evaluate, fix values with `set`, and
  then continue (the error then exits with its usual code).


### 10.24 Regex — PCRE2 regular expressions

Requires `rolang::import::<regex>`. Patterns are PCRE2 regular expressions (loaded via `dlopen`
from `libpcre2-8`; if it cannot be loaded the call dies with
`error[state]`); matching is partial (search anywhere) unless
anchored. All three take `(text, pattern)`
`string` arguments:

- `regex_match(text, pattern) -> bool` — true when the pattern
  matches anywhere in the text.
- `regex_find(text, pattern) -> [string]` — every non-overlapping
  whole match, left to right. An empty match advances one byte
  (byte-wise; on UTF-8 text prefer patterns that match whole
  characters).
- `regex_groups(text, pattern) -> [string]` — the first match and
  its capture groups: index 0 is the whole match, indexes 1..n
  the groups (unmatched groups are `""`); empty when nothing
  matches. At most 16 entries are returned.

An invalid pattern is `error[parse]` (exit 6) with the
`regerror` detail, identical in both engines.

### 10.25 Compress — zlib, as base64 text

Requires `rolang::import::<compress>`. `libz` is loaded with
`dlopen` at first use; if it cannot be loaded the call dies with
`error[state]`.

- `compressed(s) -> string` — zlib-compresses `s` and returns
  the bytes base64-encoded, so the result is safe text for
  files, variables and wire formats.
- `decompressed(s) -> string` — inverse. Invalid base64 or
  corrupt/uncompressible data is `error[parse]` (exit 6).

Inputs and outputs are text (`string`); decompressed data with
embedded NUL bytes reads as text up to the first NUL, like every
RoLang string.

### 10.26 Http — libcurl client

Requires `rolang::import::<http>`. `libcurl` is loaded with
`dlopen` at first use; if it cannot be loaded the call dies with
`error[state]`. Redirects are followed; every request times out
after 30 seconds.

- `http_get(url) -> string` — response body.
- `http_post(url, data) -> string` — POSTs `data` as the body
  (libcurl's default form content type) and returns the body.
- `http_status(url) -> i64` — the HTTP status code (the body is
  fetched and discarded). Any reached server answers, including
  404/500; only transport failures die.

Transport failures (unreachable host, DNS, timeout) are
`error[network]` (exit 8) with libcurl's error text, identical
messages in both engines. Any URL libcurl supports works,
including `file://` for local files.

### 10.27 Uuid — random identifiers

Requires `rolang::import::<uuid>`.

- `make_uuid() -> string` — a random RFC 4122 version-4 UUID in
  canonical lowercase text form
  (`xxxxxxxx-xxxx-4xxx-yxxx-xxxxxxxxxxxx`, `y` one of
  `8/9/a/b`), read from `/dev/urandom` where available (a
  time/pid/counter mix elsewhere).

### 10.28 Map — string-keyed hash maps

Requires `rolang::import::<map>`. A map is a string-keyed hash
table (open addressing) holding `RoVal` values of any type;
`make_map()` returns a new empty one. Maps are reference-like:
assigning a map variable aliases the same map.

- `make_map() -> map`
- `map_put(m, key, value) -> bool` — store `value` under string
  `key`; returns true if the key is new, false if overwritten.
- `map_get(m, key)` — the stored value. A missing key is a runtime
  `error[range]: map key not found: '<key>'` (exit 5) in both
  engines. Values keep their stored type; assigning the result to
  a typed variable converts like any assignment (`i64`, `f64`,
  `bool`, `string`, ...).
- `map_get_or(m, key, fallback)` — the stored value, or
  `fallback` when the key is absent (never errors).
- `map_has(m, key) -> bool`, `map_len(m) -> i64`,
  `map_delete(m, key) -> bool` (true if a key was removed),
  `map_keys(m) -> [string]` (sorted ascending).

Typical counting idiom: `map_put(m, k, map_get_or(m, k, 0) + 1);`

### 10.29 Catch_error — every error, before anything runs

Optional; requires `rolang::import::<catch_error>` (the alias
`catch_errors` is also accepted). This import is **separate** from
`errors` (§10.3): `errors` keeps categorized `eprt_<kind>` printing
and `Result`/`?`; `catch_error` adds whole-program error collection
around `main`. A program opts in by bracketing `stack->main()`:

```ro
rolang::import::<quickprt>
rolang::import::<catch_error>

stack->main() {
    catch_error(main);
    // ... the whole program body ...
    end_catch(main);
  }
```

Placement is strict and checked: `catch_error(main);` must be the
**first** statement of `stack->main()` and `end_catch(main);` the
**last** (stray `;`s aside). The only supported target is `main`;
the markers may not appear in any other function, at the top level,
or nested inside a block, and each may appear at most once. Using a
marker without the import, or importing without the markers, is an
error.

Effect, in three parts:

1. **Collect every error before anything runs.** Parsing, import
   validation, the static checker (§11) and interface checks run in
   collection mode: recovery is per statement (per top-level item at
   parse time), so one bad statement never hides the errors behind
   it. All collected diagnostics are printed sorted by file/line,
   each as `file:line:col: error[catch_error:<category>]: message`
   with the usual caret line, followed by
   `catch_error: N error(s) -- program not run`, and the command
   exits 1 without running (or compiling) anything. Categories:
   `syntax`, `import`, `name`, `arity`, `type`, `mutability`,
   `flow`, the tagged runtime kinds (`error[<kind>]` messages keep
   their kind: `unknown`, `file`, `divzero`, `type`, `range`,
   `parse`, `input`, `network`, `permission`, `state`, `assert`,
   `math`, `memory`, `timeout`), and `error` as the fallback.
   `rolang check --json` prints one JSON object per error (with an
   extra `category` field) plus a final
   `{"file": ..., "ok": false, "errors": N}`.
2. **Literal value checks.** In this mode the checker also rejects
   literal division/modulo by zero (`error[divzero]`, exit code 3
   in the diagnostic) and literal out-of-bounds indexing of array
   and string literals (`error[range]`). Without the import these
   remain runtime errors with the same tags and codes.
3. **Runtime guard.** Between the markers, a hard-fault guard is
   installed (`SIGFPE`, `SIGSEGV`, `SIGABRT`, `SIGILL`): a fault is
   reported as `error[catch_error:<kind>]: ...` and the process
   exits `128 + signal`. `end_catch(main);` restores the previous
   handlers. Value-dependent runtime errors (a computed zero
   divisor, a missing file, a parse failure, ...) keep their usual
   categorized `error[<kind>]` messages and exit codes in both
   engines.

Recovery limits, honestly: collection resumes per statement and per
top-level item, but a few whole-program checks (duplicate function
definitions, interface conformance, generic entry-point
instantiation) stop at their first hit, and the report caps at 256
diagnostics (any remainder is counted and noted). Programs without
the import are completely unaffected — same first-error behavior,
and `rolang compile --emit-c` output is byte-identical to a build
without `catch_error` support (the guard prelude is emitted only
when the import is present).

### 10.30 Colorgirl — ANSI colors and text styles

Requires `rolang::mod::<colorgirl>`. The mod predefines string
variables holding ANSI SGR escape sequences (`"\033[<code>m"`).
They are ordinary `string` values: print them, concatenate them,
store them, pass them around.

- `color_reset` — `\033[0m`, clears all formatting.
- Effects `style_<name>`: `style_bold` (1), `style_dim` (2),
  `style_italic` (3), `style_underline` (4), `style_blink` (5),
  `style_blink_rapid` (6), `style_reverse` (7), `style_hidden`
  (8), `style_strikethrough` (9), `style_double_underline` (21),
  and the off-switches `style_normal_intensity` (22),
  `style_no_italic` (23), `style_no_underline` (24),
  `style_no_blink` (25), `style_no_reverse` (27),
  `style_no_hidden` (28), `style_no_strikethrough` (29).
- Foreground `color_<name>`: `color_black` (30), `color_red`
  (31), `color_green` (32), `color_yellow` (33), `color_blue`
  (34), `color_magenta` (35), `color_cyan` (36), `color_white`
  (37); bright forms `color_bright_<name>` (90–97).
- Background `color_bg_<name>` (40–47) and
  `color_bg_bright_<name>` (100–107).

The **neon** form of a plain color is its bright code, reached
with the `::mod::<neon>` postfix: `color_red::mod::<neon>` is
`\033[91m` (identical to `color_bright_red`), and likewise
`color_yellow::mod::<neon>` is `\033[93m`, `color_bg_red::mod::<neon>`
is `\033[101m`. `::mod::<neon>` on a non-color variable, on an
already-bright color, or with any other mod name is a compile
error, as is using a colorgirl variable without the mod.

Naming your own color variable uses the same postfix on the left:

```ro
sunny::mod::<neon> = color_yellow::mod::<neon>;
prt_("{}warm{} and {}plain{}", sunny, color_reset, color_red, color_reset);
```

defines the immutable string variable `sunny`. Colorgirl names
are reserved (they cannot be declared as variables or functions);
reassigning one is an error. Typical use wraps a span of output:

```ro
prt_("{}-> this text is yellow {}", color_yellow, color_reset);
```

Codes are plain strings in both engines, so interpreted and
compiled output are byte-identical.

### 10.31 Backend — REST APIs and microservices in English

Requires `rolang::import::<backend>`. A backend is an HTTP/1.1
server (thread-per-connection, keep-alive, `Content-Length` and
chunked request bodies) plus the client calls a microservice needs
to talk to other services. Responses are byte-identical between
the engines for the same program; in the interpreter handlers run
one at a time (the tree-walking evaluator is serialized), while
compiled handlers run concurrently on their connection threads.

```ro
rolang::import::<backend>
rolang::import::<json>

build-> get_user() -> void {
    let id = request_param("id");
    reply_json(200, json { "id": id, "name": "user-" + id });
  }
stack->main() {
    let app = create_backend();
    on_get(app, "/users/:id", get_user);
    add_health_check(app);
    listen_on(app, 8080);
  }
```

- `create_backend() -> i64` — a new empty server (its handle).
- `on_get/on_post/on_put/on_delete/on_patch(app, route, handler)`,
  `on_route(app, method, route, handler)` — register a
  `() -> void` handler (a named function or a lambda) for a route.
  Routes match in registration order; a `:name` segment captures
  one path segment (see `request_param`), a trailing `*` segment
  captures the rest of the path. All return `bool`.
- `on_not_found(app, handler)` — handler for unmatched requests
  (default reply: `404 {"error":"not found"}`).
- `add_health_check(app) -> bool` — serves `GET /health` as
  `{"status":"ok"}`.
- `serve_files(app, route_prefix, folder) -> bool` — serves static
  files under a route prefix (`GET` only), by extension content
  type; `..` path segments are rejected with 404.
- `listen_on(app, port)` — serve forever. `serve_requests(app,
  port, count)` — serve until `count` requests have been handled,
  then return (finished servers for tests and workers).
- Middleware, all opt-in and checked in this order:
  `limit_requests(app, per_minute)` (fixed 60-second window per
  client IP, then `429 {"error":"too many requests"}`),
  `require_api_key(app, key)` (every request must carry a matching
  `X-API-Key` header, else `401 {"error":"unauthorized"}`),
  `allow_any_origin(app)` (CORS: `Access-Control-Allow-Origin: *`
  on every reply and automatic `OPTIONS` preflight answers),
  `limit_body(app, bytes)` (request bodies larger than this get
  `413 {"error":"request body too large"}`; default 4 MiB),
  `log_requests(app)` (one `METHOD path status` line per request
  on stderr).

Inside a handler, the current request is read with:

- `request_method()`, `request_path()` (decoded, no query string),
  `request_body()`, `request_ip()` — all `-> string`.
- `request_param(name)`, `request_query(name)`,
  `request_header(name)` — `-> string`, `""` when absent
  (header names are case-insensitive).
- `request_query_or(name, fallback) -> string`.

and answered with (each sets the reply; the last reply call before
the handler returns wins for status/body):

- `reply_text(status, text)`, `reply_json(status, value)` (any
  JSON-serializable value, serialized compactly;
  `application/json`), `reply_error(status, message)` (body
  `{"error":"<message>"}`), `reply_status(status)` (empty body for
  204/304, otherwise the reason phrase),
  `reply_header(name, value)`, `reply_redirect(location)` (302).
  A handler that never replies gets `200` with an empty body.
  Calling a `request_*`/`reply_*` builtin outside a handler is
  `error[state]` (exit 10), identical in both engines.

Service-to-service client calls reuse the http import's libcurl
engine (backend implies http in compiled programs):
`backend_get(url) -> string`, `backend_post(url, data) -> string`,
`backend_status(url) -> i64`.

Compiled-program limits: header/query/param/response-header
tables hold at most 16 entries with keys up to 95 chars and values
up to 1023 chars (longer input truncates); the interpreter has no
such caps. Backend port range is 1–65535; listen failures are
`error[network]` (exit 8).

### 10.32 Web dev mod — live web pages from code blocks

Requires **both** `rolang::mod::<code>` and `rolang::mod::<web_dev>`
(the spellings `webdev`/`WebDev` are also accepted, as is
`rolang::import::<web_dev>`). The code mod captures each language
block (§10.16); the web_dev mod adds one builtin that binds the
three captures into a single working page:

- `build_web_page(html, css, javascript) -> code` — takes three
  `code` values (plain strings are also accepted, `code` and
  `string` being assignable) and returns the bound page as a `code`
  value. Calling it without both mods is a compile error naming the
  two lines to add. A third block may instead be any backend
  language (`start_coding("python")`, …): such a function executes
  as usual when called and returns its source; the page itself is
  the html/css/javascript triple.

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
    let page_html := html();
    let page_css := css();
    let page_js := javascript();
    let page := build_web_page(page_html, page_css, page_js);
    prt_("{}", page);
  }
```

Binding rules (identical in the interpreter and compiled binaries):

- The CSS becomes a `<style>` block inserted before `</head>` (or
  just after the `<body...>` tag, or at the start of the document);
  the JavaScript becomes a `<script>` block inserted before
  `</body>` (or at the end). A blank (all-whitespace) css or
  javascript argument adds no block.
- An html fragment (no `<html>` tag) is wrapped in a full document:
  `<!DOCTYPE html>`, `<html>`, `<head>` with
  `<meta charset="utf-8">` and the style block, `<body>` with the
  fragment and the script block.
- `</script` / `</style` inside the embedded source (any case) is
  escaped to `<\/script` / `<\/style` so it cannot close its tag
  early. The result always ends with a newline.

The live view is tooling, not language semantics: `rolang preview
<file.ro|project> [-o out.html | --stdout]` runs the program with
the preview pointed at `out.html` (default: the source path with
`.html`) and discards the program's own stdout; `build_web_page`
writes the bound page there on every call. `--stdout` instead
prints the last page built. A program that never calls
`build_web_page` fails the preview (`did not build a page`, exit 1,
no file written). The same write happens under `rolang run` (and in
compiled binaries) whenever the environment variable
`ROLANG_WEB_PREVIEW` names a path; a write failure is `error[file]`
(exit 2). RoStudio's **Web Dev** button (Ctrl+Shift+W) is built on
this: with both mods present it opens a live pane and re-runs
`rolang preview` on a debounce while you type, so the rendered
page follows the code as you write it; without both mods the button
says which lines to add. The code mod alone may capture
html/css/javascript blocks and return them as `code` values — only
`build_web_page` (and the IDE button) require the pair.

### 10.32 Nmap — network scans as command maps

Requires `rolang::import::<nmap>` and the `nmap` binary on
`PATH`. A **command map** is built with a `map_string{...}`
literal whose elements are the argument vector (all strings;
the first element is the program, usually `"nmap"`). The
canonical three-line idiom is:

```ro
rolang::import::<nmap>
rolang::import::<quickprt>

stack->main() {
    map_string{"nmap", "-A", "192.168.1.1"};
    nmap = map_string;
    prt_("{}", nmap.output);
}
```

- `map_string{<expr>, ...}` — a `map` value flagged as a command
  map. As a statement (`map_string{...};`) it also defines the
  variable `map_string` holding the command map, so the idiom
  above works verbatim; `let cmd := map_string{...};` is the
  same value directly.
- `nmap = map_string;` — defines the variable `nmap` (the first
  assignment to `nmap` under this import is a definition, like
  `let`; later assignments rebind it).
- `<cmdmap>.output` — runs the command (fork/execvp, stdout and
  stderr merged), caches the capture, and returns it as a string.
  `.output` on a plain `make_map()` map, or any use without the
  import, is a compile error; running a program that is not
  installed is `error[state]` (exit 10) in both engines.
  Repeated `.output` reads return the cached capture without
  re-running.

Any nmap flags work (`-A`, `-sV`, `-p 80,443`, `-sn`,
`--top-ports 100`, `-oN file`, `--script ...`); elements may be
computed strings. There is no shell: arguments are passed
directly to `execvp`, so metacharacters are inert. Interpreted
and compiled output are identical apart from nmap's own timing
lines.

### 10.33 Request — Python requests in English

Requires `rolang::import::<request>` (also spelled `requests`).
`libcurl` is loaded with `dlopen` at first use, like the
`http` import (§10.26); if it cannot be loaded the request dies
with `error[state]`. This is the friendlier client: verbs,
headers, query parameters, JSON bodies, sessions, and a typed
`response` value to read the answer from. Redirects are followed.
The `http` import's one-shot text fetches still work unchanged.

English statements declare a mutable `response` variable:

```ro
request get "https://api.example.com/users" with param "page" "2" with header "Accept" "application/json" with timeout 10 as reply;
request post "https://api.example.com/users" with json "{\"name\": \"Ada\"}" as created;
```

- Statement form: `request <verb> <url-expr> [with ...] as <name>;`
  where the verb is one of `get`, `post`, `put`, `patch`, `delete`,
  `head` (lowercase). The URL is any `string` expression.
- Clauses, in any order before `as`: `with json <expr>` /
  `with text <expr>` (at most one body — a second is a parse
  error), `with header <name-expr> <value-expr>` and
  `with param <key-expr> <value-expr>` (repeatable), and
  `with timeout <seconds-expr>` (at most one). Names, values and
  `with text` bodies must be `string`; the timeout is an integer
  number of seconds.
- `with json`: a `string` value is sent as-is; any other
  JSON-serializable value (§10.18) is serialized to JSON text
  first. A `Content-Type: application/json` header is added
  unless a content-type header was already given. `with text`
  sends the string as the body and forces no content type. With
  no body clause, no body is sent.
- Query params are encoded like Python's `urlencode` (unreserved
  bytes pass through, space becomes `+`, everything else `%XX`
  uppercase) and appended with `?`, or `&` when the URL already
  has a query.
- Using the statement without the import is a compile error
  naming the import line; an unknown verb is a parse error
  listing the six verbs.

Typed calls mirror Python's `requests` functions. All send
functions return a `response`:

- One-shot: `request_get(url)`, `request_post(url, body)`,
  `request_put(url, body)`, `request_patch(url, body)`,
  `request_delete(url)`, `request_head(url)`, and the generic
  `request_send(method, url, body)`. For the two `send` forms an
  empty body string means no body; the method is uppercased and
  must be 1–16 letters (anything else is `error[state]`).
- Sessions (Python's `Session`): `make_session() -> i64`;
  `session_header(s, name, value)` adds a header sent on every
  request; `session_timeout(s, seconds)` sets the per-request
  timeout (0 restores the 30-second default; negative is
  `error[range]`); `session_get(s, url)`, `session_post(s, url,
  body)`, `session_put`, `session_patch`, `session_delete`,
  `session_head`, `session_send(s, method, url, body)` behave
  like the one-shot calls with the session's headers and timeout.
  An integer handle not made by `make_session()` dies with
  `error[state]`: `<fn> expects a session made by make_session()`.

The `response` value (type name `response`, reference counted
like `map`/`json`; `==`/`!=` compare identity; truthy; prints
as `<response 200>`) carries the completed exchange:

- Fields: `r.status_code` (`i64`; 0 for non-HTTP schemes such as
  `file://`), `r.ok` (`bool`, `status_code < 400` — Python's
  rule), `r.text` (`string`, the body), `r.url` (`string`, the
  final URL after redirects), `r.content_length` (`i64`, body
  bytes received; 0 for `head`).
- Methods: `r.json() -> json` parses `r.text` (unparseable text
  is `error[parse]`, exit 6); `r.header(name) -> string` reads a
  response header case-insensitively (a missing header is
  `error[range]`, exit 5); `r.header_or(name, fallback)` is the
  same with a fallback; `r.has_header(name) -> bool` tests
  presence. Only the final response's headers are kept when
  redirects are followed.
- A response is assignable only to `response`-typed variables,
  parameters and returns. Reading any other field or calling
  any other method is a compile error listing what a response
  has.

Wire behavior: the method is sent as a custom request method
(`HEAD` also suppresses the body); a body is sent with
`Content-Length`. Session headers are sent before per-request
headers. Unless the session or the request sets one, requests
carry `User-Agent: rolang-request/<version>`. The timeout
defaults to 30 seconds. Transport failures (unreachable host,
DNS, timeout) die with `error[network]` (exit 8):
`request to '<url>' failed: <libcurl text>` — prefix-free and
byte-identical in both engines, like §10.26. Any reached server
answers normally, including 404/500: HTTP error statuses are
`response` values, not deaths — check `.ok`. Responses print
and behave identically interpreted and compiled.

### 10.34 Data file system — tables, charts, statistics, models and dashboards in English

Requires `rolang::import::<data_file_system>` (also spelled
`datafilesystem`). One import covers the everyday Python data
stack — loading and shaping tables (Pandas), column arithmetic
and reductions (NumPy), static SVG charts (Matplotlib/Seaborn),
hover-interactive HTML charts (Plotly-style, self-contained, no
CDN), statistics and line fitting (SciPy), nearest-centroid
classification and k-means (scikit-learn style basics), and a
standalone HTML dashboard (Streamlit style) — in English-like
statements. Interpreted and compiled output are identical,
including generated chart/dashboard/save files.

A `table` value holds named columns of text cells; a cell is
*numeric* when its text parses fully as a finite number.
Table variables print as `<table N rows x M cols>` and support
`.rows` / `.cols`; fitted-model values print as
`<model regression …>` / `<model classifier …>` and support
`.slope` / `.intercept` / `.score` (regression only). Tables
are reference values: `keep`/`sort`/`pick`/`summarize` and
friends return new tables, while `add row`, `add column`,
`make column`, `change column`, `rename column` and
`drop column` mutate in place. Column names in `where`/`from`/
`to` expressions shadow same-named variables; a name that is
not a column falls back to the variable of that name, and a
name that is neither dies with `error[range]`
(`no column or variable named "x" in data expression`).
Numeric operations in data expressions are floating-point.

Loading and building:

- `load csv "<path>" as t;` / `load tsv …` / `load json …` /
  `load table …` — TSV is tab-delimited; JSON is an array of
  flat objects (an object-per-line `.jsonl` file, or a single
  object, also loads; nested JSON values become JSON text
  cells); `load table` chooses by extension and sniffs the
  first line (tab ⇒ TSV, else CSV) for other names. CSV
  supports quoted fields (commas/newlines inside quotes,
  doubled quotes) and a UTF-8 BOM. A header row is required;
  duplicate column names, ragged rows, an empty file and an
  unterminated quote die with `error[parse]`; a missing file
  dies with `error[file]`. Table names default to the file's
  base name.
- `make table "<name>" with columns "<a>", "<b>" as t;` —
  an empty typed-by-header table.
- `add row to t values <expr>, …;` — value count must match
  the column count (`error[state]` otherwise). Numbers are
  stored in canonical `%.15g` text, bools as `true`/`false`,
  chars as their character; other types die with
  `error[type]`.
- `add column "<name>" to t with values <expr>, …;` — one
  value per row, in row order; the column must not exist.
- `make column "<name>" in t from <expr>;` — per-row
  expression (upsert: creates or replaces the column).
  `change column "<name>" in t to <expr>;` — same, but the
  column must already exist.
- `rename column "<old>" in t to "<new>";`
- `drop column "<name>" from t;`
- `data files in "<folder>" as names;` — regular files in a
  folder, sorted by name, as `[string]`.

Shaping (each binds a new table with `as`):

- `keep rows of t where <expr> as out;` — per-row filter.
  Expressions support literals, column/variable references,
  `+ - * / %`, comparisons, `&&`/`||`/`!` (the word forms
  `and`/`or`/`not` are also accepted in data expressions;
  columns so named are reserved there), parentheses,
  string `+` concatenation and comparisons, string methods
  `contains`, `starts_with`, `ends_with`, `.len`, and the
  functions `min`, `max`, `abs`, `sqrt`, `pow`, `floor`,
  `ceil`, `len`. (In compiled code, other calls in data
  expressions die with `error[state]`.)
- `sort t by "<col>" ascending|descending as out;` —
  numeric-aware (numbers compare numerically and sort before
  text), stable; ascending is the default.
- `pick columns "<a>", "<b>" from t as out;`
- `first <N> rows of t as out;` / `head t as out;` (first 5).
- `remove duplicate rows from t as out;` — first occurrence wins.
- `summarize t by "<group>" with total "<col>", average "<col>",
  minimum …, maximum …, median …, count "<col>" as out;` —
  one row per group (first-appearance order) with columns
  `<group>`, `<col>_total`, `<col>_average`, …; `count`
  counts rows in the group. Aggregations skip non-numeric
  cells; a group with no numeric values gets an empty cell.

Reading values:

- `average of "<col>" in t as x;`, `total of …`,
  `minimum of …`, `maximum of …`, `median of …`,
  `standard deviation of "<col>" in t as x;` (population
  standard deviation, NumPy-style) and
  `quantile of "<col>" in t at <q> as x;` (linear
  interpolation, NumPy-style; `q` outside [0,1] dies with
  `error[range]`) — all `f64`, skipping non-numeric cells;
  a column with no numeric values dies with `error[state]`.
- `count of t as n;` / `row count of t as n;` /
  `column count of t as m;` — `i64`.
- `columns of t as names;` — `[string]`.
- `column "<col>" of t as texts;` — `[string]` cell texts.
- `numbers of "<col>" in t as amounts;` — `[f64]`; any
  non-numeric cell dies with `error[state]` naming the row.
- `value of t at row <i> column "<col>" as x;` — the cell as
  a `string` (0-based row; out of range dies `error[range]`).
- `correlation between "<a>" and "<b>" in t as r;` — Pearson
  correlation over rows where both cells are numeric;
  fewer than 2 such rows, or a zero-variance column, dies
  with `error[state]`.
- `describe "<col>" in t as d;` — an 8-row `metric`/`value`
  table: count, mean, std, min, max, median, q1, q3.
  `describe t as d;` — one row per numeric column with
  `column, count, mean, std, min, max, median`.
- `show t;` — prints the header and up to 10 rows, padded to
  column widths, plus `... N more rows` when truncated.
  `show summary of t;` — prints the `describe t` table.
- `save table t to "<path>";` — by extension: `.csv`, `.tsv`
  (quoting fields that need it) or `.json` (array of objects;
  numeric cells become JSON numbers). Other extensions die
  with `error[state]`.

Missing columns die with `error[range]`:
`table has no column "x" (columns: a, b)`. Using a model
where a table is expected (or vice versa) dies with
`error[type]`.

Charts (all write a file; `.svg` is a static chart, `.html`
wraps the same SVG in a page with hover tooltips — points,
bars and slices carry `data-tip` text):

- `bar chart t by "<label>" and "<value>" [titled "<title>"] to "<path>";`
  — sums `<value>` per label (first-appearance order).
- `pie chart t by "<label>" and "<value>" [titled …] to "<path>";`
  — positive summed shares with a legend; non-positive
  totals die with `error[state]`.
- `line chart t by "<x>" and "<y>" [titled …] to "<path>";`
  — points sorted by x. `scatter chart …` — row order.
- `histogram of t column "<col>" into <N> bins [titled …] to "<path>";`
  — equal-width bins (default 10), last bin inclusive.
- `box chart of t column "<value>" by "<group>" [titled …] to "<path>";`
  — Tukey box plots (1.5·IQR whiskers, outlier dots).
- `heat chart of t columns "<a>", "<b>", … [titled …] to "<path>";`
  — the Pearson correlation matrix as a coloured grid.

Default titles are generated (`<value> by <label>`,
`<y> vs <x>`, `Distribution of <col>`, `Correlation`).
Rows whose value cells are not numeric are skipped by the
x/y charts and aggregations. Chart layout is fixed
(720×460 SVG, five axis ticks) so generated files are
byte-identical across runs and engines.

Models:

- `fit line to t with x "<x>" and y "<y>" as model;` —
  ordinary least squares; `model.slope`, `model.intercept`,
  `model.score` (R²). Needs ≥2 numeric pairs and x-variance.
- `predict model with x <expr> as y;` — `f64` prediction.
- `teach classifier from t with features "<f1>", … and label
  "<col>" as model;` — nearest-centroid classifier over the
  numeric feature columns, grouped by the label column's
  cell text.
- `classify <v1>, … with model as guess;` — the nearest
  centroid's label as a `string`; the value count must match
  the feature count (`error[state]` otherwise).
- `clusters in t by "<f1>", … into <k> as out;` — k-means
  (deterministic: first-k-rows initialisation, ≤100
  iterations) returning a copy of the table with a
  `cluster` column (0-based; empty for non-numeric rows).

Dashboards:

- `make dashboard from t [titled "<title>"] saved to "<path>.html";`
  — a standalone page (inline CSS/JS, no network): title,
  KPI cards (rows, columns, numeric-column count, and the
  first numeric column's total/average), the data table
  (first 200 rows), a bar chart (first text column × first
  numeric column), a scatter chart (first two numeric
  columns) and the correlation heat map (up to 8 numeric
  columns) — each section present only when the needed
  columns exist, with hover tooltips.

There is no spreadsheet format: `.xlsx` and friends are not
loaded (convert to CSV/JSON first). Native compiled code
supports the same statements; data expressions in compiled
code support the subset listed under `keep rows of`.

### 10.35 Netty — the networking toolkit in English

Requires `rolang::import::<netty>` (also spelled `Netty`). One
import gathers what Python spreads over `netifaces`, `psutil`,
`ipaddress`, `socket`/`asyncio` helpers and `pcapy`/`dpkt`/
`pyshark`: interface discovery, address and subnet analysis,
name resolution, connection probes, packet-capture summaries,
packet parsing/crafting as bytes, `nmap` scans, service banners
and parallel probing. It never sends crafted packets or
intercepts traffic: capture analysis reads pcap files, and the
only traffic it generates is ordinary TCP connects, one HTTP GET
for a banner, `nmap`, or your own probe range. Functions return
plain values; English statements declare their result with `as`
(§ below). A user function with the same name as one of these
functions takes precedence, so existing programs keep working
without the import.

Interfaces (netifaces/psutil):

- `network_interfaces() -> [string]` — names of interfaces that
  are up, sorted.
- `all_interfaces() -> [string]` — every interface name, sorted.
- `interface_addresses(name) -> [string]` — its IPv4/IPv6
  addresses, sorted, deduplicated; an unknown name is
  `error[range]`.
- `interface_mac(name) -> string` — its hardware address
  (`aa:bb:...`), `""` when it has none; an unknown name is
  `error[range]`.
- `interface_up(name) -> bool` — `false` for an unknown name.

Addresses and subnets (ipaddress). Both IPv4 and IPv6 are
accepted where noted:

- `parse_ipv4(text) -> i64` / `ip_to_int(text) -> i64` — the
  32-bit value of a dotted quad; not IPv4 is `error[parse]`.
- `int_to_ip(n) -> string` — the dotted quad for `0..4294967295`;
  outside is `error[range]`.
- `ip_version(text) -> i64` — 4, 6, or 0 when it is not an IP.
- `is_ip(text) -> bool`.
- `ip_is_private(text) -> bool` — `false` for non-IPs. Private
  means `0.0.0.0/8`, `10.0.0.0/8`, `100.64.0.0/10`,
  `127.0.0.0/8`, `169.254.0.0/16`, `172.16.0.0/12`,
  `192.168.0.0/16`, and `::1`, `fc00::/7`, `fe80::/10`.
- `cidr_network(text) -> string`, `cidr_broadcast(text) ->
  string` — the masked network address and the last address of
  `addr/prefix` (a bare address means /32 or /128).
- `cidr_prefix(text) -> i64`, `cidr_count(text) -> i64` — the
  prefix length and the number of addresses (a v6 subnet whose
  count does not fit in 64 bits is `error[range]`).
- `in_subnet(ip, cidr) -> bool` — family-aware prefix test;
  mismatched families are `false`.
- Malformed address text is `error[parse]` with the text quoted.

Name resolution and probes (socket/asyncio):

- `resolve(host) -> [string]` — every address, sorted,
  deduplicated; failure is `error[network]`.
- `reverse_name(ip) -> string` — the PTR name (strict, like
  Python's `gethostbyaddr`); failure is `error[network]`, a
  non-IP is `error[parse]`.
- `port_open(host, port) -> bool` — a TCP connect with a
  1-second timeout.
- `can_connect(host, port, seconds) -> bool` — the same with
  your timeout.
- `local_ip() -> string` — the address this machine would use to
  reach the internet (no packet is sent), `127.0.0.1` when there
  is none.

Capture summaries (pcapy/dpkt/pyshark, without Wireshark). They
read classic pcap files (both endiannesses, microsecond or
nanosecond timestamps) and understand Ethernet, raw IP,
BSD loopback and Linux cooked link types:

- `capture_packets(path) -> i64` and `capture_bytes(path) ->
  i64` — packet count and total on-wire bytes.
- `capture_duration(path) -> f64` — seconds between the first
  and last packet (0 with fewer than two).
- `capture_protocols(path) -> [string]` — counts per protocol,
  sorted: `["arp 1", "icmp 1", "tcp 2", "udp 1"]` (names: tcp,
  udp, icmp, icmpv6, arp, other).
- An unreadable file is `error[file]`; a file that is not a pcap
  capture is `error[parse]`.

More system and interface facts (psutil/netifaces):

- `default_gateway() -> string` — the IPv4 default gateway, or
  `"none"` when there is no route.
- `connections() -> [string]` — this machine's sockets, one line
  each, sorted: `"tcp 127.0.0.1:8080 -> 0.0.0.0:0 listen"` (kind,
  local, remote, state; `udp` lines say `udp`). Empty where the
  system keeps no such table (non-Linux).
- `bytes_sent() -> i64`, `bytes_received() -> i64` — totals over
  all interfaces since boot (0 where unavailable).

More address math (ipaddress):

- `is_loopback(text) -> bool`, `is_multicast(text) -> bool`.
- `hostmask(text) -> string` — the inverse of the netmask
  (`0.0.0.255` for `192.168.1.0/24`); malformed text is
  `error[parse]`.

Packets as bytes (scapy/construct):

- `craft_udp(src, dst, sport, dport, payload) -> string` and
  `craft_icmp(src, dst, id, seq, payload) -> string` — a complete
  IPv4 datagram as hex text, with correct IP, UDP and ICMP
  checksums. IPv4 addresses only; bad ports are `error[range]`.
- `packet_summary(hex) -> string` — one line:
  `"ipv4 udp 10.0.0.1:40000 -> 10.0.0.2:53 ttl=64 len=30"`.
- `packet_field(hex, field) -> string` — one header field:
  `src`, `dst`, `sport`, `dport`, `proto`, `version`, `ttl` or
  `len` (spaces, colons and `0x` are ignored in the hex text;
  Ethernet frames are accepted and skipped).
- `hex_of(text) -> string`, `text_of(hex) -> string` — binary
  conversion both ways (even hex digits required).

Capture decoding (pyshark/dpkt/pcapy):

- `packets_of_capture(path) -> [string]` — one line per packet,
  `"1 tcp 10.0.0.1:12345 -> 10.0.0.2:80 len=54"`.
- `analyze_capture(path) -> [string]` — a report:
  `["packets 4", "bytes 194", "duration 4.500000", "tcp 2", ...]`.

Scans and services (python-nmap/impacket/asyncio):

- `nmap_scan(target, arguments) -> string` — runs `nmap` with
  the space-separated arguments on the target and returns its
  output (a missing binary is `error[state]`).
- `banner_grab(host, port) -> string` — connects, reads the
  service greeting (or sends one HTTP `GET` when it stays
  silent) and returns the first line block, `""` when nothing
  answers.
- `scan_parallel(host, first, last, workers) -> [i64]` — the same
  probe as `open ports on`, spread over `workers` threads
  (1..64), sorted.

English statements declare a variable:

```
netty resolve "<host>" as addrs;                 // [string]
netty addresses of "<iface>" as addrs;           // [string]
netty hardware address of "<iface>" as mac;      // string
netty my address as ip;                         // string
netty open ports on "<host>" 9000..9010 as ports; // [i64] (200 ms each)
netty inspect capture "<file>" as summary;       // [string]
netty in subnet "<ip>" inside "<cidr>" as yes;   // bool
netty default gateway as gw;                     // string
netty connections as conns;                     // [string]
netty bytes sent as n;   /  netty bytes received as n; // i64
netty packets of capture "<file>" [matching "<proto>"] as lines; // [string]
netty analyze capture "<file>" as report;        // [string]
netty nmap scan "<target>" with "<args>" as out; // string
netty banner from "<host>" port 80 as text;      // string
netty probe "<host>" 9000..9010 in parallel as ports; // [i64]
```

Each mirrors the function of the same name; `open ports on` and
`probe ... in parallel` scan the inclusive range and collect the
open ports. The statement requires the import, and a wrong
argument type is the checker's usual `error[type]`.

Library map (what each Python library's job became). Everything
is implemented natively in C (no Python is run) except `nmap`,
which shells out to the real binary:

| Python | netty English |
|---|---|
| Scapy | `craft_udp`/`craft_icmp`/`packet_summary`/`packet_field`, `packets of capture` |
| Python-Nmap | `nmap_scan`, `netty nmap scan` |
| Socket | `port_open`, `can_connect`, `banner_grab` |
| Netifaces | `network_interfaces`, `all_interfaces`, `interface_addresses`, `interface_mac`, `interface_up`, `default_gateway` |
| Psutil | `connections`, `bytes_sent`, `bytes_received`, `interface_addresses` |
| Asyncio | `scan_parallel`, `netty probe ... in parallel` |
| IPaddress | `parse_ipv4`, `int_to_ip`, `ip_version`, `is_ip`, `ip_is_private`, `is_loopback`, `is_multicast`, `cidr_network`, `cidr_broadcast`, `cidr_prefix`, `cidr_count`, `hostmask`, `in_subnet` |
| Impacket | `banner_grab` (service inspection); protocol exploitation is out of scope |
| PyShark | `analyze_capture`, `capture_protocols` |
| Pcapy | `packets of capture ... matching`, `capture_packets/bytes/duration` |
| dpkt | `packets_of_capture`, `packet_field` |
| PyDivert | not included (packet interception is platform-specific and needs privileges) |
| Construct | `craft_udp`/`craft_icmp`, `hex_of`/`text_of`, `packet_field` |

### 10.36 Ninja_crypt mod — encrypt everything the program sends

Requires `rolang::mod::<ninja_crypt>` (alias: `ninja`). While ninja
is active, everything the program sends out — backend HTTP replies,
http/request/backend client bodies, socket messages, and files it
writes through io/filesys — is encrypted with ChaCha20-Poly1305
(RFC 8439) and framed as text:

```
NINJA1:<base64 nonce(12) | counter(8, LE) | ciphertext | tag(16)>
```

Activation is explicit and main-only, like catch_error's markers:

```ro
rolang::mod::<ninja_crypt>
stack->main() {
    go_ninja();              // or go_ninja("passphrase")
    ...                      // protection on, for the whole program
    no_ninja();              // optional: wipe the key, protection off
  }
```

- `go_ninja()` / `go_ninja(passphrase)` — direct statements of
  `stack->main()` only (the same holds for `no_ninja()`). With a
  non-empty passphrase argument the key is
  PBKDF2-HMAC-SHA256(passphrase, "RoLang ninja_crypt v1", 100000).
  Without an argument the key comes from `$NINJA_CRYPT_KEY` (64 hex
  characters are the raw 32-byte key; anything else is treated as a
  passphrase), or is generated ephemerally for this process when the
  variable is unset — peers then cannot decrypt, so set the variable
  or pass a passphrase to talk to other programs.
- `no_ninja()` — wipes the key material and turns protection off.
  Calling `go_ninja()` while already active is a no-op (the current
  key is kept; call `no_ninja()` first to re-key), and `no_ninja()`
  while inactive is a no-op. Importing the mod without ever calling
  `go_ninja()` is allowed: traffic simply stays plaintext.
- `ninja_encrypt(s) -> string`, `ninja_decrypt(s) -> string`,
  `ninja_on() -> bool` — usable in any function, class or method.
  When ninja is not active, encrypt/decrypt return their input
  unchanged: helpers never fail. When active, a frame that fails
  authentication (wrong key, tampered data, bad base64) or repeats
  an already-seen counter is passed through unchanged with a
  one-line `ninja_crypt: warning: ...` on stderr — authentication
  problems never terminate the program at any layer below.
  Plaintext (unframed) input also passes through silently. Every
  message carries a fresh random nonce and a per-process counter.

What is protected while active, identically in both engines:

- **Backend**: reply bodies (every `reply_*` helper, static files
  included) are framed. Incoming request bodies that carry a frame
  are unwrapped before the handler runs; a frame that fails
  authentication is delivered to the handler unchanged (with a
  stderr warning), never a 400. Plaintext requests from
  non-ninja clients still work — their replies are framed.
- **http / request / backend clients**: request bodies are framed
  before sending; framed response bodies are unwrapped (on
  authentication failure the framed text is passed through with a
  warning, exactly like the helpers).
- **Sockets**: whole messages passed to send/receive are
  framed/unwrapped (TCP messages are expected to arrive in one
  read, as with the plain socket API).
- **Files**: io `write_file`/`read_file` encrypt the whole file;
  filesys `write_file` appends one frame per call and `read_text`
  unwraps frame-per-line (so a `write_file_newline` newline is not
  preserved inside framed chunks). A file that cannot be unwrapped
  reads back as its framed text (with a warning).

**Never-fail policy.** No ninja_crypt operation terminates the
program: activation toggles are idempotent, helpers are identity
functions while inactive, and every authentication problem is a
stderr warning plus passthrough. Trade-off, plainly: a frame with
the wrong key reaches your code as framed text instead of an error,
so code that cannot decrypt should check for the `NINJA1:` prefix
(or the warning) if it needs the guarantee. Compile-time rules are
unchanged: the markers only work directly in `stack->main()`, and
the helpers still need the mod.

Honest limits: this protects data in transit and at rest. It does
not hide plaintext from anyone who can inspect the running process
(the key is in RAM by design), and it does not encrypt HTTP
headers, status lines, stdout/stderr, or traffic sent outside these
APIs. A passphrase written in source is only as secret as the
source. Think "encrypted traffic", not "unhackable".

### 10.37 Polyglot — cross-language calls, shared data, one project

Requires `rolang::import::<polyglot>` (alias: `Polyglot`). The code
mod (§10.16) *executes* foreign blocks; polyglot *calls into* them:
a snippet defines one function, `polyglot_fn`, RoLang passes it a
JSON arguments string, and the snippet's JSON answer comes back as a
`Result[string,state]` — the same value in the interpreter and in
compiled binaries. Snippets are ordinary `code` values (capture them
with `start_coding("text") { ... }` + `end_code()` so nothing runs
yet, or build them as strings):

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
if r.ok { prt_("sum={}", r.value); }   // sum={"sum": 42}
```

Builtins (all need the import; wrong counts/types are compile errors):

- `polyglot_call(lang: string, snippet: code, argsJson: string) ->
  Result[string,state]` — runs the snippet once and returns its
  stdout (trailing newlines stripped) as the ok string value.
- `polyglot_build(lang: string, snippet: code) -> Result[bool,state]`
  — pre-compiles/pre-checks the snippet (the one build system:
  compiled languages are built once per unique source+driver and
  cached by content hash in the code mod's cache, shared by both
  engines; scripts are syntax-checked).
- `shared_set(ns: string, key: string, json: string) -> bool`,
  `shared_get(ns, key) -> string` (the stored JSON text, `""` when
  missing), `shared_has(ns, key) -> bool`,
  `shared_delete(ns, key) -> bool` — the shared store (below).
  `shared_set` returns `false` for empty/invalid JSON text or a
  namespace/key containing a tab or newline.
- `set_polyglot_trace(on: bool) -> void` — the one debugger: while
  on, every build/call writes one deterministic line to stderr,
  `[polyglot] call <lang>: <argsJson> -> ok` (or `-> error[state]`),
  `[polyglot] build <lang> -> ok`.
- `polyglot_helpers(lang: string) -> string` — the shared-store
  helper source RoLang injects for that language (`""` when the
  language has none), for inspection or pasting into real files.

The `polyglot_fn` contract per language (the driver is generated;
the snippet never writes `main`):

- `python` (also `py`/`python3`): `def polyglot_fn(args): ...` —
  `args` is the parsed JSON value; the return value is
  JSON-serialized back. Echo/raise freely — helpers below are
  already in scope.
- `node` (also `js`/`javascript`): `function polyglot_fn(args) {...}`
  — same JSON-in/JSON-out contract as Python.
- `golang` (also `go`): a whole `package main` file defining
  `func polyglot_fn(args string) (string, error)` — `args` is the raw
  JSON text; return the raw JSON answer text (or a non-nil error).
- `rust` (also `rs`): `fn polyglot_fn(args: &str) ->
  Result<String, String>` — raw JSON text in, raw JSON text out.
- `c`: `const char *polyglot_fn(const char *args, char *errbuf,
  size_t errcap)` — return a static answer string, or `NULL` with a
  message in `errbuf`.
- `c++` (also `cpp`): `std::string polyglot_fn(const
  std::string &args)` — may throw; the what() becomes the error.
- Any other script language with a runner (`ruby`, `lua`, `bash`,
  `perl`, …): the generic protocol — the snippet is a complete
  program that reads the args JSON on stdin and writes its JSON
  answer on stdout. `polyglot_build` then only checks the runner
  exists.

**Shared data / unified memory.** The store is one UTF-8 file, one
record per line: `<namespace>\t<key>\t<single-line JSON>`. Its path
is `$ROLANG_POLYGLOT_STORE` (alias `$ROLANG_SHARED_STORE`), else
`$XDG_CACHE_HOME/rolang_polyglot/shared.tsv` (default
`~/.cache/rolang_polyglot/shared.tsv`). RoLang and snippet code read
and write the *same* file, so Python can create data that Go, Rust,
C++ or Node read back in the same run (and across runs). Generated
helpers are injected into every driver snippet: Python/Node get
`shared_set/shared_get/shared_has/shared_delete` (parsed JSON
values; Node names are the same), Go gets
`polySharedSet/polySharedGet/polySharedHas/polySharedDelete` (raw
JSON text), Rust and C/C++ get the `poly_shared_*` equivalents.
Concurrent writers are not locked — calls are sequential by design;
serialize multi-process sharing yourself.

**Unified errors.** Every failure — missing toolchain, compile
error, snippet exception/panic/throw, nonzero exit — is
`error[state]` with one message shape, `<lang>: <detail>`, where
detail is the snippet's own `polyglot_error:` line when present,
else the first stderr line, else `exited with <n>`. The `?`
operator propagates it like any other `Result[_,state]`.

**One project.** A RoLang program already organizes all of this:
snippet-capturing functions (`-> code`) sit beside RoLang functions,
`polyglot_build` warms the cache once at startup, and calls slot
into ordinary control flow. Honest limits: arguments and answers are
JSON *text* (no zero-copy memory sharing — the store file is the
controlled sharing mechanism), each call is a fresh subprocess (no
resident foreign runtimes), and `java`/`c#` snippets are not
supported yet (they report `error[state]`).

### 10.38 Extra stdlib imports — crypto, encoding, random, path, os, env, csv, log, test, bytes, url, process, datetime

Thirteen imports added in 1.12.2, each enabling a small group of
builtins. The semantics are identical in the interpreter and in
compiled binaries; the implementations shell out to `openssl`,
`python3`, `date`, and core utilities where those are available.

- `crypto` (alias `encryption`): `crypto_sha256(s)`, `crypto_sha512(s)`,
  `crypto_md5(s)`, `crypto_sha1(s)` — lowercase hex digests;
  `crypto_hmac_sha256(key, data)` — hex HMAC-SHA256;
  `crypto_encrypt(data, key)` / `crypto_decrypt(data, key)` —
  AES-256-CBC with PBKDF2 and a random salt, base64 text out and in;
  `crypto_generate_key()` — a fresh base64 key;
  `crypto_random_bytes(n)` — `2n` hex chars (`n` defaults to 32);
  `crypto_random_token()` — a URL-safe random token;
  `crypto_password_hash(pw)` — `salt$hexdigest` text;
  `crypto_password_verify(pw, hash) -> bool`.
- `encoding` (alias `base64`): `base64_encode(s)`, `base64_decode(s)`,
  `hex_encode(s)`, `hex_decode(s)` — all `string -> string`.
- `random` (alias `rand`): `random_int(a, b)` — an integer in
  `[a, b]` inclusive (defaults 0 and 100); `random_float()` — a
  float in `[0, 1]`; `random_uuid()` / `uuid_v4()` — a random UUID.
- `path`: `path_join(a, b)` joins with `/`; `path_base(p)` is the
  final component; `path_dir(p)` is everything before the final
  `/` (`.` when there is none); `path_ext(p)` is the final `.`
  suffix including the dot, or `""`.
- `os`: `os_cwd()` — the current working directory;
  `os_platform()` — the platform name (`"linux"`).
- `env`: `env_get(k)` — the variable's value, or `""` when unset;
  `env_set(k, v)` sets it for the rest of the process.
- `csv`: `csv_parse_line(s)` turns a comma-separated line into
  newline-separated fields; `csv_join(s)` turns newline-separated
  fields back into one comma-separated line. No quoting is
  processed — fields containing commas or newlines are not supported.
- `log`: `log_info(msg)`, `log_warn(msg)`, `log_error(msg)` write
  `[INFO]`/`[WARN]`/`[ERROR]` plus the message to stderr.
- `test`: `assert_true(cond[, msg])` and `assert_eq(a, b)` return
  `true` when the check holds and otherwise print the failure to
  stderr and exit with code 1 (`assert_eq` compares strings as
  strings, otherwise numerically — floats if either side is a float,
  otherwise integers).
- `bytes`: `bytes_len(s)` — the byte length of a string.
- `url`: `url_encode(s)` percent-encodes; `url_decode(s)` reverses it.
- `process`: `process_run(cmd)` runs `cmd` through `bash -lc` and
  returns its captured stdout (stderr discarded);
  `process_exit(code)` exits immediately with `code` (default 0).
- `datetime`: `now_iso()` / `datetime_now()` — local time as
  `YYYY-MM-DD HH:MM:SS`; `timestamp_ms()` / `datetime_ts()` — the
  Unix epoch time in milliseconds.

`rolang::import::<math>` is also accepted as a no-op: the math
builtins (`sqrt`, `pow`, `floor`, `ceil`, `abs`, `min`, `max`) are
core and need no import.

## 11. Static checking (`rolang check`)

`rolang check` parses the program and statically verifies, before
anything runs: import usage, undefined variables/functions/classes/
fields/methods, argument counts and types, mutability (variables and
fields), `break`/`continue`/`return` placement, loop conditions,
range bounds, literal `prt_` format counts, constructor arity/types,
array element homogeneity, index types, `.len`/`push`/`pop` and
for-in usage, `Result` construction/assignability and `?`
propagation rules (operand and enclosing-function checks), io
builtin signatures, and return coverage. The same checks run before
`rolang run`, so a
program that passes `check` cannot fail later for any of these
reasons. Compile-time type errors exit with code 4; other compile
errors exit 1.

**Diagnostics (0.9, A6).** Errors print as
`file:line:column: error: message` followed by the offending source
line with a caret span (columns count codepoints). Undefined
variables/functions/fields/methods may include a
`= help: did you mean '...'?` suggestion (Levenshtein over visible
names). `rolang check <file> --json` instead prints one JSON object
on stdout — `{"file","line","column","code","message"[,"suggestion"]}`
on error (exit code as above), or `{"file": "...", "ok": true}` on
success — for editor/LSP consumption. Settings: the legacy
`file:line:` form is used when no column is known.

Runtime backstops remain for value-dependent failures: division by
zero with a non-literal divisor, `prt_` formats built from variables,
and the call-depth cap.

## 12. Implementation notes (non-normative)

The reference implementation is a tree-walking interpreter in C11
(`src/rolang.c`). Objects and arrays are heap allocations shared by
alias and **reference counted** (0.6): each owning `Value` holds one
reference; assignment retains, scope exit / reassignment / element
overwrite releases, and reaching zero frees (cascading into fields
and elements). Memory use is therefore bounded by *live* data, not
by total allocations. Known limitations: (1) reference **cycles**
(an object/array/enum reachable from itself, including
self-recursive let-lambdas whose environment captures
themselves) are not collected and leak until exit; (2) in
compiled code, a few nested temporaries still leak until exit
(fresh values consumed only for truthiness, e.g. `if f() { }`).
Strings, enums, and `Result`s are otherwise fully
reference counted in both engines: compiled strings are
refcounted boxes (literals are interned immortals), payloads
retained on alias stores and released at block scope exit as
well as function exit, discarded temporaries at statement,
call-argument, `prt_`-argument, string-concat/comparison, and
equality boundaries are released, and enum payloads that are
`Result`s compare structurally (ok/kind/message, then payload
identity for objects, arrays, enums, and closures).
The interpreter caps call depth at 1000; compiled programs carry
the same counter guard.

**Native compilation** (`rolang compile file.ro -o prog`, v0.5):
the checked AST is transpiled to C11 (`src/emit.c`) and linked with
`cc`. Scalars map to `int64_t`/`double`/`_Bool`/`char*`; arrays and
objects are heap structs (shared/aliased, as in the interpreter);
`Result[T,K]` are by-value structs; formatting (`prt_`), division
traps, index bounds, and error exit codes reproduce the
interpreter's behavior exactly, as does `defer` (heap defer
contexts + per-function cleanup labels) and `?` propagation.
Arguments are pre-evaluated left-to-right to match the interpreter.
`--emit-c <file.c>` writes only the C source; `--keep-c <file.c>`
keeps it after a successful build; `--cc <compiler>` selects the
C compiler (default `cc`); `-O0|-O1|-O2|-O3|-Os|-Oz` (default `-O2`),
`-g`, and `--cflags "<flags>"` pass through to the C compiler.
Temporary C files go under `$TMPDIR` (default `/tmp`) and output
paths are shell-quoted. The compiler itself builds with a plain
C11 `cc` (the emitter's in-memory streams fall back to `tmpfile`
on platforms without `open_memstream`); generated C needs only
POSIX.1-2008 (`getline`) plus GNU statement expressions, which both
gcc and clang provide. The test suite compiles every example
and diffs native output against interpreted output, and since 0.9
also runs a seeded random-program parity fuzzer
(`tests/fuzz_parity.py`: `check` + run + compile + exec, diffing
stdout/stderr/exit codes). Mixed signed/unsigned comparisons
convert both operands to the promoted type before comparing
(unsigned wins width ties), in both engines.

**Formatting** (`rolang fmt [--check|--stdout] file.ro`): a
token-stream formatter — 4 spaces per brace level, block closings in the
close-pair staircase (the first `}` sits two spaces deeper than the
second, each on its own line; one-line blocks such as
`build-> get(self) { return self.x; }` stay intact), normalized
spacing around operators/commas/colons (generic `Box<T>` and
`build->`/`stack->` kept tight, lambda bars tight inside), trailing
`//` comments aligned within consecutive-line groups, blank runs
collapsed to one line, and unbalanced braces are an error (nothing
is written). Strings, char literals, and comment contents are
preserved byte-for-byte, and original line breaks are kept
(continuation lines take their block's indent). A tree-sitter
grammar lives in `editor/tree-sitter/` (validated against every
example).

**REPL** (`rolang repl`, §D): chunks are parsed, merged into one
persistent program, fully validated, and only their new top-level
statements execute in the persistent global scope; bare expressions
echo their value. Errors are trapped and reported without exiting
(declarations from a failed chunk are rolled back by count; module
imports are rejected). `prt_` is pre-imported. Interactive sessions
get raw-mode line editing with persistent history
(`$ROLANG_HISTORY`/`~/.rolang_history`), Ctrl-C both cancels the
current chunk and interrupts running code, and dot-commands
`.vars` (globals with values), `.defs` (declared names), `.type
<expr>`, `.clear` (reset state), `.help`, and `.quit`.

**LSP** (`rolang lsp`, §D): JSON-RPC over stdio with `initialize`,
`shutdown`/`exit`, incremental-sync `didOpen`/`didChange`/`didClose`
(multiple documents; range edits applied in order), `hover` showing
the defining line of functions/classes/enums/interfaces/lets, and
`publishDiagnostics` carrying the checker's collected errors (it
recovers per statement/function body and reports many at once,
sorted by position, or an empty list when clean) with UTF-16
ranges. Module imports in a document produce a diagnostic.

See `README.md` for building, running, and the roadmap beyond this
specification.
