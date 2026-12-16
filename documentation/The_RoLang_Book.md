# The RoLang Book

### Learn RoLang by running it: core syntax, twenty-nine imports, eight mods, and one very large program

*RoLang 1.11.0 — a tiny language built in C, mixing the best syntax of C, Rust and Go.*

![RoLang at a glance: core, imports, mods](images/language-map.svg)

This book teaches RoLang the way RoLang itself works: **run the code**.
Every chapter is built from the runnable programs in
[`../examples/`](../examples) — small snippets you can type, compare
against the full programs, and run yourself. Appendix B reprints
*every* example program in full, so the book and the examples can
never drift apart: if a snippet here teaches it, the whole program
is one `rolang run` away.

**How to read this book**

1. Work through Chapters 1–3 for the core language.
2. Skim Chapter 4's import map, then read the sections for the
   imports you need — each one ends with a tiny program to try.
3. Chapter 5 covers the eight mods (devices, foreign code, colors, web pages and encryption).
4. Chapter 6 walks the megaproject: one program using everything.
5. Chapter 7 shows how RoLang stays fast and honest — the same
   checker guards both engines, and 3,100+ generated checks (100 per
   import and mod) verify they agree.

**Prerequisites** — a terminal. Build RoLang and install it:

```sh
make -C ~/Projects/rolang        # builds ./rolang (single C11 file, src/rolang.c)
make -C ~/Projects/rolang install # installs ~/.local/bin/rolang
rolang --version                 # rolang 1.11.0
```

---

## Chapter 1 — Hello, RoLang

Every RoLang program has one entry point, `stack->main()`. (There
is no `fn` keyword.) Printing needs the `quickprt` import:

```ro
rolang::import::<quickprt>

stack->main() {
    let name := "world";     // Go-style := , type inferred, mutable
    let mut count: i64 = 0;  // Rust-style let mut with a type
    count += 2;              // C-style compound assignment

    prt_("Hello, {}!", name);
    prt_("count = {}", count);
    prt_("pi = {:.2}", 3.14159265);
    prt_("answer in hex = {:#x}", 255);
    prt_("padded = {:05}", 42);
  }
}
```

Run it — interpreted, checked, compiled, formatted:

```sh
rolang run examples/hello.ro     # run now (tree-walking interpreter)
rolang check examples/hello.ro   # static checks only
rolang compile examples/hello.ro -o hello   # native binary (via C)
rolang fmt examples/hello.ro     # re-indent to canonical style
rolang repl                      # poke at expressions interactively
```

Output:

```
Hello, world!
count = 2
pi = 3.14
answer in hex = 0xff
padded = 00042
```

Three habits to learn on day one:

- **Imports go on their own lines at the top.** Using a feature
  without its import is a compile error that prints the line to add.
- **Blocks close with two braces.** RoLang writes block endings as
  `}}` — the first brace indented two spaces past the block, the
  second at the block's own level:

  ```ro
  stack->main() {
      if ready {
          prt_("go");
        }
      }
    }
  ```
- **The checker runs before everything.** `run`, `compile` and
  `check` all type-check first, so a program that checks cannot
  fail later for shape reasons — and the interpreter and the
  compiled binary produce *identical* stdout, stderr and exit code.
  That parity is tested everywhere in this book (Chapter 7).

### Functions

`build->` defines a function; `-> type` after the parameters is the
return type (omit it for `void`, written with no return type):

```ro
build-> square(x: i64) -> i64 {
    return x * x;
  }
}
build-> greet(name: string) {          // no return type = void
    prt_("hello, {}", name);
  }
}
```

Try it: `examples/fib.ro` (recursion), `examples/control.ro`
(`defer`, loop forms, deep recursion).

---

## Chapter 2 — The core language

### Variables and types

```ro
let a: i8 = 127;            // fixed-width integers wrap on overflow
let b: i8 = a + 1;          // -128
let g: u64 = 0xFFFFFFFFFFFFFFFF;
let f: f32 = 0.1;           // f32 rounds through float precision
let mut x: i64 = 17;        // `mut` = assignable later
x += 3; x -= 5; x *= 4; x /= 3; x %= 7; x++; x--;
```

Integer types: `i8 i16 i32 i64 u8 u16 u32 u64 isize usize`, floats
`f32 f64`, plus `bool`, `char` (a Unicode codepoint), `string`,
`void`, and `code` (foreign-code source, Chapter 5). `:=` infers
the type and is mutable; `let` is immutable unless `mut`. See
`examples/core.ro` for wrapping, precedence and truthiness
(`0` and `""` are falsy).

Bitwise operators (integers only, C precedence — `&` binds tighter
than `|`, looser than `==`): `a & b`, `a | b`, `a ^ b`, `~a`,
`a << 2`, `a >> 2`, with compound forms `&=`, `|=`, `^=`. Shift
counts are taken modulo 64. The math builtins need no import:
`sqrt`, `pow`, `floor`, `ceil`, `abs`, `min`, `max` (a user
function of the same name shadows them; the names just can't be
variables). Arrays sort in place with `xs.sort()`, reverse with
`xs.reverse()`, and test membership with `xs.contains(v)`;
strings repeat with `s.repeat(n)`.

### Control flow

```ro
for j := 0; j < 20; j++ {        // C-style loop
    if j == 3 { continue; }
    }
    if j == 7 { break; }
    }
  }
while n > 0 { prt_("while {}", n); n--; }
for i in 0..10 { ... }           // ranges (0..10, 0..=9, a..b)
for x in xs { ... }              // arrays and strings (codepoints)
consultate::(ev) { ... }        // exhaustive enum dispatch (below)
defer cleanup("early");          // Go-style defer, runs LIFO at exit
```

### Strings

Source files may use LF or CRLF line endings and may start
with a UTF-8 BOM (Windows editors) — both just work. Strings
are Unicode-aware: `.len` counts codepoints, indexing
`s[i]` yields a `char`, and slicing is `s[a..b]`, `s[..b]`, `s[a..]`.

```ro
let s := "  Héllo→World  ";
prt_("len={} first={}", s.len, s[0]);
prt_("trim='{}'", s.trim());
prt_("upper={}", "aBc".to_upper());
prt_("contains={}", s.contains("→"));
prt_("replace={}", "a-b-a".replace("-", "+"));
let parts := "one,two,three".split(',');
prt_("joined={}", parts.join(";"));
prt_("concat={}", "con" + "cat");
prt_("ord={} chr={}", ord('A'), chr(937));
```

Methods: `len`, `trim`, `trim_start`, `trim_end`, `to_upper`,
`to_lower`, `contains`, `starts_with`, `ends_with`, `replace`,
`split`. For scanning large texts in place, the byte methods
`byte_len()` (byte length), `byte_at(i)` (byte value at byte
index `i`), `find_byte(needle, from)` (first match at or after
byte `from`, or -1) and `byte_slice(a, b)` work on raw bytes
instead of codepoints; out-of-range use is `error[range]`.
Full tour: `examples/strings.ro`.

### Arrays

`[T]` is a dynamically sized slice type. Array literals infer
their element type; `[unknown]` is refused — annotate it.

```ro
let xs = [1, 2, 3];
xs.push(4);
prt_("len={} last={}", xs.len, xs[xs.len - 1]);
prt_("slice={}", xs[1..3]);
prt_("pop={}", xs.pop());
prt_("joined={}", ["a", "b"].join("-"));
```

### Formatting with `prt_`

`prt_("...", args)` fills `{}` placeholders; `prt` is the same
without the trailing newline, `eprt_` writes to stderr.

```ro
prt_("pi={:.2} exp={}", 3.14159265, 1e3);
prt_("hex={:#x} bin={:08b} oct={:o}", 255, 10, 8);
prt_("pad={:05} wide=[{:6}] left=[{:6}]", 42, 42, -42);
prt_("str={:.3} braces={{{}}}", "hello", "{}");
prt_("arr={} point={}", [1, 2, 3], Point(3, 4));
```

Every spec is in `examples/formats.ro`. A wrong placeholder count
or spec is a *compile-time* error.

### Classes and `build->class`

Data and behavior are declared separately, C++-style:

```ro
class Point {
    x: i64;
    y: i64;
  }
}
class Counter {
    mut value: i64;  // a `mut` field can be assigned later
  }
}
build->class Point {
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
    }
  }
}
let p := Point(3, 4);
prt_("dist2={}", p.dist2());
```

`class` may extend (`class B: A`) and implement interfaces
(`class C: Getter<i64>`); `build->class` methods dispatch virtually.
Construction is `Point(3, 4)` or `Point.new(3, 4)`. See
`examples/classes.ro` and the `Point` at the top of
`examples/arrays.ro`.

### Enums and `consultate::`

```ro
enum Status { Operational, Warning, Offline }
}
enum Event { Hit(i64), Miss, Respawn(string) }
}
let ev := Event::Hit(42);
consultate::(ev) {
    Event::Hit(n) => { prt_("hit {}", n); }}
    Event::Miss => { prt_("miss"); }}
    Event::Respawn(at) => { prt_("respawn {}", at); }}
  }
}
```

`consultate::` is exhaustive: forgetting a variant is a compile
error unless you add a `_` arm. Payloads bind in the arm.
`examples/enums.ro` has the whole tour.

### Closures

```ro
let base := 10;
let add := |x: i64| -> i64 { return x + base; }};
let mut cnt: i64 = 0;
let bump := || -> i64 { cnt += 1; return cnt; }};   // mutable capture cell
let fib := |n: i64| -> i64 {
    if n < 2 { return n; }}
    return fib(n - 1) + fib(n - 2);
  }};
prt_("{} {} {}", add(5), bump(), fib(10));
```

Closures capture by value; a captured variable that the body
assigns is shared through a cell (that's why `bump()` and `cnt`
stay in sync). Function types are written `(i64) -> i64`.
`examples/closures.ro`.

### Generics

```ro
interface Getter<T> { build-> get(self) -> T; }
}
class Box<T>: Getter<T> { mut value: T; }
}
enum Option<T> { Some(T), None }
}
build-> first<T>(xs: [T]) -> T { return xs[0]; }}
build-> id<T>(x: T) -> T { return x; }}
let b := Box(42);
let s: Box<string> = Box("hello");
prt_("{} {} {}", b.get(), s.get(), first(["a", "b"]));
prt_("explicit={}", id<i64>(9));
```

Functions, classes, methods, enums and interfaces can all be
generic; bounds are written `G: Getter<T>`. Instantiation is
inferred from arguments (or given explicitly: `id<i64>(9)`).
`examples/generics.ro`.

---

## Chapter 3 — Modules and projects

A module is just another `.ro` file whose `pub` items are visible
to its importers:

```ro
// modules_lib.ro
pub let mut counter: i64 = 0;
pub build-> greeting(name: string) -> string {
    return "hello, " + name + "!";
  }
}
```

```ro
// main.ro
rolang::import::<./modules_lib>
stack->main() {
    prt_("greeting: {}", greeting("Ada"));
    prt_("counter now {}", counter);
  }
}
```

Private helpers and globals stay inside their file — using them
from outside is a compile error. Bundle a whole project into one
runnable file with `rolang build main.ro`, or scaffold one with
`rolang new myapp` (a `rolang.toml` + `src/` layout). Chapter 6's
megaproject uses a `./report` module exactly like this.
`examples/modules.ro` + `examples/modules_lib.ro`.

---

## Chapter 4 — The twenty-nine imports

![Core, imports and mods](images/language-map.svg)

Each import is one line at the top of the file. Nothing else can
be imported — `rolang::import::<fmt>` is rejected with the full
list. Using a feature without its import tells you the line to add.

### 4.1 `quickprt` — printing

`prt_`, `prt`, `eprt_`, `eprt` (Chapter 2's formatting). No other
printing builtin exists; the old `quickprt::println` is rejected.

### 4.2 `errors` — categorized failures and `Result`

`Result[T, kind]` values carry `ok`, `value`, `kind` and
`message`. `?` propagates an error out of a Result-returning
function; `eprt_<kind>("...")` warns and continues,
`eprt_<kind>?("...")` warns and exits with the kind's code
(file=2, divzero=3, type=4, range=5, parse=6, input=7, network=8,
permission=9, state=10, assert=11, math=12, memory=13, timeout=14).

```ro
rolang::import::<errors>
rolang::import::<io>
rolang::import::<quickprt>

build-> double_it(s: string) -> Result[i64, parse] {
    let n := parse_i64(s)?;
    return ok(n * 2);
  }
}
stack->main() {
    let r := double_it("21");
    if r.ok { prt_("double={}", r.value); }
    }
    let bad := double_it("xyz");
    if bad.ok { prt_("bad={}", bad.value); }
    } else { eprt_parse("handled: {}", bad.message); }
    }
  }
}
```

Exit codes are part of the language: `main` returning an error
exits with its kind's code, in both engines. `examples/errors.ro`,
`examples/errors_io.ro`.

### 4.3 `io` — files and parsing as values

`read_file`, `write_file` and `parse_i64`/`parse_f64` return
`Result`s; `readln()` reads a line; `file_exists` answers directly.

```ro
let w := write_file("note.txt", "hello io");
let rc := read_file("note.txt");
prt_("wrote={} read={}", w.ok, rc.value);
let f := parse_f64("2.5");
prt_("f={:.1}", f.value);
let line := readln();
```

### 4.4 `filesys` — whole files in English sentences

A session model: create/open a file, write to it, close it, then
read/list/copy/move/delete. Folders and the current folder too.

```ro
rolang::import::<filesys>
    create_file("notes.txt");
    write_file("hello");
    write_file_newline(" world");
    close_file;
    read_text("notes.txt") as content;
    file_exists("notes.txt") as ok;
    file_size("notes.txt") as sz;
    copy_file("notes.txt", "copy.txt");
    move_file("copy.txt", "moved.txt");
    list_files(".") as names;
    make_folder("sub");
    change_folder("sub");
    current_folder as here;
    delete_file("moved.txt");
```

Paths are relative to the process working directory.
`examples/filesys.ro`.

### 4.5 `linux` — run commands and code files

```ro
rolang::import::<linux>
    ex_cmd("true");                       // returns exit code (i64)
    let code := ex_cmd("exit 3");         // 3
    ex_cmd = ["printf", "hi"];            // argv-list form
    ex_lang({./script.py});               // run a script file
    ex_lang = [{./main.go}];
    ex_cmd_&_lang = ["printf", "A"];      // command, then language file
```

`examples/linux.ro`.

### 4.6 `json` — Python's `json`, in English

Values are `json` trees. Parse, build literals, read fields with
`.name`/`["name"]`/`[0]`, extract typed values by assigning to a
typed variable, and serialize compact or pretty.

```ro
rolang::import::<json>
    from json "{\"name\": \"Ada\", \"age\": 36}" as data;
    let name: string = data.name;
    let age: i64 = data.age;
    let lit = json {"name": "Bo", "age": 7, "ok": true};
    to json lit as text;
    to pretty json lit as pretty;
    read json file "data.json" as loaded;
    write json file "data.json" with lit;
    prt_("{} {} {}", name, age, lit.ok);
```

Dynamic rules, identical in both engines: wrong-kind extraction
is `error[type]` (4), a missing key is `error[range]` (5),
malformed JSON is `error[parse]` (6) with the byte position.
`examples/json.ro`.

### 4.7 `hashit` — Python's `hashlib`, in English

OpenSSL-backed (dlopen'd — no link dependency unless used), so
digests match Python's `hashlib` byte for byte.

```ro
rolang::import::<hashit>
    hash "sha256" of "hello" as h;
    start hash "sha256" as acc;
    add to acc "hel";
    add to acc "lo";
    hex of acc as hx;              // == h
    digest of acc as bytes;        // [i64] raw bytes
    copy hash acc as acc2;
    hash "sha256" of file "data.bin" as fh;
    derive key from "password" with salt "salt" for 100000 rounds as k;
    derive scrypt key from "password" with salt "salt" as sk;
```

Algorithms: `md5`, `sha1`, `sha224/256/384/512`, `sha3-224/256/384/512`,
`blake2b`, `blake2s`, `shake128/256`. Finishing a hasher and then
adding to it is `error[state]`. `examples/hashit.ro`.

### 4.8 `socket` — TCP and UDP blocks

```ro
rolang::import::<socket>
    set_server("127.0.0.1:19121") {
        accept;
        receive as msg;
        send "pong";
        close;
      }
    }
    // client side:
    set_client("127.0.0.1:19121") {
        connect;
        send "ping";
        receive as reply;
        close;
      }
    }
    // append `udp` after the address for datagrams
    prt_("host={}", hostname());
```

Outside a block, `probe "127.0.0.1:9000" as open_now;` tests a
connection without failing (a mutable `bool`), `scan "127.0.0.1"
9000..9010 as open_ports;` lists the open ports, and inside a client
block `ask "ping" as reply;` sends and receives in one statement.

`examples/socket.ro`, `socket_echo_server.ro`, `socket_echo_client.ro`,
`socket_client.ro`.

### 4.9 `sql` — SQLite in English

```ro
rolang::import::<sql>
    open_database(":memory:");
    create table users(id integer primary key, name text, age integer);
    insert into users(id, name, age) values(1, "Ada", 36);
    let who := "Bob";
    insert into users(name, age) values(who, 31);
    select name, age from users where age > 21 order by age {
        prt_("row {} {}", name, age);
      }
    }
    update users set age = 37 where id = 1;
    delete from users where age < 18;
    execute "create table r(a integer)";
    select count(*) as n from users {
        prt_("count={}", n);
      }
    }
    close_database;
```

Row variables are dynamically typed columns. `examples/sql.ro`.

### 4.10 `systemproc` — Python's `os` / `sys` / `platform`

```ro
rolang::import::<systemproc>
    platform as p;
    machine as m;
    processor count as cpus;
    process id as pid;
    arguments as args;
    argument count as na;
    set environment "K" to "v";
    environment "K" as v;
    join path "/tmp" "f.txt" as joined;
    folder of "/a/b/c.txt" as dir;
    file name of "/a/b/c.txt" as base;
    absolute path "rel.txt" as ap;
    is file "x.txt" as isf;
    is folder "examples" as isdir;
    run command "exit 3" as code;
    home folder as home;
    rolang version as rv;
    sleep 1 milliseconds;
    exit with 3;
```

`walk folder "examples" as files;` walks a tree. `examples/systemproc.ro`
(run it with extra words: `rolang run examples/systemproc.ro one two`).

### 4.11 `CLI` — command-line tools

```ro
rolang::import::<CLI>
    cli "deploy" about "ship things" {
        command "push" about "push to prod" {
            flag "force" about "skip checks"
            option "env" about "target env" default "staging"
            argument "target" about "what to push"
            if force {
                prt_("FORCE push {} to {}", target, env);
              }
            } else {
                prt_("push {} to {}", target, env);
              }
            }
          }
        }
        command "status" about "show status" {
            prt_("all systems go");
          }
        }
      }
    }
```

Generated `--help`, usage errors exit 2, identical in both
engines. Program arguments arrive after the file/binary name:
`rolang run examples/cli.ro push app --env prod`. `examples/cli.ro`.

### 4.12 `GUI` — real X11 windows, headless transcripts

```ro
rolang::import::<GUI>
    window "Counter" about "a tiny greeter" {
        label "Who are you?" as greeting
        entry "Name" as name
        checkbox "Subscribe" as subscribed
        button "Greet" {
            greeting = "Hello, " + name + "!";
          }
        }
        button "Quit" {
            close;
          }
        }
      }
    }
```

With a display this opens a real window (X11 via dlopen). With
`ROLANG_GUI_HEADLESS=1` it prints the window layout instead —
that's how the test suite runs it everywhere. `examples/gui.ro`.

### 4.13 `ai` — talk to a local model

Against any Ollama-compatible server (default
`http://127.0.0.1:11434`, model `llama3.2`):

```ro
rolang::import::<ai>
    model "llama3.2" at "http://127.0.0.1:11434";
    set system "You are concise.";
    ask "Say hello in one word" as reply;
    stream "Count to three" as tale;
    embed "the cat sat on the mat" as v1;
    similarity between v1 and v2 as score;
    status as st;
    forget;
```

`ROLANG_AI_SIM=1` swaps in a deterministic built-in simulator —
the same program then runs identically in CI, in tests, and in
this book's megaproject. Real mode needs the server; sim mode
needs nothing. `examples/ai.ro`, `ai_cli.ro`, `ai_gui.ro`.

### 4.14 `thread/multiproc/asyncio` — jobs, shared state, queues

One import, three Python libraries, one model: **jobs**.

![Threads, processes and async tasks](images/concurrency.svg)

```ro
rolang::import::<thread/multiproc/asyncio>
build-> square(x: i64) -> i64 {
    return x * x;
  }
}
    start thread square(7) as tj;       // real thread
    start process square(9) as pj;      // forked child process
    start task square(11) as aj;        // async task
    result of tj as a;
    wait for pj as b;
    await aj as c;
    gather jobs tj, pj, aj as all;
    run square in parallel process over [1, 2, 3, 4] as squares;
    start timer square(2) after 10 milliseconds as tm;
    cancel aj;                          // tasks/timers/processes
    wait for aj within 2 seconds as r;  // timed wait
```

Synchronization mirrors Python's names:

```ro
    shared total = 0;                   // works across processes too
    increase total by 1;
    read total as cur;
    make lock guard;                    // lock guard; ... unlock guard;
    make event ready;                   // signal ready; wait for signal ready;
    make semaphore permits = 2;         // acquire / release
    make condition changed with lock guard;
    make barrier gate = 3;              // wait at barrier gate;
    make queue jobs;                    // put 7 into jobs; take from jobs as x;
    sleep for 200 milliseconds;         // fractions welcome
    worker count as cpus;
```

Process results are limited to numbers/text/bool/char/json
(checked statically); threads and tasks return anything.
Canceling a task is cooperative and taking its result is
`error[state]`. `examples/concurrency.ro` runs the whole tour.

### 4.15 `time` — Python's `time` module

```ro
rolang::import::<time>
    now as t;                            // time.time()
    now in nanoseconds as ns;            // time.time_ns()
    monotonic as m;
    performance counter as pc;
    process time as pt;
    thread time as tt;
    parse time "%Y-%m-%d %H:%M:%S" from "2026-06-15 12:30:45" as t2;
    year of t2 as y;                     // broken-down fields (local)
    utc month of t2 as mo;               // ... in UTC
    weekday of t2 as wd;                 // Monday = 0
    yearday of t2 as yd;
    format time "%Y-%m-%d" from t2 as ds;
    format utc time "%H:%M" as now_text;
    readable time from t2 as s;          // time.ctime
    timezone offset as tz;
    daylight saving offset as alt;
    observes daylight as od;
    sleep for 0.005 seconds;
```

`sleep for` is shared with the concurrency import (either import
enables it). `examples/time.ro`.

---


### 4.16 `wifi` — name and start this machine's Wi-Fi hotspot

One function creates your own network: give it a name and it starts.

```ro
rolang::import::<wifi>
rolang::import::<quickprt>

stack->main() {
    prt_("hotspot started={}", name_and_start_wifi("Home Net"));
  }
}
```

`name_and_start_wifi(name: str) -> bool` validates the name (1-32 bytes,
no control characters), then on Linux drives NetworkManager: it removes
any previous `rolang-hotspot` connection, adds an access-point connection
with your SSID, and brings it up. It returns `true` only when the hotspot
actually started, and prints why not otherwise (no NetworkManager, no
AP-capable adapter, or no permission). The hotspot is open — no password —
so keep it to trusted places. Stop it with
`nmcli connection down rolang-hotspot`.

Passwords chain right onto the result: `name_and_start_wifi("Home Net").create_password("password123")`
restarts the hotspot as WPA2-PSK, and `create_password("")` leaves it open.
`start_wifi_hotspot(name, password)`, `stop_wifi_hotspot()` and
`wifi_hotspot_active()` manage the same hotspot directly. On macOS the
same calls use `networksetup` ad-hoc networks (best effort on modern
macOS), and on Windows `netsh wlan` hosted networking where the adapter
still supports it; unsupported paths report why and return `false`.

### 4.17 `blues` — name and start this machine's Bluetooth

The twin of `wifi`, for Bluetooth: name it and it starts.

```ro
rolang::import::<blues>
rolang::import::<quickprt>

stack->main() {
    prt_("bluetooth started={}", name_and_start_blues("My Blues"));
  }
}
```

`name_and_start_blues(name: str) -> bool` validates the name (1-248 bytes),
then on Linux uses BlueZ (`bluetoothctl`) to power the adapter on, set its
system alias to your name, and turn on discoverable and pairable modes.
It returns `true` only when all of that succeeded. Turn discoverable off
again from your Bluetooth settings when you are done — or with
`set_bluetooth_discoverable(false)`. `bluetooth_name()` reads the current
alias/name back. Passwords chain here too:
`name_and_start_blues("My Blues").create_password("1234")` validates a
4-6 digit pairing PIN (`""` for none) and re-enables discoverable +
pairable modes. As with `wifi`, macOS (via `blueutil`) and Windows are
best-effort and say so instead of faking it.


### 4.18 `regex` — PCRE2 regular expressions

`rolang::import::<regex>` wraps PCRE2 matching (loaded with `dlopen`):

```ro
rolang::import::<regex>

let ok: bool = regex_match("abc123def", "[0-9]+");   // true
let all := regex_find("a1 b22 c333", "[0-9]+");      // ["1", "22", "333"]
let g := regex_groups("2026-12-11", "([0-9]+)-([0-9]+)-([0-9]+)");
prt_("{} {} {}", g[1], g[2], g[3]);                  // 2026 12 11
```

`regex_find` returns whole matches left to right; `regex_groups`
returns the whole match plus capture groups (`""` for a group that
did not participate, empty array when nothing matches). An invalid
pattern is `error[parse]` (exit 6) in both engines.

### 4.19 `compress` — zlib as text

`rolang::import::<compress>` loads `libz` with `dlopen` and wraps
compressed bytes in base64, so they stay ordinary RoLang text:

```ro
rolang::import::<compress>

let packed := compressed("hello hello hello, world!");
prt_("same={}", decompressed(packed) == "hello hello hello, world!");
```

Corrupt or non-base64 input to `decompressed` is `error[parse]`.

### 4.20 `http` — a libcurl client

`rolang::import::<http>` loads `libcurl` with `dlopen`:

```ro
rolang::import::<http>

let page := http_get("https://example.com/");
let code: i64 = http_status("https://example.com/");
let reply := http_post("https://example.com/api", "a=1");
```

Redirects are followed with a 30-second timeout; transport
failures are `error[network]` (exit 8). Any libcurl URL works,
including `file://` for local files — the grand tour uses that to
stay offline-safe.

### 4.20b `request` — Python requests in English

`rolang::import::<request>` is the friendlier client: verbs,
query params, headers, JSON bodies, sessions, and a `response`
value to read the answer from. Two shapes, one engine:

```ro
rolang::import::<request>

request get "https://api.example.com/users" with param "page" "2" with header "Accept" "application/json" with timeout 10 as reply;
prt_("status={} ok={}", reply.status_code, reply.ok);

let s := make_session();
session_header(s, "Authorization", "Bearer token123");
let r := session_get(s, "https://api.example.com/me");
let p := request_post("https://api.example.com/echo", "hello");
```

The statement takes `get`, `post`, `put`, `patch`, `delete` or
`head`, then clauses (`with json …`, `with text …`,
`with header …`, `with param …`, `with timeout …`) before
`as <name>;`, which declares a mutable `response`. The typed
calls mirror Python: `request_get(url)`, `request_post(url, body)`,
`request_put`, `request_patch`, `request_delete(url)`,
`request_head(url)`, `request_send(method, url, body)`, and the
`session_*` family on a `make_session()` handle.

A `response` carries `status_code`, `ok` (status < 400),
`text`, `url` (after redirects) and `content_length`, plus
`json()`, `header(name)`, `header_or(name, fallback)` and
`has_header(name)`. A 404 is a normal reply you inspect; only
transport failures die, as `error[network]`. The runnable tour
is `examples/request.ro` (it serves its own backend); the full
rules are SPEC §10.33.

### 4.20c `netty` — the networking toolkit in English

`rolang::import::<netty>` is one import for what Python splits
across `netifaces`, `psutil`, `ipaddress`, `socket` and
`pcapy`/`dpkt`/`pyshark` — read-only, nothing crafted or injected:

```ro
rolang::import::<netty>

let nics := network_interfaces();
let addrs := interface_addresses("wlan0");
let mine := local_ip();
let priv := ip_is_private("10.0.0.1");
let inside := in_subnet("10.1.2.3", "10.0.0.0/8");
let net := cidr_network("192.168.1.77/24");
let hosts := resolve("localhost");
let reachable := port_open("127.0.0.1", 8080);
let protos := capture_protocols("traffic.pcap");
```

Interfaces (`network_interfaces`, `all_interfaces`,
`interface_addresses`, `interface_mac`, `interface_up`),
address and subnet math (`parse_ipv4`, `int_to_ip`, `ip_version`,
`is_ip`, `ip_is_private`, `cidr_network`, `cidr_broadcast`,
`cidr_prefix`, `cidr_count`, `in_subnet`), DNS and probes
(`resolve`, `reverse_name`, `can_connect`, `port_open`,
`local_ip`), and capture summaries (`capture_packets`,
`capture_bytes`, `capture_duration`, `capture_protocols`).
English statements declare their result: `netty resolve
"localhost" as addrs;`, `netty in subnet "ip" inside "cidr" as
yes;`, `netty open ports on "host" 8000..8100 as ports;` and more
(SPEC §10.35).

### 4.21 `uuid` — random identifiers

`rolang::import::<uuid>` makes RFC 4122 version-4 UUIDs from
`/dev/urandom`:

```ro
rolang::import::<uuid>

let id := make_uuid();   // e.g. "3f8a1c2e-....-4xxx-[89ab]xxx-............"
```

### 4.22 `map` — string-keyed hash maps

`rolang::import::<map>` gives a string-keyed hash map
(reference-like, like arrays):

```ro
rolang::import::<map>

let counts := make_map();
map_put(counts, "apples", map_get_or(counts, "apples", 0) + 1);
```

`map_put` returns true for a new key, false on overwrite;
`map_get` errors with `error[range]` (exit 5) on a missing key;
`map_get_or` falls back instead. Also `map_has`, `map_len`,
`map_delete`, and `map_keys` (sorted ascending).

### 4.23 `catch_error` — every error, before anything runs

Separate from `errors` (§4.2), `rolang::import::<catch_error>`
brackets `stack->main()`: `catch_error(main);` must be its first
statement and `end_catch(main);` its last. The compiler then checks
the whole program first and reports **every** error it finds —
syntax, imports, undefined names, type and arity errors,
mutability, literal division by zero, literal out-of-bounds
indexes — sorted and categorized as
`error[catch_error:<category>]`, and refuses to run if there is
even one. Between the markers a signal guard also turns hard
faults (division traps, null dereferences, aborts) into categorized
exit messages, and `end_catch(main);` turns it off again. Programs
without the import behave exactly as before. See SPEC §10.29 and
`examples/catch_error.ro`.

### 4.24 `backend` — REST APIs and microservices in English

`rolang::import::<backend>` builds real HTTP backends: register
plain handler functions on routes (`on_get(app, "/users/:id", h)`),
add middleware in one call each (`allow_any_origin(app)`,
`require_api_key(app, "secret")`, `limit_requests(app, 100)`,
`add_health_check(app)`), and `listen_on(app, 8080)` serves them
forever. Inside a handler you read the request
(`request_param("id")`, `request_body()`, `request_header("X")`)
and reply (`reply_json(200, value)`, `reply_text(status, text)`,
`reply_error(status, message)`); services call services with
`backend_get`/`backend_post`. `serve_requests(app, port, count)`
serves a fixed number of requests and returns — how the tests
exercise it. See SPEC §10.31 and `examples/backend.ro`.

### 4.24 `nmap` — network scans as command maps

`rolang::import::<nmap>` runs the real `nmap` binary through a
command map. Build the argument vector with `map_string{...}`,
bind it with `nmap = map_string;`, and read `.output` to execute
and capture the scan (cached — repeated reads scan once):

```ro
map_string{"nmap", "-A", "192.168.1.1"};
nmap = map_string;
prt_("{}", nmap.output);
```

Every nmap flag works (`-sV`, `-p 80,443`, `--top-ports 100`,
`-oN file`, `--script vuln`); arguments are passed directly to
`execvp` with no shell. A missing binary is `error[state]`.
See `examples/nmap.ro` and SPEC §10.32.

### 4.25 `polyglot` — call other languages, share one store

The code mod executes foreign blocks; polyglot *calls into* them.
A snippet defines `polyglot_fn`, RoLang passes JSON in and gets JSON
back as a `Result[string,state]`:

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
}
let r := polyglot_call("python", adder(), "{\"a\": 20, \"b\": 22}");
```

Python and Node snippets take and return parsed JSON; Go, Rust, C
and C++ take and return raw JSON text (`polyglot_fn(args string)
(string, error)` in Go, `fn polyglot_fn(&str) -> Result<String,
String>` in Rust, and so on — SPEC §10.37 has every signature).
`polyglot_build(lang, snippet)` pre-compiles compiled snippets into
the shared cache. `shared_set/shared_get/shared_has/shared_delete`
are a JSON-text store (one `$ROLANG_POLYGLOT_STORE` file) that
snippet code also reads and writes through generated helpers, so
Python can create data Go reads back in the same run. Every failure
— exception, panic, throw, compile error, missing toolchain —
arrives as one `error[state]` message, `<lang>: <detail>`, and
`set_polyglot_trace(true)` traces every call to stderr. Any other
script language joins through the generic protocol: a program that
reads JSON on stdin and writes JSON on stdout. The full tour is
`examples/polyglot.ro`.

## Chapter 5 — The eight mods

Mods are broader than imports: `rolang::mod::<name>`. Exactly
eight exist.

### 5.1 `esp32` — device blocks in English

```ro
rolang::mod::<esp32>
    esp32 {
        pin 2 as output;
        led on pin 2;
        read pin 2 as level;
        set analog pin 34 to 3000;
        read analog pin 34 as raw;
        pwm pin 4 duty 128;
        set dac pin 25 to 200;
        touch pin 4;
        read touch pin 4 as th;
        release touch pin 4;
        set temperature to 31.5;
        read temperature as temp;
        set hall sensor to - 42;
        read hall sensor as hall;
        wifi connect "home" "secret";
        wifi status as ws;
        bluetooth advertise "RoLangESP";
        serial begin 115200;
        serial print "from serial";
        simulate i2c 104 with "pong";
        i2c begin;
        i2c send to 105 "ping";
        i2c receive from 104 as data;
        spi begin;
        spi send "loopback";
        spi receive as echoed;
        watchdog on;
        wait 1 milliseconds;
        every 1 milliseconds 2 times {
            prt_("tick");
          }
        }
        deep sleep;
      }
    }
```

On this machine the device is simulated identically in both
engines (same ranges, same checker rules) — the vocabulary is
the ESP32's. `examples/esp32.ro`.

### 5.2 `arduino` — setup/loop sketches

```ro
rolang::mod::<arduino>
let mut n: i64 = 0;
    arduino {
        setup {
            pin 13 as output;
            serial begin 9600;
          }
        }
        loop {
            led on pin 13;
            wait 1 milliseconds;
            led off pin 13;
            set analog A1 to 777;
            read analog A1 as raw;
            serial print raw;
            n += 1;
            if n >= 2 {
                deep sleep;
              }
            }
          }
        }
      }
    }
```

`setup` runs once, `loop` repeats until `deep sleep;`.
`examples/arduino.ro`.

### 5.3 `raspberrypi` — GPIO, camera, display

```ro
rolang::mod::<raspberrypi>
    raspberrypi {
        pin 17 as output;
        pin 27 as input;
        set pin 27 high;
        read pin 27 as level;
        led on pin 17;
        read temperature as cpu;
        set temperature to 52.25;
        camera capture "shot1.jpg";
        camera last as shot;
        display text "hello pi";
        pwm pin 18 duty 99;
        wifi connect "home" "secret";
        bluetooth advertise "RoLangPi";
        deep sleep;
      }
    }
```

`examples/raspberrypi.ro`.

### 5.4 `code` — foreign languages inside a function

`start_coding("lang") { ... }` captures the block verbatim,
runs it with the real toolchain, and `end_code();` returns the
captured source as a `code` value from a `-> code` function.
Any language name is accepted: `python`, `c`, `c++`, `c#`,
`golang`, `rust`, `ruby`, `lua`, `node`, `bash`, `java` and many
more run, while data/markup languages (`html`, `css`, `javascript`,
`json`, `xml`, `yaml`, `toml`, `markdown`, `sql`) are captured
without executing, as is any language with no runner installed
(compiled foreign code is cached by content hash).

```ro
rolang::mod::<code>
build-> python_snippet() -> code {
    start_coding("python") {
        print("hello from python", 20 + 22)
    }
    end_code();
  }
}
    let src: code = python_snippet();
    start_coding("c") {
        #include <stdio.h>
        int main(void) { printf("hello from c %d\n", 41 + 1); return 0; }
    }
    start_coding("golang") {
        package main
        import "fmt"
        func main() { fmt.Println("hello from go", 41+1) }
    }
```

`examples/code.ro`.

---

### 5.5 `flipper` — Flipper Zero and Flipper One

`rolang::mod::<flipper>` adds two device blocks — `flipper { ... }`
for Flipper Zero and `flipper one { ... }` for Flipper One. Like
the other device mods, the hardware is simulated identically in
both engines on the host: nothing is really transmitted or
flashed, and every result below is deterministic.

Flipper Zero covers the whole research toolkit in English:

```ro
rolang::mod::<flipper>
    flipper {
        listen for subghz signal as sig;            // Sub-GHz reading
        analyze wireless signal as report;          // wireless analysis
        record subghz signal as sig2;               // recording
        replay subghz signal sig2;                  // replay
        set subghz frequency to 433920000;
        read subghz frequency as freq;
        create garage test signal as gsig;          // garage research
        test garage door signal gsig as ok;
        create gate test signal as gatesig;         // gate research
        test gate signal gatesig as gok;
        read rfid card as uid;                      // RFID read/emulate/write
        emulate rfid card uid;
        write rfid "04:11:22:33" to blank card;
        read nfc tag as data;                       // NFC read/emulate/write
        emulate nfc tag data;
        write nfc "tag-data" to blank tag;
        analyze mifare card as mreport;             // MIFARE research
        read infrared signal as irsig;              // infrared read/record
        record infrared signal as ir2;
        send universal remote "power" to tv;        // universal TV remote
        control air conditioner at 22 degrees;      // AC remote
        read ibutton as bid;                        // iButton read/emulate
        emulate ibutton bid;
        emulate usb keyboard typing "hello";        // USB keyboard
        test badusb script "STRING hi" as brep;     // BadUSB testing
        automate usb task "open editor" as urep;    // USB automation
        scan for bluetooth devices as devices;      // BLE
        connect bluetooth device "FLIPPER-TEST";
        send bluetooth "hello" to device;
        read bluetooth message as bmsg;
        pin 3 as output;                            // GPIO (shared vocabulary)
        led on pin 3;
        measure voltage on pin 34 as volts;         // electronics testing
        measure resistance on pin 3 as ohms;
        read sensor "temperature" as temp;          // sensors
        run hardware debug as drep;                 // debugging
        make custom app "hello" as app;             // custom applications
        run custom app app as aresult;
        experiment with firmware "blink" as frep;   // firmware experiments
        install custom firmware "custom.fuf";       // custom firmware
        prototype circuit "led-matrix" as prep;     // prototyping
        experiment with microcontroller "blink" as mrep;
        create game "snake" as game;                // games
        play game game as score;
        save data "notes" to file "notes.txt";      // storage
        read data from file "notes.txt" as saved;
        list data files as files;
        delete data file "notes.txt";
        run automation "morning" as arep;           // automation
        test access control with card uid as aok;   // access control
        analyze access control as acrep;
        transmission count as txs;
      }
    }
```

Flipper One is the Linux computer: terminal and SSH, writing
and compiling Python/C/C++/Rust/Go programs, Wi-Fi 6E
scan/connect/monitor/capture/inject, gigabit Ethernet,
discovery, port/service scanning, traffic and PCAP
capture/analysis, DNS, DHCP, firewall, NAT, routing,
bridging, gateway, hotspots, connection sharing,
WireGuard/OpenVPN/IKEv2, load balancing, failover,
segmentation, intrusion and defensive monitoring, USB
networking/serial/storage, Bluetooth, M.2/SDR/5G/satellite/
NVMe/AI-accelerator expansion detection, embedded Linux
images, drivers, desktop/monitor/keyboard/mouse, Kodi and
Plex playback, and power measurement:

```ro
    flipper one {
        open linux terminal;
        run terminal command "echo hello-one" as out;
        connect ssh to "labhost" as session;
        run ssh command "uptime" as sout;
        run linux app "editor" as aresult;
        write python program "hello.py" with "print(41+1)";
        write c program "main.c" with "int main(void){return 0;}";
        write c++ program "app.cpp" with "int main(){return 0;}";
        write rust program "main.rs" with "fn main(){}";
        write go program "main.go" with "package main";
        compile program "hello.py" as binary;
        run program "hello.py" as output;
        set wifi band to "6e";
        read wifi band as band;
        scan wifi networks as nets;
        connect wifi to "HomeNet-5G" as ok;
        monitor wifi traffic as wrep;
        capture wifi packets as cap;
        analyze wifi packets cap as prep;
        inject wifi test packet as injected;
        connect ethernet as link;
        ethernet speed as speed;
        discover network devices as devices;
        scan network as nrep;
        scan ports on "labhost" as ports;
        detect services on "labhost" as services;
        map network as mrep;
        monitor network traffic as trep;
        capture packets as pcap;
        analyze packet capture pcap as arep;
        analyze dns for "example.com" as answer;
        configure dhcp on "lan0" as drep;
        configure firewall rule "block 23" as frep;
        enable nat on "wan0" as nrep2;
        add route "10.0.0.0/8" via "192.168.1.1" as rrep;
        enable bridging between "lan0" and "wlan0" as brep;
        set gateway to "192.168.1.254";
        create wifi hotspot "FlipperNet" as hs;
        share internet connection as irep;
        connect wireguard to "peer1" as wg;
        connect openvpn to "peer2" as ovpn;
        connect ikev2 to "peer3" as ike;
        enable load balancing as lbrep;
        enable network failover as foreport;
        segment network "iot" as srep;
        monitor for intrusion as idsrep;
        run defensive scan as defrep;
        enable usb networking as unrep;
        open usb serial as port;
        send usb serial "hello" as srep2;
        emulate usb storage with file "boot.iso" as usrep;
        detect m2 expansion as m2;
        scan sdr spectrum as sdrep;
        connect cellular as cell;
        connect satellite as sat;
        mount nvme storage as nvme;
        run ai accelerator task "vision" as airep;
        make embedded linux image as image;
        load hardware driver "wifi" as driver;
        open desktop as screen;
        connect monitor as display;
        connect keyboard as kb;
        connect mouse as ms;
        play media "movie.mp4" on kodi as krep;
        play media "show.mp4" on plex as prep2;
        measure power consumption as watts;
      }
    }
```

Zero-only operations in a `flipper one` block (and vice versa)
are static type errors. Full tours: `examples/flipper_zero.ro`
and `examples/flipper_one.ro`.

### 5.6 `colorgirl` — ANSI colors and text styles

`rolang::mod::<colorgirl>` predefines string variables holding
ANSI escape codes: foregrounds `color_red` (31) through
`color_white` (37) and brights (90–97), backgrounds
`color_bg_red` (41) through `color_bg_bright_white` (107),
effects `style_bold` (1), `style_dim`, `style_italic`,
`style_underline`, `style_blink`, `style_reverse`,
`style_hidden`, `style_strikethrough` and their off-switches,
all cleared by `color_reset` (0). The neon form of a plain color
is its bright code: `color_red::mod::<neon>` is `\033[91m`.
Name your own with `sunny::mod::<neon> = color_yellow::mod::<neon>;`
and wrap output spans, resetting afterwards:

```ro
prt_("{}-> warm text {}", color_yellow::mod::<neon>, color_reset);
```

See `examples/colorgirl.ro` and SPEC §10.30.

### 5.7 `web_dev` — live web pages from code blocks

With `rolang::mod::<code>` and `rolang::mod::<web_dev>` together,
each part of a web page is a function returning a `code` value
captured from its own language — HTML, CSS, JavaScript (or any
backend language for a third function that runs when called):

```ro
build-> html() -> code {
    start_coding("html") {
        <h1 id="title">Hello</h1>
    }
    end_code();
  }
}
build-> css() -> code {
    start_coding("css") {
        #title { color: #e07a2f; }
    }
    end_code();
  }
}
build-> javascript() -> code {
    start_coding("javascript") {
        console.log("hello");
    }
    end_code();
  }
}
stack->main() {
    let page := build_web_page(html(), css(), javascript());
    prt_("{}", page);
  }
}
```

`build_web_page` binds the three: the CSS becomes a `<style>`
block, the JS a `<script>` block, and an HTML fragment is wrapped
in a full document, so the result is one working page.
`rolang preview site.ro` writes it to `site.html` headlessly; in
RoStudio the **Web Dev** button (Ctrl+Shift+W) opens a live pane
that re-renders as you type. See `examples/web_dev.ro` and
SPEC §10.32.

### 5.8 `ninja_crypt` — encrypted traffic and files

`rolang::mod::<ninja_crypt>` (alias `ninja`) encrypts
everything the program sends — backend replies, http/request
client bodies, socket messages, and files it writes — as
ChaCha20-Poly1305 `NINJA1:` frames. Activation is explicit and
`stack->main()`-only, like catch_error's markers:

```ro
rolang::mod::<ninja_crypt>
rolang::import::<quickprt>

stack->main() {
    go_ninja("correct horse battery staple");
    prt_("{}", ninja_encrypt("hello"));
    no_ninja();
    prt_("{}", ninja_on());
  }
}
```

`go_ninja(passphrase)` derives the key with PBKDF2; without an
argument it uses `$NINJA_CRYPT_KEY` (64 hex chars = the raw
32-byte key) or an ephemeral per-process key. `ninja_encrypt`,
`ninja_decrypt` and `ninja_on` work in any function; while
ninja is off they are identity functions. The policy is
**never-fail**: a frame that fails authentication (wrong key,
tampered, replayed) passes through unchanged with a one-line
`ninja_crypt: warning:` on stderr — nothing here terminates
your program, so check for the `NINJA1:` prefix if you need
the guarantee. See SPEC §10.36.

---

## Chapter 6 — The megaproject: everything at once

[`examples/megaproject/main.ro`](../examples/megaproject/main.ro)
is a large systems program that uses **twenty-two of the twenty-nine imports, five of the eight
mods, and a local module** (`./report`) in one program:
configuration from JSON, hashing, SQLite, a socket loopback
between a worker thread and the main thread, threads/processes/
tasks with a cross-process shared counter, device blocks,
foreign Python and C, a GUI window, a simulated-or-real AI
conversation, and a CLI `status` command at the end.

![Megaproject architecture](images/megaproject.svg)

Run it exactly as the test suite does (deterministic headless
GUI + simulated AI):

```sh
ROLANG_GUI_HEADLESS=1 ROLANG_AI_SIM=1 \
  rolang run examples/megaproject/main.ro status
ROLANG_GUI_HEADLESS=1 ROLANG_AI_SIM=1 \
  rolang compile examples/megaproject/main.ro -o mega && ./mega status
```

Both runs print the same 40-line tour — sections for time, json
and filesys (it writes and cleans up its own `work/` folder),
hashit and io, errors and systemproc, sql, ai, concurrency,
socket, devices and foreign code, and the GUI — and exit 0.
Drop the environment variables (with a display and Ollama
running) and the same binary opens a real window and talks to
a real model.

---

## Chapter 7 — Fast, and honest about it

![From source to running program](images/pipeline.svg)

RoLang is a single C11 translation unit: lexer → parser →
static checker → tree-walking interpreter, with a RoLang-to-C
emitter (`src/emit.c`) for `rolang compile`. The checker runs
before *both* engines, and the test suite treats
stdout/stderr/exit-code equality between them as a hard rule:

- **285 suite tests** (`make test`) — language, every
  import/mod, error cases, and compile-parity for every example.
- **Seeded parity fuzzing** (`tests/fuzz_parity.py`) — hundreds
  of generated programs across integer widths, floats, strings,
  classes, `Result`/`?` and error exits; latest spot check:
  60/60 agreeing (seed 20261211).
- **Ten programs per import and mod** (`tests/run_ten_each.py`) —
  293 programs across 27 areas, each run interpreted and compiled;
  all 293 agree.

### The speed test

Same workload in nine languages — recursive `fib(32)`, a sieve
of 5,000,000, and a 600×600 Mandelbrot — identical output,
optimized builds everywhere, medians of 11 fresh processes,
three rounds two minutes apart
(`benchmarks/run_benchmarks.py`):

![Benchmark: median-of-medians by language](images/benchmark.svg)

| # | Language | Mode | Median-of-medians |
|---|----------|------|-------------------|
| 1 | C++ | `c++ -O3` | 62.4 ms |
| 2 | C | `cc -O3` | 63.0 ms |
| 3 | **RoLang** | `rolang compile -O3` | **63.1 ms** |
| 4 | Rust | `rustc -O3` | 65.8 ms |
| 5 | Go | `go build` | 75.3 ms |
| 6 | C# | dotnet Release, cold JIT | 112.1 ms |
| 7 | JavaScript | Node, cold JIT | 152.0 ms |
| 8 | Java | javac + java, cold JIT | 157.7 ms |
| 9 | Python | script | 2462.8 ms |

RoLang ranked **3rd, 3rd and 1st** by round — top 3 every round,
3rd by median-of-medians, 0.7 ms behind the leader; the final
round had RoLang first at 63.0 ms. (The interpreter, unranked,
ran the workload in ~14.2 s.) The compiled
cluster (C, C++, Rust, Go, RoLang) trades places with machine
load on every rerun; the full tables live in
[`../benchmarks/README.md`](../benchmarks/README.md). The
optimizations behind it cost no syntax: `bool` is a C `_Bool`,
direct plain-function recursion carries its depth counter in a
register, and counted literal `push` loops compile to a direct
fill. Syntax never changes for speed — only the emitter does.

### Where to go next

- [`../SPEC.md`](../SPEC.md) — the normative language definition.
- [`../GUIDE.md`](../GUIDE.md) — the crash-course guide this book
  grows out of.
- [`../examples/`](../examples) — every program in Appendix A/B,
  runnable as-is.
- `rolang --help` — commands; `editor/tree-sitter/` — highlighting
  grammar for editors (generate with `tree-sitter generate`).

---

## Appendix A — Example index

Every program in [`../examples/`](../examples), with the one-line purpose from its header comment. Run any of them with `rolang run <file>` (megaproject: see Chapter 6).

| Example | What it shows |
|---|---|
| [`examples/ai.ro`](../examples/ai.ro) | ai.ro -- talk to a local AI model in plain English (ai import) |
| [`examples/ai_cli.ro`](../examples/ai_cli.ro) | ai_cli.ro -- an AI command-line tool: CLI structure, AI answers |
| [`examples/ai_gui.ro`](../examples/ai_gui.ro) | ai_gui.ro -- an AI desktop window: ask the model from a button |
| [`examples/arduino.ro`](../examples/arduino.ro) | arduino.ro -- an Arduino sketch (setup/loop) in English |
| [`examples/arrays.ro`](../examples/arrays.ro) | arrays.ro -- arrays/slices and string operations |
| [`examples/backend.ro`](../examples/backend.ro) | backend.ro -- a real REST backend in plain English (backend import) |
| [`examples/catch_error.ro`](../examples/catch_error.ro) | catch_error.ro -- every error is reported before anything runs |
| [`examples/classes.ro`](../examples/classes.ro) | classes.ro -- classes like Rust structs + impl, but RoLang style: |
| [`examples/cli.ro`](../examples/cli.ro) | cli.ro -- build a command-line tool with English-like syntax (CLI import) |
| [`examples/closures.ro`](../examples/closures.ro) | closures.ro -- capture-by-value, mutable cells, recursive lambdas |
| [`examples/code.ro`](../examples/code.ro) | code.ro -- write real code in any language inside RoLang (code mod) |
| [`examples/code_random.ro`](../examples/code_random.ro) | code_random.ro -- every run picks a random language, writes the little |
| [`examples/colorgirl.ro`](../examples/colorgirl.ro) | colorgirl.ro -- ANSI colors and text styles, ready-made |
| [`examples/concurrency.ro`](../examples/concurrency.ro) | concurrency.ro -- threads, processes and async tasks in English: |
| [`examples/control.ro`](../examples/control.ro) | control.ro -- every loop form, break/continue, defer ordering, deep recursion |
| [`examples/core.ro`](../examples/core.ro) | core.ro -- integer widths/wrapping, operators, precedence and truthiness |
| [`examples/data_file_system.ro`](../examples/data_file_system.ro) | data_file_system.ro -- tables, charts, statistics, simple models and |
| [`examples/enums.ro`](../examples/enums.ro) | enums.ro -- payload enums and exhaustive consultate:: dispatch |
| [`examples/errors.ro`](../examples/errors.ro) | errors.ro -- the errors import: categorized error printing |
| [`examples/errors_io.ro`](../examples/errors_io.ro) | errors_io.ro -- Result/? propagation and the io builtins |
| [`examples/esp32.ro`](../examples/esp32.ro) | esp32.ro -- the ESP32 device vocabulary: GPIO, PWM, analog, touch, sensors, buses, WiFi, Bluetooth |
| [`examples/everything.ro`](../examples/everything.ro) | everything.ro -- EVERYTHING RoLang can do, in one program |
| [`examples/features.ro`](../examples/features.ro) | A tour of the RoLang mix: C operators and semicolons, |
| [`examples/fib.ro`](../examples/fib.ro) | Recursive Fibonacci: build-> functions, a Rust range loop, |
| [`examples/filesys.ro`](../examples/filesys.ro) | filesys.ro -- create, write, read, list, copy and move files (filesys import) |
| [`examples/flipper_one.ro`](../examples/flipper_one.ro) | flipper_one.ro -- Flipper One in English (flipper mod, Linux side) |
| [`examples/flipper_zero.ro`](../examples/flipper_zero.ro) | flipper_zero.ro -- Flipper Zero in English (flipper mod) |
| [`examples/formats.ro`](../examples/formats.ro) | formats.ro -- every prt_ placeholder kind |
| [`examples/generics.ro`](../examples/generics.ro) | generics.ro -- generic classes/functions/methods/interfaces and bounds |
| [`examples/grand_tour.ro`](../examples/grand_tour.ro) | grand_tour.ro -- every RoLang import and mod in one English-style program |
| [`examples/gui.ro`](../examples/gui.ro) | gui.ro -- build a little window with English-like syntax (GUI import) |
| [`examples/hard_math.ro`](../examples/hard_math.ro) | hard_math.ro -- difficult math at full tilt: recursive fib, |
| [`examples/hashit.ro`](../examples/hashit.ro) | hashit.ro -- hashes in plain English (hashlib, reimagined) |
| [`examples/hello.ro`](../examples/hello.ro) | Hello from RoLang! Run it with: rolang run examples/hello.ro |
| [`examples/io.ro`](../examples/io.ro) | io.ro -- the io import + Result error propagation with `?` |
| [`examples/json.ro`](../examples/json.ro) | json.ro -- JSON in plain English (Python's json library, reimagined) |
| [`examples/linux.ro`](../examples/linux.ro) | linux.ro -- run linux commands and code files (the linux import) |
| [`examples/megaproject/main.ro`](../examples/megaproject/main.ro) | megaproject/main.ro -- one large systems program using every |
| [`examples/megaproject/report.ro`](../examples/megaproject/report.ro) | report.ro -- helper module for the megaproject (see main.ro) |
| [`examples/modules.ro`](../examples/modules.ro) | modules.ro -- multi-file programs with `rolang::import::<./path>` |
| [`examples/modules_lib.ro`](../examples/modules_lib.ro) | modules_lib.ro -- a module imported by modules.ro (not run directly) |
| [`examples/netty.ro`](../examples/netty.ro) | netty.ro -- the networking toolkit in English: interfaces, IP and |
| [`examples/ninja_crypt.ro`](../examples/ninja_crypt.ro) | ninja_crypt.ro -- encrypt everything the program sends (SPEC 10.36) |
| [`examples/nmap.ro`](../examples/nmap.ro) | nmap.ro -- run real nmap scans from RoLang code |
| [`examples/polyglot.ro`](../examples/polyglot.ro) | polyglot.ro -- call Python, Go, Rust, C, C++ and Node from one |
| [`examples/port_scanner.ro`](../examples/port_scanner.ro) | port_scanner.ro -- simple TCP port scanner |
| [`examples/raspberrypi.ro`](../examples/raspberrypi.ro) | raspberrypi.ro -- GPIO, camera and display on a Raspberry Pi, in English |
| [`examples/request.ro`](../examples/request.ro) | request.ro -- Python's requests library, in plain RoLang English |
| [`examples/rr.ro`](../examples/rr.ro) | rr.ro -- talk to a real web server with a socket client (socket import) |
| [`examples/sentinel.ro`](../examples/sentinel.ro) | sentinel.ro -- SENTINEL//NET network integrity monitor, in RoLang 1.3 |
| [`examples/showcase.ro`](../examples/showcase.ro) | showcase.ro -- everything RoLang can do so far, in one program |
| [`examples/socket.ro`](../examples/socket.ro) | socket.ro -- a tiny TCP server with English-like socket syntax |
| [`examples/socket_client.ro`](../examples/socket_client.ro) | socket_client.ro -- the client half of the socket demo (GUI-free zone: |
| [`examples/socket_echo_client.ro`](../examples/socket_echo_client.ro) | socket_echo_client.ro -- TCP echo client (pair with socket_echo_server.ro) |
| [`examples/socket_echo_server.ro`](../examples/socket_echo_server.ro) | socket_echo_server.ro -- TCP echo server (pair with socket_echo_client.ro) |
| [`examples/sql.ro`](../examples/sql.ro) | sql.ro -- a tiny database in plain English (sql import, SQLite) |
| [`examples/starwatch.ro`](../examples/starwatch.ro) | starwatch.ro -- STARWATCH orbital station integrity monitor, in RoLang 1.3 |
| [`examples/strings.ro`](../examples/strings.ro) | strings.ro -- string methods, slicing and Unicode codepoints |
| [`examples/systemproc.ro`](../examples/systemproc.ro) | systemproc.ro -- Python's os/sys/platform, in English (one import) |
| [`examples/time.ro`](../examples/time.ro) | time.ro -- telling time in English (Python's time library) |
| [`examples/web_dev.ro`](../examples/web_dev.ro) | web_dev.ro -- build a web page in RoLang (web_dev mod, SPEC 10.32) |
| [`examples/wifi_blues.ro`](../examples/wifi_blues.ro) | wifi_blues.ro -- your own Wi-Fi hotspot and Bluetooth identity, in English |

## Appendix B — The full example gallery

Every example program, complete and verbatim, so this book is self-contained. Open an entry to read the code; run it from the repo root with `rolang run <path>`.

<details><summary><code>examples/ai.ro</code> — ai.ro -- talk to a local AI model in plain English (ai import)</summary>

```ro
// ai.ro -- talk to a local AI model in plain English (ai import).
// Run it with: rolang run examples/ai.ro
// Needs a local Ollama server (http://127.0.0.1:11434) with a pulled
// model (the default is llama3.2); set ROLANG_AI_SIM=1 to run the
// same program against the built-in simulated model instead.
rolang::import::<ai>
rolang::import::<quickprt>

stack->main() {
    status as st;
    prt_("ai status: {}", st);
    set system "You are concise.";
    ask "Say hello in one word" as reply;
    prt_("ask: {}", reply);
    stream "Count to three" as tale;
    prt_("");
    prt_("streamed {} chars", tale.len);
    embed "the cat sat on the mat" as v1;
    embed "the cat sat on the mat" as v2;
    similarity between v1 and v2 as score;
    prt_("embedding dims={} self-similarity={:.4}", v1.len, score);
    forget;
    ask "What did I say before?" as again;
    prt_("after forget: {}", again);
  }
}
```
</details>

<details><summary><code>examples/ai_cli.ro</code> — ai_cli.ro -- an AI command-line tool: CLI structure, AI answers</summary>

```ro
// ai_cli.ro -- an AI command-line tool: CLI structure, AI answers.
// Run it with: rolang run examples/ai_cli.ro ask "Why is the sky blue?"
//              rolang run examples/ai_cli.ro status
// Needs a local Ollama server (or ROLANG_AI_SIM=1 for the simulator).
rolang::import::<ai>
rolang::import::<CLI>
rolang::import::<quickprt>

stack->main() {
    cli "assistant" about "ask the local model" {
        command "ask" about "ask a question" {
            argument "question" about "what to ask"
            ask question as reply;
            prt_("AI: {}", reply);
          }
        }
        command "status" about "is the model reachable?" {
            status as s;
            prt_("ai={}", s);
          }
        }
      }
    }
  }
}
```
</details>

<details><summary><code>examples/ai_gui.ro</code> — ai_gui.ro -- an AI desktop window: ask the model from a button</summary>

```ro
// ai_gui.ro -- an AI desktop window: ask the model from a button.
// Run it with: rolang run examples/ai_gui.ro
// Type a question, press Ask. Needs a local Ollama server (or
// ROLANG_AI_SIM=1). With ROLANG_GUI_HEADLESS=1 it prints the layout.
rolang::import::<ai>
rolang::import::<GUI>
rolang::import::<quickprt>

stack->main() {
    window "AI Assistant" about "ask the local model" {
        label "Answer" as answer
        entry "Question" as question
        button "Ask" {
            ask question as reply;
            answer = reply;
          }
        }
        button "Quit" {
            close;
          }
        }
      }
    }
  }
}
```
</details>

<details><summary><code>examples/arduino.ro</code> — arduino.ro -- an Arduino sketch (setup/loop) in English</summary>

```ro
// arduino.ro -- an Arduino sketch (setup/loop) in English.
// Run it with: rolang run examples/arduino.ro
rolang::mod::<arduino>
rolang::import::<quickprt>
let mut n: i64 = 0;
stack->main() {
    arduino {
        setup {
            pin 13 as output;
            serial begin 9600;
          }
        }
        loop {
            led on pin 13;
            wait 1 milliseconds;
            led off pin 13;
            set analog A1 to 777;
            read analog A1 as raw;
            serial print raw;
            serial print "blink";
            n += 1;
            if n >= 2 {
                deep sleep;
              }
            }
          }
        }
      }
    }
    prt_("stopped {}", n);
  }
}
```
</details>

<details><summary><code>examples/arrays.ro</code> — arrays.ro -- arrays/slices and string operations</summary>

```ro
// arrays.ro -- arrays/slices and string operations.
// Run it with: rolang run examples/arrays.ro
rolang::import::<quickprt>
rolang::import::<errors>

class Point {
    x: i64;
    y: i64;
  }
}

build->class Point {
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
    }
  }
}

// typed array parameters: [i64] is "an array of i64", any length
build-> sum(xs: [i64]) -> i64 {
    let mut total: i64 = 0;
    for x in xs {
        total += x;
      }
    }
    return total;
  }
}

build-> max(xs: [i64]) -> i64 {
    if xs.len == 0 {
        eprt_range? ("max of an empty array");  // exit code 5 if reached
      }
    }
    let mut best: i64 = xs[0];
    for i in 1..xs.len {
        if xs[i] > best {
            best = xs[i];
          }
        }
      }
    }
    return best;
  }
}

stack->main() {
    // array literals + .len + printing whole arrays
    let scores := [10, 42, 7, 99, 23];
    prt_("scores={} len={} sum={} max={}", scores, scores.len, sum(scores), max(scores));

    // push / pop (the array variable must be mutable: scores came from :=)
    scores.push(100);
    prt_("push 100 -> {} max={}", scores, max(scores));
    prt_("pop -> {} now {}", scores.pop(), scores);

    // element assignment and ++
    scores[0] = 11;
    scores[1]++;
    prt_("mutated {}", scores);

    // sort / reverse in place, plus membership tests
    scores.sort();
    prt_("sorted {}", scores);
    scores.reverse();
    prt_("reversed {} has43={} has42={}", scores, scores.contains(43), scores.contains(42));

    // declared element type converts values: ints become floats here
    let floats: [f64] = [1, 2.5, 3];
    prt_("floats={} first={:.1}", floats, floats[0]);

    // arrays of objects, iterated with for-in
    let points := [Point(3, 4), Point(6, 8)];
    prt_("points={}", points);
    let mut total2: i64 = 0;
    for p in points {
        total2 += p.dist2();
      }
    }
    prt_("sum of dist2 = {}", total2);

    // nested arrays
    let matrix := [[1, 2], [3, 4]];
    prt_("matrix[1][0] = {}  matrix={}", matrix[1][0], matrix);

    // strings: .len, [index] -> char, iterate by character
    let word := "RoLang";
    prt_("word={} len={} [0]={} [5]={}", word, word.len, word[0], word[5]);
    let mut vowels: i64 = 0;
    for ch in word {
        if ch == 'o' || ch == 'a' {
            vowels++;
          }
        }
      }
    }
    prt_("vowels in {} = {}", word, vowels);
    prt_("len() call form = {} / {}", scores.len(), word.len());
  }
}
```
</details>

<details><summary><code>examples/backend.ro</code> — backend.ro -- a real REST backend in plain English (backend import)</summary>

```ro
// backend.ro -- a real REST backend in plain English (backend import).
// Run it with: rolang run examples/backend.ro
// It serves exactly 3 requests (serve_requests), curls itself in the
// background, prints "backend handled 3 requests and stopped", and
// exits. For a forever server, swap serve_requests(app, 18080, 3) for
// listen_on(app, 18080) and curl it from another terminal.
rolang::import::<backend>
rolang::import::<json>
rolang::import::<linux>
rolang::import::<quickprt>

build-> get_user() -> void {
    let id = request_param("id");
    let greeting = request_query("greeting");
    reply_json(200, json { "id": id, "name": "user-" + id, "greeting": greeting });
  }
}
build-> echo() -> void {
    reply_header("Content-Type", "application/json");
    reply_text(201, request_body());
  }
}
stack->main() {
    let app = create_backend();
    on_get(app, "/users/:id", get_user);
    on_post(app, "/echo", echo);
    add_health_check(app);
    allow_any_origin(app);
    ex_cmd = ["sh", "-c", "(sleep 0.5; curl -s http://127.0.0.1:18080/health; echo; curl -s http://127.0.0.1:18080/users/42?greeting=hi; echo; curl -s -X POST -H 'Content-Type: application/json' -d '{\"name\":\"Ada\"}' http://127.0.0.1:18080/echo) &"];
    serve_requests(app, 18080, 3);
    prt_("\nbackend handled 3 requests and stopped");
  }
}
```
</details>

<details><summary><code>examples/catch_error.ro</code> — catch_error.ro -- every error is reported before anything runs</summary>

```ro
// catch_error.ro -- every error is reported before anything runs.
// Run it with: rolang run examples/catch_error.ro
// `catch_error(main);` must be the first statement of stack->main()
// and `end_catch(main);` the last. With them, the compiler checks the
// whole program first and lists ALL errors (wrong types, undefined
// names, a literal 1 / 0, a literal out-of-bounds index, ...) instead
// of stopping at the first one -- and refuses to run if there is even
// one. Try it: add a bad line between the markers, e.g.
//     let z: i64 = 1 / 0;
//     prt_("{}", missing);
// and `rolang run` prints every error, categorized, and runs nothing.
// Delete `end_catch(main);` to see the placement error. This import
// is separate from `errors` (eprt_<kind> printing stays as it was),
// and programs that don't import it behave exactly as before.
rolang::import::<quickprt>
rolang::import::<catch_error>

build-> average(xs: [i64]) -> i64 {
    let mut total: i64 = 0;
    for x in xs {
        total += x;
      }
    }
    return total / xs.len;
  }
}

stack->main() {
    catch_error(main);
    let scores := [10, 20, 30, 40];
    prt_("scores={} average={} first={}", scores, average(scores), scores[0]);
    prt_("checked clean, now running");
    end_catch(main);
  }
}
```
</details>

<details><summary><code>examples/classes.ro</code> — classes.ro -- classes like Rust structs + impl, but RoLang style:</summary>

```ro
// classes.ro -- classes like Rust structs + impl, but RoLang style:
//   class Point { ... }   declares the fields (the data)
//   build->class Point { ... }   adds the methods (the behavior) -- Rust's `impl`, renamed
// Run it with: rolang run examples/classes.ro
rolang::import::<quickprt>

// --- the class block: fields only ---
class Point {
    x: i64;
    y: i64;
  }
}

class Line {
    a: Point;  // a field whose type is another class
    b: Point;
  }
}

class Counter {
    mut value: i64;  // a `mut` field can be assigned later
  }
}

class BankAccount {
    mut balance: i64;
    owner: string;
  }
}

// --- the build->class block: methods only, `self` is the object ---
build->class Point {
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
    }
  }
}

build->class Line {
    build-> length2(self) -> i64 {
        let dx: i64 = self.b.x - self.a.x;
        let dy: i64 = self.b.y - self.a.y;
        return dx * dx + dy * dy;
      }
    }
  }
}

build->class Counter {
    build-> inc(self) {
        self.value += 1;  // mut field: fine through a plain `self`
      }
    }
    build-> add(mut self, by: i64) {
        self.value += by;
      }
    }
    build-> get(self) -> i64 {
        return self.value;
      }
    }
  }
}

build->class BankAccount {
    build-> deposit(mut self, amount: i64) {
        self.balance += amount;
      }
    }
    build-> balance_now(self) -> i64 {
        return self.balance;
      }
    }
  }
}

stack->main() {
    // construction: ClassName(args) in field order, or ClassName.new(args)
    let p := Point(3, 4);
    let q := Point.new(6, 8);
    prt_("p = ({}, {}) dist2={}", p.x, p.y, p.dist2());
    prt_("q = ({}, {}) dist2={}", q.x, q.y, q.dist2());

    // objects compare by identity with == / !=
    let p2 := p;
    prt_("p == p2 (same object): {}   p == q: {}", p == p2, p == q);

    // a class-typed field, and a method call chained through it
    let line := Line(Point(0, 0), Point(3, 4));
    prt_("line length2={}", line.length2());

    // mutating methods
    let counter := Counter(10);
    counter.inc();
    counter.add(5);
    prt_("counter = {}", counter.get());
    // counter.value++;     // would also work (mut field) -- try it!

    let acct := BankAccount(100, "Ada");
    acct.deposit(50);
    prt_("{} balance = {}", acct.owner, acct.balance_now());
  }
}
```
</details>

<details><summary><code>examples/cli.ro</code> — cli.ro -- build a command-line tool with English-like syntax (CLI import)</summary>

```ro
// cli.ro -- build a command-line tool with English-like syntax (CLI import).
// Run it with: rolang run examples/cli.ro push app --env prod
//              rolang run examples/cli.ro status
//              rolang run examples/cli.ro --help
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
            } else {
                prt_("push {} to {}", target, env);
              }
            }
          }
        }
        command "status" about "show status" {
            prt_("all systems go");
          }
        }
      }
    }
  }
}
```
</details>

<details><summary><code>examples/closures.ro</code> — closures.ro -- capture-by-value, mutable cells, recursive lambdas</summary>

```ro
// closures.ro -- capture-by-value, mutable cells, recursive lambdas.
// Run it with: rolang run examples/closures.ro
rolang::import::<quickprt>
build-> apply(f: (i64) -> i64, x: i64) -> i64 { return f(x); }}
build-> twice(f: (i64) -> i64, x: i64) -> i64 { return f(f(x)); }}
stack->main() {
    let base := 10;
    let add := |x: i64| -> i64 { return x + base; }};
    let mut cnt: i64 = 0;
    let bump := || -> i64 { cnt += 1; return cnt; }};
    prt_("bump={} {} {} outer={}", bump(), bump(), bump(), cnt);
    let fib := |n: i64| -> i64 {
        if n < 2 { return n; }}
        return fib(n - 1) + fib(n - 2);
      }};
    prt_("fib10={} add={} apply={} twice={}", fib(10), add(5), apply(add, 7), twice(add, 1));
    let fns: [(i64) -> i64] = [add, |x: i64| -> i64 { return x * 3; }}];
    prt_("fns={} {}", fns[0](1), fns[1](2));
    let snap_src := 100;
    let get := || -> i64 { return snap_src; }};
    prt_("snap={}", get());
  }
}
```
</details>

<details><summary><code>examples/code.ro</code> — code.ro -- write real code in any language inside RoLang (code mod)</summary>

```ro
// code.ro -- write real code in any language inside RoLang (code mod).
// Run it with: rolang run examples/code.ro
// start_coding("python") { ... } captures the block verbatim, runs it
// with that language's toolchain, and end_code() returns the captured
// source as a `code` value from the enclosing function.
rolang::mod::<code>
rolang::import::<quickprt>

build-> code_editor() -> code {
    start_coding("python") {
        x = 41
        print("hello from python", x + 1)
    }
    end_code();
  }
}
stack->main() {
    let src: code = code_editor();
    prt_("returned {} chars of source:", src.len);
    prt_("{}", src);
    start_coding("c") {
        #include <stdio.h>
        int main(void) { printf("hello from c %d\n", 41 + 1); return 0; }
    }
    start_coding("golang") {
        package main
        import "fmt"
        func main() { fmt.Println("hello from go", 41+1) }
    }
    start_coding("ruby") {
        puts "hello from ruby #{41 + 1}"
    }
    start_coding("lua") {
        print("hello from lua " .. (41 + 1))
    }
    prt_("done");
  }
}
```
</details>

<details><summary><code>examples/code_random.ro</code> — code_random.ro -- every run picks a random language, writes the little</summary>

```ro
// code_random.ro -- every run picks a random language, writes the little
// program with the code mod, runs it, and prints the source that ran.
rolang::mod::<code>
rolang::import::<quickprt>
rolang::import::<time>
rolang::import::<systemproc>

build-> pick() -> code {
    now in nanoseconds as ns;
    process id as pid;
    let n := (ns + pid) % 5;
    if n == 0 {
        start_coding("python") {
            print("python says", 6 * 7)
        }
      }
    } else if n == 1 {
        start_coding("ruby") {
            puts "ruby says #{6 * 7}"
        }
      }
    } else if n == 2 {
        start_coding("lua") {
            print("lua says " .. 6 * 7)
        }
      }
    } else if n == 3 {
        start_coding("bash") {
            echo "bash says $((6 * 7))"
        }
      }
    } else {
        start_coding("awk") {
            BEGIN { print "awk says", 6 * 7 }
        }
      }
    }
    end_code();
  }
}

stack->main() {
    let src := pick();
    prt_("--- the code that ran ---");
    prt_("{}", src);
  }
}
```
</details>

<details><summary><code>examples/colorgirl.ro</code> — colorgirl.ro -- ANSI colors and text styles, ready-made</summary>

```ro
// colorgirl.ro -- ANSI colors and text styles, ready-made.
// Run it with: rolang run examples/colorgirl.ro
// `rolang::mod::<colorgirl>` brings in string variables holding
// escape codes: color_red (31), color_bright_red (91), the
// background color_bg_red (41) / color_bg_bright_red (101),
// effects like style_bold (1) and style_underline (4), and
// color_reset (0) to turn it all off. Add ::mod::<neon> to a
// plain color for its bright neon form: color_red::mod::<neon>
// is the same code as color_bright_red. Name your own:
// sunny::mod::<neon> = color_yellow::mod::<neon>; defines sunny.
rolang::import::<quickprt>
rolang::mod::<colorgirl>

stack->main() {
    sunny::mod::<neon> = color_yellow::mod::<neon>;
    prt_("plain {}red{} and {}neon bright red{}", color_red, color_reset, color_red::mod::<neon>, color_reset);
    prt_("{}bold{}\t{}dim italic underlined{}", style_bold, color_reset, style_dim + style_italic + style_underline, color_reset);
    prt_("{}green on blue{} and {}white on bright magenta{}", color_green + color_bg_blue, color_reset, color_white + color_bg_bright_magenta, color_reset);
    prt_("{}sunny alias{} shows the current value is: {}", sunny, color_reset, 42);
    prt_("{}hidden{}", style_hidden + "secret" + style_no_hidden, color_reset);
    prt_("{}blink{} / {}rapid{} / {}reverse{} / {}strike{} / {}double{}", style_blink, color_reset, style_blink_rapid, color_reset, style_reverse, color_reset, style_strikethrough, color_reset, style_double_underline + color_cyan, color_reset);
  }
}
```
</details>

<details><summary><code>examples/concurrency.ro</code> — concurrency.ro -- threads, processes and async tasks in English:</summary>

```ro
// concurrency.ro -- threads, processes and async tasks in English:
// Python's threading + multiprocessing + asyncio in one import.
// Run it with: rolang run examples/concurrency.ro
rolang::import::<thread/multiproc/asyncio>
rolang::import::<quickprt>

shared total = 0;
make lock guard;
make queue jobs;
make event ready;
make semaphore permits = 2;
make barrier gate = 2;

build-> square(x: i64) -> i64 {
    return x * x;
  }
}
build-> bump_locked(n: i64) -> i64 {
    for i in 0..n {
        lock guard;
        increase total by 1;
        unlock guard;
      }
    }
    return 0;
  }
}
build-> producer(n: i64) -> i64 {
    for i in 0..n {
        put i into jobs;
      }
    }
    return 0;
  }
}
build-> announce() -> i64 {
    signal ready;
    return 1;
  }
}
build-> take_perm() -> i64 {
    acquire permits;
    release permits;
    return 1;
  }
}
build-> meet() -> i64 {
    wait at barrier gate;
    return 1;
  }
}
build-> nap() -> i64 {
    sleep for 20 milliseconds;
    return 5;
  }
}
stack->main() {
    start thread square(7) as t1;
    result of t1 as a;
    prt_("thread square={}", a);
    start process square(9) as p1;
    wait for p1 as b;
    prt_("process square={}", b);
    start task square(11) as a1;
    await a1 as c;
    prt_("task square={}", c);
    gather jobs t1, p1, a1 as all;
    prt_("gather={}", all);
    start thread bump_locked(50) as w1;
    start thread bump_locked(50) as w2;
    wait for w1;
    wait for w2;
    read total as cur;
    prt_("total={}", cur);
    run square in parallel process over[1, 2, 3, 4] as squares;
    prt_("parallel={}", squares);
    start thread producer(4) as prod;
    wait for prod;
    size of jobs as n;
    prt_("queue size={}", n);
    take from jobs as first;
    take from jobs as second;
    prt_("took {} {}", first, second);
    start task announce() as ann;
    await ann as annr;
    wait for signal ready within 1000 milliseconds as ok;
    prt_("event ready={} ann={}", ok, annr);
    start task take_perm() as tp;
    await tp as tpr;
    prt_("sem={}", tpr);
    start task meet() as m1;
    start task meet() as m2;
    await m1 as mr1;
    await m2 as mr2;
    prt_("barrier={}{}", mr1, mr2);
    start timer nap() after 10 milliseconds as tm;
    await tm as tv;
    prt_("timer={}", tv);
    worker count as cpus;
    prt_("cpus positive={}", cpus > 0);
  }
}
```
</details>

<details><summary><code>examples/control.ro</code> — control.ro -- every loop form, break/continue, defer ordering, deep recursion</summary>

```ro
// control.ro -- every loop form, break/continue, defer ordering, deep recursion.
// Run it with: rolang run examples/control.ro
rolang::import::<quickprt>
build-> cleanup(tag: string) { prt_("cleanup {}", tag); }}
build-> early(n: i64) -> i64 {
    defer cleanup("early");
    if n > 0 { return 1; }
    }
    return 2;
  }
}
build-> deep(n: i64) -> i64 {
    if n <= 0 { return 0; }
    }
    return deep(n - 1) + 1;
  }
}
stack->main() {
    defer prt_("main defer B");
    defer prt_("main defer A");
    let mut total: i64 = 0;
    for j := 0; j < 20; j++ {
        if j == 3 { continue; }
        }
        if j == 7 { break; }
        }
        total += j;
      }
    }
    prt_("cfor={}", total);
    let mut k: i64 = 0;
    for k < 3 { prt_("cond {}", k); k++; }
    }
    let mut n: i64 = 3;
    while n > 0 { prt_("while {}", n); n--; }
    }
    for i in 1..=3 { prt_("range {}", i); }
    }
    prt_("early={} {} deep={}", early(1), early(0), deep(900));
    defer cleanup("last registered runs first");
    prt_("body done");
  }
}
```
</details>

<details><summary><code>examples/core.ro</code> — core.ro -- integer widths/wrapping, operators, precedence and truthiness</summary>

```ro
// core.ro -- integer widths/wrapping, operators, precedence and truthiness.
// Run it with: rolang run examples/core.ro
rolang::import::<quickprt>
stack->main() {
    let a: i8 = 127;
    let b: i8 = a + 1;
    let c: u8 = 255;
    let d: u8 = c + 1;
    let e: i32 = 2000000000;
    let f: f32 = 0.1;
    let g: u64 = 0xFFFFFFFFFFFFFFFF;
    prt_("i8={} u8={} i32={} f32={} u64={}", b, d, e + e, f, g);
    let mut x: i64 = 17;
    x += 3; x -= 5; x *= 4; x /= 3; x %= 7;
    x++; x--;
    prt_("x={} prec={}", x, 2 + 3 * 4 - 10 / 2);
    prt_("cmp={} {} {} {} {}", 1 < 2, 2 <= 2, 3 > 4, 4 >= 4, 5 == 5);
    prt_("logic={} {} {}", true && false, true || false, !true);
    prt_("bitwise={} {} {} {} {} {}", 12 & 10, 12 | 10, 12 ^ 10, ~5, 1 << 10, 256 >> 4);
    let mut m: i64 = 12;
    m &= 10; m |= 3; m ^= 1;
    prt_("bitwise-compound={} shift-prec={}", m, 1 + 2 << 3);
    prt_("math={:.2} {:.2} {:.2} {:.2} {} {} {}", sqrt(81.0), pow(2.0, 10.0), floor(3.7), ceil(3.2), abs(-7), min(4, 9), max(4, 9));
    prt_("bit-scale={}", 1_000_000 + 0x10 + 5);
    if 0 { prt_("zero-true"); }
    } else { prt_("zero-falsy"); }
    }
    if "" { prt_("empty-true"); }
    } else { prt_("empty-falsy"); }
    }
  }
}
```
</details>

<details><summary><code>examples/data_file_system.ro</code> — data_file_system.ro -- tables, charts, statistics, simple models and</summary>

```ro
// data_file_system.ro -- tables, charts, statistics, simple models and
// a dashboard in one English import (Pandas + NumPy + Matplotlib +
// Seaborn + Plotly-style charts + SciPy + scikit-learn basics +
// Streamlit-style dashboard, SPEC 10.34).
// Run it with: rolang run examples/data_file_system.ro
// It writes sales_by_region.svg, sales_dashboard.html and
// region_revenue.csv into the current directory.
rolang::import::<data_file_system>
rolang::import::<quickprt>

stack->main() {
    load csv "examples/data_sales.csv" as sales;
    prt_("sales: {} rows x {} cols", sales.rows, sales.cols);
    show sales;

    average of "revenue" in sales as avg;
    total of "revenue" in sales as tot;
    prt_("average revenue = {:.2} (total {})", avg, tot);

    keep rows of sales where revenue > 60 as big;
    count of big as nbig;
    prt_("rows with revenue over 60 = {}", nbig);

    summarize sales by "region" with total "revenue", average "units" as by_region;
    show by_region;

    make column "gross" in sales from revenue * 1.1;
    correlation between "units" and "revenue" in sales as r;
    prt_("units/revenue correlation = {:.4}", r);

    fit line to sales with x "units" and y "revenue" as model;
    predict model with x 10 as yhat;
    prt_("model: slope={:.4} intercept={:.4} score={:.4} predict(10)={:.2}",
    model.slope, model.intercept, model.score, yhat);

    bar chart sales by "region" and "revenue" to "sales_by_region.svg";
    make dashboard from sales titled "Harbor Market Sales" saved to "sales_dashboard.html";
    save table by_region to "region_revenue.csv";
    prt_("wrote sales_by_region.svg, sales_dashboard.html and region_revenue.csv");
  }
}
```
</details>

<details><summary><code>examples/enums.ro</code> — enums.ro -- payload enums and exhaustive consultate:: dispatch</summary>

```ro
// enums.ro -- payload enums and exhaustive consultate:: dispatch.
// Run it with: rolang run examples/enums.ro
rolang::import::<quickprt>
enum Status { Operational, Warning, Offline }
}
enum Event { Hit(i64), Miss, Respawn(string) }
}
enum Shape { Circle(f64), Rect(f64, f64) }
}
stack->main() {
    let st := Status::Warning;
    let ev := Event::Hit(42);
    prt_("status={} ev={} eq={}", st, ev, Status::Warning == st);
    consultate::(ev) {
        Event::Hit(n) => { prt_("hit {}", n); }}
        Event::Miss => { prt_("miss"); }}
        Event::Respawn(at) => { prt_("respawn {}", at); }}
      }
    }
    let sh := Shape::Rect(3.0, 4.0);
    consultate::(sh) {
        Shape::Circle(r) => { prt_("circle r={:.1}", r); }}
        Shape::Rect(w, h) => { prt_("rect {}x{}", w, h); }}
      }
    }
    let st2 := Status::Operational;
    consultate::(st2) {
        Status::Operational => { prt_("operational"); }}
        _ => { prt_("other"); }}
      }
    }
  }
}
```
</details>

<details><summary><code>examples/errors.ro</code> — errors.ro -- the errors import: categorized error printing</summary>

```ro
// errors.ro -- the errors import: categorized error printing.
//
//   eprt_<kind>("...")   warns: error[<kind>]: ... to stderr, program keeps going
//   eprt_<kind>?("...")  fatal: same line to stderr, then the program exits
//                        with that kind's exit code (see README for all kinds)
//
// Run it:  rolang run examples/errors.ro
// The last lines are never reached: loading "missing" is fatal (exit code 2).
rolang::import::<quickprt>
rolang::import::<errors>

build-> load(name: string) -> string {
    if name == "" {
        eprt_file("no config name given, using defaults");  // warning only (no ?)
        return "defaults";
      }
    }
    if name == "missing" {
        eprt_file? ("could not open '{}'", name);  // fatal: exits with code 2
      }
    }
    return "loaded " + name;
  }
}

build-> divide(a: i64, b: i64) -> i64 {
    if b == 0 {
        eprt_divzero? ("cannot divide {} by {}", a, b);  // fatal: exits with code 3
      }
    }
    return a / b;
  }
}

stack->main() {
    eprt_state("demo started (this warning does not stop the program)");
    prt_("config: {}", load(""));
    prt_("17 / 5 = {}", divide(17, 5));

    let hp: i64 = 80;
    if hp < 0 {
        eprt_assert? ("hp must not be negative, got {}", hp);  // would exit with code 11
      }
    }

    prt_("now loading the missing file...");
    prt_("result: {}", load("missing"));  // never prints: eprt_file? exits first (code 2)
  }
}
```
</details>

<details><summary><code>examples/errors_io.ro</code> — errors_io.ro -- Result/? propagation and the io builtins</summary>

```ro
// errors_io.ro -- Result/? propagation and the io builtins.
// Run it with: rolang run examples/errors_io.ro
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>
build-> double_it(s: string) -> Result[i64, parse] {
    let n := parse_i64(s)?;
    return ok(n * 2);
  }
}
stack->main() -> Result[i64, file] {
    eprt_file("warn: using defaults");
    eprt_state("state note (continues)");
    let r := double_it("21");
    if r.ok { prt_("double={}", r.value); }
    }
    let bad := double_it("xyz");
    if bad.ok { prt_("bad={}", bad.value); }
    } else { eprt_parse("handled: {} [kind={}]", bad.message, bad.kind); }
    }
    let w := write_file("/tmp/opencode/bigtest_note.txt", "hello io\n");
    if w.ok { prt_("wrote exists={}", file_exists("/tmp/opencode/bigtest_note.txt")); }
    }
    let content := read_file("/tmp/opencode/bigtest_note.txt")?;
    prt_("read='{}' len={}", content, content.len);
    prt("name? ");
    let line := readln();
    prt_("got line='{}'", line);
    let f := parse_f64("2.5");
    if f.ok { prt_("f={:.1}", f.value); }
    }
    return ok(0);
  }
}
```
</details>

<details><summary><code>examples/esp32.ro</code> — esp32.ro -- the ESP32 device vocabulary: GPIO, PWM, analog, touch, sensors, buses, WiFi, Bluetooth</summary>

```ro
// esp32.ro -- the ESP32 device vocabulary: GPIO, PWM, analog, touch, sensors, buses, WiFi, Bluetooth.
// Run it with: rolang run examples/esp32.ro
rolang::mod::<esp32>
rolang::import::<quickprt>
stack->main() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        read pin 2 as level;
        prt_("led={}", level);
        set analog pin 34 to 3000;
        read analog pin 34 as raw;
        prt_("analog={}", raw);
        pwm pin 4 duty 128;
        set dac pin 25 to 200;
        touch pin 4;
        read touch pin 4 as th;
        prt_("touch={}", th);
        release touch pin 4;
        read touch pin 4 as th2;
        prt_("released={}", th2);
        set temperature to 31.5;
        read temperature as temp;
        prt_("temp={}", temp);
        set hall sensor to - 42;
        read hall sensor as hall;
        prt_("hall={}", hall);
        wifi connect "home" "secret";
        wifi status as ws;
        prt_("wifi={}", ws);
        wifi disconnect;
        wifi status as ws2;
        prt_("wifi2={}", ws2);
        bluetooth advertise "RoLangESP";
        bluetooth name as bn;
        prt_("bt={}", bn);
        serial begin 115200;
        serial print "from serial";
        simulate i2c 104 with "pong";
        i2c begin;
        i2c send to 105 "ping";
        i2c receive from 105 as sent;
        prt_("i2c-sent={}", sent);
        i2c receive from 104 as data;
        prt_("i2c={}", data);
        spi begin;
        spi send "loopback";
        spi receive as echoed;
        prt_("spi={}", echoed);
        watchdog on;
        wait 1 milliseconds;
        every 1 milliseconds 2 times {
            prt_("tick");
          }
        }
        deep sleep;
        prt_("unreachable");
      }
    }
    prt_("done");
  }
}
```
</details>

<details><summary><code>examples/everything.ro</code> — everything.ro -- EVERYTHING RoLang can do, in one program</summary>

```ro
// everything.ro -- EVERYTHING RoLang can do, in one program.
//
// Imports (19 of the 28: quickprt, errors, io, linux, CLI, GUI,
// socket, filesys, ai, sql, systemproc, hashit, json,
// thread/multiproc/asyncio, time, wifi, blues, request) and mods
// (6 of the 7: code, esp32, arduino, raspberrypi, flipper, web_dev);
// functions, classes + build->class,
// generics (interfaces, bounds, generic methods), closures, enums +
// consultate::, arrays, strings, loops in all forms, defer,
// Result + `?` propagation, io builtins, linux execution, CLI blocks,
// GUI windows, socket probe/scan/ask, spawn, error kinds, formatting
// placeholders. Device/network demos are defined, not called below
// (the runnable versions live in their own example files).
//
// Run interpreted:  rolang run examples/everything.ro
// Run compiled:     rolang compile examples/everything.ro -o everything && ./everything
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>
rolang::import::<linux>
rolang::import::<CLI>
rolang::import::<GUI>
rolang::import::<socket>
rolang::import::<filesys>
rolang::import::<ai>
rolang::import::<sql>
rolang::import::<systemproc>
rolang::import::<hashit>
rolang::import::<json>
rolang::import::<thread/multiproc/asyncio>
rolang::import::<time>
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<request>
rolang::import::<netty>
rolang::mod::<code>
rolang::mod::<esp32>
rolang::mod::<arduino>
rolang::mod::<raspberrypi>
rolang::mod::<flipper>
rolang::mod::<web_dev>

// ---------- globals ----------
let mut score: i64 = 0;               // Rust-style let mut global
pub let app_name: string = "RoLang";  // pub global (visible to modules)

// ---------- classes: `class` = fields, `build->class` = methods (Rust impl, renamed) ----------
class Point {
    x: i64;
    y: i64;
  }
}

build->class Point {
    build-> dist2(self) -> i64 {
        return self.x * self.x + self.y * self.y;
      }
    }
  }
}

class BankAccount {
    mut balance: i64;
    owner: string;
    history: [i64];  // a field typed as an array of i64
  }
}

build->class BankAccount {
    build-> deposit(mut self, amount: i64) {
        self.balance += amount;
        self.history.push(amount);
      }
    }
    build-> withdraw(mut self, amount: i64) -> Result[bool, assert] {
        if amount > self.balance {
            return err_assert("insufficient funds");
          }
        }
        self.balance -= amount;
        self.history.push(-amount);
        return ok(true);
      }
    }
  }
}

// ---------- generics: interface, class, generic method, enum, bounds ----------
interface Getter<T> {
    build-> get(self) -> T;
  }
}

class Box<T>: Getter<T> {
    mut value: T;
  }
}

build->class Box {
    build-> get(self) -> T { return self.value; }}
    build-> wrap<U>(x: U) -> Box<U> { return Box(x); }}
  }
}

enum Option<T> { Some(T), None }}

build-> unwrap_get<T, G: Getter<T>>(g: G) -> T { return g.get(); }}

// ---------- functions: build-> with typed params and -> return ----------
build-> factorial(n: i64) -> i64 {
    if n <= 1 {
        return 1;
      }
    }
    return n * factorial(n - 1);  // recursion
  }
}

build-> sum(xs: [i64]) -> i64 {
    let mut total: i64 = 0;
    for x in xs {
        total += x;
      }
    }
    return total;
  }
}

// ---------- Result helpers with `?` propagation ----------
build-> parse_positive(s: string) -> Result[i64, parse] {
    let n := parse_i64(s)?;  // propagates parse errors up
    if n < 0 {
        return err_parse("negative number");
      }
    }
    return ok(n);
  }
}

build-> load_score(path: string) -> Result[i64, file] {
    let content := read_file(path)?;
    let parsed := parse_i64(content);
    if parsed.ok {
        return ok(parsed.value);
      }
    }
    return err_file(parsed.message);
  }
}

build-> load_score_wrap(path: string) -> Result[i64, file] {
    let r := load_score(path);  // inspect manually instead of ?
    if r.ok {
        return ok(r.value);
      }
    }
    return r;
  }
}

// ---------- CLI + GUI demos (defined, not called here) ----------
// Runnable versions live in examples/cli.ro and examples/gui.ro. They
// are only defined (never called) in this tour: a live cli block
// dispatches on argv and exits, and a live window blocks until closed.
build-> cli_demo() {
    cli "demo" about "example CLI" {
        command "go" about "say go" {
            prt_("go!");
          }
        }
      }
    }
  }
}
build-> gui_demo() {
    window "Demo" {
        label "Demo window" as note
        button "Close" {
            close;
          }
        }
      }
    }
  }
}

// Socket demo (defined, not called: runnable version is socket.ro).
build-> sock_demo() {
    set_client("127.0.0.1:9000") {
        connect;
        send "hello";
        receive as reply;
        prt_("reply: {}", reply);
        close;
      }
    }
  }
}

// Socket probe/scan/ask demo (defined, not called: runnable versions
// are socket.ro and the socket tour cases in tests/run_ten_each.py).
build-> socket_probe_demo() {
    probe "127.0.0.1:9000" as open_now;
    scan "127.0.0.1" 9000..9002 as open_ports;
    prt_("open={} ports={}", open_now, open_ports);
    set_client("127.0.0.1:9000") {
        probe as peer_open;
        connect;
        ask "ping" as reply;
        prt_("peer={} reply={}", peer_open, reply);
        close;
      }
    }
  }
}

// Request demo (defined, not called: runnable version is request.ro).
build-> request_demo() {
    request get "https://api.example.com/users" with param "page" "2" with header "Accept" "application/json" with timeout 10 as reply;
    prt_("status={} ok={}", reply.status_code, reply.ok);
    let s := make_session();
    session_header(s, "Authorization", "Bearer token123");
    let r := session_get(s, "https://api.example.com/me");
    prt_("me={} len={}", r.status_code, r.content_length);
    request post "https://api.example.com/users" with json "{\"name\": \"Ada\"}" as created;
    prt_("created={}", created.status_code);
  }
}

// Netty demo (defined, not called: runnable version is netty.ro).
build-> netty_demo() {
    let nics := network_interfaces();
    prt_("nics={} my_ip={}", nics, local_ip());
    prt_("subnet={} inside={}", cidr_network("192.168.1.77/24"), in_subnet("10.1.2.3", "10.0.0.0/8"));
    netty resolve "localhost" as addrs;
    netty in subnet "10.1.2.3" inside "10.0.0.0/8" as yes;
    prt_("stmt {} {}", addrs.len, yes);
  }
}

// ESP32 demo (defined, not called: runnable version is esp32.ro).
build-> esp_demo() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        pin 34 as input;
        read analog pin 34 as raw;
        prt_("analog={}", raw);
        deep sleep;
      }
    }
  }
}

// Arduino + Raspberry Pi demos (defined, not called: see arduino.ro
// and raspberrypi.ro for the runnable versions).
build-> arduino_demo() {
    arduino {
        setup {
            pin 13 as output;
          }
        }
        loop {
            led on pin 13;
            deep sleep;
          }
        }
      }
    }
  }
}
build-> pi_demo() {
    raspberrypi {
        pin 17 as output;
        led on pin 17;
        deep sleep;
      }
    }
  }
}

// Flipper demo (defined, not called: runnable version is
// flipper_zero.ro / flipper_one.ro).
build-> flipper_demo() {
    flipper {
        listen for subghz signal as heard;
        prt_("heard={}", heard);
        run hardware debug as report;
        prt_("debug={}", report);
        scan for bluetooth devices as ble_devices;
        prt_("ble={}", ble_devices);
      }
    }
  }
}

// Filesys demo (defined, not called: runnable version is filesys.ro).
build-> filesys_demo() {
    create_file("/tmp/opencode/filesys_demo/demo.txt");
    write_file("hello");
    write_file_newline("filesys");
    close_file;
    read_text("/tmp/opencode/filesys_demo/demo.txt") as content;
    prt_("demo='{}'", content);
  }
}

// AI demo (defined, not called: runnable versions are ai.ro,
// ai_cli.ro and ai_gui.ro).
build-> ai_demo() {
    ask "Say hello" as reply;
    prt_("AI: {}", reply);
  }
}

// Wi-Fi + Bluetooth demos (defined, not called: runnable version is
// wifi_blues.ro).
build-> wifi_demo() {
    let open_ok := name_and_start_wifi("Home Net");
    let secured := name_and_start_wifi("Cafe").create_password("password123");
    prt_("wifi {} {} active={}", open_ok, secured, wifi_hotspot_active());
    prt_("hotspot={}", start_wifi_hotspot("Home Net", "password123"));
    prt_("stopped={}", stop_wifi_hotspot());
  }
}
build-> blues_demo() {
    let bt := name_and_start_blues("My Blues").create_password("1234");
    prt_("bluetooth={} name={}", bt, bluetooth_name());
    prt_("discoverable={}", set_bluetooth_discoverable(true));
  }
}

// SQL demo (defined, not called: runnable version is sql.ro).
build-> sql_demo() {
    open_database(":memory:");
    create table notes(text text);
    insert into notes values("hello sql");
    select text from notes {
        prt_("note: {}", text);
      }
    }
    close_database;
  }
}

// Systemproc demo (defined, not called: runnable version is systemproc.ro).
build-> sysproc_demo() {
    platform as p;
    processor count as cpus;
    prt_("{} on {} cores", p, cpus);
  }
}

// Hashit demo (defined, not called: runnable version is hashit.ro).
build-> hash_demo() {
    hash "sha256" of "hello" as h;
    prt_("sha256={}", h);
  }
}

// JSON demo (defined, not called: runnable version is json.ro).
build-> json_demo() {
    let lit = json { "name": "Ada", "age": 36 };
    to json lit as text;
    prt_("json={}", text);
  }
}
// Concurrency demo (defined, not called: runnable version is concurrency.ro).
build-> conc_square(x: i64) -> i64 {
    return x * x;
  }
}
build-> conc_demo() {
    start thread conc_square(3) as j;
    spawn conc_square(7) as t0;
    result of j as r;
    result of t0 as sr;
    prt_("square={} spawn={}", r, sr);
  }
}
// Time demo (defined, not called: runnable version is time.ro).
build-> time_demo() {
    parse time "%Y-%m-%d" from "2026-06-15" as t;
    year of t as y;
    prt_("year={}", y);
  }
}

// Code demo (defined, not called: runnable version is code.ro).
build-> code_demo() -> code {
    start_coding("python") {
        print("hello from python")
    }
    end_code();
  }
}

// Web dev demo (defined, not called: runnable version is web_dev.ro).
build-> web_demo() -> code {
    let page_html := web_demo_html();
    let page_css := web_demo_css();
    let page_js := web_demo_js();
    return build_web_page(page_html, page_css, page_js);
  }
}
build-> web_demo_html() -> code {
    start_coding("html") {
        <p>hello from everything.ro</p>
    }
    end_code();
  }
}
build-> web_demo_css() -> code {
    start_coding("css") {
        p { color: navy; }
    }
    end_code();
  }
}
build-> web_demo_js() -> code {
    start_coding("javascript") {
        console.log("everything web demo");
    }
    end_code();
  }
}

// ---------- main: stack->main ----------
stack->main() -> Result[i64, file] {
    defer prt_("defer: cleanup ran (registered first, runs last)");
    defer prt_("defer: cleanup ran (registered second, runs first)");

    // ----- variables: Rust let / let mut, Go := -----
    let player := "Ada";    // := inferred + mutable
    let mut hp: i64 = 100;  // let mut with type
    let pi: f64 = 3.14159265;
    let alive: bool = true;
    let grade: char = 'S';
    prt_("{} {} hp={} alive={} grade={}", app_name, player, hp, alive, grade);

    // ----- C-style arithmetic and precedence -----
    let a: i64 = 17;
    let b: i64 = 5;
    prt_("arith: {} {} {} {} {} (2+3*4={})", a + b, a - b, a * b, a / b, a % b, 2 + 3 * 4);
    prt_("bitwise: {} {} {} {} {} {}", a & b, a | b, a ^ b, ~a, a << 2, a >> 2);
    prt_("math: sqrt={:.2} pow={:.2} abs={} min={} max={}", sqrt(81.0), pow(2.0, 10.0), abs(-a), min(a, b), max(a, b));
    hp -= 25;
    prt_("hp after -= 25: {}", hp);

    // ----- strings: concat, compare, .len, indexing, chars -----
    let word := "RoLang";
    let greeting := "Hello, " + player + "!";
    if greeting == "Hello, Ada!" {
        prt_("{} len={} [0]={} vowels check", greeting, word.len, word[0]);
      }
    }
    let mut vowels: i64 = 0;
    for ch in word {
        if ch == 'o' || ch == 'a' {
            vowels++;
          }
        }
      }
    }
    prt_("vowels in {} = {}", word, vowels);

    // ----- arrays: literal, push/pop, len, index, assignment, iteration -----
    let mut scores := [10, 42, 7, 99, 23];
    prt_("scores={} len={} sum={}", scores, scores.len, sum(scores));
    scores.push(100);
    prt_("push -> {} pop -> {}", scores, scores.pop());
    scores[0] = 11;
    scores[1]++;
    prt_("mutated {}", scores);
    scores.sort();
    prt_("sorted {}", scores);
    scores.reverse();
    prt_("reversed {} has43={}", scores, scores.contains(43));
    let floats: [f64] = [1, 2.5, 3];
    prt_("floats={} first={:.1}", floats, floats[0]);

    // ----- nested arrays + objects in arrays -----
    let points := [Point(3, 4), Point(6, 8)];
    prt_("points={}", points);
    let mut t2: i64 = 0;
    for p in points {
        t2 += p.dist2();
      }
    }
    prt_("sum of dist2 = {}", t2);

    // ----- classes and methods -----
    let acct := BankAccount(100, "Ada", [50]);
    acct.deposit(25);
    let w := acct.withdraw(200);
    if w.ok {
        prt_("withdraw ok, balance={}", acct.balance);
      }
    } else {
        eprt_assert("withdraw failed: {} [kind={}]", w.message, w.kind);
      }
    }
    acct.withdraw(30);
    prt_("account {} balance={} history={}", acct.owner, acct.balance, acct.history);

    // ----- recursion + functions -----
    prt_("factorial(6)={}", factorial(6));
    score += 40;
    prt_("global score={}", score);

    // ----- loops: range-for, C-for, condition-for, while -----
    prt_("range: ");
    for i in 1..4 {
        prt("{} ", i);
      }
    }
    prt_("");
    let mut total: i64 = 0;
    for j := 0; j < 10; j++ {
        if j == 2 {
            continue;
          }
        }
        if j == 5 {
            break;
          }
        }
        total += j;
      }
    }
    prt_("C-for total={}", total);
    let mut k: i64 = 0;
    for k < 2 {
        prt_("cond-for k={}", k);
        k++;
      }
    }
    let mut n: i64 = 3;
    while n > 0 {
        prt_("countdown {}", n);
        n--;
      }
    }

    // ----- boolean logic -----
    if alive && hp > 0 || !alive {
        prt_("still in the game");
      }
    }

    // ----- io + Result: read/parse with ? and manual inspection -----
    let input := "score=99";
    let parsed := parse_i64("99");
    if parsed.ok {
        prt_("parse_i64 ok value={} kind='{}'", parsed.value, parsed.kind);
      }
    } else {
        eprt_parse("parse failed: {} [kind={}]", parsed.message, parsed.kind);
      }
    }
    let bad := parse_i64("xyz");
    if bad.ok {
        prt_("bad parsed {}", bad.value);
      }
    } else {
        eprt_parse("bad parse handled: {} [kind={}]", bad.message, bad.kind);
      }
    }
    let pos := parse_positive("42");
    if pos.ok {
        prt_("parse_positive ok={}", pos.value);
      }
    }
    let neg := parse_positive("-5");
    if neg.ok {
        prt_("neg ok={}", neg.value);
      }
    } else {
        eprt_parse("neg handled: {}", neg.message);
      }
    }

    // write then read back (propagating file errors with ?)
    let wres := write_file("/tmp/opencode/rolang-everything.txt", "12345");
    if wres.ok {
        prt_("wrote demo file exists={}", file_exists("/tmp/opencode/rolang-everything.txt"));
      }
    } else {
        eprt_file? ("write failed: {}", wres.message);
      }
    }
    let via := read_file("/tmp/opencode/rolang-everything.txt")?;
    prt_("read_file -> '{}' len={}", via, via.len);
    let sc := load_score_wrap("/tmp/opencode/rolang-everything.txt");
    if sc.ok {
        prt_("load_score_wrap={}", sc.value);
      }
    } else {
        prt_("load_score_wrap err kind={}", sc.kind);
      }
    }
    let missing := load_score_wrap("/tmp/opencode/rolang-everything-missing.txt");
    if missing.ok {
        prt_("missing ok={}", missing.value);
      }
    } else {
        eprt_file("missing handled (continuing): {} [kind={}]", missing.message, missing.kind);
      }
    }

    // ----- generics: inference, interfaces, bounds, generic methods -----
    let bx := Box(42);
    let gg: Getter<i64> = bx;
    let oo := Option::Some(7);
    prt_("generic box={} iface={} bound={} wrap={} opt={}", bx.get(), gg.get(), unwrap_get<i64, Box<i64>>(bx), bx.wrap("hi").get(), oo);

    // ----- closures: capture-by-value, stored generic lambda -----
    let base2 := 10;
    let add2 := |x: i64| -> i64 { return x + base2; }};
    let id2 := |<T>|x: T| -> T { return x; }};
    let incl := |<T>|x: T, inc: T| -> T { return x + inc; }};
    prt_("closure={} id={} {} incl={}", add2(5), id2(1), id2("s"), incl(40, 2));

    // ----- enums + consultate:: -----
    consultate::(oo) {
        Option::Some(v) => { prt_("some {}", v); }}
        Option::None => { prt_("none"); }}
      }
    }

    // ----- linux: run a command, then a code file -----
    ex_cmd = ["echo", "ran via ex_cmd"];
    ex_lang({./examples/hello.py});
    ex_cmd_&_lang = ["echo", "combined:", "{./examples/hello.py}"];

    // ----- CLI + GUI + socket: demos above (see cli.ro/gui.ro/socket.ro) -----

    // ----- formatting: every placeholder kind -----
    prt_("pi={:.2} full={}", pi, pi);
    prt_("hex={:#x} bin={:b} oct={:o} bin8={:08b}", 255, 5, 8, 10);
    prt_("padded={:05} wide=[{:6}] braces={{{}}}", 42, 42, "{}");

    // ----- eprt_ plain stderr -----
    eprt_("plain stderr line (eprt_)");
    eprt_state("state warning (continues)");

    // ----- return from main via Result -----
    // (the tour score becomes the process exit code: expect exit 40)
    return ok(score);
  }
}
```
</details>

<details><summary><code>examples/features.ro</code> — A tour of the RoLang mix: C operators and semicolons,</summary>

```ro
// A tour of the RoLang mix: C operators and semicolons,
// Rust let/mut/fn/range-for, Go := /defer/for-header,
// generics, closures, enums + consultate::, CLI blocks, GUI windows,
// sockets (set_client/set_server).
// Run it with: rolang run examples/features.ro
rolang::import::<quickprt>
rolang::import::<CLI>
rolang::import::<GUI>
rolang::import::<socket>
rolang::import::<filesys>
rolang::import::<ai>
rolang::import::<sql>
rolang::import::<systemproc>
rolang::import::<hashit>
rolang::import::<json>
rolang::import::<thread/multiproc/asyncio>
rolang::import::<time>
rolang::mod::<code>
rolang::mod::<esp32>
rolang::mod::<arduino>
rolang::mod::<raspberrypi>

build-> first<T>(xs: [T]) -> T { return xs[0]; }}

class Box<T> { mut value: T; }}
build->class Box { build-> get(self) -> T { return self.value; }} }}

enum Option<T> { Some(T), None }}

build-> describe(label: string, n: i64) -> string {
    if n % 2 == 0 {
        return label + " is even";
      }
    } else {
        return label + " is odd";
      }
    }
  }
}

build-> cleanup(tag: string) {
    prt_("cleanup: {}", tag);
  }
}

// CLI + GUI demos (defined, not called: runnable versions are
// examples/cli.ro and examples/gui.ro).
build-> cli_demo() {
    cli "demo" about "example CLI" {
        command "go" about "say go" {
            prt_("go!");
          }
        }
      }
    }
  }
}
build-> gui_demo() {
    window "Demo" {
        label "Demo window" as note
        button "Close" {
            close;
          }
        }
      }
    }
  }
}

// Socket demo (defined, not called: runnable version is socket.ro).
build-> sock_demo() {
    set_client("127.0.0.1:9000") {
        connect;
        send "hello";
        receive as reply;
        prt_("reply: {}", reply);
        close;
      }
    }
  }
}

// ESP32 demo (defined, not called: runnable version is esp32.ro).
build-> esp_demo() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        pin 34 as input;
        read analog pin 34 as raw;
        prt_("analog={}", raw);
        deep sleep;
      }
    }
  }
}

// Arduino + Raspberry Pi demos (defined, not called: see arduino.ro
// and raspberrypi.ro for the runnable versions).
build-> arduino_demo() {
    arduino {
        setup {
            pin 13 as output;
          }
        }
        loop {
            led on pin 13;
            deep sleep;
          }
        }
      }
    }
  }
}
build-> pi_demo() {
    raspberrypi {
        pin 17 as output;
        led on pin 17;
        deep sleep;
      }
    }
  }
}

// Filesys demo (defined, not called: runnable version is filesys.ro).
build-> filesys_demo() {
    create_file("/tmp/opencode/filesys_demo/demo.txt");
    write_file("hello");
    write_file_newline("filesys");
    close_file;
    read_text("/tmp/opencode/filesys_demo/demo.txt") as content;
    prt_("demo='{}'", content);
  }
}

// AI demo (defined, not called: runnable versions are ai.ro,
// ai_cli.ro and ai_gui.ro).
build-> ai_demo() {
    ask "Say hello" as reply;
    prt_("AI: {}", reply);
  }
}

// SQL demo (defined, not called: runnable version is sql.ro).
build-> sql_demo() {
    open_database(":memory:");
    create table notes(text text);
    insert into notes values("hello sql");
    select text from notes {
        prt_("note: {}", text);
      }
    }
    close_database;
  }
}

// Systemproc demo (defined, not called: runnable version is systemproc.ro).
build-> sysproc_demo() {
    platform as p;
    processor count as cpus;
    prt_("{} on {} cores", p, cpus);
  }
}

// Hashit demo (defined, not called: runnable version is hashit.ro).
build-> hash_demo() {
    hash "sha256" of "hello" as h;
    prt_("sha256={}", h);
  }
}

// JSON demo (defined, not called: runnable version is json.ro).
build-> json_demo() {
    let lit = json { "name": "Ada", "age": 36 };
    to json lit as text;
    prt_("json={}", text);
  }
}
// Concurrency demo (defined, not called: runnable version is concurrency.ro).
build-> conc_square(x: i64) -> i64 {
    return x * x;
  }
}
build-> conc_demo() {
    start thread conc_square(3) as j;
    result of j as r;
    prt_("square={}", r);
  }
}
// Time demo (defined, not called: runnable version is time.ro).
build-> time_demo() {
    parse time "%Y-%m-%d" from "2026-06-15" as t;
    year of t as y;
    prt_("year={}", y);
  }
}

// Code demo (defined, not called: runnable version is code.ro).
build-> code_demo() -> code {
    start_coding("python") {
        print("hello from python")
    }
    end_code();
  }
}

stack->main() {
    defer cleanup("main is done");  // Go-style defer (runs last, LIFO)

    // Rust range-for, exclusive and inclusive
    for i in 1..4 {
        prt("{} ", i);
      }
    }
    prt_("");
    for i in 1..=3 {
        prt("{} ", i);
      }
    }
    prt_("");

    // C/Go-style for with init, condition and post statement
    let mut total: i64 = 0;
    for j := 0; j < 4; j++ {
        total += j;
        if j == 2 {
            continue;
          }
        }
        prt_("j={} total={}", j, total);
      }
    }

    // while loop
    let mut n: i64 = 3;
    while n > 0 {
        prt_("countdown {}", n);
        n--;
        if n == 1 {
            break;
          }
        }
      }
    }

    // Go-style condition-only for (like while)
    let mut k: i64 = 0;
    for k < 2 {
        prt_("k={}", k);
        k++;
      }
    }

    // Generics (inferred or explicit) + a stored generic lambda
    let bx := Box(42);
    let id := |<T>|x: T| -> T { return x; }};
    prt_("first={} box={} id={} {}", first([10, 20]), bx.get(), id(1), id("s"));

    // Enums + consultate::
    let oo := Option::Some(7);
    consultate::(oo) {
        Option::Some(v) => { prt_("some {}", v); }}
        Option::None => { prt_("none"); }}
      }
    }

    // Strings, bools, chars and every prt_ placeholder kind
    let ok: bool = true;
    let grade: char = 'A';
    prt_("{}", describe("4", 4));
    prt_("{} {} {} {:b} {:o}", ok, grade, 2.5, 5, 8);
    prt_("escaped braces: {{}}");
    prt_("wide={:6} zero={:04}", 42, 7);
    prt_("bitwise={} {} {} sqrt={:.1}", 12 & 10, 1 << 8, 255 >> 4, sqrt(49.0));
  }
}
```
</details>

<details><summary><code>examples/fib.ro</code> — Recursive Fibonacci: build-> functions, a Rust range loop,</summary>

```ro
// Recursive Fibonacci: build-> functions, a Rust range loop,
// and formatted output from the one and only import, quickprt.
// Run it with: rolang run examples/fib.ro
rolang::import::<quickprt>

build-> fib(n: i64) -> i64 {
    if n < 2 {
        return n;
      }
    }
    return fib(n - 1) + fib(n - 2);
  }
}

stack->main() -> i64 {
    for i in 0..10 {
        prt_("fib({}) = {}", i, fib(i));
      }
    }
    return 0;
  }
}
```
</details>

<details><summary><code>examples/filesys.ro</code> — filesys.ro -- create, write, read, list, copy and move files (filesys import)</summary>

```ro
// filesys.ro -- create, write, read, list, copy and move files (filesys import).
// Run it with: rolang run examples/filesys.ro
rolang::import::<filesys>
rolang::import::<quickprt>

stack->main() {
    make_folder("/tmp/opencode/filesys_demo");
    create_file("/tmp/opencode/filesys_demo/notes.txt");
    write_file("hello");
    write_file_newline(" world");
    write_file_newline("second line");
    close_file;
    read_text("/tmp/opencode/filesys_demo/notes.txt") as content;
    prt_("content='{}'", content);
    file_exists("/tmp/opencode/filesys_demo/notes.txt") as ok;
    prt_("exists={}", ok);
    file_size("/tmp/opencode/filesys_demo/notes.txt") as sz;
    prt_("size={}", sz);
    copy_file("/tmp/opencode/filesys_demo/notes.txt", "/tmp/opencode/filesys_demo/copy.txt");
    list_files("/tmp/opencode/filesys_demo") as names;
    prt_("files={}", names);
    move_file("/tmp/opencode/filesys_demo/copy.txt", "/tmp/opencode/filesys_demo/moved.txt");
    delete_file("/tmp/opencode/filesys_demo/moved.txt");
    make_folder("/tmp/opencode/filesys_demo/sub");
    current_folder as here;
    prt_("cwd={}", here);
    remove_folder("/tmp/opencode/filesys_demo/sub");
  }
}
```
</details>

<details><summary><code>examples/flipper_one.ro</code> — flipper_one.ro -- Flipper One in English (flipper mod, Linux side)</summary>

```ro
// flipper_one.ro -- Flipper One in English (flipper mod, Linux side).
// Simulated device model on the host (like the esp32 mod): every
// service below runs against the identical simulated Flipper One
// in both engines, so output matches byte for byte.
// Run it with: rolang run examples/flipper_one.ro
rolang::mod::<flipper>
rolang::import::<quickprt>

stack->main() {
    flipper one {
        open linux terminal;
        run terminal command "echo hello-one" as term_out;
        prt_("terminal={}", term_out);
        run terminal command "whoami" as user;
        prt_("user={}", user);
        connect ssh to "labhost" as session;
        run ssh command "uptime" as ssh_out;
        prt_("ssh {} {}", session, ssh_out);
        run linux app "editor" as app_result;
        prt_("linux app={}", app_result);
        write python program "hello.py" with "print(41+1)";
        write c program "main.c" with "int main(void){return 0;}";
        write c++ program "app.cpp" with "int main(){return 0;}";
        write rust program "main.rs" with "fn main(){}";
        write go program "main.go" with "package main";
        compile program "hello.py" as py_bin;
        compile program "main.c" as c_bin;
        compile program "app.cpp" as cpp_bin;
        compile program "main.rs" as rs_bin;
        compile program "main.go" as go_bin;
        run program "hello.py" as py_out;
        run program "main.c" as c_out;
        prt_("compiled python={} c={} cpp={} rust={} go={}", py_bin, c_bin, cpp_bin, rs_bin, go_bin);
        prt_("ran {} {}", py_out, c_out);
        scan wifi networks as wifi_nets;
        prt_("wifi nets={}", wifi_nets);
        set wifi band to "6e";
        read wifi band as band;
        prt_("band={}", band);
        connect wifi to "HomeNet-5G" as wifi_ok;
        prt_("wifi connected={}", wifi_ok);
        monitor wifi traffic as wifi_traffic;
        prt_("traffic={}", wifi_traffic);
        capture wifi packets as wifi_capture;
        analyze wifi packets wifi_capture as packet_report;
        prt_("packets={} {}", wifi_capture, packet_report);
        inject wifi test packet as injected;
        prt_("injected={}", injected);
        connect ethernet as eth_link;
        ethernet speed as eth_speed;
        prt_("ethernet {} {} Mbps", eth_link, eth_speed);
        discover network devices as net_devices;
        prt_("devices={}", net_devices);
        scan network as net_report;
        prt_("scan={}", net_report);
        scan ports on "labhost" as open_ports;
        detect services on "labhost" as services;
        prt_("ports={} services={}", open_ports, services);
        map network as net_map;
        prt_("map={}", net_map);
        monitor network traffic as net_traffic;
        prt_("net traffic={}", net_traffic);
        capture packets as pcap;
        analyze packet capture pcap as pcap_report;
        prt_("pcap={} {}", pcap, pcap_report);
        analyze dns for "example.com" as dns_answer;
        prt_("dns={}", dns_answer);
        configure dhcp on "lan0" as dhcp_report;
        prt_("dhcp={}", dhcp_report);
        configure firewall rule "block 23" as fw_report;
        prt_("firewall={}", fw_report);
        enable nat on "wan0" as nat_report;
        prt_("nat={}", nat_report);
        add route "10.0.0.0/8" via "192.168.1.1" as route_report;
        prt_("route={}", route_report);
        enable bridging between "lan0" and "wlan0" as bridge_report;
        prt_("bridge={}", bridge_report);
        set gateway to "192.168.1.254";
        create wifi hotspot "FlipperNet" as hotspot;
        prt_("hotspot={}", hotspot);
        share internet connection as ics_report;
        prt_("sharing={}", ics_report);
        connect wireguard to "peer1" as wg;
        connect openvpn to "peer2" as ovpn;
        connect ikev2 to "peer3" as ike;
        prt_("vpn {} {} {}", wg, ovpn, ike);
        enable load balancing as lb_report;
        enable network failover as fo_report;
        segment network "iot" as seg_report;
        prt_("lb={} failover={} segment={}", lb_report, fo_report, seg_report);
        monitor for intrusion as ids_report;
        run defensive scan as def_report;
        prt_("ids={} defensive={}", ids_report, def_report);
        enable usb networking as usbnet_report;
        open usb serial as usb_port;
        send usb serial "hello usb" as usb_sent;
        emulate usb storage with file "boot.iso" as usb_storage_report;
        prt_("usbnet={} {} {} {}", usbnet_report, usb_port, usb_sent, usb_storage_report);
        scan for bluetooth devices as ble_devices;
        connect bluetooth device "FLIPPER-TEST";
        prt_("ble={}", ble_devices);
        detect m2 expansion as m2_device;
        prt_("m2={}", m2_device);
        scan sdr spectrum as sdr_report;
        prt_("sdr={}", sdr_report);
        connect cellular as cell_link;
        connect satellite as sat_link;
        prt_("wan {} {}", cell_link, sat_link);
        mount nvme storage as nvme_storage;
        prt_("nvme={}", nvme_storage);
        run ai accelerator task "vision" as ai_result;
        prt_("ai={}", ai_result);
        pin 39 as output;
        led on pin 39;
        read pin 39 as gpio_level;
        measure voltage on pin 34 as volts;
        prt_("gpio={} volts={}", gpio_level, volts);
        make embedded linux image as linux_image;
        prt_("image={}", linux_image);
        load hardware driver "wifi" as driver;
        prt_("driver={}", driver);
        open desktop as screen;
        connect monitor as display;
        connect keyboard as keyboard_dev;
        connect mouse as mouse_dev;
        prt_("desktop {} {} {} {}", screen, display, keyboard_dev, mouse_dev);
        play media "movie.mp4" on kodi as kodi_result;
        play media "show.mp4" on plex as plex_result;
        prt_("media {} {}", kodi_result, plex_result);
        measure power consumption as watts;
        prt_("power={}W", watts);
        save data "one-notes" to file "one.txt";
        read data from file "one.txt" as saved_one;
        list data files as one_files;
        prt_("stored={} files={}", saved_one, one_files);
      }
    }
    prt_("flipper one tour done");
  }
}
```
</details>

<details><summary><code>examples/flipper_zero.ro</code> — flipper_zero.ro -- Flipper Zero in English (flipper mod)</summary>

```ro
// flipper_zero.ro -- Flipper Zero in English (flipper mod).
// Simulated device model on the host (like the esp32 mod): signals
// are synthetic lab test signals, nothing is really transmitted.
// Run it with: rolang run examples/flipper_zero.ro
rolang::mod::<flipper>
rolang::import::<quickprt>

stack->main() {
    flipper {
        listen for subghz signal as heard;
        prt_("heard={}", heard);
        analyze wireless signal as report;
        prt_("analysis={}", report);
        record subghz signal as recorded;
        prt_("recorded={}", recorded);
        replay subghz signal recorded;
        create garage test signal as garage_sig;
        test garage door signal garage_sig as garage_ok;
        prt_("garage test={}", garage_ok);
        create gate test signal as gate_sig;
        test gate signal gate_sig as gate_ok;
        prt_("gate test={}", gate_ok);
        set subghz frequency to 433920000;
        read subghz frequency as freq;
        prt_("freq={}", freq);
        read rfid card as uid;
        prt_("rfid={}", uid);
        emulate rfid card uid;
        write rfid "04:11:22:33" to blank card;
        read rfid card as uid2;
        prt_("rfid written={}", uid2);
        read nfc tag as nfc_data;
        prt_("nfc={}", nfc_data);
        emulate nfc tag nfc_data;
        write nfc "tag-data-1" to blank tag;
        analyze mifare card as mifare_report;
        prt_("mifare={}", mifare_report);
        read infrared signal as ir_heard;
        record infrared signal as ir_recorded;
        prt_("ir {} {}", ir_heard, ir_recorded);
        send universal remote "power" to tv;
        control air conditioner at 22 degrees;
        read ibutton as ibutton_id;
        emulate ibutton ibutton_id;
        prt_("ibutton={}", ibutton_id);
        emulate usb keyboard typing "hello lab";
        test badusb script "STRING hello\nENTER" as badusb_report;
        prt_("badusb={}", badusb_report);
        automate usb task "open editor" as usb_report;
        prt_("usb={}", usb_report);
        scan for bluetooth devices as ble_devices;
        connect bluetooth device "FLIPPER-TEST";
        send bluetooth "hello ble" to device;
        read bluetooth message as ble_msg;
        prt_("ble {} {}", ble_devices, ble_msg);
        pin 3 as output;
        led on pin 3;
        read pin 3 as pin_level;
        pwm pin 5 duty 128;
        set analog pin 34 to 3000;
        measure voltage on pin 34 as volts;
        measure resistance on pin 3 as ohms;
        read sensor "temperature" as temp;
        prt_("gpio {} volts={} ohms={} temp={}", pin_level, volts, ohms, temp);
        serial begin 115200;
        serial print "uart hello";
        i2c begin;
        i2c send to 60 "ping";
        i2c receive from 60 as i2c_data;
        spi begin;
        spi send "loopback";
        spi receive as spi_data;
        prt_("i2c={} spi={}", i2c_data, spi_data);
        run hardware debug as debug_report;
        prt_("debug={}", debug_report);
        make custom app "hello" as app;
        run custom app app as app_result;
        prt_("app={}", app_result);
        experiment with firmware "blink" as fw_report;
        prt_("firmware experiment={}", fw_report);
        install custom firmware "custom.fuf";
        prototype circuit "led-matrix" as proto_report;
        prt_("prototype={}", proto_report);
        experiment with microcontroller "blink" as micro_report;
        prt_("micro={}", micro_report);
        create game "snake" as game;
        play game game as score;
        prt_("game score={}", score);
        save data "lab notes" to file "notes.txt";
        read data from file "notes.txt" as saved;
        list data files as files;
        prt_("saved={} files={}", saved, files);
        delete data file "notes.txt";
        run automation "morning" as auto_report;
        prt_("automation={}", auto_report);
        test access control with card uid as access_ok;
        analyze access control as access_report;
        prt_("access {} {}", access_ok, access_report);
        transmission count as txs;
        prt_("transmissions={}", txs);
        wait 1 milliseconds;
      }
    }
    prt_("flipper zero tour done");
  }
}
```
</details>

<details><summary><code>examples/formats.ro</code> — formats.ro -- every prt_ placeholder kind</summary>

```ro
// formats.ro -- every prt_ placeholder kind.
// Run it with: rolang run examples/formats.ro
rolang::import::<quickprt>
class Point { x: i64; y: i64; }
}
stack->main() {
    prt_("pi={:.2} full={} exp={}", 3.14159265, 3.14159265, 1e3);
    prt_("hex={:#x} up={:X} bin={:b} oct={:o} bin8={:08b} prec={:.4x}", 255, 255, 5, 8, 10, 255);
    prt_("pad5={:05} wide=[{:6}] left=[{:6}]", 42, 42, -42);
    prt_("str-trunc={:.3} int-min={:.4}", "hello", 7);
    prt_("braces={{{}}} bool={} chr={}", "{}", true, 'Z');
    prt_("arr={} point={}", [1, 2, 3], Point(3, 4));
    let fmt := "dyn={} and {}";
    prt_(fmt, 1, 2);
    prt_("neg={} zero={}", -42, 0);
    prt_("big={}", 1234567890123);
  }
}
```
</details>

<details><summary><code>examples/generics.ro</code> — generics.ro -- generic classes/functions/methods/interfaces and bounds</summary>

```ro
// generics.ro -- generic classes/functions/methods/interfaces and bounds.
// Run it with: rolang run examples/generics.ro
rolang::import::<quickprt>
interface Getter<T> { build-> get(self) -> T; }
}
class Box<T>: Getter<T> { mut value: T; }
}
build->class Box {
    build-> get(self) -> T { return self.value; }}
    build-> wrap<U>(x: U) -> Box<U> { return Box(x); }}
  }
}
enum Option<T> { Some(T), None }
}
build-> first<T>(xs: [T]) -> T { return xs[0]; }}
build-> unwrap_get<T, G: Getter<T>>(g: G) -> T { return g.get(); }}
build-> id<T>(x: T) -> T { return x; }}
stack->main() {
    let b := Box(42);
    let s: Box<string> = Box("hello");
    let g: Getter<i64> = b;
    prt_("{} {} {} {} {}", b.get(), s.get(), g.get(), first([10, 20, 30]), first(["a", "b"]));
    prt_("wrap={} id={} {}", b.wrap("hi").get(), id(7), id(2.5));
    prt_("explicit={}", id<i64>(9));
    let bid := |<T>|x: T| -> T { return x; }};
    prt_("lambda={} {}", bid(1), bid("z"));
    let o := Option::Some(11);
    consultate::(o) {
        Option::Some(v) => { prt_("some {}", v); }}
        _ => { prt_("none"); }}
      }
    }
  }
}
```
</details>

<details><summary><code>examples/grand_tour.ro</code> — grand_tour.ro -- every RoLang import and mod in one English-style program</summary>

```ro
// grand_tour.ro -- every RoLang import and mod in one English-style program.
//
// Imports (27): quickprt, errors, io, linux, CLI, GUI, socket, filesys,
// ai, sql, systemproc, hashit, json, thread/multiproc/asyncio, time,
// wifi, blues, regex, compress, http, request, netty, uuid, map, backend,
// catch_error, nmap.
// Mods (7): esp32, arduino, raspberrypi, flipper, code, colorgirl, web_dev.
//
// Run it:  ROLANG_GUI_HEADLESS=1 ROLANG_AI_SIM=1 rolang run examples/grand_tour.ro
// (GUI/AI sections need the flags above — or a display + a local Ollama.)
// The CLI block runs last: pass `status` to print the final line instead
// of the usage text.
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>
rolang::import::<linux>
rolang::import::<CLI>
rolang::import::<GUI>
rolang::import::<socket>
rolang::import::<filesys>
rolang::import::<ai>
rolang::import::<sql>
rolang::import::<systemproc>
rolang::import::<hashit>
rolang::import::<json>
rolang::import::<thread/multiproc/asyncio>
rolang::import::<time>
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<regex>
rolang::import::<compress>
rolang::import::<http>
rolang::import::<request>
rolang::import::<netty>
rolang::import::<uuid>
rolang::import::<map>
rolang::import::<backend>
rolang::import::<catch_error>
rolang::import::<nmap>
rolang::mod::<esp32>
rolang::mod::<arduino>
rolang::mod::<raspberrypi>
rolang::mod::<flipper>
rolang::mod::<code>
rolang::mod::<colorgirl>
rolang::mod::<web_dev>

make event tour_listening;
let mut tour_blinks: i64 = 0;
const TOUR_MAX: i64 = 3;

build-> square(x: i64) -> i64 {
    return x * x;
  }
}

build-> echo_server() -> i64 {
    set_server("127.0.0.1:24993") {
        signal tour_listening;
        accept;
        receive as msg;
        send "pong";
        close;
      }
    }
    return 0;
  }
}

build-> tour_hello() -> void {
    reply_text(200, "hello from the tour backend");
  }
}
build-> tour_serve(app: i64, port: i64) -> i64 {
    serve_requests(app, port, 2);
    return 0;
  }
}

build-> device_esp() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        read pin 2 as level;
        prt_("esp led={}", level);
        set analog pin 34 to 3000;
        read analog pin 34 as raw;
        prt_("esp analog={}", raw);
        set temperature to 31.5;
        read temperature as temp;
        prt_("esp temp={}", temp);
      }
    }
  }
}

build-> device_arduino() {
    arduino {
        setup {
            pin 13 as output;
            serial begin 9600;
          }
        }
        loop {
            led on pin 13;
            wait 1 milliseconds;
            led off pin 13;
            tour_blinks += 1;
            if tour_blinks >= 2 {
                deep sleep;
              }
            }
          }
        }
      }
    }
  }
}

build-> device_pi() {
    raspberrypi {
        pin 17 as output;
        led on pin 17;
        read temperature as cpu;
        prt_("pi cpu={}", cpu);
        camera capture "shot1.jpg";
        camera last as shot;
        prt_("pi shot={}", shot);
      }
    }
  }
}

build-> device_flipper() {
    flipper {
        listen for subghz signal as heard;
        prt_("flipper heard={}", heard);
        set subghz frequency to 433920000;
        read subghz frequency as freq;
        prt_("flipper freq={}", freq);
        create garage test signal as gate_sig;
        test garage door signal gate_sig as gate_ok;
        prt_("flipper garage test={}", gate_ok);
      }
    }
  }
}

build-> foreign_python() -> code {
    start_coding("python") {
        print("hello from python", 20 + 22)
    }
    end_code();
  }
}

build-> tour_html() -> code {
    start_coding("html") {
        <p id="tour-title">tour page</p>
    }
    end_code();
  }
}
build-> tour_css() -> code {
    start_coding("css") {
        #tour-title { color: teal; }
    }
    end_code();
  }
}
build-> tour_js() -> code {
    start_coding("javascript") {
        console.log("tour page ready");
    }
    end_code();
  }
}

stack->main() {
    catch_error(main);
    prt_("== grand tour: printing, errors, io ==");
    let bad := parse_i64("not-a-number");
    prt_("bad parse ok={} kind={}", bad.ok, bad.kind);
    eprt_state("grand tour warning (non-fatal)");
    let wrote := write_file("grand_tour_io.txt", "tour data");
    let read_back := read_file("grand_tour_io.txt");
    prt_("io wrote={} read={}", wrote.ok, read_back.value);

    prt_("== linux ==");
    run "true";
    ex_cmd(["echo", "via-ex_cmd"]);
    prt_("linux done");

    prt_("== filesys ==");
    create_file("grand_tour_notes.txt");
    write_file("note one");
    write_file_newline(" note two");
    close_file;
    read_text("grand_tour_notes.txt") as notes;
    prt_("notes={} exists={}", notes, file_exists("grand_tour_notes.txt"));
    delete_file("grand_tour_notes.txt");
    delete_file("grand_tour_io.txt");

    prt_("== systemproc ==");
    platform as plat;
    processor count as cpus;
    working folder as here;
    prt_("platform={} cpus>0={} here>0={}", plat, cpus > 0, here.len > 0);
    set environment "GRAND_TOUR" to "on";
    environment "GRAND_TOUR" as envv;
    prt_("env={}", envv);

    prt_("== json ==");
    from json "{\"service\": \"grand-tour\", \"port\": 24993, \"tags\": [\"a\", \"b\"]}" as cfg;
    let service: string = cfg.service;
    let port: i64 = cfg.port;
    prt_("service={} port={} first_tag={}", service, port, cfg.tags[0]);
    to json cfg as cfg_text;
    prt_("json roundtrip has service={}", cfg_text.contains("grand-tour"));

    prt_("== hashit ==");
    hash "sha256" of "grand tour" as digest;
    prt_("sha256={}", digest);
    derive key from "tour-password" with salt "salt" for 1000 rounds as key;
    prt_("derived key bytes={}", key.len);

    prt_("== regex ==");
    prt_("match={} nomatch={}", regex_match("abc123def", "[0-9]+"), regex_match("abc", "^z"));
    let all := regex_find("a1 b22 c333", "[0-9]+");
    prt_("found={} n={}", all, all.len);
    let g := regex_groups("2026-12-11", "([0-9]+)-([0-9]+)-([0-9]+)");
    prt_("date y={} mo={} d={}", g[1], g[2], g[3]);

    prt_("== compress ==");
    let msg := "hello hello hello, compressible grand tour!";
    let packed := compressed(msg);
    let len_diff: i64 = packed.len - msg.len;
    let smaller: bool = len_diff < 0;
    let same: bool = decompressed(packed) == msg;
    prt_("packed smaller={} roundtrip={}", smaller, same);

    prt_("== uuid ==");
    let u := make_uuid();
    prt_("uuid shape={} version={}", u.len == 36 && u[14] == '4', u[8] == '-' && u[23] == '-');

    prt_("== http (file://) ==");
    let wrote_http := write_file("grand_tour_http.txt", "hello from file");
    let page := http_get("file://" + here + "/grand_tour_http.txt");
    prt_("http wrote={} body={}", wrote_http.ok, page.trim());
    delete_file("grand_tour_http.txt");

    prt_("== request (own backend, loopback) ==");
    let tour_app = create_backend();
    on_get(tour_app, "/hello", tour_hello);
    start thread tour_serve(tour_app, 24994) as tour_srv;
    for i in 0..50 {
        probe "127.0.0.1:24994" as tour_up;
        if tour_up { break; }}
        sleep for 100 milliseconds;
      }
    }
    request get "http://127.0.0.1:24994/hello" as tour_reply;
    let tour_r2 := request_get("http://127.0.0.1:24994/hello");
    prt_("request stmt {} {} fn {} {}", tour_reply.status_code, tour_reply.text, tour_r2.status_code, tour_r2.ok);
    wait for tour_srv;

    prt_("== netty ==");
    prt_("interfaces has lo={}", network_interfaces().contains("lo"));
    prt_("subnet {} count {}", cidr_network("192.168.1.77/24"), cidr_count("192.168.1.77/24"));
    netty in subnet "10.1.2.3" inside "10.0.0.0/8" as tenish;
    prt_("netty stmt subnet={}", tenish);

    prt_("== socket ==");
    start thread echo_server() as srv;
    wait for signal tour_listening;
    set_client("127.0.0.1:24993") {
        timeout 2;
        connect;
        ask "ping" as reply;
        prt_("socket reply={}", reply);
        close;
      }
    }
    wait for srv;
    scan "127.0.0.1" 24990..24996 as open_ports;
    prt_("scan found={}", open_ports.len);

    prt_("== nmap ==");
    map_string { "nmap", "-p", "22", "127.0.0.1" };
    nmap = map_string;
    let scan_out := nmap.output;
    prt_("nmap scanned={} port22 listed={}", scan_out.len > 0, scan_out.contains("22/tcp"));

    prt_("== sql ==");
    open_database(":memory:");
    create table jobs(id integer primary key, name text, done integer);
    insert into jobs(id, name, done) values(1, "build", 1);
    insert into jobs(id, name, done) values(2, "test", 0);
    select count(*) as n from jobs where done = 1 {
        prt_("done count={}", n);
      }
    }
    close_database;

    prt_("== time ==");
    parse time "%Y-%m-%d" from "2026-12-11" as t;
    year of t as y;
    format time "%Y-%m-%d" from t as ds;
    now as n;
    monotonic as m1;
    sleep for 1 milliseconds;
    monotonic as m2;
    prt_("date={} now>0={} monotonic rising={}", ds, n > 0 && y == 2026, m2 >= m1);

    prt_("== wifi and blues (invalid names: validated, no radio touched) ==");
    prt_("wifi bad name={}", name_and_start_wifi("this-name-is-way-too-long-for-an-ssid"));
    prt_("wifi chain bad={}", name_and_start_wifi("this-name-is-way-too-long-for-an-ssid").create_password("password123"));
    prt_("blues empty name={}", name_and_start_blues(""));

    prt_("== concurrency ==");
    spawn square(9) as spawned;
    result of spawned as sr;
    start process square(3) as pj;
    wait for pj as pr;
    start task square(5) as ta;
    await ta as ar;
    prt_("jobs thread={} process={} task={}", sr, pr, ar);

    prt_("== ai (simulated with ROLANG_AI_SIM=1) ==");
    status as st;
    ask "Say hello in one word" as reply2;
    embed "the cat sat on the mat" as v1;
    embed "the cat sat on the mat" as v2;
    similarity between v1 and v2 as score;
    prt_("ai status={} reply_len={} dims={} self={:.4}", st, reply2.len, v1.len, score);
    forget;

    prt_("== map, bytes, match, sprint, const, go ==");
    let tour_map := make_map();
    map_put(tour_map, "b", 2);
    map_put(tour_map, "a", 1);
    prt_("map len={} a={} or={} keys={} max={}", map_len(tour_map), map_get(tour_map, "a"), map_get_or(tour_map, "zz", -1), map_keys(tour_map), TOUR_MAX);
    let tour_line := "aa bb cc";
    prt_("bytes len={} blen={} at={} find={} slice={}", tour_line.len, tour_line.byte_len(), tour_line.byte_at(3), tour_line.find_byte("cc", 0), tour_line.byte_slice(3, 5));
    prt_("sprint={}", sprint("n={} s={}", 42, "hi"));
    match 2 {
        1 => {
            prt_("match one");
          }
        }
        2 => {
            prt_("match two");
          }
        }
        _ => {
            prt_("match other");
          }
        }
      }
    }
    go square(TOUR_MAX);
    prt_("go started");

    prt_("== bitwise, math, arrays, repeat ==");
    let tour_scores := [3, 1, 2];
    tour_scores.sort();
    tour_scores.reverse();
    prt_("bits={} {} {} {} math={:.1} {:.1} {} {} has2={}", 12 & 10, 1 << 8, 255 >> 4, ~0, sqrt(81.0), pow(2.0, 10.0), min(3, 9), max(3, 9), tour_scores.contains(2));
    prt_("sorted-reversed={} repeat={}", tour_scores, "ab".repeat(3));

    prt_("== colorgirl ==");
    prt_("{}plain red{} {}neon{} {}bold on blue{}", color_red, color_reset, color_red::mod::<neon>, color_reset, style_bold + color_bg_blue, color_reset);

    prt_("== gui (headless transcript with ROLANG_GUI_HEADLESS=1) ==");
    window "Grand Tour" about "all imports, one window" {
        label "Welcome to the grand tour" as greeting
        button "Finish" {
            close;
          }
        }
      }
    }

    prt_("== devices and foreign code ==");
    device_esp();
    device_arduino();
    device_pi();
    device_flipper();
    let src: code = foreign_python();
    prt_("foreign python source chars={}", src.len);

    prt_("== web_dev ==");
    let tour_page := build_web_page(tour_html(), tour_css(), tour_js());
    prt_("web page chars={} styled={} scripted={}", tour_page.len, tour_page.contains("<style>"), tour_page.contains("<script>"));

    cli "grand-tour" about "every import and mod in one program" {
        command "status" about "report completion" {
            prt_("grand tour complete");
          }
        }
      }
    }
    end_catch(main);
  }
}
```
</details>

<details><summary><code>examples/gui.ro</code> — gui.ro -- build a little window with English-like syntax (GUI import)</summary>

```ro
// gui.ro -- build a little window with English-like syntax (GUI import).
// Run it with: rolang run examples/gui.ro
// Click into the Name box and type, tick Subscribe, then press Greet
// and Quit. No display handy? ROLANG_GUI_HEADLESS=1 prints the window
// layout instead of opening it (handy in CI).
rolang::import::<quickprt>
rolang::import::<GUI>

stack->main() {
    prt_("opening the Counter window...");
    window "Counter" about "a tiny greeter" {
        label "Who are you?" as greeting
        entry "Name" as name
        checkbox "Subscribe" as subscribed
        button "Greet" {
            greeting = "Hello, " + name + "!";
            prt_("greeting={}", greeting);
          }
        }
        button "Quit" {
            prt_("subscribed={} name={}", subscribed, name);
            close;
          }
        }
      }
    }
    prt_("window closed");
  }
}
```
</details>

<details><summary><code>examples/hard_math.ro</code> — hard_math.ro -- difficult math at full tilt: recursive fib,</summary>

```ro
// hard_math.ro -- difficult math at full tilt: recursive fib,
// escape-time Mandelbrot and an integer fixed-point n-body sim.
// Run it with: rolang run examples/hard_math.ro
// (compiled, it is the RoLang entry in benchmarks/hardmath/, where
// it races C, C++, Go, Rust and Python on byte-identical output.)
// Two exact symmetries do the heavy lifting: Mandelbrot rows are
// symmetric about the real axis (compute half, double the totals;
// cardioid/bulb interior pixels count as max_iter without
// iterating), and integer n-body pair forces are antisymmetric
// (each i<j pair is computed once and applied +f/-f).

rolang::import::<quickprt>
build-> fib(n: i64) -> i64 {
    if n < 2 { return n; }}
    return fib(n - 1) + fib(n - 2);
  }
}

build-> nbody(nb: i64, steps: i64) -> u64 {
    let mut xs: [i64] = [];
    let mut ys: [i64] = [];
    let mut vxs: [i64] = [];
    let mut vys: [i64] = [];
    let mut axs: [i64] = [];
    let mut ays: [i64] = [];
    let mut seed: u64 = 88172645463325252;
    for i in 0..nb {
        seed = seed * 6364136223846793005 + 1442695040888963407;
        let rx: u64 = (seed >> 33) % 200000;
        let sx: i64 = rx;
        xs.push(sx - 100000);
        seed = seed * 6364136223846793005 + 1442695040888963407;
        let ry: u64 = (seed >> 33) % 200000;
        let sy: i64 = ry;
        ys.push(sy - 100000);
        vxs.push(0);
        vys.push(0);
        axs.push(0);
        ays.push(0);
      }
    }
    let g: i64 = 1000000000;
    for step in 0..steps {
        for i in 0..nb {
            axs[i] = 0;
            ays[i] = 0;
          }
        }
        for i in 0..nb {
            for j in i + 1..nb {
                let dx: i64 = xs[j] - xs[i];
                let dy: i64 = ys[j] - ys[i];
                let d2: i64 = dx * dx + dy * dy + 1000000000;
                let fx: i64 = dx * g / d2;
                let fy: i64 = dy * g / d2;
                axs[i] += fx;
                ays[i] += fy;
                axs[j] -= fx;
                ays[j] -= fy;
              }
            }
          }
        }
        for i in 0..nb {
            vxs[i] += axs[i];
            vys[i] += ays[i];
            xs[i] += vxs[i] / 1024;
            ys[i] += vys[i] / 1024;
          }
        }
      }
    }
    let mut total: u64 = 0;
    for i in 0..nb {
        let xw: u64 = xs[i];
        let yw: u64 = ys[i];
        let iu: u64 = i + 1;
        let ju: u64 = 131 * i + 7;
        total += xw * iu + yw * ju;
      }
    }
    return total;
  }
}

stack->main() {
    let w: i64 = 400;
    let h: i64 = 400;
    let max_iter: i64 = 200;
    let mut total_iters: u64 = 0;
    let mut escaped: i64 = 0;
    let mut py: i64 = 0;
    while py < h / 2 {
        let y: f64 = -1.5 + 3.0 * py / 399.0;
        let mut px: i64 = 0;
        while px < w {
            let x: f64 = -2.0 + 3.0 * px / 399.0;
            let q: f64 = (x - 0.25) * (x - 0.25) + y * y;
            let mut iter: i64 = 0;
            if x * x + y * y <= 0.0625 || q * (q + (x - 0.25)) <= 0.25 * y * y {
                iter = max_iter;
              }
            } else {
                let mut zx: f64 = 0.0;
                let mut zy: f64 = 0.0;
                while iter < max_iter && zx * zx + zy * zy <= 4.0 {
                    let nx: f64 = zx * zx - zy * zy + x;
                    zy = 2.0 * zx * zy + y;
                    zx = nx;
                    iter += 1;
                  }
                }
              }
            }
            total_iters += iter;
            if iter < max_iter {
                escaped += 1;
              }
            }
            px += 1;
          }
        }
        py += 1;
      }
    }
    prt_("fib={} mandel_iters={} escaped={} nbody={}", fib(32), total_iters * 2, escaped * 2, nbody(192, 36));
  }
}
```
</details>

<details><summary><code>examples/hashit.ro</code> — hashit.ro -- hashes in plain English (hashlib, reimagined)</summary>

```ro
// hashit.ro -- hashes in plain English (hashlib, reimagined).
// Run it with: rolang run examples/hashit.ro
rolang::import::<hashit>
rolang::import::<quickprt>

stack->main() {
    hash "sha256" of "hello" as h;
    prt_("sha256(hello)={}", h);
    hash "md5" of "hello" as m;
    prt_("md5(hello)={}", m);
    start hash "sha256" as acc;
    add to acc "hel";
    add to acc "lo";
    hex of acc as acchex;
    prt_("incremental match={}", acchex == h);
    digest of acc as bytes;
    prt_("digest bytes={} first={}", bytes.len, bytes[0]);
    copy hash acc as acc2;
    hex of acc2 as acc2hex;
    prt_("copy match={}", acc2hex == acchex);
    hash "sha256" of file "examples/hashit.ro" as fh;
    prt_("file hash len={}", fh.len);
    derive key from "password" with salt "salt" for 100000 rounds as key;
    prt_("pbkdf2={}", key);
    derive scrypt key from "password" with salt "salt" as skey;
    prt_("scrypt len={}", skey.len);
    hash "blake2b" of "hello" as b2;
    prt_("blake2b={}", b2);
  }
}
```
</details>

<details><summary><code>examples/hello.ro</code> — Hello from RoLang! Run it with: rolang run examples/hello.ro</summary>

```ro
// Hello from RoLang! Run it with: rolang run examples/hello.ro
rolang::import::<quickprt>

stack->main() {
    let name := "world";     // Go-style := , type inferred, mutable
    let mut count: i64 = 0;  // Rust-style let mut with a type
    count += 2;              // C-style compound assignment

    prt_("Hello, {}!", name);
    prt_("count = {}", count);
    prt_("pi = {:.2}", 3.14159265);
    prt_("answer in hex = {:#x}", 255);
    prt_("padded = {:05}", 42);
  }
}
```
</details>

<details><summary><code>examples/io.ro</code> — io.ro -- the io import + Result error propagation with `?`</summary>

```ro
// io.ro -- the io import + Result error propagation with `?`.
//
// Run it interactively:   rolang run examples/io.ro     (then type a number)
// Or with piped input:    echo 21 | rolang run examples/io.ro
//
// read_file/write_file/parse_* return Result[T, kind] values:
//   ok(v)               a success value    err_file("...")  an error value
//   r.ok / r.kind / r.message / r.value    inspect without propagating
//   expr?               propagate: if err, return it from this function
//                       (the function must return a Result themselves)
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>

// ? propagation: a parse error here becomes this function's error result
build-> double_value(s: string) -> Result[i64, parse] {
    let n := parse_i64(s)?;
    return ok(n * 2);
  }
}

// ? propagation across calls: read_file's file error flows through here
build-> file_length(path: string) -> Result[i64, file] {
    let content := read_file(path)?;
    return ok(content.len);
  }
}

build-> save_note(path: string, text: string) -> Result[void, file] {
    return write_file(path, text);
  }
}

stack->main() {
    prt("type a number, then Enter: ");
    let line := readln();
    if line == "" {
        eprt_input("no input given, using 21");  // warning only (no ?)
        line = "21";
      }
    }

    // manual handling: inspect the Result's fields
    let parsed := parse_i64(line);
    if parsed.ok {
        prt_("parsed {} (kind='{}')", parsed.value, parsed.kind);
      }
    } else {
        eprt_parse? ("{} (kind={})", parsed.message, parsed.kind);  // fatal, code 6
      }
    }

    // propagation through a helper, then manual handling in main
    let d := double_value(line);
    if d.ok {
        prt_("double_value = {}", d.value);
      }
    } else {
        eprt_parse? ("{}", d.message);
      }
    }

    // write a file, then read it back through a propagating helper
    let w := write_file("/tmp/opencode/rolang-io-demo.txt", "hello from RoLang\n");
    if w.ok {
        prt_("wrote /tmp/opencode/rolang-io-demo.txt");
      }
    } else {
        eprt_file? ("{}", w.message);
      }
    }
    let len := file_length("/tmp/opencode/rolang-io-demo.txt");
    if len.ok {
        prt_("file_length = {}", len.value);
      }
    } else {
        eprt_file? ("{}", len.message);
      }
    }

    // a missing file, handled manually (error[file], but we choose to continue)
    let missing := file_length("/tmp/opencode/rolang-io-demo-missing.txt");
    if missing.ok {
        prt_("missing len = {}", missing.value);
      }
    } else {
        eprt_file("continuing anyway: {} [kind={}]", missing.message, missing.kind);
      }
    }
    prt_("done");
  }
}
```
</details>

<details><summary><code>examples/json.ro</code> — json.ro -- JSON in plain English (Python's json library, reimagined)</summary>

```ro
// json.ro -- JSON in plain English (Python's json library, reimagined).
// Run it with: rolang run examples/json.ro
rolang::import::<json>
rolang::import::<quickprt>

stack->main() {
    from json "{\"name\": \"Ada\", \"age\": 36, \"score\": 9.5, \"active\": true, \"tags\": [\"math\", \"code\"], \"address\": {\"city\": \"London\", \"zip\": \"E1\"}, \"nick\": null}" as data;
    let name: string = data.name;
    let age: i64 = data.age;
    let score: f64 = data.score;
    let active: bool = data.active;
    let city: string = data.address.city;
    let zip: string = data.address["zip"];
    let first_tag: string = data.tags[0];
    prt_("name={} age={} score={} active={}", name, age, score, active);
    prt_("city={} zip={} tag={}", city, zip, first_tag);
    prt_("tags={} keys={}", data.tags.len, data.len);
    prt_("address={}", data.address);
    to json data as text;
    prt_("text={}", text);
    to pretty json data as pretty;
    prt_("pretty=\n{}", pretty);
    let lit = json { "name": "Bo", "age": 7, "ok": true };
    let lname: string = lit.name;
    let lage: i64 = lit["age"];
    prt_("lit {} {} {}", lname, lage, lit.ok);
    let nums = json[1, 2.5, "three", true];
    to json nums as ntext;
    prt_("nums={}", ntext);
    let arr = [1, 2, 3];
    to json arr as atext;
    prt_("arr={}", atext);
    prt_("age+1={} name==Ada={} age>30={}", data.age + 1, data.name == "Ada", data.age > 30);
    if data.active { prt_("active branch"); }}
    write json file "example.json" with data;
    read json file "example.json" as loaded;
    let loaded_name: string = loaded.name;
    prt_("loaded={}", loaded_name);
  }
}
```
</details>

<details><summary><code>examples/linux.ro</code> — linux.ro -- run linux commands and code files (the linux import)</summary>

```ro
// linux.ro -- run linux commands and code files (the linux import).
// Run it with: rolang run examples/linux.ro
// (paths below are relative to the working directory)
rolang::import::<quickprt>
rolang::import::<linux>

stack->main() {
    // A linux command: program + arguments, executed directly.
    ex_cmd = ["echo", "hello from a linux command"];

    // A code file, run with the interpreter for its extension.
    ex_lang({./examples/hello.py});

    // Command and code file, one after another: plain strings form
    // the command, a {braced} element is the code file.
    ex_cmd_&_lang = ["echo", "and then a python file:", "{./examples/hello.py}"];

    // The array form runs several code files in order.
    ex_lang = [{./examples/hello.py}];

    // Every form returns the exit code (first nonzero wins).
    let rc := ex_cmd(["true"]);
    let rc2 := ex_cmd(["false"]);
    prt_("true exit code = {} false exit code = {}", rc, rc2);
  }
}
```
</details>

<details><summary><code>examples/megaproject/main.ro</code> — megaproject/main.ro -- one large systems program using every</summary>

```ro
// megaproject/main.ro -- one large systems program using every
// RoLang import and mod: quickprt, errors, io, linux, CLI, GUI,
// socket, filesys, ai, sql, systemproc, hashit, json,
// thread/multiproc/asyncio, time, wifi, blues, regex, compress,
// http, uuid, map, and the esp32, arduino, raspberrypi, code and
// flipper mods, plus the ./report module.
//
// Run it (headless GUI + simulated AI, as in CI):
//   ROLANG_GUI_HEADLESS=1 ROLANG_AI_SIM=1 rolang run examples/megaproject/main.ro status
// With a display and a local Ollama server the GUI/AI sections
// run for real instead.
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>
rolang::import::<linux>
rolang::import::<CLI>
rolang::import::<GUI>
rolang::import::<socket>
rolang::import::<filesys>
rolang::import::<ai>
rolang::import::<sql>
rolang::import::<systemproc>
rolang::import::<hashit>
rolang::import::<json>
rolang::import::<thread/multiproc/asyncio>
rolang::import::<time>
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<regex>
rolang::import::<compress>
rolang::import::<http>
rolang::import::<uuid>
rolang::import::<map>
rolang::import::<./report>
rolang::mod::<esp32>
rolang::mod::<arduino>
rolang::mod::<raspberrypi>
rolang::mod::<flipper>
rolang::mod::<code>

shared mega_total = 0;
make lock mega_guard;
make event listening;
make queue mega_jobs;
let mut blink_count: i64 = 0;

build-> square(x: i64) -> i64 {
    return x * x;
  }
}
build-> bump(n: i64) -> i64 {
    for i in 0..n {
        lock mega_guard;
        increase mega_total by 1;
        unlock mega_guard;
      }
    }
    return 0;
  }
}
build-> serve() -> i64 {
    set_server("127.0.0.1:19147") {
        signal listening;
        accept;
        receive as msg;
        send "pong";
        close;
      }
    }
    return 0;
  }
}
build-> device_esp() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        read pin 2 as level;
        prt_("esp led={}", level);
        set analog pin 34 to 3000;
        read analog pin 34 as raw;
        prt_("esp analog={}", raw);
        set temperature to 31.5;
        read temperature as temp;
        prt_("esp temp={}", temp);
      }
    }
  }
}
build-> device_arduino() {
    arduino {
        setup {
            pin 13 as output;
            serial begin 9600;
          }
        }
        loop {
            led on pin 13;
            wait 1 milliseconds;
            led off pin 13;
            blink_count += 1;
            if blink_count >= 2 {
                deep sleep;
              }
            }
          }
        }
      }
    }
  }
}
build-> device_pi() {
    raspberrypi {
        pin 17 as output;
        led on pin 17;
        read temperature as cpu;
        prt_("pi cpu={}", cpu);
        camera capture "shot1.jpg";
        camera last as shot;
        prt_("pi shot={}", shot);
      }
    }
  }
}
build-> foreign_python() -> code {
    start_coding("python") {
        print("hello from python", 20 + 22)
    }
    end_code();
  }
}
stack->main() {
    prt_("{}", section_title("megaproject"));
    prt_("double={}", double_it(21));

    prt_("{}", section_title("time"));
    parse time "%Y-%m-%d %H:%M:%S" from "2026-06-15 12:30:45" as t;
    year of t as y;
    month of t as mo;
    day of t as d;
    format time "%Y-%m-%d" from t as ds;
    prt_("date {}-{}-{} ({})", y, mo, d, ds);
    now as n;
    prt_("now sane={}", n > 0);
    sleep for 1 milliseconds;

    prt_("{}", section_title("json and filesys"));
    read json file "examples/megaproject/data.json" as cfg;
    let service: string = cfg.service;
    let port: i64 = cfg.port;
    let first_tag: string = cfg.tags[0];
    prt_("service={} port={} tag={}", service, port, first_tag);
    make_folder("examples/megaproject/work");
    create_file("examples/megaproject/work/hello.py");
    write_file_newline("print('hello from script') ");
    close_file;
    ex_lang({./examples/megaproject/work/hello.py});
    create_file("examples/megaproject/work/notes.txt");
    write_file("notes");
    close_file;
    file_exists("examples/megaproject/work/notes.txt") as exists;
    prt_("notes exist={}", exists);

    prt_("{}", section_title("hashit and io"));
    hash "sha256" of file "examples/megaproject/data.json" as fh;
    prt_("data sha256={}", fh);
    derive key from "megapassword" with salt "salt" for 1000 rounds as key;
    prt_("key len={}", key.len);
    let w := write_file("examples/megaproject/work/io.txt", "logged");
    let rc := read_file("examples/megaproject/work/io.txt");
    let content := rc.value;
    prt_("io wrote={} read={}", w.ok, content);

    prt_("{}", section_title("errors and systemproc"));
    eprt_state("tour warning (non-fatal)");
    let bad := parse_i64("NaN-ish");
    prt_("bad parse ok={} kind={}", bad.ok, bad.kind);
    platform as plat;
    processor count as cpus;
    run command "true" as code;
    prt_("platform={} cpus>0={} cmd={}", plat, cpus > 0, code);
    set environment "MEGA_TOUR" to "on";
    environment "MEGA_TOUR" as envv;
    prt_("env={}", envv);

    prt_("{}", section_title("sql"));
    open_database(":memory:");
    create table jobs(id integer primary key, name text, done integer);
    insert into jobs(id, name, done) values(1, "build", 1);
    insert into jobs(id, name, done) values(2, "test", 0);
    insert into jobs(id, name, done) values(3, "ship", 1);
    select name from jobs where done = 1 order by id {
        prt_("done job {}", name);
      }
    }
    update jobs set done = 1 where id = 2;
    select count(*) as n from jobs where done = 1 {
        prt_("done count={}", n);
      }
    }
    close_database;

    prt_("{}", section_title("ai"));
    status as st;
    prt_("ai status: {}", st);
    ask "Say hello in one word" as reply;
    prt_("ai reply len={}", reply.len);
    embed "the cat sat on the mat" as v1;
    embed "the cat sat on the mat" as v2;
    similarity between v1 and v2 as score;
    prt_("embed dims={} self-similarity={:.4}", v1.len, score);
    forget;

    prt_("{}", section_title("concurrency"));
    start thread square(7) as tj;
    result of tj as a;
    start process square(9) as pj;
    wait for pj as b;
    start task square(11) as aj;
    await aj as c;
    prt_("jobs {} {} {}", a, b, c);
    gather jobs tj, pj, aj as all;
    prt_("gather={}", all);
    run square in parallel process over[1, 2, 3, 4] as squares;
    prt_("parallel={}", squares);
    start thread bump(30) as w1;
    start thread bump(30) as w2;
    start process bump(40) as wp;
    wait for w1;
    wait for w2;
    wait for wp;
    read mega_total as total;
    prt_("shared total={}", total);
    put 7 into mega_jobs;
    put 8 into mega_jobs;
    take from mega_jobs as q1;
    take from mega_jobs as q2;
    prt_("queue {} {}", q1, q2);

    prt_("{}", section_title("socket"));
    start thread serve() as srv;
    wait for signal listening;
    set_client("127.0.0.1:19147") {
        connect;
        send "ping";
        receive as answer;
        prt_("socket answer={}", answer);
        close;
      }
    }
    wait for srv;

    prt_("{}", section_title("devices and foreign code"));
    device_esp();
    device_arduino();
    prt_("arduino blinks={}", blink_count);
    device_pi();
    let src: code = foreign_python();
    prt_("python snippet chars={}", src.len);
    start_coding("c") {
        #include <stdio.h>
        int main(void) { printf("hello from c %d\n", 41 + 1); return 0; }
    }

    prt_("{}", section_title("flipper"));
    flipper {
        listen for subghz signal as heard;
        create garage test signal as gsig;
        test garage door signal gsig as garage_ok;
        replay subghz signal gsig;
        read rfid card as uid;
        prt_("heard={} garage={} rfid={}", heard, garage_ok, uid);
        send universal remote "power" to tv;
        transmission count as txs;
        prt_("tx={}", txs);
      }
    }
    flipper one {
        open linux terminal;
        run terminal command "echo mega" as term_out;
        connect wifi to "HomeNet-5G" as wifi_ok;
        measure power consumption as watts;
        prt_("term={} wifi={} watts={}", term_out, wifi_ok, watts);
      }
    }

    prt_("{}", section_title("gui"));
    window "Megaproject" about "tour window" {
        label "Everything works" as greeting
        entry "Name" as name
        checkbox "Subscribe" as subscribed
        button "Quit" {
            close;
          }
        }
      }
    }
    prt_("window closed");

    prt_("{}", section_title("regex compress uuid"));
    let nums := regex_find("status ok=200 errors=0", "[0-9]+");
    prt_("numbers={}", nums);
    prt_("date match={}", regex_match("2026-12-11", "[0-9]{4}-[0-9]{2}-[0-9]{2}"));
    let packed := compressed("megaproject megaproject megaproject");
    prt_("compress roundtrip={}", decompressed(packed) == "megaproject megaproject megaproject");
    let mid := make_uuid();
    prt_("uuid len={} v4={}", mid.len, mid[14] == '4');

    prt_("{}", section_title("http"));
    working folder as here;
    let hw := write_file("examples/megaproject/work/http.txt", "mega over http");
    let page := http_get("file://" + here + "/examples/megaproject/work/http.txt");
    prt_("http wrote={} page={}", hw.ok, page.trim());

    prt_("{}", section_title("wifi and blues (validated names only)"));
    prt_("wifi bad name={}", name_and_start_wifi("this-name-is-way-too-long-for-an-ssid"));
    prt_("blues empty name={}", name_and_start_blues(""));

    prt_("{}", section_title("map"));
    let mega_counts := make_map();
    map_put(mega_counts, "apples", map_get_or(mega_counts, "apples", 0) + 1);
    map_put(mega_counts, "apples", map_get_or(mega_counts, "apples", 0) + 1);
    map_put(mega_counts, "pears", 1);
    prt_("map len={} apples={} keys={}", map_len(mega_counts), map_get(mega_counts, "apples"), map_keys(mega_counts));

    delete_file("examples/megaproject/work/hello.py");
    delete_file("examples/megaproject/work/http.txt");
    delete_file("examples/megaproject/work/notes.txt");
    delete_file("examples/megaproject/work/io.txt");
    remove_folder("examples/megaproject/work");

    cli "mega" about "megaproject tour" {
        command "status" about "report status" {
            prt_("mega status ok");
          }
        }
      }
    }
  }
}
```
</details>

<details><summary><code>examples/megaproject/report.ro</code> — report.ro -- helper module for the megaproject (see main.ro)</summary>

```ro
// report.ro -- helper module for the megaproject (see main.ro).
rolang::import::<quickprt>

// pub function: a ruled section title for the tour below.
pub build-> section_title(name: string) -> string {
    return "== " + name + " ==";
  }
}

// pub function: used by main for a quick arithmetic check.
pub build-> double_it(x: i64) -> i64 {
    return x * 2;
  }
}
```
</details>

<details><summary><code>examples/modules.ro</code> — modules.ro -- multi-file programs with `rolang::import::<./path>`</summary>

```ro
// modules.ro -- multi-file programs with `rolang::import::<./path>`.
//
// This file is the entry point; it imports "modules_lib" (next to it).
// Only `pub` items from a module are usable here; private helpers and
// globals stay inside their own file. Try running it:
//
//   rolang run examples/modules.ro
//
// Bundle the whole thing into ONE runnable file with:
//
//   rolang build examples/modules.ro   (writes modules.ro.ro)
//
// or scaffold a fresh project with `rolang new myapp`.
rolang::import::<quickprt>
rolang::import::<./modules_lib>

stack->main() {
    prt_("greeting: {}", greeting("Ada"));
    prt_("added: {} (counter now {})", add_to_counter(5), counter);
    // helper() and secret_note are private to modules_lib.ro --
    // using them here would be a compile error.
  }
}
```
</details>

<details><summary><code>examples/modules_lib.ro</code> — modules_lib.ro -- a module imported by modules.ro (not run directly)</summary>

```ro
// modules_lib.ro -- a module imported by modules.ro (not run directly).
// Items prefixed with `pub` are visible to importers; the rest are not.
rolang::import::<quickprt>

// a pub global: importers may read it (and assign it, since it is `mut`)
pub let mut counter: i64 = 0;

// private: usable only inside this file
build-> helper() {
    prt_("helper() called from inside modules_lib.ro");
  }
}

// private: importers cannot even see this name
let secret_note: string = "shh";

// pub function: visible to importers
pub build-> greeting(name: string) -> string {
    helper();
    return "hello, " + name + "!";
  }
}

// pub function using this module's own keyed counter
pub build-> add_to_counter(by: i64) -> i64 {
    counter += by;
    return counter;
  }
}
```
</details>

<details><summary><code>examples/netty.ro</code> — netty.ro -- the networking toolkit in English: interfaces, IP and</summary>

```ro
// netty.ro -- the networking toolkit in English: interfaces, IP and
// subnet math, name resolution, port probes, packet parsing/crafting
// and capture decoding. One import instead of the dozen Python
// libraries (netifaces, psutil, ipaddress, socket, scapy, pcapy...).
// It never sends crafted packets or intercepts traffic.
//
// Run it with: rolang run examples/netty.ro
// It starts its own backend on 127.0.0.1:18151, probes it, and asks it
// one question over a raw socket.
rolang::import::<backend>
rolang::import::<netty>
rolang::import::<quickprt>
rolang::import::<socket>
rolang::import::<thread/multiproc/asyncio>
rolang::import::<time>

build-> ping() -> void {
    reply_text(200, "pong");
  }
}
build-> run_server(app: i64, port: i64) -> i64 {
    serve_requests(app, port, 1);
    return 0;
  }
}

stack->main() {
    let app = create_backend();
    on_get(app, "/ping", ping);
    start thread run_server(app, 18151) as srv;
    let mut up := false;
    for i in 0..50 {
        probe "127.0.0.1:18151" as now_up;
        if now_up { up = true; break; }}
        sleep for 100 milliseconds;
      }
    }

    // Connection probes (socket / asyncio, without the boilerplate).
    prt_("server up: {}", up);
    prt_("port open: {} can connect: {}", port_open("127.0.0.1", 18151), can_connect("127.0.0.1", 18151, 1));
    netty open ports on "127.0.0.1" 18150..18152 as open_ports;
    prt_("open ports in 18150..18152: {}", open_ports);

    // One real question over the socket, so the backend serves it and stops.
    // Read until the server closes (a single receive may get a partial chunk).
    set_client("127.0.0.1:18151") {
        connect;
        send "GET /ping HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n";
        let mut got := "";
        for true {
            receive as more;
            if more.len == 0 { break; }}
            got += more;
          }
        }
        prt_("ping reply has pong: {}", got.contains("pong"));
        close;
      }
    }
    wait for srv;

    // Interfaces (netifaces / psutil).
    let nics := network_interfaces();
    prt_("interfaces: {}", nics);
    for nic in nics {
        prt_("  {} up={} mac=[{}] addrs={}", nic, interface_up(nic), interface_mac(nic), interface_addresses(nic));
      }
    }
    prt_("my address: {}", local_ip());

    // Addresses and subnets (ipaddress).
    netty resolve "localhost" as hosts;
    prt_("localhost resolves: {}", hosts);
    prt_("private 10.0.0.1: {} public 8.8.8.8: {}", ip_is_private("10.0.0.1"), ip_is_private("8.8.8.8"));
    prt_("192.168.1.77/24 network {} broadcast {} hosts {}",
         cidr_network("192.168.1.77/24"), cidr_broadcast("192.168.1.77/24"), cidr_count("192.168.1.77/24"));
    prt_("192.168.1.9 in 192.168.1.0/24: {}", in_subnet("192.168.1.9", "192.168.1.0/24"));
    netty in subnet "10.1.2.3" inside "10.0.0.0/8" as tenish;
    prt_("statement subnet: {}", tenish);
    prt_("ipv4 10.1.2.3 = {} back = {}", parse_ipv4("10.1.2.3"), int_to_ip(167838211));
    prt_("hostmask of /24: {} loopback: {} multicast: {}",
         hostmask("192.168.1.0/24"), is_loopback("127.0.0.1"), is_multicast("224.0.0.1"));

    // More system facts (psutil): the default route and traffic totals.
    prt_("gateway: {}", default_gateway());
    prt_("bytes sent >= 0: {} received >= 0: {}", bytes_sent() >= 0, bytes_received() >= 0);

    // Packets as bytes (scapy / construct): craft a datagram, then read
    // it back with the same field names Wireshark shows.
    let datagram := craft_udp("10.0.0.1", "10.0.0.2", 40000, 53, "hello");
    prt_("crafted: {}", packet_summary(datagram));
    prt_("fields: {}:{} -> {}:{} proto={} ttl={}",
         packet_field(datagram, "src"), packet_field(datagram, "sport"),
         packet_field(datagram, "dst"), packet_field(datagram, "dport"),
         packet_field(datagram, "proto"), packet_field(datagram, "ttl"));
    prt_("hex round trip: {}", text_of(hex_of("Otter")) == "Otter");
  }
}
```
</details>

<details><summary><code>examples/ninja_crypt.ro</code> — ninja_crypt.ro -- encrypt everything the program sends (SPEC 10.36)</summary>

```ro
// ninja_crypt.ro -- encrypt everything the program sends (SPEC 10.36).
// Run it with: rolang run examples/ninja_crypt.ro
//
// go_ninja() in stack->main() turns protection on for the whole
// program: backend replies, http client bodies, socket messages and
// files written through io/filesys are ChaCha20-Poly1305 framed as
// NINJA1:<base64> text. Receivers running with the same passphrase
// unwrap frames transparently. no_ninja() wipes the key.
rolang::mod::<ninja_crypt>
rolang::import::<backend>
rolang::import::<errors>
rolang::import::<http>
rolang::import::<io>
rolang::import::<quickprt>
rolang::import::<socket>
rolang::import::<thread/multiproc/asyncio>

build-> echo() -> void {
    reply_text(200, request_body());
  }
}
build-> serve(app: i64, port: i64) -> i64 {
    serve_requests(app, port, 1);
    return 0;
  }
}
build-> seal(x: string) -> string {
    return ninja_encrypt(x);
  }
}

stack->main() {
    go_ninja("demo-passphrase");

    // Helpers work anywhere (functions, classes, methods).
    let framed := seal("attack at dawn");
    prt_("framed: {}", framed);
    prt_("unwrapped: {}", ninja_decrypt(framed));

    // Files are encrypted at rest and read back transparently.
    let w := write_file("/tmp/ninja_crypt_demo.txt", "launch codes are 42");
    let r := read_file("/tmp/ninja_crypt_demo.txt");
    prt_("file roundtrip ok={} val={}", w.ok && r.ok, r.value);

    // The backend's replies are framed; the http client in this same
    // program unwraps them. A curl/browser without the passphrase
    // only ever sees NINJA1:... ciphertext.
    let app = create_backend();
    on_post(app, "/echo", echo);
    start thread serve(app, 18431) as server;
    let mut up := false;
    for tries in 0..50 {
        probe "127.0.0.1:18431" as now_up;
        if now_up { up = true; break; }}
        sleep for 100 milliseconds;
      }
    }
    let reply := http_post("http://127.0.0.1:18431/echo", "top secret payload");
    prt_("echo reply: {}", reply);

    wait for server;
    no_ninja();
    prt_("ninja off={}", !ninja_on());
  }
}
```
</details>

<details><summary><code>examples/nmap.ro</code> — nmap.ro -- run real nmap scans from RoLang code</summary>

```ro
// nmap.ro -- run real nmap scans from RoLang code.
// Run it with: rolang run examples/nmap.ro
// Needs the nmap binary on PATH. The scan is a command map:
// build it with map_string{...}, bind it with nmap = map_string;,
// then nmap.output runs it (once, cached) and gives you the text.
rolang::import::<nmap>
rolang::import::<quickprt>

stack->main() {
    map_string { "nmap", "-p", "22,80,443", "127.0.0.1" };
    nmap = map_string;
    prt_("{}", nmap.output);
    map_string { "nmap", "-sV", "--top-ports", "5", "127.0.0.1" };
    nmap = map_string;
    prt_("{}", nmap.output);
  }
}
```
</details>

<details><summary><code>examples/polyglot.ro</code> — polyglot.ro -- call Python, Go, Rust, C, C++ and Node from one</summary>

```ro
// polyglot.ro -- call Python, Go, Rust, C, C++ and Node from one
// RoLang program, share data between them, and get every error back
// in one format (polyglot import, SPEC 10.37).
// Run it with: rolang run examples/polyglot.ro
// (or compile it: rolang compile examples/polyglot.ro -o polyglot)
// Snippets define one function, polyglot_fn; RoLang generates the
// driver main() around them. Capture with start_coding("text") so
// nothing runs until polyglot_call says so.
rolang::import::<quickprt>
rolang::import::<polyglot>
rolang::mod::<code>

build-> py_adder() -> code {
    start_coding("text") {
        def polyglot_fn(args):
            # Python creates the data...
            shared_set("scores", "from_python", {"py_sum": args["a"] + args["b"]})
            return {"sum": args["a"] + args["b"]}
    }
    end_code();
  }
}

build-> go_adder() -> code {
    start_coding("text") {
        package main

        import "encoding/json"

        func polyglot_fn(args string) (string, error) {
            var in struct {
                A int `json:"a"`
                B int `json:"b"`
            }
            if err := json.Unmarshal([]byte(args), &in); err != nil {
                return "", err
            }
            // ...and Go reads what Python wrote, same store.
            from_py, _ := polySharedGet("scores", "from_python")
            out, _ := json.Marshal(map[string]any{
                "sum": in.A + in.B, "python_said": json.RawMessage(from_py),
            })
            return string(out), nil
        }
    }
    end_code();
  }
}

build-> rust_adder() -> code {
    start_coding("text") {
        fn polyglot_fn(args: &str) -> Result<String, String> {
            let mut nums: Vec<i64> = Vec::new();
            let mut cur = String::new();
            for ch in args.chars() {
                if ch.is_ascii_digit() || (ch == '-' && cur.is_empty()) {
                    cur.push(ch);
                } else if !cur.is_empty() {
                    if let Ok(n) = cur.parse::<i64>() { nums.push(n); }
                    cur.clear();
                }
            }
            if !cur.is_empty() {
                if let Ok(n) = cur.parse::<i64>() { nums.push(n); }
            }
            let sum: i64 = nums.iter().sum();
            Ok(format!("{{\"sum\": {}}}", sum))
        }
    }
    end_code();
  }
}

build-> c_adder() -> code {
    start_coding("text") {
        #include <stdlib.h>
        #include <string.h>
        static long next_num(const char **pp) {
            const char *p = *pp;
            while (*p && !((*p >= '0' && *p <= '9') || *p == '-')) p++;
            char *end = NULL;
            long v = strtol(p, &end, 10);
            *pp = end;
            return v;
        }
        const char *polyglot_fn(const char *args, char *errbuf, size_t errcap) {
            static char out[128];
            const char *p = args;
            long a = next_num(&p);
            long b = next_num(&p);
            (void)errbuf; (void)errcap;
            snprintf(out, sizeof out, "{\"sum\": %ld}", a + b);
            return out;
        }
    }
    end_code();
  }
}

build-> cpp_adder() -> code {
    start_coding("text") {
        #include <string>
        #include <cstdlib>
        std::string polyglot_fn(const std::string &args) {
            const char *p = args.c_str();
            while (*p && !((*p >= '0' && *p <= '9') || *p == '-')) p++;
            char *end = NULL;
            long a = strtol(p, &end, 10);
            p = end;
            while (*p && !((*p >= '0' && *p <= '9') || *p == '-')) p++;
            long b = strtol(p, NULL, 10);
            poly_shared_set("scores", "from_cpp", "{\"cpp_sum\": 42}");
            return std::string("{\"sum\": ") + std::to_string(a + b) + "}";
        }
    }
    end_code();
  }
}

build-> node_adder() -> code {
    start_coding("text") {
        function polyglot_fn(args) {
            return { sum: args.a + args.b };
        }
    }
    end_code();
  }
}

build-> py_divider() -> code {
    start_coding("text") {
        def polyglot_fn(args):
            return {"quotient": args["a"] / args["b"]}
    }
    end_code();
  }
}

stack->main() {
    let args: string = "{\"a\": 20, \"b\": 22}";

    // One build system: warm the cache for every compiled snippet.
    let b := polyglot_build("golang", go_adder());
    if b.ok {
        prt_("build golang ok");
    }
    } else {
        prt_("build golang failed: {}", b.message);
    }
    }

    // One debugger: trace every cross-language call.
    set_polyglot_trace(true);
    let rp := polyglot_call("python", py_adder(), args);
    if rp.ok {
        prt_("python  -> {}", rp.value);
    }
    } else {
        prt_("python failed [{}]: {}", rp.kind, rp.message);
    }
    }
    let rg := polyglot_call("golang", go_adder(), args);
    if rg.ok {
        prt_("golang  -> {}", rg.value);
    }
    } else {
        prt_("golang failed [{}]: {}", rg.kind, rg.message);
    }
    }
    set_polyglot_trace(false);

    let rr := polyglot_call("rust", rust_adder(), args);
    if rr.ok {
        prt_("rust    -> {}", rr.value);
    }
    } else {
        prt_("rust failed [{}]: {}", rr.kind, rr.message);
    }
    }
    let rc := polyglot_call("c", c_adder(), args);
    if rc.ok {
        prt_("c       -> {}", rc.value);
    }
    } else {
        prt_("c failed [{}]: {}", rc.kind, rc.message);
    }
    }
    let rpp := polyglot_call("c++", cpp_adder(), args);
    if rpp.ok {
        prt_("c++     -> {}", rpp.value);
    }
    } else {
        prt_("c++ failed [{}]: {}", rpp.kind, rpp.message);
    }
    }
    let rn := polyglot_call("node", node_adder(), args);
    if rn.ok {
        prt_("node    -> {}", rn.value);
    }
    } else {
        prt_("node failed [{}]: {}", rn.kind, rn.message);
    }
    }

    // Unified errors: Python's ZeroDivisionError arrives as one
    // error[state] with the same shape as every other language.
    let rd := polyglot_call("python", py_divider(), "{\"a\": 1, \"b\": 0}");
    if rd.ok {
        prt_("divide  -> {}", rd.value);
    }
    } else {
        prt_("divide failed [{}]: {}", rd.kind, rd.message);
    }
    }

    // Shared data: written by Python and C++ snippets, read in RoLang.
    prt_("shared from_python = {}", shared_get("scores", "from_python"));
    prt_("shared from_cpp     = {}", shared_get("scores", "from_cpp"));
    prt_("shared has from_cpp = {}", shared_has("scores", "from_cpp"));
  }
}
```
</details>

<details><summary><code>examples/port_scanner.ro</code> — port_scanner.ro -- simple TCP port scanner</summary>

```ro
// port_scanner.ro -- simple TCP port scanner.
// Scans ports 1..1024 on a host (default 127.0.0.1, or the first
// command-line argument) and prints every open port.
// Run: rolang run examples/port_scanner.ro [host]
rolang::import::<quickprt>
rolang::import::<socket>
rolang::import::<systemproc>

stack->main() {
    let host := "127.0.0.1";
    arguments as args;
    if args.len > 0 {
        host = args[0];
      }
    }
    prt_("scanning {} ports 1..1024 ...", host);
    scan host 1..1024 as open_ports;
    for p in open_ports {
        prt_("open: {}:{}", host, p);
      }
    }
    prt_("done: {} open port(s) found", open_ports.len);
  }
}
```
</details>

<details><summary><code>examples/raspberrypi.ro</code> — raspberrypi.ro -- GPIO, camera and display on a Raspberry Pi, in English</summary>

```ro
// raspberrypi.ro -- GPIO, camera and display on a Raspberry Pi, in English.
// Run it with: rolang run examples/raspberrypi.ro
rolang::mod::<raspberrypi>
rolang::import::<quickprt>
stack->main() {
    raspberrypi {
        pin 17 as output;
        pin 27 as input;
        set pin 27 high;
        read pin 27 as level;
        prt_("gpio27={}", level);
        led on pin 17;
        read temperature as cpu;
        prt_("cpu={}", cpu);
        set temperature to 52.25;
        read temperature as cpu2;
        prt_("cpu2={}", cpu2);
        camera capture "shot1.jpg";
        camera last as shot;
        prt_("shot={}", shot);
        display text "hello pi";
        pwm pin 18 duty 99;
        wifi connect "home" "secret";
        wifi status as ws;
        prt_("wifi={}", ws);
        bluetooth advertise "RoLangPi";
        bluetooth name as bn;
        prt_("bt={}", bn);
        deep sleep;
      }
    }
    prt_("done");
  }
}
```
</details>

<details><summary><code>examples/request.ro</code> — request.ro -- Python's requests library, in plain RoLang English</summary>

```ro
// request.ro -- Python's requests library, in plain RoLang English.
//
// Run it with: rolang run examples/request.ro
// It starts its own tiny backend on 127.0.0.1:18131 (the backend
// import), serves exactly 3 requests, makes them with the request
// import, and exits. For a forever server, swap serve_requests for
// listen_on and point the calls at your own URLs.
rolang::import::<backend>
rolang::import::<json>
rolang::import::<quickprt>
rolang::import::<request>
rolang::import::<socket>
rolang::import::<thread/multiproc/asyncio>
rolang::import::<time>

build-> echo() -> void {
    reply_header("X-Demo", "request-demo");
    reply_json(201, json { "method": request_method(), "path": request_path(), "you sent": request_body() });
  }
}
build-> serve(app: i64, port: i64) -> i64 {
    serve_requests(app, port, 3);
    return 0;
  }
}

stack->main() {
    let app = create_backend();
    on_post(app, "/echo", echo);
    add_health_check(app);  // GET /health -> {"status":"ok"}
    start thread serve(app, 18131) as server;
    probe "127.0.0.1:18131" as up;  // wait until the backend is listening
    let mut tries: i64 = 0;
    for tries < 50 && !up {
        sleep for 100 milliseconds;
        probe "127.0.0.1:18131" as up_now;
        up = up_now;
        tries++;
      }
    }

    // 1. The Python way: request_get(url) -> response, then fields.
    let health := request_get("http://127.0.0.1:18131/health");
    prt_("health: status={} ok={} text={}", health.status_code, health.ok, health.text);

    // 2. The English way: request post ... with json ... as reply;
    request post "http://127.0.0.1:18131/echo" with json "{\"hello\": \"from request\"}" as reply;
    prt_("echo: status={} demo={}", reply.status_code, reply.header("X-Demo"));
    let data := reply.json();
    let sent: string = data["you sent"];
    prt_("echo body: {}", sent);

    // 3. HTTP errors are values, not crashes: check .ok / .status_code.
    request get "http://127.0.0.1:18131/missing" as missing;
    prt_("missing: status={} ok={} has_location={}", missing.status_code, missing.ok, missing.has_header("Location"));

    wait for server;
    prt_("request demo done");
  }
}
```
</details>

<details><summary><code>examples/rr.ro</code> — rr.ro -- talk to a real web server with a socket client (socket import)</summary>

```ro
// rr.ro -- talk to a real web server with a socket client (socket import).
// Run it with: rolang run examples/rr.ro
// Sends an HTTP GET to google.com:80 and prints the first response chunk.
// (A bare "ping" gets no answer: port 80 speaks HTTP, so the request
// must be a complete HTTP request — timeout 5 keeps the receive bounded.)
rolang::import::<quickprt>
rolang::import::<socket>

stack->main() {
    set_client("google.com:80") {
        connect;
        timeout 5;
        send "GET / HTTP/1.0\r\nHost: google.com\r\n\r\n";
        receive as reply;
        prt_("client got: {}", reply);
        close;
      }
    }
    prt_("client done");
  }
}
```
</details>

<details><summary><code>examples/sentinel.ro</code> — sentinel.ro -- SENTINEL//NET network integrity monitor, in RoLang 1.3</summary>

```ro
// sentinel.ro -- SENTINEL//NET network integrity monitor, in RoLang 1.3.
//
// Rust original mapped to RoLang:
//   enum SystemStatus        -> enum SystemStatus + consultate:: dispatch
//   struct Network           -> class Network (fields)
//   struct SystemCheck       -> class SystemCheck (fields)
//   impl-style free fns      -> build-> functions taking the object
//   &Network references      -> aliases (objects are reference-like)
//   println!/print!          -> prt_/prt
//   io::stdin().read_line    -> readln()        (io import)
//   match menu               -> if/else-if on chars; consultate:: for enums
//   String helpers           -> RoLang builtins (trim/case/contains/
//                               starts_with/ends_with/replace/split/join)
//
// Run it:   echo 1 | rolang run examples/sentinel.ro   (then it reads EOF and exits)
//           printf '1\n2\n3\n4\n5\n0\n' | rolang run examples/sentinel.ro
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>

// ==========================================
// STATUS (was: enum SystemStatus -- now a real RoLang enum, B7)
// ==========================================

enum SystemStatus { Operational, Warning, Offline }}

// ==========================================
// CLASSES (were: structs)
// ==========================================

class Network {
    name: string;
    ip: string;
    firewall: bool;
    encryption: bool;
    connection: bool;
  }
}

class SystemCheck {
    firewall_ok: bool;
    encryption_ok: bool;
    connection_ok: bool;
  }
}

// ==========================================
// BUILD NETWORK
// ==========================================

build-> build_network() -> Network {
    return Network("SENTINEL-NODE", "192.168.1.100", true, true, true);
  }
}

// ==========================================
// SECURITY CHECKS
// ==========================================

build-> check_firewall(network: Network) -> bool {
    return network.firewall;
  }
}

build-> check_encryption(network: Network) -> bool {
    return network.encryption;
  }
}

build-> check_connection(network: Network) -> bool {
    return network.connection;
  }
}

// ==========================================
// AGGREGATE CHECK
// ==========================================

build-> run_checks(network: Network) -> SystemCheck {
    return SystemCheck(
    check_firewall(network),
    check_encryption(network),
    check_connection(network)
    );
  }
}

// ==========================================
// CENTRAL STATUS (was: get_status returning SystemStatus)
// ==========================================

build-> get_status(checks: SystemCheck) -> SystemStatus {
    if !checks.connection_ok {
        return SystemStatus::Offline;
      }
    } else if !checks.firewall_ok || !checks.encryption_ok {
        return SystemStatus::Warning;
      }
    } else {
        return SystemStatus::Operational;
      }
    }
  }
}

// ==========================================
// STRING HELPERS (now builtins, 0.9/B11)
// ==========================================
// s.trim()/to_upper()/to_lower()/contains()/starts_with()/ends_with()/
// replace()/split(), chr()/ord() and s[a..b] slicing are all builtin
// methods/functions now -- no hand-rolling needed.

// describe_status via consultate:: (Rust: match on the enum)
build-> describe_status(st: SystemStatus) {
    consultate::(st) {
        SystemStatus::Operational => { prt_("  -> all systems nominal"); }}
        SystemStatus::Warning => { prt_("  -> degraded: check firewall/encryption"); }}
        SystemStatus::Offline => { prt_("  -> OFFLINE: connection lost"); }}
      }
    }
  }
}

// ==========================================
// DISPLAY DASHBOARD
// ==========================================

build-> display_network(network: Network, checks: SystemCheck) {
    prt_("\n================================");
    prt_("       SENTINEL//NET");
    prt_("================================");
    prt_("Network:     {}", network.name);
    prt_("IP Address:  {}", network.ip);
    prt_("Firewall:    {}", checks.firewall_ok);
    prt_("Encryption:  {}", checks.encryption_ok);
    prt_("Connection:  {}", checks.connection_ok);
    prt_("--------------------------------");
    prt_("STATUS:      {}", get_status(checks));
    prt_("================================");
  }
}

// ==========================================
// FOR LOOP DEMO (was: array of tuples + for-in destructuring)
// ==========================================

build-> for_loop_demo(checks: SystemCheck) {
    // RoLang has no tuples; parallel arrays + index loop say the same thing.
    let names := ["Firewall", "Encryption", "Connection"];
    let mut results: [bool] = [];
    results.push(checks.firewall_ok);
    results.push(checks.encryption_ok);
    results.push(checks.connection_ok);

    prt_("\nSECURITY CHECK REPORT");
    for i in 0..names.len {
        prt_("{}: {}", names[i], results[i]);
      }
    }
  }
}

// ==========================================
// WHILE LOOP DEMO
// ==========================================

build-> while_loop_demo() {
    let mut scan: i64 = 1;
    while scan <= 3 {
        prt_("Monitoring cycle: {}", scan);
        scan += 1;
      }
    }
  }
}

// ==========================================
// STRING LAB
// ==========================================

build-> string_lab() {
    let hostname := "  SENTINEL-NODE  ";

    prt_("\\nSTRING LAB");
    prt_("Original:     '{}'", hostname);
    prt_("is_empty:     {}", hostname.len == 0);
    prt_("len:          {}", hostname.len);
    prt_("trim:         '{}'", hostname.trim());
    prt_("trim_start:   '{}'", hostname.trim_start());
    prt_("trim_end:     '{}'", hostname.trim_end());
    prt_("to_string:    {}", hostname.trim());
    prt_("lowercase:    {}", hostname.to_lower());
    prt_("uppercase:    {}", hostname.to_upper());
    prt_("contains:     {}", hostname.contains("NODE"));
    prt_("replace:      {}", hostname.replace("NODE", "SERVER"));
    prt_("starts_with:  {}", hostname.trim().starts_with("SENTINEL"));
    prt_("ends_with:    {}", hostname.trim().ends_with("NODE"));
    prt_("split:        {}", hostname.trim().split('-'));
    prt_("slice[2..9]:  '{}'", hostname[2..9]);
  }
}

// ==========================================
// MAIN MENU (was: loop + match on stdin line)
// ==========================================

stack->main() {
    let network := build_network();

    let mut running: bool = true;
    while running {
        prt_("\n================================");
        prt_("       SENTINEL//NET CLI");
        prt_("================================");
        prt_("1. Display Network");
        prt_("2. Run Security Checks");
        prt_("3. For Loop Demo");
        prt_("4. While Loop Demo");
        prt_("5. String Lab");
        prt_("0. Exit");
        prt("\nSelect: ");

        let input := readln();
        let trimmed := input.trim();
        let mut choice: char = '?';
        if trimmed.len == 1 {
            choice = trimmed[0];
          }
        }

        if choice == '1' {
            let checks := run_checks(network);
            display_network(network, checks);
          }
        } else if choice == '2' {
            let checks := run_checks(network);
            prt_("\nSecurity checks completed.");
            prt_("Firewall: {}", checks.firewall_ok);
            prt_("Encryption: {}", checks.encryption_ok);
            prt_("Connection: {}", checks.connection_ok);
            prt_("Status: {}", get_status(checks));
            describe_status(get_status(checks));
          }
        } else if choice == '3' {
            let checks := run_checks(network);
            for_loop_demo(checks);
          }
        } else if choice == '4' {
            while_loop_demo();
          }
        } else if choice == '5' {
            string_lab();
          }
        } else if choice == '0' {
            prt_("Shutting down SENTINEL//NET...");
            running = false;
          }
        } else if trimmed.len == 0 {
            // EOF on stdin (scripted runs): exit cleanly instead of looping.
            prt_("Shutting down SENTINEL//NET...");
            running = false;
          }
        } else {
            prt_("Invalid selection.");
          }
        }
      }
    }
  }
}
```
</details>

<details><summary><code>examples/showcase.ro</code> — showcase.ro -- everything RoLang can do so far, in one program</summary>

```ro
// showcase.ro -- everything RoLang can do so far, in one program.
// Run it with: rolang run examples/showcase.ro
rolang::import::<quickprt>
rolang::import::<linux>
rolang::import::<CLI>
rolang::import::<GUI>
rolang::import::<socket>
rolang::import::<filesys>
rolang::import::<ai>
rolang::import::<sql>
rolang::import::<systemproc>
rolang::import::<hashit>
rolang::import::<json>
rolang::import::<thread/multiproc/asyncio>
rolang::import::<time>
rolang::import::<request>
rolang::import::<netty>
rolang::mod::<code>
rolang::mod::<esp32>
rolang::mod::<arduino>
rolang::mod::<raspberrypi>

// --- a global variable (Rust-style let mut at the top level) ---
let mut score: i64 = 0;

// --- functions: build-> with typed params + -> return type ---
build-> factorial(n: i64) -> i64 {
    if n <= 1 {
        return 1;
      }
    }
    return n * factorial(n - 1);  // recursion works
  }
}

build-> grade(points: i64) -> string {
    if points >= 90 {
        return "A";
      }
    } else if points >= 60 {
        return "B";
      }
    } else {
        return "C";
      }
    }
  }
}

// a `mut` parameter (Rust) can be modified inside the function
build-> countdown(mut n: i64) {
    while n > 0 {
        prt("{} ", n);
        n--;  // C-style --
      }
    }
    prt_("-> blast off!");
  }
}

build-> add_score(amount: i64) {
    score += amount;  // compound assignment on a global
  }
}

// --- generics: interface, class, generic method, enum, bounds ---
interface Getter<T> {
    build-> get(self) -> T;
  }
}

class Box<T>: Getter<T> {
    mut value: T;
  }
}

build->class Box {
    build-> get(self) -> T { return self.value; }}
    build-> wrap<U>(x: U) -> Box<U> { return Box(x); }}
  }
}

enum Option<T> { Some(T), None }}

build-> unwrap_get<T, G: Getter<T>>(g: G) -> T { return g.get(); }}

build-> apply1(f: (i64) -> i64, x: i64) -> i64 { return f(x); }}

// --- CLI + GUI demos (defined, not called: see cli.ro / gui.ro) ---
build-> cli_demo() {
    cli "demo" about "example CLI" {
        command "go" about "say go" {
            prt_("go!");
          }
        }
      }
    }
  }
}
build-> gui_demo() {
    window "Demo" {
        label "Demo window" as note
        button "Close" {
            close;
          }
        }
      }
    }
  }
}

// Socket demo (defined, not called: runnable version is socket.ro).
build-> sock_demo() {
    set_client("127.0.0.1:9000") {
        connect;
        send "hello";
        receive as reply;
        prt_("reply: {}", reply);
        close;
      }
    }
  }
}

// Request demo (defined, not called: runnable version is request.ro).
build-> request_demo() {
    request get "https://example.com" with timeout 10 as reply;
    prt_("status={} ok={} len={}", reply.status_code, reply.ok, reply.content_length);
    let r := request_post("https://example.com/submit", "hello");
    prt_("posted={}", r.status_code);
  }
}

// Netty demo (defined, not called: runnable version is netty.ro).
build-> netty_demo() {
    prt_("interfaces={}", network_interfaces());
    prt_("private={} subnet={}", ip_is_private("10.0.0.1"), cidr_network("192.168.1.77/24"));
  }
}

// ESP32 demo (defined, not called: runnable version is esp32.ro).
build-> esp_demo() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        pin 34 as input;
        read analog pin 34 as raw;
        prt_("analog={}", raw);
        deep sleep;
      }
    }
  }
}

// Arduino + Raspberry Pi demos (defined, not called: see arduino.ro
// and raspberrypi.ro for the runnable versions).
build-> arduino_demo() {
    arduino {
        setup {
            pin 13 as output;
          }
        }
        loop {
            led on pin 13;
            deep sleep;
          }
        }
      }
    }
  }
}
build-> pi_demo() {
    raspberrypi {
        pin 17 as output;
        led on pin 17;
        deep sleep;
      }
    }
  }
}

// Filesys demo (defined, not called: runnable version is filesys.ro).
build-> filesys_demo() {
    create_file("/tmp/opencode/filesys_demo/demo.txt");
    write_file("hello");
    write_file_newline("filesys");
    close_file;
    read_text("/tmp/opencode/filesys_demo/demo.txt") as content;
    prt_("demo='{}'", content);
  }
}

// AI demo (defined, not called: runnable versions are ai.ro,
// ai_cli.ro and ai_gui.ro).
build-> ai_demo() {
    ask "Say hello" as reply;
    prt_("AI: {}", reply);
  }
}

// SQL demo (defined, not called: runnable version is sql.ro).
build-> sql_demo() {
    open_database(":memory:");
    create table notes(text text);
    insert into notes values("hello sql");
    select text from notes {
        prt_("note: {}", text);
      }
    }
    close_database;
  }
}

// Systemproc demo (defined, not called: runnable version is systemproc.ro).
build-> sysproc_demo() {
    platform as p;
    processor count as cpus;
    prt_("{} on {} cores", p, cpus);
  }
}

// Hashit demo (defined, not called: runnable version is hashit.ro).
build-> hash_demo() {
    hash "sha256" of "hello" as h;
    prt_("sha256={}", h);
  }
}

// JSON demo (defined, not called: runnable version is json.ro).
build-> json_demo() {
    let lit = json { "name": "Ada", "age": 36 };
    to json lit as text;
    prt_("json={}", text);
  }
}
// Concurrency demo (defined, not called: runnable version is concurrency.ro).
build-> conc_square(x: i64) -> i64 {
    return x * x;
  }
}
build-> conc_demo() {
    start thread conc_square(3) as j;
    result of j as r;
    prt_("square={}", r);
  }
}
// Time demo (defined, not called: runnable version is time.ro).
build-> time_demo() {
    parse time "%Y-%m-%d" from "2026-06-15" as t;
    year of t as y;
    prt_("year={}", y);
  }
}

// Code demo (defined, not called: runnable version is code.ro).
build-> code_demo() -> code {
    start_coding("python") {
        print("hello from python")
    }
    end_code();
  }
}

// --- closures: capture-by-value + stored generic lambda (below) ---

stack->main() {
    // --- Go-style defer: runs at function exit, LIFO order ---
    defer prt_("defer A (registered first, runs last)");
    defer prt_("defer B (registered second, runs first)");

    // --- variables: Rust let / let mut, Go := ---
    let player := "Ada";            // := inferred type, mutable
    let version: string = "0.1.0";  // let + explicit type, immutable
    let mut hp: i64 = 100;          // let mut: mutable
    let pi: f64 = 3.14159265;
    let alive: bool = true;
    let rank: char = 'S';

    // --- C-style arithmetic and precedence ---
    let a: i64 = 17;
    let b: i64 = 5;
    prt_("arithmetic: {} {} {} {} {} (2+3*4={})",
    a + b, a - b, a * b, a / b, a % b, 2 + 3 * 4);

    // --- bitwise operators and math builtins ---
    prt_("bitwise: {} {} {} {} {} {}",
    a & b, a | b, a ^ b, ~a, a << 2, a >> 2);
    prt_("math: sqrt={:.2} pow={:.2} abs={} min={} max={}",
    sqrt(81.0), pow(2.0, 10.0), abs(-a), min(a, b), max(a, b));

    // --- strings: concat with +, compare with == ---
    let greeting := "Hello, " + player + "!";
    if greeting == "Hello, Ada!" {
        prt_(greeting);
      }
    }

    // --- functions, globals, if / else-if / else ---
    add_score(30);
    add_score(12);
    let points: i64 = score + 43;  // 85
    prt_("score={} points={} grade={} factorial(5)={}",
    score, points, grade(points), factorial(5));

    // --- boolean logic: && || ! ---
    if alive && hp > 0 || !alive {
        prt_("still in the game (alive={}, hp={})", alive, hp);
      }
    }

    // --- loops: Rust range-for (exclusive and inclusive) ---
    prt("range 1..4:   ");
    for i in 1..4 {
        prt("{} ", i);
      }
    }
    prt_("");
    prt("range 1..=3:  ");
    for i in 1..=3 {
        prt("{} ", i);
      }
    }
    prt_("");

    // --- loops: C/Go for init;cond;post, with break/continue ---
    let mut total: i64 = 0;
    for j := 0; j < 10; j++ {
        if j == 2 {
            continue;  // skip 2
          }
        }
        if j == 5 {
            break;  // stop at 5
          }
        }
        total += j;
      }
    }
    prt_("for loop total (0+1+3+4) = {}", total);

    // --- loops: Go-style condition-only for ---
    let mut k: i64 = 0;
    for k < 2 {
        prt_("condition-for: k={}", k);
        k++;
      }
    }

    // --- generics: inference, interfaces, bounds, generic methods ---
    let bx := Box(42);
    let g: Getter<i64> = bx;
    let opt := Option::Some(7);
    prt_("generic box={} iface={} bound={} wrap={} opt={}", bx.get(), g.get(), unwrap_get<i64, Box<i64>>(bx), bx.wrap("hi").get(), opt);

    // --- closures: capture-by-value and a stored generic lambda ---
    let base := 10;
    let add := |x: i64| -> i64 { return x + base; }};
    let id := |<T>|x: T| -> T { return x; }};
    prt_("closure={} generic-id={} {}", apply1(add, 5), id(1), id("s"));

    // --- enums + consultate:: ---
    consultate::(opt) {
        Option::Some(v) => { prt_("some {}", v); }}
        Option::None => { prt_("none"); }}
      }
    }

    // --- linux: run a command ---
    ex_cmd = ["echo", "ran via ex_cmd"];

    // --- CLI + GUI + socket + request: demos above (runnable: cli.ro, gui.ro, socket.ro, request.ro) ---

    hp -= 25;

    // --- prt_ formatting: every placeholder kind ---
    prt_("version={} rank={} alive={}", version, rank, alive);
    prt_("pi={:.2} pi-full={}", pi, pi);
    prt_("hex={:#x} binary={:b} octal={:o} bin-of-10={:08b}", 255, 5, 8, 10);
    prt_("padded={:05} wide=[{:6}] literal-braces={{{}}}", 42, 42, "{}");

    // --- mut parameter in action ---
    countdown(3);
  }
}
```
</details>

<details><summary><code>examples/socket.ro</code> — socket.ro -- a tiny TCP server with English-like socket syntax</summary>

```ro
// socket.ro -- a tiny TCP server with English-like socket syntax.
// Run it with: rolang run examples/socket.ro
// It starts the client (examples/socket_client.ro) in the background,
// accepts the connection, answers "ping" with "pong", and exits.
// Add `udp` after the address for a datagram socket instead:
//   set_server("127.0.0.1:19099") udp { receive as msg; ... }
rolang::import::<quickprt>
rolang::import::<linux>
rolang::import::<socket>

stack->main() {
    prt_("listening on {} (127.0.0.1:19099)", hostname());
    ex_cmd = ["sh", "-c", "sleep 0.3; rolang run examples/socket_client.ro &"];
    set_server("127.0.0.1:19099") {
        accept;
        receive as msg;
        prt_("server got: {}", msg);
        send "pong";
        close;
      }
    }
    prt_("server done");
  }
}
```
</details>

<details><summary><code>examples/socket_client.ro</code> — socket_client.ro -- the client half of the socket demo (GUI-free zone:</summary>

```ro
// socket_client.ro -- the client half of the socket demo (GUI-free zone:
// see socket.ro, which runs this in the background, then serves it).
// Run standalone only while examples/socket.ro is listening:
//   rolang run examples/socket_client.ro
rolang::import::<quickprt>
rolang::import::<socket>

stack->main() {
    set_client("127.0.0.1:19099") {
        connect;
        send "ping";
        receive as reply;
        prt_("client got: {}", reply);
        close;
      }
    }
    prt_("client done");
  }
}
```
</details>

<details><summary><code>examples/socket_echo_client.ro</code> — socket_echo_client.ro -- TCP echo client (pair with socket_echo_server.ro)</summary>

```ro
// socket_echo_client.ro -- TCP echo client (pair with socket_echo_server.ro).
// Run it with: rolang run examples/socket_echo_client.ro
rolang::import::<quickprt>
rolang::import::<socket>
stack->main() {
    prt_("host={}", hostname());
    set_client("127.0.0.1:19121") {
        connect;
        timeout 5;
        send "ping";
        receive as reply;
        prt_("client got: {}", reply);
        send "ping2";
        receive as reply2;
        prt_("client got2: {}", reply2);
        close;
      }
    }
    prt_("client done");
  }
}
```
</details>

<details><summary><code>examples/socket_echo_server.ro</code> — socket_echo_server.ro -- TCP echo server (pair with socket_echo_client.ro)</summary>

```ro
// socket_echo_server.ro -- TCP echo server (pair with socket_echo_client.ro).
// Run it with: rolang run examples/socket_echo_server.ro
rolang::import::<quickprt>
rolang::import::<socket>
stack->main() {
    set_server("127.0.0.1:19121") {
        accept;
        receive as msg;
        prt_("server got: {}", msg);
        send "pong";
        receive as msg2;
        prt_("server got2: {}", msg2);
        send "bye";
        close;
      }
    }
    prt_("server done");
  }
}
```
</details>

<details><summary><code>examples/sql.ro</code> — sql.ro -- a tiny database in plain English (sql import, SQLite)</summary>

```ro
// sql.ro -- a tiny database in plain English (sql import, SQLite).
// Run it with: rolang run examples/sql.ro
rolang::import::<sql>
rolang::import::<quickprt>

stack->main() {
    open_database(":memory:");
    create table users(id integer primary key, name text, age integer);
    insert into users values(1, "Ada", 36);
    let who := "Bob";
    insert into users(name, age) values(who, 31);
    insert into users(name, age) values("Cid", 17);
    select name, age from users where age > 21 order by age {
        prt_("row {} {}", name, age);
      }
    }
    update users set age = 37 where id = 1;
    select age from users where name = "Ada" {
        prt_("ada age={}", age);
      }
    }
    delete from users where age < 18;
    select count(*) as n from users {
        prt_("count={}", n);
      }
    }
    close_database;
    prt_("done");
  }
}
```
</details>

<details><summary><code>examples/starwatch.ro</code> — starwatch.ro -- STARWATCH orbital station integrity monitor, in RoLang 1.3</summary>

```ro
// starwatch.ro -- STARWATCH orbital station integrity monitor, in RoLang 1.3.
//
// A companion to sentinel.ro (same syntax, different mission):
//   enum StationStatus       -> enum StationStatus + consultate:: dispatch
//   struct Station           -> class Station (fields)
//   struct StationCheck      -> class StationCheck (fields)
//   impl-style free fns      -> build-> functions taking the object
//   &Station references      -> aliases (objects are reference-like)
//   println!/print!          -> prt_/prt
//   io::stdin().read_line    -> readln()        (io import)
//   match menu               -> if/else-if on chars; consultate:: for enums
//   String helpers           -> RoLang builtins (trim/case/contains/
//                               starts_with/ends_with/replace/split/join)
//
// Run it:   echo 1 | rolang run examples/starwatch.ro   (then it reads EOF and exits)
//           printf '1\n2\n3\n4\n5\n0\n' | rolang run examples/starwatch.ro
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>

// ==========================================
// STATUS (was: enum SystemStatus -- now a real RoLang enum, B7)
// ==========================================

enum StationStatus { Operational, Warning, Offline }}

// ==========================================
// CLASSES (were: structs)
// ==========================================

class Station {
    name: string;
    orbit: string;
    hull: bool;
    oxygen: bool;
    comms: bool;
  }
}

class StationCheck {
    hull_ok: bool;
    oxygen_ok: bool;
    comms_ok: bool;
  }
}

// ==========================================
// BUILD STATION
// ==========================================

build-> build_station() -> Station {
    return Station("STARWATCH-LEO", "alt 408km", true, true, true);
  }
}

// ==========================================
// INTEGRITY CHECKS
// ==========================================

build-> check_hull(station: Station) -> bool {
    return station.hull;
  }
}

build-> check_oxygen(station: Station) -> bool {
    return station.oxygen;
  }
}

build-> check_comms(station: Station) -> bool {
    return station.comms;
  }
}

// ==========================================
// AGGREGATE CHECK
// ==========================================

build-> run_checks(station: Station) -> StationCheck {
    return StationCheck(
    check_hull(station),
    check_oxygen(station),
    check_comms(station)
    );
  }
}

// ==========================================
// CENTRAL STATUS (was: get_status returning StationStatus)
// ==========================================

build-> get_status(checks: StationCheck) -> StationStatus {
    if !checks.comms_ok {
        return StationStatus::Offline;
      }
    } else if !checks.hull_ok || !checks.oxygen_ok {
        return StationStatus::Warning;
      }
    } else {
        return StationStatus::Operational;
      }
    }
  }
}

// ==========================================
// STRING HELPERS (now builtins, 0.9/B11)
// ==========================================
// s.trim()/to_upper()/to_lower()/contains()/starts_with()/ends_with()/
// replace()/split(), chr()/ord() and s[a..b] slicing are all builtin
// methods/functions now -- no hand-rolling needed.

// describe_status via consultate:: (Rust: match on the enum)
build-> describe_status(st: StationStatus) {
    consultate::(st) {
        StationStatus::Operational => { prt_("  -> all decks nominal, crew green"); }}
        StationStatus::Warning => { prt_("  -> degraded: inspect hull/oxygen"); }}
        StationStatus::Offline => { prt_("  -> DARK: comms lost, drifting silent"); }}
      }
    }
  }
}

// ==========================================
// DISPLAY DASHBOARD
// ==========================================

build-> display_station(station: Station, checks: StationCheck) {
    prt_("\n================================");
    prt_("       STARWATCH // ORBITAL");
    prt_("================================");
    prt_("Station:     {}", station.name);
    prt_("Orbit:       {}", station.orbit);
    prt_("Hull:        {}", checks.hull_ok);
    prt_("Oxygen:      {}", checks.oxygen_ok);
    prt_("Comms:       {}", checks.comms_ok);
    prt_("--------------------------------");
    prt_("STATUS:      {}", get_status(checks));
    prt_("================================");
  }
}

// ==========================================
// FOR LOOP DEMO (was: array of tuples + for-in destructuring)
// ==========================================

build-> for_loop_demo(checks: StationCheck) {
    // RoLang has no tuples; parallel arrays + index loop say the same thing.
    let names := ["Hull", "Oxygen", "Comms"];
    let mut results: [bool] = [];
    results.push(checks.hull_ok);
    results.push(checks.oxygen_ok);
    results.push(checks.comms_ok);

    prt_("\nINTEGRITY CHECK REPORT");
    for i in 0..names.len {
        prt_("{}: {}", names[i], results[i]);
      }
    }
  }
}

// ==========================================
// WHILE LOOP DEMO
// ==========================================

build-> while_loop_demo() {
    let mut orbit: i64 = 1;
    while orbit <= 3 {
        prt_("Orbit pass: {}", orbit);
        orbit += 1;
      }
    }
  }
}

// ==========================================
// STRING LAB
// ==========================================

build-> string_lab() {
    let callsign := "  STARWATCH-LEO  ";

    prt_("\nSTRING LAB");
    prt_("Original:     '{}'", callsign);
    prt_("is_empty:     {}", callsign.len == 0);
    prt_("len:          {}", callsign.len);
    prt_("trim:         '{}'", callsign.trim());
    prt_("trim_start:   '{}'", callsign.trim_start());
    prt_("trim_end:     '{}'", callsign.trim_end());
    prt_("to_string:    {}", callsign.trim());
    prt_("lowercase:    {}", callsign.to_lower());
    prt_("uppercase:    {}", callsign.to_upper());
    prt_("contains:     {}", callsign.contains("LEO"));
    prt_("replace:      {}", callsign.replace("LEO", "GEO"));
    prt_("starts_with:  {}", callsign.trim().starts_with("STARWATCH"));
    prt_("ends_with:    {}", callsign.trim().ends_with("LEO"));
    prt_("split:        {}", callsign.trim().split('-'));
    prt_("slice[2..11]: '{}'", callsign[2..11]);
  }
}

// ==========================================
// MAIN MENU (was: loop + match on stdin line)
// ==========================================

stack->main() {
    let station := build_station();

    let mut running: bool = true;
    while running {
        prt_("\n================================");
        prt_("       STARWATCH // CONSOLE");
        prt_("================================");
        prt_("1. Display Station");
        prt_("2. Run Integrity Checks");
        prt_("3. For Loop Demo");
        prt_("4. While Loop Demo");
        prt_("5. String Lab");
        prt_("0. Exit");
        prt("\nSelect: ");

        let input := readln();
        let trimmed := input.trim();
        let mut choice: char = '?';
        if trimmed.len == 1 {
            choice = trimmed[0];
          }
        }

        if choice == '1' {
            let checks := run_checks(station);
            display_station(station, checks);
          }
        } else if choice == '2' {
            let checks := run_checks(station);
            prt_("\nIntegrity checks completed.");
            prt_("Hull: {}", checks.hull_ok);
            prt_("Oxygen: {}", checks.oxygen_ok);
            prt_("Comms: {}", checks.comms_ok);
            prt_("Status: {}", get_status(checks));
            describe_status(get_status(checks));
          }
        } else if choice == '3' {
            let checks := run_checks(station);
            for_loop_demo(checks);
          }
        } else if choice == '4' {
            while_loop_demo();
          }
        } else if choice == '5' {
            string_lab();
          }
        } else if choice == '0' {
            prt_("Returning control to Mission Console...");
            running = false;
          }
        } else if trimmed.len == 0 {
            // EOF on stdin (scripted runs): exit cleanly instead of looping.
            prt_("Returning control to Mission Console...");
            running = false;
          }
        } else {
            prt_("Invalid selection.");
          }
        }
      }
    }
  }
}
```
</details>

<details><summary><code>examples/strings.ro</code> — strings.ro -- string methods, slicing and Unicode codepoints</summary>

```ro
// strings.ro -- string methods, slicing and Unicode codepoints.
// Run it with: rolang run examples/strings.ro
rolang::import::<quickprt>
stack->main() {
    let s := "  Héllo→World  ";
    prt_("len={} first={} at2={}", s.len, s[0], s[4]);
    prt_("trim='{}'", s.trim());
    prt_("upper={} lower={}", "aBc".to_upper(), "AbC".to_lower());
    prt_("contains={} starts={} ends={}", s.contains("→"), s.trim_start().starts_with("Hé"), s.trim_end().ends_with("d"));
    prt_("replace={}", "a-b-a".replace("-", "+"));
    let parts := "one,two,three".split(',');
    prt_("parts={} joined={}", parts, parts.join(";"));
    prt_("slice={} {} {} {}", s[2..7], s[..3], s[9..], s[..]);
    let mut count: i64 = 0;
    for ch in "héllo" { count += 1; prt_("{} ", ch); }
    }
    prt_("");
    prt_("count={} eq={} cmp={}", count, "abc" == "abc", "abc" < "abd");
    prt_("concat={}", "con" + "cat" + "enate");
    prt_("ord={} chr={}", ord('A'), chr(937));
    prt_("repeat={}", "ab".repeat(3));
    prt_("byte_len={} find_byte={} byte_slice={}", "héllo".byte_len(), "héllo".find_byte("llo", 0), "héllo".byte_slice(0, 3));
  }
}
```
</details>

<details><summary><code>examples/systemproc.ro</code> — systemproc.ro -- Python's os/sys/platform, in English (one import)</summary>

```ro
// systemproc.ro -- Python's os/sys/platform, in English (one import).
// Run it with: rolang run examples/systemproc.ro one two
rolang::import::<systemproc>
rolang::import::<quickprt>

stack->main() {
    platform as p;
    machine as m;
    system name as sn;
    node name as node;
    kernel release as rel;
    processor count as cpus;
    process id as pid;
    arguments as args;
    argument count as na;
    prt_("platform={} machine={} system={} node={}", p, m, sn, node);
    prt_("kernel={} cpus={} pid>0={} argc={}", rel, cpus, pid > 0, na);
    prt_("args={}", args);
    set environment "ROLANG_DEMO_VAR" to "hello-env";
    environment "ROLANG_DEMO_VAR" as val;
    prt_("env={}", val);
    join path "/tmp" "sub/file.txt" as joined;
    folder of "/a/b/c.txt" as dir;
    file name of "/a/b/c.txt" as base;
    prt_("joined={} dir={} base={}", joined, dir, base);
    is file "examples/systemproc.ro" as isf;
    is folder "examples" as isdir;
    prt_("isfile={} isfolder={}", isf, isdir);
    run command "exit 3" as code;
    prt_("run code={}", code);
    rolang version as rv;
    prt_("rolang={}", rv);
    home folder as home;
    prt_("home set={}", home.len > 0);
    sleep 1 milliseconds;
    prt_("done");
  }
}
```
</details>

<details><summary><code>examples/time.ro</code> — time.ro -- telling time in English (Python's time library)</summary>

```ro
// time.ro -- telling time in English (Python's time library).
// Run it with: rolang run examples/time.ro
rolang::import::<time>
rolang::import::<quickprt>

stack->main() {
    parse time "%Y-%m-%d %H:%M:%S" from "2026-06-15 12:30:45" as t;
    year of t as y;
    month of t as mo;
    day of t as d;
    hour of t as h;
    minute of t as mi;
    second of t as se;
    weekday of t as wd;
    yearday of t as yd;
    daylight of t as dst;
    prt_("{}-{}-{} {}:{}:{} weekday={} yearday={} dst={}", y, mo, d, h, mi, se, wd, yd, dst);
    format time "%Y-%m-%d" from t as text;
    prt_("formatted={}", text);
    readable time from t as read;
    prt_("readable={}", read);
    parse utc time "%Y-%m-%d %H:%M:%S" from "1970-01-01 00:00:00" as epoch;
    prt_("epoch={}", epoch);
    now as n;
    monotonic as m;
    performance counter as pc;
    process time as pt;
    thread time as tt;
    prt_("clocks sane={}", n > 0 && m > 0 && pc > 0 && pt >= 0 && tt >= 0);
    now in nanoseconds as ns;
    monotonic in nanoseconds as mns;
    prt_("nanoseconds sane={}", ns > 0 && mns > 0);
    sleep for 1 milliseconds;
    sleep for 0.001 seconds;
    prt_("slept ok");
    timezone offset as tz;
    observes daylight as od;
    prt_("tz known={}", tz == tz && od == od);
  }
}
```
</details>

<details><summary><code>examples/web_dev.ro</code> — web_dev.ro -- build a web page in RoLang (web_dev mod, SPEC 10.32)</summary>

```ro
// web_dev.ro -- build a web page in RoLang (web_dev mod, SPEC 10.32).
// Run it with: rolang run examples/web_dev.ro
// Build the page file with: rolang preview examples/web_dev.ro
// In RoStudio, the Web Dev button (or Ctrl+Shift+W) opens the live
// preview pane and re-renders this page as you type.
//
// Both mods are required for the live preview: the code mod captures
// each language block, and web_dev binds them into one working page.
rolang::mod::<code>
rolang::mod::<web_dev>
rolang::import::<quickprt>

build-> html() -> code {
    start_coding("html") {
        <h1 id="title">Hello from RoLang</h1>
        <button id="btn">Click me</button>
        <p id="msg">not clicked yet</p>
    }
    end_code();
  }
}
build-> css() -> code {
    start_coding("css") {
        #title { color: #e07a2f; }
        #btn { background: #2f7de0; color: #fff; }
    }
    end_code();
  }
}
build-> javascript() -> code {
    start_coding("javascript") {
        document.getElementById("btn").addEventListener("click", () => {
            document.getElementById("msg").textContent = "clicked!";
        });
    }
    end_code();
  }
}
stack->main() {
    let page_html := html();
    let page_css := css();
    let page_js := javascript();
    let page := build_web_page(page_html, page_css, page_js);
    prt_("{}", page);
  }
}
```
</details>

<details><summary><code>examples/wifi_blues.ro</code> — wifi_blues.ro -- your own Wi-Fi hotspot and Bluetooth identity, in English</summary>

```ro
// wifi_blues.ro -- your own Wi-Fi hotspot and Bluetooth identity, in English.
// Run it with: rolang run examples/wifi_blues.ro
// Linux (NetworkManager + BlueZ) is fully supported; macOS uses
// networksetup/blueutil, Windows uses netsh where still supported.
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<quickprt>

stack->main() {
    let open_ok: bool = name_and_start_wifi("Home Net");
    prt_("open hotspot={}", open_ok);
    let secured: bool = name_and_start_wifi("Home Net").create_password("password123");
    prt_("secured hotspot={} active={}", secured, wifi_hotspot_active());
    prt_("stopped={}", stop_wifi_hotspot());
    let bt: bool = name_and_start_blues("My Blues").create_password("1234");
    prt_("bluetooth={} name='{}'", bt, bluetooth_name());
    prt_("discoverable off={}", set_bluetooth_discoverable(false));
  }
}
```
</details>

## Appendix C — Command reference

```
rolang run <file.ro>        run a RoLang program (interpreter)
rolang <file.ro>            shorthand for `run`
rolang check <file.ro>      parse and validate without running
rolang compile <file.ro> -o <prog>
                            compile to a native binary (via C; -O0..-O3, -Os)
rolang compile <file.ro> --emit-c <file.c>
                            emit generated C only
rolang fmt [--check|--stdout] <file.ro>
                            format (4-space indent, }} block closes)
rolang build [target]       bundle a project/file into one runnable .ro
rolang preview <file.ro> [-o out.html | --stdout]
                            build a web_dev page to HTML (RoStudio's
                            Web Dev live preview, headless)
rolang new <name>           scaffold a project (rolang.toml + src/)
rolang init <name>          create <name>.ro (hello world)
rolang repl                 interactive REPL with persistent state
rolang lsp                  language server over stdio
rolang debug <file.ro>      run under the RoStudio debugger protocol
                            (breakpoints/step/eval; env:
                             ROSTUDIO_DEBUG_BREAKPOINTS,
                             ROSTUDIO_DEBUG_STOP_ON_ENTRY=1,
                             ROSTUDIO_DEBUG_BREAK_ON_ERROR=1)
rolang --version            print the version (1.11.0)
rolang --help               the built-in help, including the import list
```

Environment variables that change behavior (same in both engines):

```
ROLANG_GUI_HEADLESS=1   GUI import prints a transcript instead of opening a window
ROLANG_AI_SIM=1         AI import uses the built-in simulated model (no server)
ROLANG_WEB_PREVIEW=path build_web_page also writes the page to path (run/preview)
```

Exit codes: `0` success; compile-time type errors `4`, other
compile errors `1`; runtime error kinds — file=2, divzero=3,
type=4, range=5, parse=6, input=7, network=8, permission=9,
state=10, assert=11, math=12, memory=13, timeout=14; CLI usage
errors `2`; a `main` returning `Result` exits with its error
kind's code.

