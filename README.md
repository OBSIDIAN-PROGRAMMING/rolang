# ![RoLang icon](assets/rolang.svg) RoLang

A tiny programming language **built in C**, mixing the best syntax of
**C, Rust and Go** — with just **forty-two imports** in the whole language:

```ro
rolang::import::<quickprt>  // enables prt_ printing
rolang::import::<errors>    // enables eprt_<kind>? and Result/?
rolang::import::<io>        // enables readln/read_file/write_file/parse_*
rolang::import::<linux>     // enables ex_cmd/ex_lang (run commands and code files)
rolang::import::<CLI>       // enables cli/command/flag/option/argument blocks
rolang::import::<GUI>       // enables window/label/button/entry/checkbox blocks
rolang::import::<socket>    // enables set_client/set_server blocks and hostname()
rolang::import::<filesys>   // enables create_file/write_file/write_file_newline and friends
rolang::import::<ai>        // enables ask/stream/embed/similarity AI statements
rolang::import::<sql>       // enables open_database/create table/insert/select... statements
rolang::import::<systemproc> // enables exit with/arguments/platform/run command and friends
rolang::import::<hashit>     // enables hash/start hash/add to/hex of/digest of statements
rolang::import::<json>       // enables to json/from json/read json file/write json file statements
rolang::import::<thread/multiproc/asyncio> // enables start thread/process/task, locks, queues, shared counters
rolang::import::<time>       // enables now/monotonic/performance counter/format time statements
rolang::import::<wifi>       // enables name_and_start_wifi(name) — this machine's own Wi-Fi hotspot
rolang::import::<blues>      // enables name_and_start_blues(name) — this machine's own Bluetooth
rolang::import::<regex>      // enables regex_match/regex_find/regex_groups (POSIX ERE)
rolang::import::<compress>   // enables compressed/decompressed (zlib, base64 text)
rolang::import::<http>       // enables http_get/http_post/http_status (libcurl)
rolang::import::<request>    // enables request get/post/... statements, request_get/make_session and response values (Python requests)
rolang::import::<netty>      // enables network_interfaces/resolve/cidr_*/capture_* and netty statements (interfaces, subnets, DNS, pcaps)
rolang::import::<data_file_system> // enables load table/make table/summarize/chart statements (tables, stats, models)
rolang::import::<uuid>       // enables make_uuid()
rolang::import::<map>        // enables make_map/map_put/map_get/map_keys and friends
rolang::import::<backend>    // enables REST servers + microservice clients: create_backend/on_get/listen_on/request_*/reply_*
rolang::import::<catch_error> // enables catch_error(main); ... end_catch(main); (report every error before running)
rolang::import::<nmap>       // enables map_string{"nmap", ...} command maps (nmap.output runs the scan)
rolang::import::<polyglot>   // enables polyglot_call/polyglot_build + shared_* (call Python/Go/Rust/C/C++/Node, share data)
rolang::import::<crypto>    // enables crypto_sha256/crypto_hmac_sha256/crypto_encrypt/crypto_password_hash and friends (openssl)
rolang::import::<encoding>  // enables base64_encode/base64_decode/hex_encode/hex_decode (base64 is an alias)
rolang::import::<random>    // enables random_int/random_float/random_uuid (rand is an alias)
rolang::import::<path>      // enables path_join/path_base/path_dir/path_ext
rolang::import::<os>        // enables os_cwd/os_platform
rolang::import::<env>       // enables env_get/env_set
rolang::import::<csv>       // enables csv_parse_line/csv_join
rolang::import::<log>       // enables log_info/log_warn/log_error (to stderr)
rolang::import::<test>      // enables assert_true/assert_eq
rolang::import::<bytes>     // enables bytes_len
rolang::import::<url>       // enables url_encode/url_decode
rolang::import::<process>   // enables process_run/process_exit
rolang::import::<datetime>  // enables now_iso/datetime_now and timestamp_ms/datetime_ts
```

`quickprt` enables formatted printing with the `prt_` builtins, and
`errors` enables categorized error printing (see `examples/errors.ro`).
Trying to import anything else is an error. The full definition of the
language is [`SPEC.md`](SPEC.md), and
[`documentation/The_RoLang_Book.md`](documentation/The_RoLang_Book.md)
is an illustrated book that teaches the whole language from the
runnable programs in [`examples/`](examples/) — start there.

```ro
rolang::import::<quickprt>

stack->main() {
    let name := "world";     // Go-style := , inferred + mutable
    let mut count: i64 = 0;  // Rust-style let mut with a type
    count += 2;              // C-style compound assignment

    prt_("Hello, {}!", name);
    prt_("count = {}", count);
    prt_("pi = {:.2}", 3.14159265);
  }
```

Output:

```
Hello, world!
count = 2
pi = 3.14
```

## Build and run

```sh
curl -fsSL https://raw.githubusercontent.com/Rolang-Programmimg/rolang/main/install.sh | sh
# ...or build from source:
make                # builds ./rolang from src/rolang.c (C11, one file)
make install        # installs to ~/.local/bin/rolang (no sudo needed)
make test           # runs the test suite

rolang run hello.ro # run a program
rolang hello.ro     # shorthand
rolang check hello.ro     # parse + static type check (nothing runs)
rolang debug hello.ro     # run under the RoStudio debugger adapter
rolang fmt hello.ro       # re-indent (see Formatting below)
rolang preview site.ro    # build a web_dev page file (site.html)
rolang init myapp   # create myapp.ro with a hello-world program
rolang --version
```

## The syntax mix

| RoLang                                       | From | Notes                                             |
|----------------------------------------------|------|---------------------------------------------------|
| `let x: i64 = 1;`                            | Rust | immutable by default                              |
| `let mut x: i64 = 0;` / `x = 2;`             | Rust | `mut` makes a variable assignable                 |
| `build-> add(a: i64, b: i64) -> i64 { ... }` | RoLang | defines a function (there is no `fn` keyword)     |
| `stack->main() { ... }`                      | RoLang | the entry point; `stack->` only works with `main`  |
| typed params, `->` return type               | Rust | used after `build-> name(...)`                     |
| `for i in 0..10 { }`, `for i in 0..=10 { }`  | Rust | ranges; the loop variable is immutable            |
| `{}` `{:.2}` `{:x}` placeholders              | Rust | used by `prt_`                                    |
| `prt_("...", args);` / `prt(...)`             | RoLang | formatted printing; `prt_` adds a newline, `prt` doesn't |
| `eprt_<kind>("...", args);`                   | RoLang | warning: `error[<kind>]: ...` to stderr, keeps going (needs `errors` import) |
| `eprt_<kind>?("...", args);`                  | RoLang | fatal: same line, then exit with the kind's code |
| `class Point { x: i64; ... }`                 | RoLang | declares a class's fields (data)                |
| `build->class Point { build-> m(self) { ... } }`     | RoLang | adds methods to a class (Rust `impl`, renamed)  |
| `Point(3, 4)`, `Point.new(3, 4)`, `p.x`, `p.m()` | RoLang | construct, read a field, call a method          |
| `[1, 2, 3]`, `xs[i]`, `xs.len`, `xs.push(v)`  | RoLang | dynamic arrays `[T]`; index, length, push/pop   |
| `for x in xs { ... }`, `s[i]`, `s.len`        | RoLang | iterate arrays/strings; string index → `char`   |
| `x := 42;`                                   | Go   | short declaration: inferred type, mutable         |
| `defer cleanup("x");`                        | Go   | runs at function exit, LIFO; args evaluated now   |
| `for i := 0; i < 3; i++ { }`                 | Go/C | init; condition; post                             |
| `for cond { }`                               | Go   | condition-only loop (like `while`)                |
| `string`, `//` and block comments            | Go/C |                                                   |
| `;`, `++` `--`, `+=` `-=`, C precedence      | C    | semicolons are required                           |
| `stack->main() -> i64 { return 3; }`         | C    | the return value becomes the process exit code    |
| `'a'` char literals, `1_000_000`             | C/Rust | underscores in numbers are ignored              |

New to RoLang? Start with the **[crash course](GUIDE.md)** — 14 short
lessons with runnable code. For practice, [`study/`](study/) is a complete
project (`rolang.toml` + `main.ro` + `lib.ro` module) exercising every
feature in one program — run it interpreted, bundled, or compiled:
`rolang run study/main.ro`. A full tour is also in
[`examples/features.ro`](examples/features.ro) and
[`examples/showcase.ro`](examples/showcase.ro), and
[`examples/fib.ro`](examples/fib.ro) shows recursion.

### Rules worth knowing

- **Immutability (Rust rule):** `let x = 1;` cannot be reassigned.
  Use `let mut x`, `x := ...`, or a `mut` parameter:
  `build-> f(mut n: i64) { n++; }`.
- **Imports are required before use:** `prt_` needs
  `rolang::import::<quickprt>`, and `eprt_<kind>` / `eprt_<kind>?` needs
  `rolang::import::<errors>` (a trailing `;` is allowed on import lines,
  and you may import both). Using either without its import is an error
  that shows you the line to add.
  `prt_`, `prt`, `eprt_`, `eprt` and every `eprt_<kind>` are reserved names.
- **Braces are required** for `if` / `else` / `while` / `for` bodies
  (Rust/Go style). Conditions do not need parentheses.
- **Types:** `i8 i16 i32 i64 u8 u16 u32 u64 isize usize int` are all
  i64 at runtime in v0.1, `f32 f64 float` are f64, plus `bool`, `string`
  (`str` also works), `char` and `void` (`unit` too).
  int ↔ float assignment to a *typed* variable converts (C-style);
  every other mismatch is a runtime type error with a line number.
- **`defer`** only takes a call (`defer f(x);`, `defer prt_(...);`).
  Like Go, its arguments are evaluated immediately; the call itself runs
  when the enclosing function returns, in last-in-first-out order.

## prt_ — printing, from the quickprt import

To print, you type `prt_`:

```ro
rolang::import::<quickprt>

prt_("hello world");  // formatted print + newline (the usual one)
prt("no newline: ");  // formatted print, no newline
prt_("{} + {} = {}", 2, 3, 5);
eprt_("to stderr");  // eprt_ / eprt: same two, to stderr
```

`prt_("...")` was previously spelled `quickprt::println(...)` and
`prt(...)` was `quickprt::print(...)`; the old spellings are now errors
that point you at `prt_`. The English-friendly aliases `say(...)`,
`say_(...)`, `print_(...)` and `println(...)` are exactly `prt_`
(with newline — `print` also ends the line, unlike `prt`).

Format placeholders (Rust-style):

| Placeholder | Meaning                                              |
|-------------|------------------------------------------------------|
| `{}`        | default formatting (bool → `true`/`false`, char → the character) |
| `{:.2}`     | floats: 2 decimal places; strings: truncated to 2 chars; ints: min digits |
| `{:x}` `{:X}` `{:b}` `{:o}` | hex / binary / octal integers (chars use their code) |
| `{:#x}`     | alternate form: `0xff`, `0b101`, `0o17`              |
| `{:5}` `{:05}` | width 5, space- or zero-padded (`42` → `   42` / `00042`) |
| `{:8.2}`    | width and precision together                        |
| `{{` `}}`   | a literal `{` / `}`                                  |

Wrong argument counts are errors:

```
$ rolang run bad.ro
bad.ro:4: error: prt_: format string has more placeholders than arguments
```

## errors — error handling, from the errors import

Bring it in with `rolang::import::<errors>`. Error printing starts with
`eprt_`, then the **kind** of error, then an optional `?` attached to the
statement:

```ro
rolang::import::<quickprt>
rolang::import::<errors>

eprt_file("could not open '{}', using defaults", name);  // warning: prints
// error[file]: could not open '...' to stderr, then keeps going
eprt_file? ("could not open '{}'", name);                // fatal: same line,
// then the program exits immediately with code 2
eprt_? ("something broke");                              // fatal general error:
// error[unknown]: something broke, exit code 1
```

Both forms take the same `{}` placeholders as `prt_`. The `?` form is the
fatal one: it exits right away (pending `defer`s do not run). Writing an
unknown kind, e.g. `eprt_bogus?(...)`, is an error listing all kinds.
Two kinds are also used automatically by the runtime itself: dividing by
zero reports `error[divzero]` and exits 3, and a type mismatch reports
`error[type]` and exits 4 (both with their `file:line` location).

All the kinds (`eprt_<kind>`, exit code shown is for the `?` form):

| Kind | Exit | Use it when… |
|------|------|--------------|
| `unknown`  | 1  | a general/catch-all error (`eprt_?` is this kind) |
| `file`     | 2  | a file is missing or cannot be opened/read/written |
| `divzero`  | 3  | division or modulo by zero |
| `type`     | 4  | a value has the wrong type |
| `range`    | 5  | a value is out of range (bad index, negative count…) |
| `parse`    | 6  | text could not be parsed (e.g. not a number) |
| `input`    | 7  | input is unavailable, at EOF, or cancelled |
| `network`  | 8  | a connection or network operation failed |
| `permission` | 9 | the operation is not allowed |
| `state`    | 10 | invalid state or order (e.g. used before it was ready) |
| `assert`   | 11 | an assertion/invariant failed |
| `math`     | 12 | a math domain error (e.g. sqrt of a negative) |
| `memory`   | 13 | out of memory |
| `timeout`  | 14 | an operation took too long |

See [`examples/errors.ro`](examples/errors.ro) for a runnable tour.

## classes & build->class — data and behavior

Like Rust, a class is declared in two parts: `class` holds the **fields**
(the data), and `build->class` — RoLang's word for Rust's `impl` — holds the
**methods** (the behavior):

```ro
class Point {
    x: i64;
    y: i64;
  }

build->class Point {
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
  }
```

- **Construction:** `Point(3, 4)` — positional, in field-declaration
  order — or the Rust-style `Point.new(3, 4)`. Argument types are checked
  against the field types.
- **Fields:** `p.x` reads a field. A field declared `mut x: i64;` can be
  assigned (`p.x = 9;`, `p.x += 1;`, `p.x++;`); a plain field is immutable
  and assigning it is an error — unless the assignment happens in a
  `mut self` method, which may assign any field of its own object.
- **Methods:** inside a `build->class` block, `build-> name(self, ...)` — `self`
  is the object the method was called on (write `mut self` for the
  mutating kind; `self` may also be omitted entirely, it is still there).
  Call with `p.dist2()`. Methods can call other methods (`self.other()`),
  recurse, and return objects.
- **Field/method types:** a field or parameter can be typed with a class
  name (`a: Point`), and values must match that class.
- **Objects are reference-like in v1:** `let p2 := p;` aliases the same
  object (mutations through one name are visible through the other), and
  `==`/`!=` on objects compare identity. Inheritance (`class Dog : Animal`),
  `super` calls, and conformance-checked interfaces are part of 1.0.

Methods in a `class` block, or fields in a `build->class` block, are errors that
point you to the right block. See [`examples/classes.ro`](examples/classes.ro).

## Arrays & strings

Arrays are dynamic `[T]` values (any length, typed elements, checked
statically — heterogeneous literals like `[1, "two"]` are compile
errors):

```ro
let scores := [10, 42, 7];     // inferred [i64]
let floats: [f64] = [1, 2.5];  // declared: elements convert to f64
scores.push(99);               // append (scores is mutable via :=)
prt_("{} len={} max={} last={}", scores, scores.len, scores[0], scores.pop());

for x in scores {  // iterate values
    prt_("{} ", x);
  }
```

- `xs[i]` indexes (bounds-checked: out of bounds is `error[range]`,
  exit 5), `xs.len` / `xs.len()` measures, `push`/`pop` mutate.
  Element assignment needs a mutable array variable.
- Arrays are reference-like (like objects): assignment aliases.
- Strings support `.len`, `[index]` → `char`, `+`, comparisons, and
  `for ch in s` iteration. Strings are immutable.
- `prt_` prints whole arrays/objects: `[1, 2, 3]`,
  `Point{x: 3, y: 4}`.

See [`examples/arrays.ro`](examples/arrays.ro).

## io & Result — files, input, and error propagation

```ro
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>

build-> config_len(path: string) -> Result[i64, file] {
    let content := read_file(path)?;  // ? propagates file errors out
    return ok(content.len);
  }

stack->main() -> Result[i64, file] {
    prt("path? ");
    let r := config_len(readln());
    if r.ok {
        return ok(r.value);
      }
    return r;  // main prints error[file]: ..., exits 2
  }
```

- **io builtins** (import `io`): `readln() -> string`,
  `read_file(path) -> Result[string, file]`,
  `write_file(path, content) -> Result[void, file]`,
  `file_exists(path) -> bool`, `parse_i64(s) -> Result[i64, parse]`,
  `parse_f64(s) -> Result[f64, parse]`.
- **`Result[T, K]`** (import `errors`): build with `ok(v)` /
  `err_<kind>("msg")`; inspect `r.ok`, `r.kind`, `r.message`,
  `r.value`, `r.unwrap()`.
- **`expr?`** unwraps a Result; on error it returns that error from
  the enclosing function (defers still run). The function must
  declare `-> Result[T, K]` with a matching kind — checked statically.
- **`stack->main() -> Result[T, K]`:** an error return prints
  `error[<kind>]: ...` and exits with the kind's code; an ok `i64`
  becomes the exit code.

See [`examples/io.ro`](examples/io.ro) (try: `echo 21 | rolang run examples/io.ro`).

With `rolang::import::<linux>` you can also run linux commands and
code files of any language: `ex_cmd=["ls", "-l"];`,
`ex_lang({./main.go});`, and `ex_cmd_&_lang=["echo", "hi", "{./x.py}"];`
to run a command and a file one after another — see
[`examples/linux.ro`](examples/linux.ro).

And with `rolang::import::<CLI>` you build whole command-line tools
in English-like syntax — `cli "deploy" { command "push" { flag
"force" ... } }` with generated help, options, and arguments — see
[`examples/cli.ro`](examples/cli.ro).

And with `rolang::import::<GUI>` you open real windows the same way —
`window "Counter" { label "Count is 0" as status button "Increment"
{ status = "clicked"; } }` with entries, checkboxes, and `close;` —
see [`examples/gui.ro`](examples/gui.ro).

And with `rolang::import::<socket>` you write TCP/UDP clients and
servers in English-like blocks — `set_client("127.0.0.1:9000") {
connect; send "hello"; receive as reply; close; }` — see
[`examples/socket.ro`](examples/socket.ro).

And with `rolang::import::<filesys>` you handle files in English —
`create_file("notes.txt");` then `write_file("hello");` /
`write_file_newline("world");`, plus read/list/copy/move/delete,
folders and cwd — see [`examples/filesys.ro`](examples/filesys.ro).

And with `rolang::import::<ai>` you build AI apps, AI CLIs and AI
GUIs against a local model in plain English — `ask "…" as reply;`,
`stream`, `embed`, `similarity between … and …`, `set system`,
`status` — see [`examples/ai.ro`](examples/ai.ro),
[`examples/ai_cli.ro`](examples/ai_cli.ro) and
[`examples/ai_gui.ro`](examples/ai_gui.ro).

And with `rolang::import::<sql>` you build SQLite databases in
English — `open_database("app.db");`, `create table users (...);`,
`insert into users (name, age) values ("Ada", 36);`,
`select name, age from users where age > 21 { ... }` — see
[`examples/sql.ro`](examples/sql.ro).

And with `rolang::import::<systemproc>` you get Python's `os`/`sys`/
`platform` in English — `platform as p;`, `arguments as args;`,
`run command "…" as code;`, `exit with 3;`, path helpers and more —
see [`examples/systemproc.ro`](examples/systemproc.ro).

And with `rolang::import::<hashit>` you hash in English —
`hash "sha256" of "hello" as h;`, incremental `start hash` /
`add to` / `hex of`, `digest of`, `copy hash`, and PBKDF2/scrypt
key derivation — see [`examples/hashit.ro`](examples/hashit.ro).

And with `rolang::import::<json>` you read and write JSON in
English — `from json "{...}" as data;`, `data.name`,
`to pretty json data as text;`, `read json file "x.json" as d;` —
see [`examples/json.ro`](examples/json.ro).

And with `rolang::import::<thread/multiproc/asyncio>` Python's
threading, multiprocessing and asyncio arrive as one import —
`start thread f(x) as job;`, `start process`, `start task`,
`result of`, `await`, `gather jobs`, `run f in parallel process
over xs as ys;`, plus shared counters, locks, events, semaphores,
conditions, barriers and queues — see
[`examples/concurrency.ro`](examples/concurrency.ro).

And with `rolang::import::<time>` you tell time in English —
`now as t;`, `monotonic in nanoseconds as ns;`,
`format time "%Y-%m-%d" from t as d;`, `year of t as y;`,
`sleep for 200 milliseconds;` — see
[`examples/time.ro`](examples/time.ro).

And with `rolang::import::<request>` you fetch the web like
Python's `requests`, in English — `request get "https://..."`
`with param "page" "2"` `with header "Accept" "application/json"`
`with timeout 10 as reply;`, `request post "..." with json "..." as r;`,
plus typed calls (`request_get(url)`, `make_session()` with
`session_header`/`session_timeout`/`session_get`) returning a
`response` value you read with `r.status_code`, `r.ok`, `r.text`,
`r.url`, `r.json()` and `r.header("Content-Type")` — see
[`examples/request.ro`](examples/request.ro).

And with `rolang::import::<netty>` you get the whole networking
toolkit in one import, read-only and in English: interfaces
(`network_interfaces()`, `interface_addresses("wlan0")`), address
and subnet math (`ip_is_private("10.0.0.1")`,
`cidr_network("192.168.1.77/24")`, `in_subnet(ip, "10.0.0.0/8")`),
name resolution and probes (`resolve("localhost")`,
`port_open("127.0.0.1", 8080)`, `can_connect(host, port, 1)`) and
packet-capture summaries without Wireshark (`capture_packets("t.pcap")`,
`capture_protocols("t.pcap")`) — plus English statements like
`netty resolve "localhost" as addrs;`,
`netty in subnet "10.1.2.3" inside "10.0.0.0/8" as tenish;` and
`netty open ports on "127.0.0.1" 8000..8100 as open;` — see
[`examples/netty.ro`](examples/netty.ro).

Mods are broader than imports: `rolang::mod::<esp32>`,
`rolang::mod::<arduino>` and `rolang::mod::<raspberrypi>` bring in
device blocks for programming those boards in English — pins, PWM,
analog/touch/temperature sensors, serial, I2C/SPI, WiFi, Bluetooth,
timers, deep sleep — and `rolang::mod::<code>` lets you embed real
code in any language inside a RoLang function with
`start_coding("python") { … }` / `end_code();` (exactly eight mods
exist now — the eighth, `ninja_crypt`, encrypts program traffic and
files while active; Python, C, C++, C#, Go, Rust, Ruby, Lua, Node,
Bash, Java and more run, html/css/javascript are captured) — see
[`examples/esp32.ro`](examples/esp32.ro),
[`examples/arduino.ro`](examples/arduino.ro) and
[`examples/raspberrypi.ro`](examples/raspberrypi.ro).

And with `rolang::mod::<flipper>` you program Flipper Zero and
Flipper One in the same English style — `flipper { listen for
subghz signal as sig; ... }` for radio/RFID/NFC/infrared/iButton/
USB/BLE research, and `flipper one { ... }` for its Linux
terminal, networking and expansion hardware (simulated on the
host, identical in both engines) — see
[`examples/flipper_zero.ro`](examples/flipper_zero.ro) and
[`examples/flipper_one.ro`](examples/flipper_one.ro).

And `rolang::mod::<colorgirl>` brings ready-made ANSI colors and
text styles as string variables — `color_red`, `color_bg_blue`,
`style_bold`, `color_reset`, and the neon form
`color_red::mod::<neon>` — see [`examples/colorgirl.ro`](examples/colorgirl.ro).

And `rolang::mod::<web_dev>` (with `rolang::mod::<code>`) builds web
pages from language blocks: one function per part —
`build-> html() -> code { start_coding("html") { … } end_code(); }`,
likewise `css()` and `javascript()` — bound in `main` by
`build_web_page(html(), css(), javascript())`, which injects the CSS
into a `<style>` block and the JS into `<script>` (wrapping fragments
in a full document) and returns one working page.
`rolang preview site.ro` writes that page to `site.html`; in the
RoStudio IDE the **Web Dev** button opens a live pane that re-renders
the page as you type — see [`examples/web_dev.ro`](examples/web_dev.ro).

## Downloading RoLang

Prebuilt binaries for every release are on the
[Releases page](https://github.com/Rolang-Programmimg/rolang/releases)
— pick your platform, no build needed:

| Platform | File |
|---|---|
| Linux (x86_64) | `rolang-linux-x86_64` |
| macOS (Apple Silicon) | `rolang-macos-arm64` |
| Windows (x86_64) | `rolang-windows-x86_64.exe` |

```sh
# Linux / macOS example:
chmod +x rolang-<platform>
./rolang-<platform> run examples/hello.ro
```

On Windows, put `rolang-windows-x86_64.exe` on your `PATH` as
`rolang.exe`. The Windows build targets MSYS2/MinGW semantics:
core language, tools and the `wifi` import work there; features
built on POSIX processes (`linux` commands, `code` mod foreign
execution, process jobs) degrade to clean failures instead of
crashing. Building from source works the same everywhere:
`make` (MSYS2 + `gcc make` on Windows).

## Wi-Fi and Bluetooth — naming this machine's own radios

The `wifi` and `blues` imports each add one function that names and starts
this machine's own radio. You only supply the name:

```ro
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<quickprt>

stack->main() {
    prt_("wifi={} blues={}",
         name_and_start_wifi("Home Net"),
         name_and_start_blues("My Blues"));
       }
```

Both functions take a `str` name and return `bool`: `true` when the radio
was started under that name, `false` when it could not be (the reason is
printed to stderr). Names with invalid lengths or control characters are
rejected without touching the hardware: a Wi-Fi name (SSID) is 1–32 bytes,
a Bluetooth name is 1–248 bytes.

- **`name_and_start_wifi(name)`** (Linux): deletes any previous
  `rolang-hotspot` connection, creates a NetworkManager Wi-Fi access point
  with your SSID (`mode ap`, shared IPv4), and brings it up. Needs
  NetworkManager, a Wi-Fi adapter with AP mode, and permission to manage
  connections. The hotspot is **open** (no password) — anyone in range can
  join, so only use it on networks you trust. To stop it:
  `nmcli connection down rolang-hotspot`.
- **`name_and_start_blues(name)`** (Linux): powers the adapter on, sets its
  system alias to your name, and turns on discoverable + pairable modes via
  BlueZ (`bluetoothctl`). Needs BlueZ and a Bluetooth adapter. To undo it:
  turn discoverable off in your Bluetooth settings/menu.
- **Passwords chain onto both**: `name_and_start_wifi("Home Net").create_password("password123")`
  restarts the hotspot as WPA2-PSK (`create_password("")` keeps it open),
  and `name_and_start_blues("My Blues").create_password("1234")` validates a
  4-6 digit pairing PIN. Direct forms: `start_wifi_hotspot(name, password)`,
  `stop_wifi_hotspot()`, `wifi_hotspot_active()`,
  `set_bluetooth_discoverable(on)`, `bluetooth_name()`.

Linux is fully supported (shared hotspots also need the `dnsmasq`
package). macOS uses `networksetup` ad-hoc networks and `blueutil`;
Windows uses `netsh wlan` hosted networking where the adapter still
supports it — unsupported paths print why and return `false`.
RoLang's embedded `wifi`/`bluetooth` statements for ESP32-class
targets are separate (see SPEC 10.22). Runnable tour:
[`examples/wifi_blues.ro`](examples/wifi_blues.ro).

## Modules & projects

Programs can span files with module imports (relative to the importing
file; `.ro` is added when missing):

```ro
rolang::import::<./lib>        // pulls in lib.ro
rolang::import::<./util/math>  // subdirectories work too
```

Modules merge into one program (one flat namespace, like C). Only
`pub` items are visible across files:

```ro
// lib.ro
pub let mut counter: i64 = 0;
build-> helper() { /* private to lib.ro */ }
pub build-> greeting() -> string { helper(); return "hi!"; }
```

Using a non-`pub` function/class/global from another file is a
compile error (`function 'secret' is private to ./vlib.ro ...`).
Files load once (diamond imports share), circles are rejected with
the chain shown, and missing files name the path looked for.

```sh
rolang new myapp                 # scaffold: rolang.toml + src/ + README + .gitignore
rolang run myapp                 # run a project (resolves the toml entry)
rolang run                       # inside a project dir: same thing
rolang check myapp               # type-check a project
rolang build myapp               # bundle into myapp/myapp.ro (one runnable file)
rolang build myapp -o out.ro     # ...or a chosen output path
rolang build myapp --stdout      # ...or print the bundle to stdout
rolang build file.ro             # or bundle a single file + its modules
rolang compile myapp -o app      # compile a project to a native binary
make dist                        # (in the rolang repo: source tarball)
```

`rolang.toml` is a minimal manifest (`name`, `version`, `entry`);
`run`/`check`/`compile` accept a project directory (or no argument
inside one) and resolve `entry`. `build` writes a `//!ro`-headed
bundle that `rolang run` executes without the module files. A
GitHub Actions workflow (`.github/workflows/ci.yml`) runs the suite
on Linux, on the forced-tmpfile emitter path, and on macOS. See
[`examples/modules.ro`](examples/modules.ro).

## Native binaries (`rolang compile`)

```sh
rolang compile hello.ro -o hello        # -> ./hello, a real ELF binary
./hello
Hello, world!
count = 2
pi = 3.14
answer in hex = 0xff
padded = 00042

rolang compile hello.ro --emit-c hello.c   # just the C source
rolang compile hello.ro -o hello --keep-c hello.c --cc clang
rolang compile hello.ro -o hello -O3 -g            # optimization + debug info
```

## Formatting (`rolang fmt`)

```sh
rolang fmt hello.ro            # re-indent in place (4 spaces per brace level)
rolang fmt --check hello.ro    # exit 1 if the file is not formatted
rolang fmt --stdout hello.ro   # print the formatted source, don't write
```

`fmt` is a token-stream formatter: it preserves every string, char
literal, and comment exactly (braces inside them don't affect
indentation), normalizes spacing around operators, commas, and
colons, aligns trailing `//` comments within consecutive-line
groups, fixes block indentation including `} else {` lines,
collapses blank-line runs, and refuses unbalanced braces without
writing anything. Original line breaks are kept.

## REPL and LSP

```sh
rolang repl   # persistent globals/functions; bare expressions echo
rolang lsp    # language server over stdio (diagnostics, hover, definition, references, symbols)
```

The REPL (`rolang repl`) keeps one program's state across chunks:
declarations, functions, classes, and globals persist, multi-line
input is collected until braces balance, bare expressions echo their
value, and errors are reported without exiting. Interactive use gets
raw-mode line editing (arrows/home/end, Ctrl-A/E/U/L), persistent
history (`$ROLANG_HISTORY` or `~/.rolang_history`), and Ctrl-C
recovery; dot-commands `.vars`, `.defs`, `.type <expr>`, `.clear`,
`.help`, and `.quit` inspect or reset state. `prt_` is pre-imported;
module imports are not supported there.

The LSP server (`rolang lsp`) speaks JSON-RPC over stdio with
incremental sync (multiple documents, range edits), hover (shows
the defining line for functions/classes/enums/lets), definition,
references, and document symbols (all lexical: strings and comments
are skipped), `initialize`,
`shutdown`/`exit`, and `textDocument/publishDiagnostics` from the
normal checker (many errors at once with UTF-16 ranges; the checker
recovers per statement/function in this mode). Point your editor
at `rolang lsp` as the server command for `*.ro` files:

`compile` runs the full pipeline first (parse → merge modules →
static type check), then transpiles the checked AST to C11
(`src/emit.c`) and invokes your C compiler. Compiled programs match
the interpreter exactly — same output, same `error[<kind>]` lines,
same exit codes — which the test suite verifies for every example.
Features map naturally: classes to structs, `build->class` methods to
free functions taking `self`, arrays to heap structs, `Result`s to
by-value structs, `defer` to heap defer contexts run at every exit
path, and `?` propagation to a goto into the function's cleanup
label. Modules and bundles compile like single files.

## Errors

All compiler/runtime errors carry `file:line` and explain the fix, e.g.
importing something that does not exist:

```
$ cat bad.ro
rolang::import::<fmt>
stack->main() {}
$ rolang run bad.ro
bad.ro:1: error: unknown import 'fmt': supported imports include quickprt, errors, io, linux, CLI, GUI, socket, filesys, ai, sql, systemproc, hashit, json, thread/multiproc/asyncio, time, wifi, blues, regex, compress, http, request, netty, uuid, map, backend, catch_error, nmap, data_file_system, polyglot, crypto, encoding, random, path, os, env, csv, log, test, bytes, url, process, datetime, base64, math (write: rolang::import::<quickprt>, rolang::import::<errors>, rolang::import::<io>, rolang::import::<linux>, rolang::import::<CLI>, rolang::import::<GUI>, rolang::import::<socket>, rolang::import::<filesys>, rolang::import::<ai>, rolang::import::<sql>, rolang::import::<systemproc>, rolang::import::<hashit>, rolang::import::<json>, rolang::import::<thread/multiproc/asyncio>, rolang::import::<time>, rolang::import::<wifi>, rolang::import::<blues>, rolang::import::<regex>, rolang::import::<compress>, rolang::import::<http>, rolang::import::<request>, rolang::import::<netty>, rolang::import::<uuid>, rolang::import::<map>, rolang::import::<backend>, rolang::import::<catch_error>, rolang::import::<nmap>, rolang::import::<data_file_system> and/or rolang::import::<polyglot>)
```

## Neovim support

RoLang comes with a little icon and full editor support in
[`editor/neovim/`](editor/neovim/):

- **Filetype + syntax highlighting** for `*.ro` files
  ([`ftdetect/rolang.vim`](editor/neovim/ftdetect/rolang.vim),
  [`syntax/rolang.vim`](editor/neovim/syntax/rolang.vim)) — keywords
  (including the CLI/GUI blocks), types, the import line, `prt_` calls,
  `{./file.py}` brace paths, and `{}` placeholders inside strings are
  all highlighted.
- **Brace matching** for RoLang's block endings
  ([`ftplugin/rolang.lua`](editor/neovim/ftplugin/rolang.lua)) — `%`
  pairs `{` with the block's `}`. Braces inside strings,
  comments, format placeholders and brace paths are ignored.
- **The RoLang icon** — an orange `R` for `.ro` files via
  [`lua/plugins/rolang.lua`](editor/neovim/lua/plugins/rolang.lua),
  which registers with `mini.icons` (LazyVim's icon plugin, so neo-tree
  and friends show it too). The project/brand icon is
  [`assets/rolang.svg`](assets/rolang.svg).
- **`:RoRun` / `:RoCheck`** commands from
  [`plugin/rolang.lua`](editor/neovim/plugin/rolang.lua) — run or check
  the current `.ro` buffer in a split terminal.
- **Tree-sitter grammar** in [`editor/tree-sitter/`](editor/tree-sitter/)
  (`grammar.js` + highlight queries, validated against every example) —
  point `nvim-treesitter` at that directory for tree-sitter highlighting
  and folding. Regenerate the parser with `tree-sitter generate` there.
- **VS Code extension** in [`editor/vscode/`](editor/vscode/) — TextMate
  grammar, snippets, run/check/format/preview commands, and an LSP client for
  `rolang lsp` (diagnostics, hover, definition, completion, rename).
  Build with `npm install && npm run compile` there, then F5 or
  `vsce package`. (Cursor picks the same extension up.)
- **Emacs mode** in [`editor/emacs/rolang-mode.el`](editor/emacs/rolang-mode.el)
  — keywords, types, and builtins highlighted, `//` and `/* */` comments;
  load it from your init to register `.ro` (and `.rolang`/`.rol`).

Packaging templates live in [`packaging/`](packaging/): an Arch
`PKGBUILD` and a Homebrew formula (checksums are filled in per release).

On this machine they are already installed:

```
~/.config/nvim/ftdetect/rolang.vim
~/.config/nvim/syntax/rolang.vim
~/.config/nvim/ftplugin/rolang.lua        (% matching for { ... })
~/.config/nvim/plugin/rolang.lua          (:RoRun, :RoCheck)
~/.config/nvim/lua/plugins/rolang.lua     (the icon)
```

To install on another machine, copy those files the same way, or
add the `editor/neovim/` directory to your `'runtimepath'`.

## Desktop / Omarchy registration

So the desktop (Omarchy is an XDG/Hyprland desktop — this is the standard
mechanism it uses) knows RoLang is a language, `.ro` files are registered
with a MIME type, an icon, and Neovim as the default handler:

```
~/.local/share/mime/packages/rolang.xml                              (application/x-rolang, *.ro)
~/.local/share/icons/hicolor/scalable/mimetypes/application-x-rolang.svg
~/.local/share/icons/hicolor/scalable/apps/rolang.svg
~/.config/mimeapps.list        application/x-rolang=nvim.desktop
```

After installing those: `update-mime-database ~/.local/share/mime` and
`gtk-update-icon-cache -f ~/.local/share/icons/hicolor`. The source files
live in [`editor/desktop/rolang.xml`](editor/desktop/rolang.xml) and
[`assets/rolang.svg`](assets/rolang.svg).

## How it works

`src/rolang.c` is a single-file C11 implementation:

```
source (.ro) → lexer → tokens → parser → AST → static type checker
                                                → tree-walking interpreter
                                                  └→ prt_ formatter
```

The language is defined by [`SPEC.md`](SPEC.md) (the 1.0 series): grammar,
types, mutability, classes/`build->class`, imports, error kinds/exit codes,
and exactly what `rolang check` guarantees. Since 0.2 the checker runs
before `run` too, so type/mutability/arity/field mistakes are compile
errors (exit 4 for type errors) instead of runtime surprises. Since
0.7 integer widths are real (`i8`…`u64`, `f32`) with wrapping
arithmetic in both engines: `127i8 + 1 == -128`. Since 0.8 strings
are UTF-8 indexed by codepoint (`.len`, `[i]`, iteration, and
`prt_` precision all count codepoints; invalid bytes decode as
U+FFFD).

Build it with `make` (needs only a C compiler and libm). It is also
clean under `-fsanitize=address,undefined` (aside from the AST intentionally
living until process exit, as is normal for a short-lived interpreter).
Since 1.0, inheritance (`class Dog : Animal`, `super` calls) and
interfaces (`interface Speaker { ... }`, conformance-checked) are
part of the language. Since 1.0, closures (`|x: i64| -> i64 { ... }`,
capture-by-value, `(i64) -> i64` function types) are part of the
language. Since 1.0, generics (`build-> first<T>(xs: [T]) -> T`,
`class Box<T> { ... }`, `enum Option<T> { ... }`, `interface
Getter<T> { ... }`, generic methods `build-> m<T>(...)`, bounds
`<T: Getter<i64>>`, and generic lambdas `|<T>|x: T| -> T { ... }`;
inferred or explicit monomorphized instantiations) are part of
the language.
Since 1.0, enums with payload variants and exhaustive
`consultate::(value) { Enum::Variant => { ... } _ => { ... } }`
dispatch are part of the language. Since 0.9 the suite also runs a seeded parity fuzzer
(`tests/fuzz_parity.py`) that generates random programs and requires
interpreter, `check`, and compiled output to agree exactly, and
diagnostics carry columns, source carets, did-you-mean suggestions,
and a `--json` mode on `rolang check`. Every import and mod also has
100 generated checks in `tests/import_sweep.py`, and the whole case
set runs through the RoStudio IDE (`tests/run_rostudio_projects.py
--all`): format, check, and run must match a direct `rolang run`.
Since 0.6, objects and arrays are reference counted in both engines
(cycles leak until exit — see `SPEC.md` §12), and compiled programs
carry the same recursion-depth guard as the interpreter.

## Roadmap

- ~~Spec + static type checker~~ (done in 0.2.0 — see `SPEC.md`)
- ~~Arrays / slices and string indexing~~ (done — see Arrays & strings)
- ~~Modules, projects, and bundling~~ (done in 0.4.0 — see Modules & projects)
- ~~Inheritance and interfaces for classes~~ (done in 1.0 — see GUIDE)
- ~~Closures~~ (done in 1.0 — `|x: i64| -> i64 { ... }`, see GUIDE)
- ~~Generics~~ (done in 1.0 — monomorphized `<T>`, see GUIDE)
- ~~Formatting parity~~ (done in 1.0 — `prt_` specs identical in both
  engines, including diagnostics for dynamic format strings)
- ~~Hardening~~ (done in 1.0 — portable memstream fallback, `compile`
  `-O`/`-g`/`--cflags` flags, `$TMPDIR` temp files, quoted paths,
  `DESTDIR` install)
- ~~Tooling: `rolang fmt` + tree-sitter grammar + REPL + LSP~~ (done
  in 1.0 — see Formatting, REPL/LSP above, and `editor/tree-sitter/`)
- ~~Project infrastructure (§E)~~ (done in 1.0 — project-dir
  resolution for run/check/compile, `build -o/--stdout`, richer
  scaffolds, `make dist`, CI on Linux/macOS/tmpfile-fallback)
~~Semantic LSP resolution~~ (done in 1.0.1 — scope-aware
  definition/references/completion/signature help, cross-file over `pub`
  module declarations)
- ~~Semantic rename across files~~ (done in 1.0.2 — `prepareRename`/`rename`
  resolve scope-aware locals and `pub` top-level declarations over module
  imports, emitting one multi-file WorkspaceEdit)
- Smaller tooling polish next: incremental LSP sync, REPL ergonomics
- ~~A native code generator (compile `.ro` to a standalone binary instead
  of interpreting)~~ (done in 0.5.0 — `rolang compile`, via C transpilation)
~~More imports~~ (done — forty-two imports and eight mods now, each small
  and focused; see above)
- More imports — maybe, later: each new import stays small and focused.
  prt_ may grow more formatting helpers instead.

## License

MIT. See [LICENSE](LICENSE).
