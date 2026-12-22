#!/usr/bin/env bash
# RoLang test suite. Usage: ./tests/run_tests.sh [path-to-rolang-binary]
set -u

BIN="${1:-./rolang}"
# Resolve to an absolute path so tests can cd into temp directories.
BIN="$(cd "$(dirname "$BIN")" 2>/dev/null && pwd)/$(basename "$BIN")"
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
TMP="$(mktemp -d)"
trap 'rm -rf "$TMP"' EXIT
mkdir -p /tmp/opencode 2>/dev/null || true
# GNU timeout is absent on macOS; fall back to running without a cap.
if ! command -v timeout >/dev/null 2>&1; then
    timeout() { shift; "$@"; }
fi

failures=0

pass() { printf 'ok   - %s\n' "$1"; }
bad()  { printf 'FAIL - %s\n' "$1"; failures=$((failures + 1)); }

# expect_run <name> <file> <expected-output-file>
expect_run() {
    local name="$1" file="$2" expected="$3"
    if "$BIN" run "$file" >"$TMP/out.txt" 2>"$TMP/err.txt" && diff -u "$expected" "$TMP/out.txt" >"$TMP/diff.txt"; then
        pass "$name"
    else
        bad "$name"
        cat "$TMP/err.txt" "$TMP/diff.txt" 2>/dev/null
    fi
}

# expect_error <name> <file> <substring>
expect_error() {
    local name="$1" file="$2" needle="$3"
    if "$BIN" run "$file" >"$TMP/out.txt" 2>"$TMP/err.txt"; then
        bad "$name (expected failure, but it ran)"
    elif grep -qF "$needle" "$TMP/err.txt"; then
        pass "$name"
    else
        bad "$name (wrong error message)"
        cat "$TMP/err.txt"
    fi
}

# --- hello.ro -------------------------------------------------------
cat > "$TMP/hello.expected" <<'EOF'
Hello, world!
count = 2
pi = 3.14
answer in hex = 0xff
padded = 00042
EOF
expect_run "hello.ro output" "$ROOT/examples/hello.ro" "$TMP/hello.expected"

# UTF-8 BOM + CRLF (Windows editors) and non-ASCII strings
printf '\357\273\277rolang::import::<quickprt>\r\nstack->main() {\r\n    prt_("bom ok");\r\n  }\r\n}\r\n' > "$TMP/bom.ro"
printf 'bom ok\n' > "$TMP/bom.expected"
expect_run "UTF-8 BOM and CRLF input accepted" "$TMP/bom.ro" "$TMP/bom.expected"

# --- fib.ro ---------------------------------------------------------
cat > "$TMP/fib.expected" <<'EOF'
fib(0) = 0
fib(1) = 1
fib(2) = 1
fib(3) = 2
fib(4) = 3
fib(5) = 5
fib(6) = 8
fib(7) = 13
fib(8) = 21
fib(9) = 34
EOF
expect_run "fib.ro output" "$ROOT/examples/fib.ro" "$TMP/fib.expected"

# --- features.ro ------------------------------------------------------
"$BIN" run "$ROOT/examples/features.ro" >"$TMP/out.txt" 2>"$TMP/err.txt"
feat_ok=1
grep -qF "1 2 3" "$TMP/out.txt"              || feat_ok=0
grep -qF "j=3 total=6" "$TMP/out.txt"        || feat_ok=0
grep -qF "4 is even" "$TMP/out.txt"          || feat_ok=0
grep -qF "true A 2.5 101 10" "$TMP/out.txt"  || feat_ok=0
[ "$(tail -n 1 "$TMP/out.txt")" = "cleanup: main is done" ] || feat_ok=0
if [ "$feat_ok" = 1 ]; then pass "features.ro output (incl. defer runs last)"; else
    bad "features.ro output"; cat "$TMP/out.txt" "$TMP/err.txt"
fi

# --- main return value becomes the exit code (C-style) ----------------
cat > "$TMP/exitcode.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() -> i64 {
    prt_("bye");
    return 3;
  }
}
EOF
"$BIN" run "$TMP/exitcode.ro" >/dev/null 2>&1
code=$?
if [ "$code" = 3 ]; then pass "main -> i64 return value is the exit code"; else bad "exit code (got $code, want 3)"; fi

# --- prt (no newline) vs prt_ (newline) -----------------------------------
cat > "$TMP/prt.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt("a");
    prt_("b");
  }
}
EOF
printf 'ab\n' > "$TMP/prt.expected"
expect_run "prt is no-newline, prt_ adds one" "$TMP/prt.ro" "$TMP/prt.expected"

# --- error cases --------------------------------------------------------
cat > "$TMP/noimport.ro" <<'EOF'
stack->main() {
    prt_("hi");
  }
}
EOF
expect_error "prt_ without the quickprt import is rejected" "$TMP/noimport.ro" \
    "rolang::import::<quickprt>"

cat > "$TMP/oldprint.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    quickprt::println("hi");
  }
}
EOF
expect_error "old quickprt::println is rejected (use prt_)" "$TMP/oldprint.ro" \
    "prt_"

cat > "$TMP/badimport.ro" <<'EOF'
rolang::import::<fmt>
stack->main() {}}
EOF
expect_error "unknown import is rejected (supported imports are listed)" "$TMP/badimport.ro" \
    "unknown import 'fmt'"

# --- wifi/blues imports: name and start this machine's radios -------
# The fake-tool tests stub nmcli/bluetoothctl, i.e. the Linux backends;
# on macOS/Windows the same APIs drive networksetup/blueutil/netsh.
export WIRELESS_LOG="$TMP/wireless.log"
if [ "$(uname)" = "Linux" ]; then
mkdir -p "$TMP/fakebin"
cat > "$TMP/fakebin/nmcli" <<'EOF2'
#!/bin/sh
echo "nmcli:$*" >> "$WIRELESS_LOG"
exit 0
EOF2
cat > "$TMP/fakebin/bluetoothctl" <<'EOF2'
#!/bin/sh
echo "bluetoothctl:$*" >> "$WIRELESS_LOG"
exit 0
EOF2
chmod +x "$TMP/fakebin/nmcli" "$TMP/fakebin/bluetoothctl"
export WIRELESS_LOG="$TMP/wireless.log"
cat > "$TMP/wifibues.ro" <<'EOF'
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<quickprt>

stack->main() {
    prt_("wifi={} blues={}", name_and_start_wifi("Home Net"), name_and_start_blues("My Blues"));
  }
}
EOF
: > "$WIRELESS_LOG"
if PATH="$TMP/fakebin:$PATH" "$BIN" run "$TMP/wifibues.ro" >"$TMP/out.txt" 2>"$TMP/err.txt" \
   && grep -qF 'wifi=true blues=true' "$TMP/out.txt" \
   && grep -qF 'ssid Home Net mode ap' "$WIRELESS_LOG" \
   && grep -qF 'bluetoothctl:system-alias My Blues' "$WIRELESS_LOG"; then
    pass "wifi/blues imports name and start host radios (fake tools)"
else
    bad "wifi/blues imports name and start host radios (fake tools)"
    cat "$TMP/err.txt" "$WIRELESS_LOG" 2>/dev/null
fi
if PATH="$TMP/fakebin:$PATH" "$BIN" compile "$TMP/wifibues.ro" -o "$TMP/wifibues-bin" >"$TMP/out.txt" 2>"$TMP/err.txt" \
   && PATH="$TMP/fakebin:$PATH" "$TMP/wifibues-bin" >>"$TMP/out.txt" 2>>"$TMP/err.txt" \
   && grep -qF 'wifi=true blues=true' "$TMP/out.txt"; then
    pass "wifi/blues imports work in compiled binaries"
else
    bad "wifi/blues imports work in compiled binaries"
    cat "$TMP/err.txt"
fi
cat > "$TMP/wifinew.ro" <<'EOF2'
rolang::import::<wifi>
rolang::import::<blues>
rolang::import::<quickprt>
stack->main() {
    prt_("chain={}", name_and_start_wifi("LabNet").create_password("password123"));
    prt_("open={}", name_and_start_wifi("LabNet").create_password(""));
    prt_("start={}", start_wifi_hotspot("OfficeNet", "password999"));
    prt_("active={}", wifi_hotspot_active());
    prt_("stop={}", stop_wifi_hotspot());
    prt_("bchain={}", name_and_start_blues("My Blues").create_password("1234"));
    prt_("badpin={}", name_and_start_blues("My Blues").create_password("12"));
    prt_("disc={}", set_bluetooth_discoverable(true));
    prt_("btname='{}'", bluetooth_name());
  }
}
EOF2
: > "$WIRELESS_LOG"
if PATH="$TMP/fakebin:$PATH" "$BIN" run "$TMP/wifinew.ro" >"$TMP/out.txt" 2>"$TMP/err.txt" \
   && grep -qF 'chain=true' "$TMP/out.txt" && grep -qF 'open=true' "$TMP/out.txt" \
   && grep -qF 'start=true' "$TMP/out.txt" && grep -qF 'stop=true' "$TMP/out.txt" \
   && grep -qF 'bchain=true' "$TMP/out.txt" && grep -qF 'badpin=false' "$TMP/out.txt" \
   && grep -qF 'disc=true' "$TMP/out.txt" && grep -qF "btname=''" "$TMP/out.txt" \
   && grep -qF 'wifi-sec.psk password123' "$WIRELESS_LOG" \
   && grep -qF 'wifi-sec.psk password999' "$WIRELESS_LOG" \
   && grep -qF 'connection down id rolang-hotspot' "$WIRELESS_LOG"; then
    pass "wifi/blues: chained create_password + start/stop/status/discoverable/name (fake tools)"
else
    bad "wifi/blues: new API (interp)"
    cat "$TMP/err.txt" "$TMP/out.txt" "$WIRELESS_LOG" 2>/dev/null
fi
cp "$TMP/out.txt" "$TMP/wifinew_i.out"; cp "$WIRELESS_LOG" "$TMP/wifinew_i.log"
if PATH="$TMP/fakebin:$PATH" "$BIN" compile "$TMP/wifinew.ro" -o "$TMP/wifinew-bin" >"$TMP/out.txt" 2>"$TMP/err.txt" \
   && : > "$WIRELESS_LOG" \
   && PATH="$TMP/fakebin:$PATH" "$TMP/wifinew-bin" >"$TMP/out.txt" 2>"$TMP/err.txt" \
   && diff -q "$TMP/out.txt" "$TMP/wifinew_i.out" >/dev/null \
   && diff -q "$WIRELESS_LOG" "$TMP/wifinew_i.log" >/dev/null; then
    pass "wifi/blues: new API identical in compiled binaries"
else
    bad "wifi/blues: new API (native parity)"
    cat "$TMP/err.txt" 2>/dev/null; diff "$TMP/out.txt" "$TMP/wifinew_i.out" 2>/dev/null | head -5
fi

else
    pass "wifi/blues fake-tool tests (Linux backends; skipped on this host)"
fi

cat > "$TMP/wifibadname.ro" <<'EOF'
rolang::import::<wifi>
rolang::import::<quickprt>

stack->main() {
    let network: bool = name_and_start_wifi("this-name-is-way-too-long-for-an-ssid");
    prt_("started={}", network);
  }
}
EOF
: > "$WIRELESS_LOG"
if PATH="$TMP/fakebin:$PATH" "$BIN" run "$TMP/wifibadname.ro" >"$TMP/out.txt" 2>"$TMP/err.txt" \
   && grep -qF 'started=false' "$TMP/out.txt" && [ ! -s "$WIRELESS_LOG" ]; then
    pass "wifi import rejects an overlong SSID without calling nmcli"
else
    bad "wifi import rejects an overlong SSID without calling nmcli"
    cat "$TMP/err.txt" "$TMP/out.txt" 2>/dev/null
fi
cat > "$TMP/wifinoimport.ro" <<'EOF'
stack->main() {
    name_and_start_wifi("Nope");
  }
}
EOF
expect_error "name_and_start_wifi without the wifi import is rejected" "$TMP/wifinoimport.ro" \
    "needs the wifi import"

cat > "$TMP/oldfn.ro" <<'EOF'
fn main() {}}
EOF
expect_error "old 'fn' keyword is rejected (use build-> / stack->)" "$TMP/oldfn.ro" \
    "build-> name"

cat > "$TMP/immutable.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let x: i64 = 1;
    x = 2;
  }
}
EOF
expect_error "assigning to an immutable let is rejected" "$TMP/immutable.ro" \
    "cannot assign to immutable variable 'x'"

cat > "$TMP/typeerr.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let x: i64 = "nope";
    prt_("{}", x);
  }
}
EOF
expect_error "string assigned to i64 is a type error" "$TMP/typeerr.ro" \
    "type mismatch, expected i64 but got string"

# --- errors import: fatal eprt_file? -----------------------------------------
"$BIN" run "$ROOT/examples/errors.ro" >"$TMP/out.txt" 2>"$TMP/err.txt"
ecode=$?
err_ok=1
[ "$ecode" = 2 ]                                            || err_ok=0
grep -qF "error[file]: could not open 'missing'" "$TMP/err.txt" || err_ok=0
grep -qF "error[state]:" "$TMP/err.txt"                     || err_ok=0
grep -qF "now loading the missing file..." "$TMP/out.txt"    || err_ok=0
grep -qF "result:" "$TMP/out.txt"                           && err_ok=0
if [ "$err_ok" = 1 ]; then pass "errors.ro: eprt_file? prints error[file] and exits 2"; else
    bad "errors.ro fatal demo (exit=$ecode)"; cat "$TMP/out.txt" "$TMP/err.txt"
fi

# --- errors import: internal divzero carries the divzero tag + code 3 -----
cat > "$TMP/divzero.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let x: i64 = 1 / 0;
    prt_("{}", x);
  }
}
EOF
"$BIN" run "$TMP/divzero.ro" >/dev/null 2>"$TMP/err.txt"
dcode=$?
if [ "$dcode" = 3 ] && grep -qF "error[divzero]: division by zero" "$TMP/err.txt"; then
    pass "internal division by zero is error[divzero], exit 3"
else
    bad "internal division by zero tag/code (exit=$dcode)"; cat "$TMP/err.txt"
fi

# --- catch_error import: every error, before anything runs (SPEC 10.29) --
cat > "$TMP/ce_multi.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<catch_error>
build-> helper(n: i64) -> i64 {
    let y: i64 = "text";
    return n + missing;
  }
}
stack->main() {
    catch_error(main);
    prt_("this must never print");
    let x: i64 = "nope";
    let z: i64 = 1 / 0;
    let w: i64 = [1, 2][9];
    prt_("{}", undefined_name);
    end_catch(main);
  }
}
EOF
"$BIN" run "$TMP/ce_multi.ro" >"$TMP/out.txt" 2>"$TMP/err.txt"; cecode=$?
ce_n=$(grep -c "error\[catch_error:" "$TMP/err.txt")
if [ "$cecode" = 1 ] && [ "$ce_n" -ge 6 ] && [ ! -s "$TMP/out.txt" ] \
   && grep -qF "error[catch_error:type]" "$TMP/err.txt" \
   && grep -qF "error[catch_error:name]" "$TMP/err.txt" \
   && grep -qF "error[catch_error:divzero]" "$TMP/err.txt" \
   && grep -qF "error[catch_error:range]" "$TMP/err.txt" \
   && grep -qF "catch_error: 6 error(s) -- program not run" "$TMP/err.txt"; then
    pass "catch_error: all errors in main + helpers reported, nothing runs"
else
    bad "catch_error multi-error report (exit=$cecode, diags=$ce_n)"; cat "$TMP/err.txt" "$TMP/out.txt"
fi

cat > "$TMP/ce_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    catch_error(main);
    prt_("hi");
    end_catch(main);
  }
}
EOF
expect_error "catch_error(main); without the catch_error import is rejected" "$TMP/ce_noimport.ro" \
    "needs rolang::import::<catch_error>"

cat > "$TMP/ce_nomarkers.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<catch_error>
stack->main() {
    prt_("hi");
  }
}
EOF
expect_error "catch_error import without the markers is rejected" "$TMP/ce_nomarkers.ro" \
    "does not start with catch_error(main);"

cat > "$TMP/ce_misplaced.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<catch_error>
stack->main() {
    prt_("hi");
    catch_error(main);
    end_catch(main);
  }
}
EOF
expect_error "catch_error(main); not first in stack->main() is rejected" "$TMP/ce_misplaced.ro" \
    "must be the first statement in stack->main()"

cat > "$TMP/ce_rtdiv.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<catch_error>
stack->main() {
    catch_error(main);
    let mut d: i64 = 2;
    d -= 2;
    prt_("divisor={}", 10 / d);
    end_catch(main);
  }
}
EOF
"$BIN" run "$TMP/ce_rtdiv.ro" >/dev/null 2>"$TMP/err.txt"; cecode=$?
if [ "$cecode" = 3 ] && grep -qF "error[divzero]: division by zero" "$TMP/err.txt"; then
    pass "catch_error: computed division by zero at runtime is error[divzero], exit 3"
else
    bad "catch_error runtime divzero (exit=$cecode)"; cat "$TMP/err.txt"
fi

cat > "$TMP/noerrors.ro" <<'EOF'
stack->main() {
    eprt_file?("x");
  }
}
EOF
expect_error "eprt_file? without the errors import is rejected" "$TMP/noerrors.ro" \
    "rolang::import::<errors>"

cat > "$TMP/badkind.ro" <<'EOF'
rolang::import::<errors>
stack->main() {
    eprt_bogus?("x");
  }
}
EOF
expect_error "unknown error kind is rejected with the kind list" "$TMP/badkind.ro" \
    "unknown error kind 'bogus'"

# --- classes: class fields + build->class methods -----------------------------------
cat > "$TMP/classes.expected" <<'EOF'
p = (3, 4) dist2=25
q = (6, 8) dist2=100
p == p2 (same object): true   p == q: false
line length2=25
counter = 16
Ada balance = 150
EOF
expect_run "classes.ro output (class + build->class)" "$ROOT/examples/classes.ro" "$TMP/classes.expected"

cat > "$TMP/mutself.ro" <<'EOF'
rolang::import::<quickprt>
class Box { v: i64; }}
build->class Box {
    build-> set(mut self, n: i64) { self.v = n; }}
    build-> get(self) -> i64 { return self.v; }}
  }
}
stack->main() {
    let b := Box(1);
    b.set(42);
    prt_("v={}", b.get());
  }
}
EOF
printf 'v=42\n' > "$TMP/mutself.expected"
expect_run "mut self method can assign an immutable field" "$TMP/mutself.ro" "$TMP/mutself.expected"

cat > "$TMP/immfield.ro" <<'EOF'
rolang::import::<quickprt>
class Point { x: i64; y: i64; }}
stack->main() {
    let p := Point(1, 2);
    p.x = 9;
  }
}
EOF
expect_error "assigning an immutable field is rejected" "$TMP/immfield.ro" \
    "field 'x' of class 'Point' is immutable"

cat > "$TMP/badmethod.ro" <<'EOF'
rolang::import::<quickprt>
class Point { x: i64; }}
stack->main() {
    let p := Point(1);
    prt_("{}", p.nope());
  }
}
EOF
expect_error "calling an unknown method lists the class's methods" "$TMP/badmethod.ro" \
    "has no method 'nope'"

cat > "$TMP/methodinclass.ro" <<'EOF'
class Point { build-> nope(self) {}} }}
stack->main() {}}
EOF
expect_error "methods in a class block point at build->class" "$TMP/methodinclass.ro" \
    "build->class Point"

cat > "$TMP/oldroply.ro" <<'EOF'
rolang::import::<quickprt>
class Point { x: i64; y: i64; }}
roply Point {
    build-> dist2(self) -> i64 { return self.x; }}
  }
}
stack->main() { prt_("hi"); }}
EOF
expect_error "old roply keyword is rejected with the build->class hint" "$TMP/oldroply.ro" \
    "'roply' was replaced in RoLang 1.5.0: write build->class Point"

cat > "$TMP/spacedbc.ro" <<'EOF'
rolang::import::<quickprt>
class Point { x: i64; }}
build -> class Point {
    build-> get(self) -> i64 { return self.x; }}
  }
}
stack->main() {
    prt_("x={}", Point(7).get());
  }
}
EOF
printf 'x=7\n' > "$TMP/spacedbc.expected"
expect_run "build -> class with spaces parses the same" "$TMP/spacedbc.ro" "$TMP/spacedbc.expected"

cat > "$TMP/oldbuildclass.ro" <<'EOF'
rolang::import::<quickprt>
class Point { x: i64; }}
build=class-> Point {
    build-> get(self) -> i64 { return self.x; }}
  }
}
stack->main() { prt_("hi"); }}
EOF
expect_error "build=class-> spelling is rejected with the build->class hint" "$TMP/oldbuildclass.ro" \
    "'build=class->' was changed in RoLang 1.5.1: write build->class Point"

# --- arrays & strings ---------------------------------------------------------
cat > "$TMP/arrays.expected" <<'EOF'
scores=[10, 42, 7, 99, 23] len=5 sum=181 max=99
push 100 -> [10, 42, 7, 99, 23, 100] max=100
pop -> 100 now [10, 42, 7, 99, 23]
mutated [11, 43, 7, 99, 23]
sorted [7, 11, 23, 43, 99]
reversed [99, 43, 23, 11, 7] has43=true has42=false
floats=[1, 2.5, 3] first=1.0
points=[Point{x: 3, y: 4}, Point{x: 6, y: 8}]
sum of dist2 = 125
matrix[1][0] = 3  matrix=[[1, 2], [3, 4]]
word=RoLang len=6 [0]=R [5]=g
vowels in RoLang = 2
len() call form = 5 / 6
EOF
expect_run "arrays.ro output (arrays, strings, push/pop, for-in)" "$ROOT/examples/arrays.ro" "$TMP/arrays.expected"

cat > "$TMP/oob.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let xs := [1, 2];
    prt_("{}", xs[5]);
  }
}
EOF
"$BIN" run "$TMP/oob.ro" >/dev/null 2>"$TMP/err.txt"
ocode=$?
if [ "$ocode" = 5 ] && grep -qF "error[range]: index 5 out of bounds for array of length 2" "$TMP/err.txt"; then
    pass "index out of bounds is error[range], exit 5"
else
    bad "index out of bounds tag/code (exit=$ocode)"; cat "$TMP/err.txt"
fi

cat > "$TMP/hetero.ro" <<'EOF'
stack->main() {
    let xs := [1, "two"];
  }
}
EOF
expect_error "checker: heterogeneous array literal is a type error" "$TMP/hetero.ro" \
    "array elements must all have the same type"

cat > "$TMP/immarr.ro" <<'EOF'
stack->main() {
    let xs: [i64] = [1, 2];
    xs[0] = 9;
  }
}
EOF
expect_error "checker: element assignment needs a mutable array variable" "$TMP/immarr.ro" \
    "element of immutable variable 'xs'"

# --- io + Result propagation --------------------------------------------------
printf '21\n' | "$BIN" run "$ROOT/examples/io.ro" >"$TMP/out.txt" 2>"$TMP/err.txt"
io_ok=1
grep -qF "parsed 21" "$TMP/out.txt"                        || io_ok=0
grep -qF "double_value = 42" "$TMP/out.txt"                || io_ok=0
grep -qF "file_length = 18" "$TMP/out.txt"                 || io_ok=0
grep -qF "error[file]: continuing anyway" "$TMP/err.txt"   || io_ok=0
if [ "$io_ok" = 1 ]; then pass "io.ro: readln/parse/read_file/write_file + ? propagation"; else
    bad "io.ro demo"; cat "$TMP/out.txt" "$TMP/err.txt"
fi

printf 'xyz\n' | "$BIN" run "$ROOT/examples/io.ro" >/dev/null 2>"$TMP/err.txt"
pcode=$?
if [ "$pcode" = 6 ] && grep -qF "error[parse]: could not parse 'xyz' as i64" "$TMP/err.txt"; then
    pass "parse failure is error[parse], exit 6"
else
    bad "parse failure tag/code (exit=$pcode)"; cat "$TMP/err.txt"
fi

cat > "$TMP/mainresult.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<errors>
rolang::import::<io>
build-> inner() -> Result[string, file] {
    return read_file("/nonexistent-rolang-test.ro");
  }
}
build-> outer() -> Result[string, file] {
    let s := inner()?;
    return ok(s);
  }
}
stack->main() -> Result[string, file] {
    let s := outer()?;
    prt_("got {}", s);
    return ok("");
  }
}
EOF
"$BIN" run "$TMP/mainresult.ro" >/dev/null 2>"$TMP/err.txt"
mcode=$?
if [ "$mcode" = 2 ] && grep -qF "error[file]: could not read file '/nonexistent-rolang-test.ro'" "$TMP/err.txt"; then
    pass "main -> Result: propagated error exits with the kind's code"
else
    bad "main Result propagation (exit=$mcode)"; cat "$TMP/err.txt"
fi

cat > "$TMP/tryvoid.ro" <<'EOF'
rolang::import::<io>
stack->main() {
    let s := read_file("x")?;
  }
}
EOF
expect_error "checker: ? in a non-Result function is rejected" "$TMP/tryvoid.ro" \
    "does not return a Result"

cat > "$TMP/noio.ro" <<'EOF'
rolang::import::<errors>
stack->main() {
    let n := parse_i64("1");
  }
}
EOF
expect_error "parse_i64 without the io import is rejected" "$TMP/noio.ro" \
    "rolang::import::<io>"

# --- modules & projects -------------------------------------------------------
cat > "$TMP/modules.expected" <<'EOF'
helper() called from inside modules_lib.ro
greeting: hello, Ada!
added: 5 (counter now 5)
EOF
expect_run "modules.ro output (module imports + pub)" \
    "$ROOT/examples/modules.ro" "$TMP/modules.expected"

mkdir -p "$TMP/privtest"
cat > "$TMP/privtest/vlib.ro" <<'EOF'
build-> secret() {}}
pub build-> open() {}}
EOF
cat > "$TMP/privtest/vmain.ro" <<'EOF'
rolang::import::<./vlib>
stack->main() { secret(); }}
EOF
expect_error "private function is not usable from another file" "$TMP/privtest/vmain.ro" \
    "is private to"

cat > "$TMP/privtest/vmain3.ro" <<'EOF'
rolang::import::<./nope>
stack->main() {}}
EOF
expect_error "missing module file is reported with the import path" "$TMP/privtest/vmain3.ro" \
    "not found"

cat > "$TMP/cyc_a.ro" <<'EOF'
rolang::import::<./cyc_b>
pub build-> fa() -> i64 { return 1; }}
stack->main() {}}
EOF
cat > "$TMP/cyc_b.ro" <<'EOF'
rolang::import::<./cyc_a>
pub build-> fb() -> i64 { return 2; }}
EOF
"$BIN" run "$TMP/cyc_a.ro" >/dev/null 2>"$TMP/err.txt"
ccode=$?
if [ "$ccode" = 1 ] && grep -qF "circular module import" "$TMP/err.txt"; then
    pass "circular module imports are rejected"
else
    bad "circular import detection (exit=$ccode)"; cat "$TMP/err.txt"
fi

# rolang new + rolang build round-trip
( cd "$TMP" && "$BIN" new demoapp >/dev/null 2>&1 && "$BIN" run demoapp/src/main.ro >new_out.txt 2>&1 )
if grep -qF "hello from lib.ro!" "$TMP/new_out.txt" 2>/dev/null; then
    pass "rolang new scaffolds a runnable project"
else
    bad "rolang new scaffolds a runnable project"; cat "$TMP/new_out.txt" 2>/dev/null
fi
( cd "$TMP" && "$BIN" build demoapp >/dev/null 2>&1 && "$BIN" run demoapp/demoapp.ro >built_out.txt 2>&1 )
if grep -qF "hello from lib.ro!" "$TMP/built_out.txt" 2>/dev/null; then
    pass "rolang build bundles a project into one runnable .ro"
else
    bad "rolang build bundles a project"; cat "$TMP/built_out.txt" 2>/dev/null
fi

# --- static type checker (0.2) ----------------------------------------------
cat > "$TMP/ck_undef.ro" <<'EOF'
stack->main() {
    let y: i64 = missing + 1;
  }
}
EOF
expect_error "checker: undefined variable is a compile error" "$TMP/ck_undef.ro" \
    "undefined variable 'missing'"

cat > "$TMP/ck_arity.ro" <<'EOF'
build-> f(a: i64) -> i64 { return a; }}
stack->main() {
    let z: i64 = f(1, 2);
  }
}
EOF
expect_error "checker: wrong argument count is a compile error" "$TMP/ck_arity.ro" \
    "takes 1 argument(s) but 2 were given"

cat > "$TMP/ck_noreturn.ro" <<'EOF'
build-> g(n: i64) -> i64 {
    if n > 0 { return 1; }}
  }
}
stack->main() {}}
EOF
expect_error "checker: missing return on some path is a compile error" "$TMP/ck_noreturn.ro" \
    "ended without returning a i64"

cat > "$TMP/ck_format.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{} {}", 1);
  }
}
EOF
expect_error "checker: prt_ placeholder count is checked statically" "$TMP/ck_format.ro" \
    "more placeholders than arguments"

cat > "$TMP/ck_type.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("this line must never run");
    let x: i64 = "nope";
  }
}
EOF
"$BIN" check "$TMP/ck_type.ro" >"$TMP/out.txt" 2>"$TMP/err.txt"
ckcode=$?
"$BIN" run "$TMP/ck_type.ro" >"$TMP/out2.txt" 2>/dev/null
if [ "$ckcode" = 4 ] && grep -qF "type mismatch, expected i64 but got string" "$TMP/err.txt" \
   && [ ! -s "$TMP/out.txt" ] && [ ! -s "$TMP/out2.txt" ]; then
    pass "checker: check catches types, and run fails before printing anything"
else
    bad "checker: static type error handling (check exit=$ckcode)"
    cat "$TMP/err.txt" "$TMP/out.txt" "$TMP/out2.txt"
fi

# --- native compilation (rolang compile) parity ------------------------------
for ex in hello fib features showcase classes errors arrays modules everything linux cli gui esp32 arduino raspberrypi core strings control formats closures enums generics errors_io catch_error colorgirl filesys ai ai_cli ai_gui sql systemproc code hashit json concurrency time flipper_zero flipper_one web_dev request netty; do
    ROLANG_GUI_HEADLESS=1 ROLANG_AI_SIM=1 "$BIN" run "$ROOT/examples/$ex.ro" >"$TMP/$ex.interp.out" 2>"$TMP/$ex.interp.err"
    iexit=$?
    if ! "$BIN" compile "$ROOT/examples/$ex.ro" -o "$TMP/$ex.bin" >"$TMP/cc.log" 2>&1; then
        iexit=99
    fi
    if [ -x "$TMP/$ex.bin" ]; then
        ROLANG_GUI_HEADLESS=1 ROLANG_AI_SIM=1 "$TMP/$ex.bin" >"$TMP/$ex.native.out" 2>"$TMP/$ex.native.err"
        nexit=$?
    else
        nexit=98
    fi
    if [ "$iexit" = "$nexit" ] \
       && diff -q "$TMP/$ex.interp.out" "$TMP/$ex.native.out" >/dev/null \
       && diff -q "$TMP/$ex.interp.err" "$TMP/$ex.native.err" >/dev/null; then
        pass "compile parity: $ex.ro (native == interpreted, exit $iexit)"
    else
        bad "compile parity: $ex.ro (interp=$iexit native=$nexit)"
        cat "$TMP/cc.log" 2>/dev/null
        diff "$TMP/$ex.interp.out" "$TMP/$ex.native.out" 2>/dev/null | head -10
        diff "$TMP/$ex.interp.err" "$TMP/$ex.native.err" 2>/dev/null | head -10
    fi
done

printf '21\n' | "$BIN" run "$ROOT/examples/io.ro" >"$TMP/io.interp.out" 2>"$TMP/io.interp.err"
io_iex=$?
if "$BIN" compile "$ROOT/examples/io.ro" -o "$TMP/io.bin" >/dev/null 2>&1; then
    printf '21\n' | "$TMP/io.bin" >"$TMP/io.native.out" 2>"$TMP/io.native.err"
    io_nex=$?
else
    io_nex=98
fi
if [ "$io_iex" = "$io_nex" ] \
   && diff -q "$TMP/io.interp.out" "$TMP/io.native.out" >/dev/null \
   && diff -q "$TMP/io.interp.err" "$TMP/io.native.err" >/dev/null; then
    pass "compile parity: io.ro (native == interpreted)"
else
    bad "compile parity: io.ro"
fi

# --- memory management (A1, 0.6): churn + recursion parity -------------------
cat > "$TMP/churn.ro" <<'EOF'
rolang::import::<quickprt>
class Node { mut next: [Node]; v: i64; }}
build-> make_chain(n: i64) -> [Node] {
    let mut xs: [Node] = [];
    for i in 0..n {
        xs.push(Node([], i));
      }
    }
    return xs;
  }
}
stack->main() {
    let mut total: i64 = 0;
    for r in 0..200 {
        let chain := make_chain(50);
        for nd in chain {
            total += nd.v;
          }
        }
        let strs := ["alpha", "beta", "gamma"];
        for s in strs {
            total += s.len;
          }
        }
      }
    }
    prt_("total={}", total);
  }
}
EOF
"$BIN" run "$TMP/churn.ro" >"$TMP/churn.interp.out" 2>/dev/null; iec=$?
if "$BIN" compile "$TMP/churn.ro" -o "$TMP/churn.bin" >/dev/null 2>&1; then
    "$TMP/churn.bin" >"$TMP/churn.native.out" 2>/dev/null; nec=$?
else
    nec=98
fi
if [ "$iec" = 0 ] && [ "$nec" = 0 ] \
   && diff -q "$TMP/churn.interp.out" "$TMP/churn.native.out" >/dev/null \
   && grep -qF "total=247800" "$TMP/churn.native.out"; then
    pass "A1: object/array churn parity (200x50 objects)"
else
    bad "A1: churn parity (interp=$iec native=$nec)"; cat "$TMP/churn.native.out" 2>/dev/null
fi

cat > "$TMP/recur.ro" <<'EOF'
build-> f(n: i64) -> i64 { return f(n + 1); }}
stack->main() { f(0); }}
EOF
"$BIN" run "$TMP/recur.ro" >/dev/null 2>"$TMP/err.txt"; iec=$?
"$BIN" compile "$TMP/recur.ro" -o "$TMP/recur.bin" >/dev/null 2>&1
timeout 10 "$TMP/recur.bin" >/dev/null 2>"$TMP/err2.txt"; nec=$?
if [ "$iec" = 1 ] && [ "$nec" = 1 ] \
   && grep -qF "call stack too deep" "$TMP/err.txt" \
   && grep -qF "call stack too deep" "$TMP/err2.txt"; then
    pass "A1: recursion guard matches in interpreter and native"
else
    bad "A1: recursion guard parity (interp=$iec native=$nec)"
fi

# --- study project: every feature, interpreted == compiled == bundled --------
"$BIN" run "$ROOT/study/main.ro" >"$TMP/study.interp.out" 2>"$TMP/study.interp.err" </dev/null
sexit=$?
"$BIN" compile "$ROOT/study/main.ro" -o "$TMP/study.bin" >/dev/null 2>&1
"$TMP/study.bin" >"$TMP/study.native.out" 2>"$TMP/study.native.err" </dev/null
nexit=$?
if [ "$sexit" = 40 ] && [ "$nexit" = 40 ] \
   && diff -q "$TMP/study.interp.out" "$TMP/study.native.out" >/dev/null \
   && diff -q "$TMP/study.interp.err" "$TMP/study.native.err" >/dev/null \
   && grep -qF "== modules ==" "$TMP/study.native.out" \
   && grep -qF "error[parse]:" "$TMP/study.native.err"; then
    pass "study project parity (interpreted == compiled, exit 40)"
else
    bad "study project parity (interp=$sexit native=$nexit)"
    diff "$TMP/study.interp.out" "$TMP/study.native.out" 2>/dev/null | head
fi

# --- integer/float widths (A2, 0.7) -------------------------------------------
cat > "$TMP/widths.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let a: i8 = 127;
    let b: i8 = a + 1;
    prt_("i8 wrap: {} + 1 = {}", a, b);
    let c: u8 = 255;
    let d: u8 = c + 1;
    prt_("u8 wrap: {} + 1 = {}", c, d);
    let e: i32 = 2000000000;
    prt_("i32 + i32 = {}", e + e);
    let f: f32 = 0.1;
    prt_("f32={} f32+f32={}", f, f + f);
    let h: i64 = -5;
    let i: u8 = h;
    prt_("i64 -5 as u8 = {}", i);
  }
}
EOF
cat > "$TMP/widths.expected" <<'EOF'
i8 wrap: 127 + 1 = -128
u8 wrap: 255 + 1 = 0
i32 + i32 = -294967296
f32=0.100000001490116 f32+f32=0.200000002980232
i64 -5 as u8 = 251
EOF
expect_run "widths: wrapping arithmetic (interpreted)" "$TMP/widths.ro" "$TMP/widths.expected"
if "$BIN" compile "$TMP/widths.ro" -o "$TMP/widths.bin" >/dev/null 2>&1 \
   && "$TMP/widths.bin" >"$TMP/widths.native.out" 2>/dev/null \
   && diff -q "$TMP/widths.expected" "$TMP/widths.native.out" >/dev/null; then
    pass "widths: wrapping arithmetic (compiled parity)"
else
    bad "widths: compiled parity"; cat "$TMP/widths.native.out" 2>/dev/null
fi

cat > "$TMP/widths_hex.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let g: u64 = 0xFFFFFFFFFFFFFFFF;
    prt_("u64 hex max={}", g);
    let arr: [i16] = [32767, 1];
    prt_("i16 elems={} sum={}", arr, arr[0] + arr[1]);
  }
}
EOF
"$BIN" run "$TMP/widths_hex.ro" >"$TMP/wh.out" 2>/dev/null
if grep -qF "u64 hex max=18446744073709551615" "$TMP/wh.out" \
   && grep -qF "sum=-32768" "$TMP/wh.out"; then
    pass "widths: u64 printing + i16 element promotion wraps"
else
    bad "widths: u64/i16 semantics"; cat "$TMP/wh.out"
fi

# --- Unicode strings (A3, 0.8) ------------------------------------------------
cat > "$TMP/uni.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let s := "héllo→🌍";
    prt_("len={} idx5={} idx6={}", s.len, s[5], s[6]);
    for ch in s { prt("{} ", ch); }}
    prt_("");
    prt_("trunc={:.3}", s);
  }
}
EOF
"$BIN" run "$TMP/uni.ro" >"$TMP/uni.interp.out" 2>/dev/null
"$BIN" compile "$TMP/uni.ro" -o "$TMP/uni.bin" >/dev/null 2>&1
"$TMP/uni.bin" >"$TMP/uni.native.out" 2>/dev/null
if grep -qF "len=7" "$TMP/uni.interp.out" && grep -qF "idx5=→" "$TMP/uni.interp.out" \
   && diff -q "$TMP/uni.interp.out" "$TMP/uni.native.out" >/dev/null; then
    pass "A3: codepoint len/index/iteration/truncation parity (interp == native)"
else
    bad "A3: unicode parity"; cat "$TMP/uni.interp.out" "$TMP/uni.native.out" 2>/dev/null
fi

# --- arithmetic edges (A4): div/mod overflow wraps, never traps ---------------
cat > "$TMP/edge.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let m: i64 = 0x8000000000000000;
    prt_("MIN/-1={} MIN%-1={}", m / -1, m % -1);
    let mut x: i64 = m;
    x /= -1;
    prt_("MIN/=-1 -> {}", x);
    let y: i8 = -128;
    let z: i8 = y / -1;
    prt_("i8 -128/-1 stored = {}", z);
    prt_("neg MIN = {}", -m);
    let mut w: i8 = 127;
    w++;
    prt_("i8 127++ = {}", w);
    prt_("fmod {} {} {}", 5.5 % 2.0, -5.5 % 2.0, 5.5 % -2.0);
  }
}
EOF
cat > "$TMP/edge.expected" <<'EOF'
MIN/-1=-9223372036854775808 MIN%-1=0
MIN/=-1 -> -9223372036854775808
i8 -128/-1 stored = -128
neg MIN = -9223372036854775808
i8 127++ = -128
fmod 1.5 -1.5 1.5
EOF
expect_run "A4: div/mod overflow wraps (interpreted)" "$TMP/edge.ro" "$TMP/edge.expected"
if "$BIN" compile "$TMP/edge.ro" -o "$TMP/edge.bin" >/dev/null 2>&1 \
   && "$TMP/edge.bin" >"$TMP/edge.native.out" 2>/dev/null \
   && diff -q "$TMP/edge.expected" "$TMP/edge.native.out" >/dev/null; then
    pass "A4: div/mod overflow wraps (compiled parity)"
else
    bad "A4: compiled edge parity"; cat "$TMP/edge.native.out" 2>/dev/null
fi

# --- parity fuzzer (A5): random programs, interp == native -------------------
if python3 "$ROOT/tests/fuzz_parity.py" "$BIN" 12 20261210 >"$TMP/fuzz.log" 2>&1; then
    pass "A5: fuzz parity (12 generated programs)"
else
    bad "A5: fuzz parity"; cat "$TMP/fuzz.log"
fi

# regression: mixed signed/unsigned comparison promotes unsigned (A5 find)
cat > "$TMP/promocmp.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let v1: u64 = 18446744073709550691;
    prt_("b={}", (v1 % 3) < (-182 / 10));
  }
}
EOF
"$BIN" run "$TMP/promocmp.ro" >/dev/null 2>&1
"$BIN" compile "$TMP/promocmp.ro" -o "$TMP/promocmp.bin" >/dev/null 2>&1
"$TMP/promocmp.bin" >"$TMP/promocmp.native.out" 2>/dev/null
if grep -qF "b=true" "$TMP/promocmp.native.out"; then
    pass "A5 regression: unsigned-promoted comparison agrees"
else
    bad "A5 regression: unsigned comparison"; cat "$TMP/promocmp.native.out"
fi

# regression: empty array without a type is a compile error (A5 find)
cat > "$TMP/emptyarr.ro" <<'EOF'
stack->main() {
    let mut arr := [];
  }
}
EOF
expect_error "A5 regression: [] needs a declared element type" "$TMP/emptyarr.ro" \
    "cannot infer the element type"

# --- diagnostics (A6, 0.9): columns, carets, suggestions, --json -------------
cat > "$TMP/diag_method.ro" <<'EOF'
rolang::import::<quickprt>
class Point { x: i64; y: i64; }}
build->class Point {
    build-> dist2(self) -> i64 { return self.x * self.x + self.y * self.y; }}
  }
}
stack->main() {
    let p := Point(3, 4);
    prt_("d={}", p.dist22());
  }
}
EOF
"$BIN" check "$TMP/diag_method.ro" >/dev/null 2>"$TMP/err.txt"; dcode=$?
if [ "$dcode" = 1 ] \
   && grep -qE "diag_method\.ro:[0-9]+:[0-9]+: error: class 'Point' has no method 'dist22'" "$TMP/err.txt" \
   && grep -qF "did you mean 'dist2'?" "$TMP/err.txt" \
   && grep -qE '\^' "$TMP/err.txt"; then
    pass "A6: column + caret + suggestion on missing method"
else
    bad "A6: method diagnostic"; cat "$TMP/err.txt"
fi
"$BIN" check "$TMP/diag_method.ro" --json >"$TMP/out.json" 2>/dev/null; jcode=$?
if [ "$jcode" = 1 ] && grep -qF '"column":' "$TMP/out.json" \
   && grep -qF '"suggestion":"dist2"' "$TMP/out.json"; then
    pass "A6: --json emits file/line/column/code/message/suggestion"
else
    bad "A6: --json output"; cat "$TMP/out.json"
fi
"$BIN" check "$ROOT/examples/hello.ro" --json >"$TMP/ok.json" 2>/dev/null
if grep -qF '"ok": true' "$TMP/ok.json"; then
    pass "A6: --json success object"
else
    bad "A6: --json success object"; cat "$TMP/ok.json"
fi

# --- sentinel study port (Rust->RoLang): full menu session parity -------------
printf '1\n2\n3\n4\n5\n9\n0\n' | "$BIN" run "$ROOT/examples/sentinel.ro" >"$TMP/sent.interp.out" 2>"$TMP/sent.interp.err"
siec=$?
"$BIN" compile "$ROOT/examples/sentinel.ro" -o "$TMP/sent.bin" >/dev/null 2>&1
printf '1\n2\n3\n4\n5\n9\n0\n' | "$TMP/sent.bin" >"$TMP/sent.native.out" 2>"$TMP/sent.native.err"
snec=$?
if [ "$siec" = 0 ] && [ "$snec" = 0 ] \
   && diff -q "$TMP/sent.interp.out" "$TMP/sent.native.out" >/dev/null \
   && grep -qF "STATUS:      SystemStatus::Operational" "$TMP/sent.interp.out" \
   && grep -qF "SENTINEL-SERVER" "$TMP/sent.interp.out" \
   && grep -qF "Invalid selection." "$TMP/sent.interp.out"; then
    pass "sentinel.ro: full menu session parity (interp == native)"
else
    bad "sentinel.ro parity (interp=$siec native=$snec)"
    diff "$TMP/sent.interp.out" "$TMP/sent.native.out" 2>/dev/null | head
fi

# --- string completeness (B11): methods, slicing, chr/ord ---------------------
cat > "$TMP/b11.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let s := "  Héllo→World  ";
    prt_("trim='{}'", s.trim());
    prt_("upper={} lower={}", s.trim().to_upper(), s.trim().to_lower());
    prt_("contains={} starts={} ends={}", s.contains("→"), s.trim().starts_with("H"), s.trim().ends_with("d"));
    prt_("replace={}", s.trim().replace("World", "RoLang"));
    prt_("split={}", s.trim().split('-'));
    prt_("join={}", ["a", "b", "c"].join(", "));
    prt_("chr={} ord={}", chr(233), ord('é'));
    prt_("slice={}", s[2..7]);
    let xs := [1, 2, 3, 4, 5];
    prt_("xslice={} incl={}", xs[1..4], xs[1..=3]);
  }
}
EOF
cat > "$TMP/b11.expected" <<'EOF'
trim='Héllo→World'
upper=HéLLO→WORLD lower=héllo→world
contains=true starts=true ends=true
replace=Héllo→RoLang
split=[Héllo→World]
join=a, b, c
chr=é ord=233
slice=Héllo
xslice=[2, 3, 4] incl=[2, 3, 4]
EOF
expect_run "B11: string methods/slicing/chr (interpreted)" "$TMP/b11.ro" "$TMP/b11.expected"
if "$BIN" compile "$TMP/b11.ro" -o "$TMP/b11.bin" >/dev/null 2>&1 \
   && "$TMP/b11.bin" >"$TMP/b11.native.out" 2>/dev/null \
   && diff -q "$TMP/b11.expected" "$TMP/b11.native.out" >/dev/null; then
    pass "B11: string methods/slicing/chr (compiled parity)"
else
    bad "B11: compiled parity"; cat "$TMP/b11.native.out" 2>/dev/null
fi

# --- enums + consultate (B7) --------------------------------------------------
cat > "$TMP/enum.ro" <<'EOF'
rolang::import::<quickprt>
enum Status { Operational, Warning, Offline }}
enum Event { Hit(i64), Miss, Respawn(string) }}
build-> describe(st: Status) -> string {
    consultate::(st) {
        Status::Operational => { return "all good"; }}
        Status::Warning => { return "degraded"; }}
        Status::Offline => { return "down"; }}
      }
    }
    return "?";
  }
}
stack->main() {
    let st := Status::Warning;
    prt_("status={} desc={}", st, describe(st));
    let ev := Event::Hit(42);
    consultate::(ev) {
        Event::Hit(n) => { prt_("hit for {}", n); }}
        Event::Miss => { prt_("miss"); }}
        Event::Respawn(at) => { prt_("respawn at {}", at); }}
      }
    }
    prt_("eq={} ne={}", Status::Warning == Status::Warning, Status::Warning != Status::Offline);
  }
}
EOF
cat > "$TMP/enum.expected" <<'EOF'
status=Status::Warning desc=degraded
hit for 42
eq=true ne=true
EOF
expect_run "B7: enums + consultate (interpreted)" "$TMP/enum.ro" "$TMP/enum.expected"
if "$BIN" compile "$TMP/enum.ro" -o "$TMP/enum.bin" >/dev/null 2>&1 \
   && "$TMP/enum.bin" >"$TMP/enum.native.out" 2>/dev/null \
   && diff -q "$TMP/enum.expected" "$TMP/enum.native.out" >/dev/null; then
    pass "B7: enums + consultate (compiled parity)"
else
    bad "B7: compiled parity"; cat "$TMP/enum.native.out" 2>/dev/null
fi

cat > "$TMP/enumown.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<errors>
enum Opt { Some(i64), None }}
class Holder { mut o: Opt; }}
build-> churn(n: i64) -> i64 {
    let mut s := 0;
    for i in 0..n {
        let e := Opt::Some(i);
        let f := e;
        if f == Opt::None { s += 100; }}
        s += 1;
      }
    }
    return s;
  }
}
stack->main() {
    let mut a := Opt::Some(10);
    let b := a;
    a = Opt::Some(20);
    let mut arr := [Opt::Some(1)];
    arr.push(b);
    arr[0] = Opt::None;
    let h := Holder(a);
    h.o = b;
    let r: Result[Opt, parse] = ok(Opt::Some(5));
    let rv := r.value;
    prt_("{} {} {} {} {} {}", a, b, arr, h.o, rv, churn(1000));
  }
}
EOF
cat > "$TMP/enumown.expected" <<'EOF'
Opt::Some(20) Opt::Some(10) [Opt::None, Opt::Some(10)] Opt::Some(10) Opt::Some(5) 1000
EOF
expect_run "B7+: enum ownership aliasing (interpreted)" "$TMP/enumown.ro" "$TMP/enumown.expected"
if "$BIN" compile "$TMP/enumown.ro" -o "$TMP/enumown.bin" >/dev/null 2>&1 \
   && "$TMP/enumown.bin" >"$TMP/enumown.native.out" 2>/dev/null \
   && diff -q "$TMP/enumown.expected" "$TMP/enumown.native.out" >/dev/null; then
    pass "B7+: enum ownership aliasing (compiled parity)"
else
    bad "B7+: enum ownership aliasing (compiled parity)"; cat "$TMP/enumown.native.out" 2>/dev/null
fi

cat > "$TMP/resown.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<errors>
class Box { mut v: i64; }}
class Holder { mut r: Result[Box, parse]; }}
enum Wrap { W(Result[Box, parse]), E }}
build-> getb(r: Result[Box, parse]) -> i64 { return r.value.v; }}
build-> idr(r: Result[Box, parse]) -> Result[Box, parse] { return r; }}
build-> fresh() -> Result[Box, parse] { return ok(Box(7)); }}
build-> churn(n: i64) -> i64 {
    let mut s := 0;
    for i in 0..n {
        let r: Result[Box, parse] = ok(Box(i));
        let q := r;
        s += q.value.v;
      }
    }
    return s;
  }
}
stack->main() {
    let r: Result[Box, parse] = ok(Box(1));
    let q := r;
    let w := Wrap::W(r);
    let mut arr := [r];
    arr.push(q);
    arr[0] = ok(Box(2));
    let h := Holder(r);
    h.r = ok(Box(3));
    let get := || -> i64 { return r.value.v; }};
    {
        let t: Result[Box, parse] = ok(Box(9));
        prt_("block={}", t.value.v);
      }
    }
    prt_("{} {} {} {} {} {} {} {} {}", r.value.v, q.value.v, getb(r), idr(r).value.v, fresh().value.v, churn(100), get(), arr[1].value.v, w);
    prt_("eq={}", Wrap::W(ok(Box(1))) == w);
  }
}
EOF
cat > "$TMP/resown.expected" <<'EOF'
block=9
1 1 1 1 7 4950 1 1 Wrap::W(Box{v: 1})
eq=false
EOF
expect_run "B7+: Result ownership aliasing (interpreted)" "$TMP/resown.ro" "$TMP/resown.expected"
if "$BIN" compile "$TMP/resown.ro" -o "$TMP/resown.bin" >/dev/null 2>&1 \
   && "$TMP/resown.bin" >"$TMP/resown.native.out" 2>/dev/null \
   && diff -q "$TMP/resown.expected" "$TMP/resown.native.out" >/dev/null; then
    pass "B7+: Result ownership aliasing (compiled parity)"
else
    bad "B7+: Result ownership aliasing (compiled parity)"; cat "$TMP/resown.native.out" 2>/dev/null
fi

cat > "$TMP/strown.ro" <<'EOF'
rolang::import::<quickprt>
class Bag { mut items: [string]; mut label: string; }}
build-> greet(name: string) -> string { return "hi " + name; }}
build-> churn(n: i64) -> i64 {
    let mut s := 0;
    for i in 0..n {
        let a := "prefix-" + chr(65 + i % 26);
        let b := a;
        let up := b.to_upper();
        s += up.len;
        let parts := a.split('-');
        s += parts.len;
      }
    }
    return s;
  }
}
stack->main() {
    let mut a := "hello";
    let b := a;
    a = "world";
    let bag := Bag(["x", b], a);
    let mut parts := bag.items;
    parts.push(greet("there"));
    parts[0] = "replaced";
    let lit := "literal";
    prt_("{} {} {} {} {} {}", a, b, bag.label, parts, greet(lit), churn(500));
    let joined := parts.join(", ");
    prt_("{}", joined);
  }
}
EOF
cat > "$TMP/strown.expected" <<'EOF'
world hello world [replaced, hello, hi there] hi literal 5000
replaced, hello, hi there
EOF
expect_run "B7+: string ownership aliasing (interpreted)" "$TMP/strown.ro" "$TMP/strown.expected"
if "$BIN" compile "$TMP/strown.ro" -o "$TMP/strown.bin" >/dev/null 2>&1 \
   && "$TMP/strown.bin" >"$TMP/strown.native.out" 2>/dev/null \
   && diff -q "$TMP/strown.expected" "$TMP/strown.native.out" >/dev/null; then
    pass "B7+: string ownership aliasing (compiled parity)"
else
    bad "B7+: string ownership aliasing (compiled parity)"; cat "$TMP/strown.native.out" 2>/dev/null
fi

cat > "$TMP/enum_nonexh.ro" <<'EOF'
enum Status { Operational, Warning, Offline }}
stack->main() {
    let st := Status::Warning;
    consultate::(st) {
        Status::Operational => { }}
      }
    }
  }
}
EOF
"$BIN" check "$TMP/enum_nonexh.ro" >/dev/null 2>"$TMP/err.txt"
ecode=$?
if [ "$ecode" = 1 ] && grep -qF "is not exhaustive" "$TMP/err.txt" \
   && grep -qF "did you mean" "$TMP/err.txt"; then
    pass "B7: non-exhaustive consultate is rejected with suggestion"
else
    bad "B7: exhaustiveness"; cat "$TMP/err.txt"
fi

# --- inheritance + interfaces (B8) --------------------------------------------
cat > "$TMP/inh.ro" <<'EOF'
rolang::import::<quickprt>
class Animal {
    name: string;
    mut legs: i64;
  }
}
build->class Animal {
    build-> describe(self) -> string { return self.name + " has " + "legs"; }}
    build-> legs_now(self) -> i64 { return self.legs; }}
  }
}
class Dog : Animal {
    good: bool;
  }
}
build->class Dog {
    build-> describe(self) -> string { return super.describe() + " (and is a good dog)"; }}
  }
}
interface Speaker {
    build-> speak(self) -> string;
  }
}
class Cat : Animal, Speaker {
    indoor: bool;
  }
}
build->class Cat {
    build-> speak(self) -> string { return "meow from " + self.name; }}
  }
}
build-> announce(s: Speaker) -> string {
    return s.speak();
  }
}
stack->main() {
    let d := Dog("Rex", 4, true);
    prt_("dog={} legs={} describe={} good={}", d.name, d.legs_now(), d.describe(), d.good);
    let a: Animal = d;
    prt_("as animal: {} legs={}", a.describe(), a.legs_now());
    let c := Cat("Milo", 4, true);
    prt_("cat speak={} via iface={}", c.speak(), announce(c));
    let s: Speaker = c;
    prt_("iface direct={}", s.speak());
  }
}
EOF
cat > "$TMP/inh.expected" <<'EOF'
dog=Rex legs=4 describe=Rex has legs (and is a good dog) good=true
as animal: Rex has legs (and is a good dog) legs=4
cat speak=meow from Milo via iface=meow from Milo
iface direct=meow from Milo
EOF
expect_run "B8: inheritance/interfaces/super (interpreted)" "$TMP/inh.ro" "$TMP/inh.expected"
if "$BIN" compile "$TMP/inh.ro" -o "$TMP/inh.bin" >/dev/null 2>&1 \
   && "$TMP/inh.bin" >"$TMP/inh.native.out" 2>/dev/null \
   && diff -q "$TMP/inh.expected" "$TMP/inh.native.out" >/dev/null; then
    pass "B8: inheritance/interfaces/super (compiled parity)"
else
    bad "B8: compiled parity"; cat "$TMP/inh.native.out" 2>/dev/null
fi

cat > "$TMP/inh_bad.ro" <<'EOF'
interface Speaker {
    build-> speak(self) -> string;
  }
}
class Rock : Speaker {
    hard: bool;
  }
}
stack->main() {}}
EOF
expect_error "B8: missing interface method is rejected" "$TMP/inh_bad.ro" \
    "does not implement method 'speak'"

# --- closures (B9) ---------------------------------------------------------
cat > "$TMP/clos.ro" <<'EOF'
rolang::import::<quickprt>
let mut counter := 100;
class Counter {
    mut n: i64;
    step: (i64) -> i64;
  }
}
build-> apply(f: (i64) -> i64, x: i64) -> i64 {
    return f(x);
  }
}
build-> triple(x: i64) -> i64 { return x * 3; }}
build-> fibmain(n: i64) -> i64 {
    if n < 2 { return n; }}
    let f := fibmain;
    return f(n - 1) + f(n - 2);
  }
}
stack->main() {
    let base := 10;
    let add := |x: i64| -> i64 { return x + base; }};
    let dbl := |x: i64| -> i64 { return x * 2; }};
    let fs: [(i64) -> i64] = [dbl, add];
    prt_("add={} apply={} fs={} {}", add(5), apply(add, 7), fs[0](3), fs[1](3));
    let mut x := 1;
    let getx := || -> i64 { return x; }};
    x = 42;
    prt_("snapshot={} eq={} fmt={}", getx(), getx == getx, getx);
    let xs := [1, 2, 3];
    let getlen := || -> i64 { return xs.len + counter; }};
    xs.push(4);
    prt_("alias={} global={}", getlen(), counter);
    let make := |n: i64| -> (i64) -> i64 { return |y: i64| -> i64 { return y + n; }}; }};
    prt_("nested={}", make(5)(10));
    let hi := |name: string| { prt_("hi {}", name); }};
    hi("bob");
    let c := Counter(0, |v: i64| -> i64 { return v + 1; }});
    prt_("field={}", c.step(41));
    let bye := |who: string| { prt_("bye {}", who); }};
    defer bye("later");
    prt_("lift={} fib10={}", triple(14), fibmain(10));
  }
}
EOF
cat > "$TMP/clos.expected" <<'EOF'
add=15 apply=17 fs=6 13
snapshot=1 eq=true fmt=<closure>
alias=104 global=100
nested=15
hi bob
field=42
lift=42 fib10=55
bye later
EOF
expect_run "B9: closures (interpreted)" "$TMP/clos.ro" "$TMP/clos.expected"
if "$BIN" compile "$TMP/clos.ro" -o "$TMP/clos.bin" >/dev/null 2>&1 \
   && "$TMP/clos.bin" >"$TMP/clos.native.out" 2>/dev/null \
   && diff -q "$TMP/clos.expected" "$TMP/clos.native.out" >/dev/null; then
    pass "B9: closures (compiled parity)"
else
    bad "B9: compiled parity"; cat "$TMP/clos.native.out" 2>/dev/null
fi

cat > "$TMP/clos_mut.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let x: i64 = 1;
    let set := |v: i64| { x = v; }};
    set(2);
  }
}
EOF
expect_error "B9: assigning an immutable capture is rejected" "$TMP/clos_mut.ro" \
    "cannot assign to immutable variable 'x'"

cat > "$TMP/clos_fin.ro" <<'EOF'
rolang::import::<quickprt>
build-> make() -> (i64) -> i64 { return |x| { return x * 2; }}; }}
stack->main() {
    let mut count := 0;
    let inc := || -> i64 { count += 1; return count; }};
    prt_("{} {} {} outer={}", inc(), inc(), inc(), count);
    let fib := |n: i64| -> i64 {
        if n < 2 { return n; }}
        return fib(n - 1) + fib(n - 2);
    }};
    prt_("fib10={}", fib(10));
    let f: (i64) -> i64 = |x| { return x + 1; }};
    prt_("inferred={} make={}", f(41), make()(21));
  }
}
EOF
cat > "$TMP/clos_fin.expected" <<'EOF'
1 2 3 outer=0
fib10=55
inferred=42 make=42
EOF
expect_run "B9-finish: mutable captures/recursive/inferred lambdas (interpreted)" "$TMP/clos_fin.ro" "$TMP/clos_fin.expected"
if "$BIN" compile "$TMP/clos_fin.ro" -o "$TMP/clos_fin.bin" >/dev/null 2>&1 \
   && "$TMP/clos_fin.bin" >"$TMP/clos_fin.native.out" 2>/dev/null \
   && diff -q "$TMP/clos_fin.expected" "$TMP/clos_fin.native.out" >/dev/null; then
    pass "B9-finish: mutable captures/recursive/inferred lambdas (compiled parity)"
else
    bad "B9-finish: compiled parity"; cat "$TMP/clos_fin.native.out" 2>/dev/null
fi

cat > "$TMP/clos_self.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let f := |x| { return x; }};
    prt_("{}", f(1));
  }
}
EOF
expect_error "B9-finish: untyped lambda param without context is rejected" "$TMP/clos_self.ro" \
    "lambda parameter 'x' needs a type"

cat > "$TMP/clos_arity.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let dbl := |x: i64| -> i64 { return x * 2; }};
    prt_("{}", dbl(1, 2));
  }
}
EOF
expect_error "B9: closure arity is checked" "$TMP/clos_arity.ro" \
    "closure 'dbl' takes 1 argument(s) but 2 were given"

# --- early return before a reference-typed let (codegen hoist) -------------
cat > "$TMP/early.ro" <<'EOF'
rolang::import::<quickprt>
class P { v: i64; }}
build-> pick(flag: bool) -> i64 {
    if flag { return 42; }}
    let p := P(7);
    return p.v;
  }
}
stack->main() { prt_("{}", pick(true)); prt_("{}", pick(false)); }}
EOF
cat > "$TMP/early.expected" <<'EOF'
42
7
EOF
expect_run "early return before ref let (interpreted)" "$TMP/early.ro" "$TMP/early.expected"
if "$BIN" compile "$TMP/early.ro" -o "$TMP/early.bin" >/dev/null 2>&1 \
   && "$TMP/early.bin" >"$TMP/early.native.out" 2>/dev/null \
   && diff -q "$TMP/early.expected" "$TMP/early.native.out" >/dev/null; then
    pass "early return before ref let (compiled parity)"
else
    bad "early return parity"; cat "$TMP/early.native.out" 2>/dev/null
fi

# --- generics (B10) ----------------------------------------------------------
cat > "$TMP/gen.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<errors>
build-> identity<T>(x: T) -> T { return x; }}
build-> first<T>(xs: [T]) -> T { return xs[0]; }}
class Box<T> {
    mut value: T;
  }
}
build->class Box {
    build-> get(self) -> T { return self.value; }}
    build-> set(mut self, v: T) { self.value = v; }}
    build-> describe(self) -> string { return "box"; }}
  }
}
class FancyBox<T> : Box<T> {
    label: string;
  }
}
build->class FancyBox {
    build-> describe(self) -> string { return super.describe() + "+" + self.label; }}
  }
}
enum Option<T> {
    Some(T),
    None,
  }
}
build-> wrap<T>(x: T) -> Box<T> { return Box(x); }}
build-> apply1(f: (i64) -> i64, x: i64) -> i64 { return f(x); }}
stack->main() {
    prt_("id={} first={} str={}", identity(42), first([10, 20]), identity("hi"));
    prt_("explicit={}", identity<i64>(7));
    let b := Box(42);
    prt_("box={} get={}", b.value, b.get());
    b.set(99);
    let s: Box<string> = Box("hello");
    prt_("sbox={} after set={}", s.get(), b.get());
    let f := FancyBox(7, "hi");
    prt_("fancy={} desc={}", f.get(), f.describe());
    let asbox: Box<i64> = f;
    prt_("virtual desc={}", asbox.describe());
    let nested := Box(Box(42));
    prt_("nested={}", nested.value.get());
    prt_("wrap={} lifted={}", wrap("hey").get(), apply1(identity<i64>, 21));
    let b2 := Box.new("newval");
    prt_("dotnew={}", b2.get());
    let o := Option::Some(123);
    consultate::(o) {
        Option::Some(v) => { prt_("some {}", v); }}
        Option::None => { prt_("none"); }}
      }
    }
    let n: Option<string> = Option::None;
    consultate::(n) {
        Some(v) => { prt_("some {}", v); }}
        _ => { prt_("none arm"); }}
      }
    }
    defer identity(123);
    prt_("deferred generic above");
  }
}
EOF
cat > "$TMP/gen.expected" <<'EOF'
id=42 first=10 str=hi
explicit=7
box=42 get=42
sbox=hello after set=99
fancy=7 desc=box+hi
virtual desc=box+hi
nested=42
wrap=hey lifted=21
dotnew=newval
some 123
none arm
deferred generic above
EOF
expect_run "B10: generics (interpreted)" "$TMP/gen.ro" "$TMP/gen.expected"
if "$BIN" compile "$TMP/gen.ro" -o "$TMP/gen.bin" >/dev/null 2>&1 \
   && "$TMP/gen.bin" >"$TMP/gen.native.out" 2>/dev/null \
   && diff -q "$TMP/gen.expected" "$TMP/gen.native.out" >/dev/null; then
    pass "B10: generics (compiled parity)"
else
    bad "B10: compiled parity"; cat "$TMP/gen.native.out" 2>/dev/null
fi

cat > "$TMP/gen_multi.ro" <<'EOF'
rolang::import::<quickprt>
class Pair<K, V> { key: K; val: V; }}
build-> swap<K, V>(p: Pair<K, V>) -> Pair<V, K> { return Pair(p.val, p.key); }}
stack->main() {
    let q := swap(Pair("age", 42));
    prt_("swap {}={}", q.key, q.val);
  }
}
EOF
cat > "$TMP/gen_multi.expected" <<'EOF'
swap 42=age
EOF
expect_run "B10: multi-param generics (interpreted)" "$TMP/gen_multi.ro" "$TMP/gen_multi.expected"
if "$BIN" compile "$TMP/gen_multi.ro" -o "$TMP/gen_multi.bin" >/dev/null 2>&1 \
   && "$TMP/gen_multi.bin" >"$TMP/gen_multi.native.out" 2>/dev/null \
   && diff -q "$TMP/gen_multi.expected" "$TMP/gen_multi.native.out" >/dev/null; then
    pass "B10: multi-param generics (compiled parity)"
else
    bad "B10: multi-param compiled parity"; cat "$TMP/gen_multi.native.out" 2>/dev/null
fi

cat > "$TMP/gen_noinfer.ro" <<'EOF'
rolang::import::<quickprt>
build-> first<T>(xs: [T]) -> T { return xs[0]; }}
stack->main() { prt_("{}", first([])); }}
EOF
expect_error "B10: uninferred type parameter is rejected" "$TMP/gen_noinfer.ro" \
    "cannot infer type parameter 'T' for 'first'"

cat > "$TMP/gen_arity.ro" <<'EOF'
rolang::import::<quickprt>
build-> getit<T>(x: T) -> T { return x; }}
stack->main() { prt_("{}", getit<i64, string>(1)); }}
EOF
expect_error "B10: wrong number of type arguments is rejected" "$TMP/gen_arity.ro" \
    "takes 1 type argument(s) but 2 were given"

cat > "$TMP/gen_iface.ro" <<'EOF'
rolang::import::<quickprt>
interface Getter<T> {
    build-> get(self) -> T;
  }
}
class Box<T> : Getter<T> {
    mut value: T;
  }
}
build->class Box {
    build-> get(self) -> T { return self.value; }}
  }
}
build-> unwrap_get<T>(g: Getter<T>) -> T { return g.get(); }}
stack->main() {
    let b := Box(42);
    let g: Getter<i64> = b;
    prt_("iface={} infer={}", g.get(), unwrap_get(b));
    let s: Box<string> = Box("hi");
    prt_("str={}", s.get());
  }
}
EOF
cat > "$TMP/gen_iface.expected" <<'EOF'
iface=42 infer=42
str=hi
EOF
expect_run "B10+: generic interfaces (interpreted)" "$TMP/gen_iface.ro" "$TMP/gen_iface.expected"
if "$BIN" compile "$TMP/gen_iface.ro" -o "$TMP/gen_iface.bin" >/dev/null 2>&1 \
   && "$TMP/gen_iface.bin" >"$TMP/gen_iface.native.out" 2>/dev/null \
   && diff -q "$TMP/gen_iface.expected" "$TMP/gen_iface.native.out" >/dev/null; then
    pass "B10+: generic interfaces (compiled parity)"
else
    bad "B10+: generic interfaces (compiled parity)"; cat "$TMP/gen_iface.native.out" 2>/dev/null
fi

cat > "$TMP/gen_method.ro" <<'EOF'
rolang::import::<quickprt>
class Box<T> {
    mut value: T;
  }
}
build->class Box {
    build-> get(self) -> T { return self.value; }}
    build-> wrap<U>(x: U) -> Box<U> { return Box(x); }}
    build-> first_or<U>(xs: [U], dflt: U) -> U {
        if xs.len == 0 { return dflt; }}
        return xs[0];
      }
    }
  }
}
class SubBox<T> : Box<T> {
    label: string;
  }
}
build->class SubBox {
    build-> wrap<U>(x: U) -> Box<U> { return Box(x); }}
  }
}
stack->main() {
    let b := Box(42);
    prt_("wrap={} first={} explicit={}", b.wrap("hi").get(), b.first_or([7, 8], 0), b.first_or<i64>([3], 9));
    let s := SubBox(1, "L");
    prt_("sub={}", s.wrap(99).get());
  }
}
EOF
cat > "$TMP/gen_method.expected" <<'EOF'
wrap=hi first=7 explicit=3
sub=99
EOF
expect_run "B10+: generic methods (interpreted)" "$TMP/gen_method.ro" "$TMP/gen_method.expected"
if "$BIN" compile "$TMP/gen_method.ro" -o "$TMP/gen_method.bin" >/dev/null 2>&1 \
   && "$TMP/gen_method.bin" >"$TMP/gen_method.native.out" 2>/dev/null \
   && diff -q "$TMP/gen_method.expected" "$TMP/gen_method.native.out" >/dev/null; then
    pass "B10+: generic methods (compiled parity)"
else
    bad "B10+: generic methods (compiled parity)"; cat "$TMP/gen_method.native.out" 2>/dev/null
fi

cat > "$TMP/gen_conflict.ro" <<'EOF'
rolang::import::<quickprt>
build-> pair<T>(a: T, b: T) -> T { return a; }}
stack->main() { prt_("{}", pair(1, "x")); }}
EOF
expect_error "B10: conflicting inference is rejected" "$TMP/gen_conflict.ro" \
    "cannot infer type arguments for 'pair'"

cat > "$TMP/gen_bounds.ro" <<'EOF'
rolang::import::<quickprt>
interface Getter<T> { build-> get(self) -> T; }}
class Box<T> : Getter<T> { mut value: T; }}
build->class Box { build-> get(self) -> T { return self.value; }} }}
class Loud { w: string; }}
build-> unwrap_bound<T, G: Getter<T>>(g: G) -> T { return g.get(); }}
class Hold<T: Getter<i64>> { mut v: T; }}
enum Maybe<T: Getter<i64>> { Some(T), None }}
stack->main() {
    let h: Hold<Box<i64>> = Hold(Box(1));
    let m: Maybe<Box<i64>> = Maybe::Some(Box(2));
    prt_("ok={} {} {}", unwrap_bound<i64, Box<i64>>(Box(9)), h.v.get(), m);
  }
}
EOF
cat > "$TMP/gen_bounds.expected" <<'EOF'
ok=9 1 Maybe<Box<i64>>::Some(Box<i64>{value: 2})
EOF
expect_run "B10+: bounds satisfied (interpreted)" "$TMP/gen_bounds.ro" "$TMP/gen_bounds.expected"
if "$BIN" compile "$TMP/gen_bounds.ro" -o "$TMP/gen_bounds.bin" >/dev/null 2>&1 \
   && "$TMP/gen_bounds.bin" >"$TMP/gen_bounds.native.out" 2>/dev/null \
   && diff -q "$TMP/gen_bounds.expected" "$TMP/gen_bounds.native.out" >/dev/null; then
    pass "B10+: bounds satisfied (compiled parity)"
else
    bad "B10+: bounds satisfied (compiled parity)"; cat "$TMP/gen_bounds.native.out" 2>/dev/null
fi

cat > "$TMP/gen_boundbad.ro" <<'EOF'
rolang::import::<quickprt>
interface Getter<T> { build-> get(self) -> T; }}
class Loud { w: string; }}
build-> unwrap_bound<T, G: Getter<T>>(g: G) -> T { return g.get(); }}
stack->main() { prt_("{}", unwrap_bound<i64, Loud>(Loud("x"))); }}
EOF
expect_error "B10+: bound violation is rejected" "$TMP/gen_boundbad.ro" \
    "does not satisfy bound 'Getter<i64>'"

cat > "$TMP/gen_lambda.ro" <<'EOF'
rolang::import::<quickprt>
interface Getter<T> { build-> get(self) -> T; }}
class Box<T> : Getter<T> { mut value: T; }}
build->class Box {
    build-> get(self) -> T { return self.value; }}
    build-> typed(self) -> (T) -> T {
        let h := |x: T| -> T { return x; }};
        return h;
      }
    }
  }
}
build-> cap<T>(seed: T) -> (i64) -> i64 {
    let f := |x: i64| -> i64 { prt_("seed={}", seed); return x; }};
    return f;
  }
}
stack->main() {
    let id: (i64) -> i64 = |<T>|x: T| -> T { return x; }};
    let ids: (string) -> string = |<T>|x: T| -> T { return x; }};
    let direct := (|<T>|x: T| -> T { return x; }})(42);
    let getit: (Box<i64>) -> i64 = |<T: Getter<i64>>|x: T| -> i64 { return x.get(); }};
    let fact: (i64) -> i64 = |<T>|n: T| -> T { if n <= 1 { return 1; }} return n * fact(n - 1); }};
    prt_("{} {} {} {} {}", id(7), ids("s"), direct, getit(Box(42)), fact(6));
    prt_("enc={} {}", Box(0).typed()(3), Box("q").typed()("y"));
    prt_("cap={}", cap("strseed")(9));
    prt_("cap2={}", cap(3)(8));
  }
}
EOF
cat > "$TMP/gen_lambda.expected" <<'EOF'
7 s 42 42 720
enc=3 y
seed=strseed
cap=9
seed=3
cap2=8
EOF
expect_run "B10+: generic lambdas (interpreted)" "$TMP/gen_lambda.ro" "$TMP/gen_lambda.expected"
if "$BIN" compile "$TMP/gen_lambda.ro" -o "$TMP/gen_lambda.bin" >/dev/null 2>&1 \
   && "$TMP/gen_lambda.bin" >"$TMP/gen_lambda.native.out" 2>/dev/null \
   && diff -q "$TMP/gen_lambda.expected" "$TMP/gen_lambda.native.out" >/dev/null; then
    pass "B10+: generic lambdas (compiled parity)"
else
    bad "B10+: generic lambdas (compiled parity)"; cat "$TMP/gen_lambda.native.out" 2>/dev/null
fi

cat > "$TMP/gen_lambda_noinfer.ro" <<'EOF'
rolang::import::<quickprt>
let gid := |<T>|x: T| -> T { return x; }};
build-> apply(f: (i64) -> i64, x: i64) -> i64 { return f(x); }}
build-> getid() -> (i64) -> i64 { return gid; }}
stack->main() {
    let id := gid;
    let fact := |<T>|n: T| -> T { if n <= 1 { return 1; }} return n * fact(n - 1); }};
    let mut m := |<T>|x: T| -> T { return x; }};
    m = |<T>|x: T| -> T { return x; }};
    prt_("{} {} {} {} {} {} {}", id(42), id("hi"), id(2.5), fact(6), apply(id, 21), getid()(9), m("s"));
  }
}
EOF
cat > "$TMP/gen_lambda_noinfer.expected" <<'EOF'
42 hi 2.5 720 21 9 s
EOF
expect_run "B10+: stored generic lambdas (interpreted)" "$TMP/gen_lambda_noinfer.ro" "$TMP/gen_lambda_noinfer.expected"
if "$BIN" compile "$TMP/gen_lambda_noinfer.ro" -o "$TMP/gen_lambda_noinfer.bin" >/dev/null 2>&1 \
   && "$TMP/gen_lambda_noinfer.bin" >"$TMP/gen_lambda_noinfer.native.out" 2>/dev/null \
   && diff -q "$TMP/gen_lambda_noinfer.expected" "$TMP/gen_lambda_noinfer.native.out" >/dev/null; then
    pass "B10+: stored generic lambdas (compiled parity)"
else
    bad "B10+: stored generic lambdas (compiled parity)"; cat "$TMP/gen_lambda_noinfer.native.out" 2>/dev/null
fi

# --- generic entry point (B10+) -----------------------------------------
cat > "$TMP/gen_main.ro" <<'EOF'
rolang::import::<quickprt>
class Box<T> { mut v: T; }}
build->class Box { build-> get(self) -> T { return self.v; }} }}
build-> show<T>(x: T) -> T { return x; }}
stack->main<T>() {
    let b := Box(42);
    prt_("v={} show={}", b.get(), show<T>(7));
  }
}
EOF
cat > "$TMP/gen_main.expected" <<'EOF'
v=42 show=7
EOF
"$BIN" run "$TMP/gen_main.ro" --main-types i64 >"$TMP/gen_main.out" 2>/dev/null
if diff -q "$TMP/gen_main.expected" "$TMP/gen_main.out" >/dev/null; then
    pass "B10+: generic main --main-types (interpreted)"
else
    bad "B10+: generic main --main-types (interpreted)"; cat "$TMP/gen_main.out" 2>/dev/null
fi
if "$BIN" compile "$TMP/gen_main.ro" --main-types i64 -o "$TMP/gen_main.bin" >/dev/null 2>&1 \
   && "$TMP/gen_main.bin" >"$TMP/gen_main.native.out" 2>/dev/null \
   && diff -q "$TMP/gen_main.expected" "$TMP/gen_main.native.out" >/dev/null; then
    pass "B10+: generic main --main-types (compiled parity)"
else
    bad "B10+: generic main --main-types (compiled parity)"; cat "$TMP/gen_main.native.out" 2>/dev/null
fi
expect_error "B10+: generic main without --main-types is rejected" "$TMP/gen_main.ro" \
    "generic entry point 'main' takes 1 type argument(s) but 0 were given"

# --- CLI builder (CLI import) -------------------------------------------
cat > "$TMP/cli.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<CLI>

let mut saved: string = "";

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
        command "keep" about "remember env" {
            option "env" about "target env" default "kept"
            saved = env;
          }
        }
      }
    }
    prt_("saved={}", saved);
  }
}
EOF
cli_case() {
    # $1 = label, rest = args
    local label="$1"; shift
    "$BIN" run "$TMP/cli.ro" "$@" >"$TMP/cli_i.out" 2>"$TMP/cli_i.err"; local ie=$?
    "$BIN" compile "$TMP/cli.ro" -o "$TMP/cli.bin" >/dev/null 2>&1
    "$TMP/cli.bin" "$@" >"$TMP/cli_n.out" 2>"$TMP/cli_n.err"; local ne=$?
    if [ "$ie" = "$ne" ] && diff -q "$TMP/cli_i.out" "$TMP/cli_n.out" >/dev/null \
       && diff -q "$TMP/cli_i.err" "$TMP/cli_n.err" >/dev/null; then
        pass "CLI: $label (interp==native, exit $ie)"
    else
        bad "CLI: $label (interp=$ie native=$ne)"
        diff "$TMP/cli_i.out" "$TMP/cli_n.out" 2>/dev/null | head -5
        diff "$TMP/cli_i.err" "$TMP/cli_n.err" 2>/dev/null | head -5
    fi
}
cli_case "push with option" push app --env prod
cli_case "push default option" push app
cli_case "push force flag" push app --force
cli_case "status command" status
cli_case "keep retains option past cli block" keep --env hello
cli_case "no args prints usage" 
cli_case "--help prints usage" --help
cli_case "command --help" push --help
cli_case "unknown command" bogus
cli_case "missing argument" push
cli_case "unknown option" push app --bogus

# --- GUI windows (GUI import) --------------------------------------------
cat > "$TMP/gui.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<GUI>

let mut saved: string = "";

stack->main() {
    window "Counter" about "a tiny greeter" {
        label "Who are you?" as greeting
        entry "Name" as name default "Ada"
        checkbox "Subscribe" as subscribed checked
        button "Greet" {
            greeting = "Hello, " + name + "!";
            prt_("greeting={}", greeting);
          }
        }
        button "Quit" {
            saved = name;
            close;
          }
        }
      }
    }
    prt_("saved={}", saved);
  }
}
EOF
ROLANG_GUI_HEADLESS=1 "$BIN" run "$TMP/gui.ro" >"$TMP/gui_i.out" 2>"$TMP/gui_i.err"; gie=$?
"$BIN" compile "$TMP/gui.ro" -o "$TMP/gui.bin" >/dev/null 2>&1
ROLANG_GUI_HEADLESS=1 "$TMP/gui.bin" >"$TMP/gui_n.out" 2>"$TMP/gui_n.err"; gne=$?
if [ "$gie" = "$gne" ] && diff -q "$TMP/gui_i.out" "$TMP/gui_n.out" >/dev/null \
   && diff -q "$TMP/gui_i.err" "$TMP/gui_n.err" >/dev/null \
   && grep -q "window: Counter" "$TMP/gui_i.out" \
   && grep -q "saved=" "$TMP/gui_i.out"; then
    pass "GUI: headless transcript interp==native (exit $gie)"
else
    bad "GUI: headless transcript parity (interp=$gie native=$gne)"
    diff "$TMP/gui_i.out" "$TMP/gui_n.out" 2>/dev/null | head -8
fi
cat > "$TMP/gui_noimport.ro" <<'EOF'
stack->main() {
    window "X" {
        button "OK" {
            close;
          }
        }
      }
    }
  }
}
EOF
expect_error "GUI: window without import is rejected" "$TMP/gui_noimport.ro" \
    "window blocks need the GUI import"
cat > "$TMP/gui_dup.ro" <<'EOF'
rolang::import::<GUI>
stack->main() {
    window "X" {
        entry "A" as dup
        entry "B" as dup
      }
    }
  }
}
EOF
expect_error "GUI: duplicate widget variable is rejected" "$TMP/gui_dup.ro" \
    "duplicate widget variable 'dup'"
cat > "$TMP/gui_return.ro" <<'EOF'
rolang::import::<GUI>
stack->main() {
    window "X" {
        button "OK" {
            return;
          }
        }
      }
    }
  }
}
EOF
expect_error "GUI: return in a button is rejected (use close;)" "$TMP/gui_return.ro" \
    "use 'close;' to close the window"
# No display anywhere: both engines must fail identically (exit 10).
env -u DISPLAY -u WAYLAND_DISPLAY "$BIN" run "$TMP/gui.ro" >"$TMP/gd_i.out" 2>"$TMP/gd_i.err"; gdie=$?
env -u DISPLAY -u WAYLAND_DISPLAY "$TMP/gui.bin" >"$TMP/gd_n.out" 2>"$TMP/gd_n.err"; gdne=$?
if [ "$gdie" = "10" ] && [ "$gdne" = "10" ] \
   && diff -q "$TMP/gd_i.err" "$TMP/gd_n.err" >/dev/null \
   && grep -q "error\[state\]: cannot open display" "$TMP/gd_i.err"; then
    pass "GUI: no-display error interp==native (exit 10)"
else
    bad "GUI: no-display error parity (interp=$gdie native=$gdne)"
    diff "$TMP/gd_i.err" "$TMP/gd_n.err" 2>/dev/null | head -5
fi

# --- sockets (socket import) ----------------------------------------------
cat > "$TMP/sock_server.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<socket>
stack->main() {
    set_server("127.0.0.1:19111") {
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
EOF
cat > "$TMP/sock_client.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<socket>
stack->main() {
    set_client("127.0.0.1:19111") {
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
EOF
"$BIN" compile "$TMP/sock_server.ro" -o "$TMP/sock_server.bin" >/dev/null 2>&1
"$BIN" compile "$TMP/sock_client.ro" -o "$TMP/sock_client.bin" >/dev/null 2>&1
timeout 10 "$BIN" run "$TMP/sock_server.ro" >"$TMP/sock_s1.out" 2>"$TMP/sock_s1.err" & spid=$!
sleep 1
timeout 10 "$TMP/sock_client.bin" >"$TMP/sock_c1.out" 2>"$TMP/sock_c1.err"; scrc=$?
wait $spid; ssr=$?
timeout 10 "$TMP/sock_server.bin" >"$TMP/sock_s2.out" 2>"$TMP/sock_s2.err" & spid=$!
sleep 1
timeout 10 "$BIN" run "$TMP/sock_client.ro" >"$TMP/sock_c2.out" 2>"$TMP/sock_c2.err"; scrc2=$?
wait $spid; ssr2=$?
if [ "$ssr" = 0 ] && [ "$scrc" = 0 ] && [ "$ssr2" = 0 ] && [ "$scrc2" = 0 ] \
   && diff -q "$TMP/sock_s1.out" "$TMP/sock_s2.out" >/dev/null \
   && diff -q "$TMP/sock_c1.out" "$TMP/sock_c2.out" >/dev/null \
   && grep -q "server got: ping" "$TMP/sock_s1.out" \
   && grep -q "client got: pong" "$TMP/sock_c1.out"; then
    pass "socket: loopback interp-server/native-client and native-server/interp-client agree"
else
    bad "socket: loopback parity (s1=$ssr c1=$scrc s2=$ssr2 c2=$scrc2)"
    cat "$TMP/sock_s1.out" "$TMP/sock_c1.out" "$TMP/sock_s1.err" "$TMP/sock_c1.err" 2>/dev/null
    cat "$TMP/sock_s2.out" "$TMP/sock_c2.out" "$TMP/sock_s2.err" "$TMP/sock_c2.err" 2>/dev/null
fi
cat > "$TMP/sock_probe.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<socket>
rolang::import::<thread/multiproc/asyncio>
make event listening;
build-> serve() -> i64 {
    set_server("127.0.0.1:24977") {
        signal listening;
        accept;
        close;
      }
    }
    return 0;
  }
}
stack->main() {
    start thread serve() as srv;
    wait for signal listening;
    set_client("127.0.0.1:24977") {
        timeout 1;
        probe as open_now;
        prt_("open={}", open_now);
        close;
      }
    }
    wait for srv;
    let target := "127.0.0.1:" + "24977";
    set_client(target) {
        timeout 1;
        probe as open_later;
        prt_("after_close={}", open_later);
        close;
      }
    }
    prt_("done");
  }
}
EOF
printf 'open=true\nafter_close=false\ndone\n' > "$TMP/sock_probe.expected"
"$BIN" compile "$TMP/sock_probe.ro" -o "$TMP/sock_probe.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/sock_probe.ro" >"$TMP/sp_i.out" 2>"$TMP/sp_i.err" \
   && timeout 20 "$TMP/sock_probe.bin" >"$TMP/sp_n.out" 2>"$TMP/sp_n.err" \
   && diff -q "$TMP/sock_probe.expected" "$TMP/sp_i.out" >/dev/null \
   && diff -q "$TMP/sp_i.out" "$TMP/sp_n.out" >/dev/null; then
    pass "socket: probe as ok (open=true, closed=false) interp==native"
else
    bad "socket: probe as ok interp==native"
    cat "$TMP/sp_i.out" "$TMP/sp_n.out" "$TMP/sp_i.err" "$TMP/sp_n.err" 2>/dev/null
fi
cat > "$TMP/sock_probe_bad.ro" <<'EOF'
rolang::import::<socket>
stack->main() {
    set_server("127.0.0.1:24978") {
        probe as ok;
      }
    }
  }
}
EOF
expect_error "socket: probe in a server block is rejected" "$TMP/sock_probe_bad.ro" \
    "'probe as ...;' is for clients (inside set_client)"
cat > "$TMP/sock_stmtforms.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<socket>
rolang::import::<thread/multiproc/asyncio>
make event listening;
make event ready2;
build-> serve() -> i64 {
    set_server("127.0.0.1:24981") {
        signal listening;
        accept;
        close;
      }
    }
    set_server("127.0.0.1:24981") {
        signal ready2;
        accept;
        receive as m;
        send "pong";
        close;
      }
    }
    return 0;
  }
}
stack->main() {
    start thread serve() as srv;
    wait for signal listening;
    probe "127.0.0.1:24981" as open_now;
    prt_("stmt_probe_open={}", open_now);
    probe "127.0.0.1:24982" as open_never;
    prt_("stmt_probe_closed={}", open_never);
    wait for signal ready2;
    set_client("127.0.0.1:24981") {
        timeout 2;
        connect;
        ask "ping" as reply;
        prt_("ask_reply={}", reply);
        close;
      }
    }
    wait for srv;
    scan "127.0.0.1" 24980..24983 as open_ports;
    prt_("scan_count={}", open_ports.len);
  }
}
EOF
printf 'stmt_probe_open=true\nstmt_probe_closed=false\nask_reply=pong\nscan_count=0\n' > "$TMP/sock_stmtforms.expected"
"$BIN" compile "$TMP/sock_stmtforms.ro" -o "$TMP/sock_stmtforms.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/sock_stmtforms.ro" >"$TMP/sf_i.out" 2>"$TMP/sf_i.err" \
   && timeout 20 "$TMP/sock_stmtforms.bin" >"$TMP/sf_n.out" 2>"$TMP/sf_n.err" \
   && diff -q "$TMP/sock_stmtforms.expected" "$TMP/sf_i.out" >/dev/null \
   && diff -q "$TMP/sf_i.out" "$TMP/sf_n.out" >/dev/null; then
    pass "socket: statement probe + ask + scan interp==native"
else
    bad "socket: statement probe + ask + scan interp==native"
    cat "$TMP/sf_i.out" "$TMP/sf_n.out" "$TMP/sf_i.err" "$TMP/sf_n.err" 2>/dev/null
fi
cat > "$TMP/linux_run.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<linux>
stack->main() {
    run "true";
    prt_("done");
  }
}
EOF
"$BIN" compile "$TMP/linux_run.ro" -o "$TMP/linux_run.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/linux_run.ro" >"$TMP/lr_i.out" 2>&1 \
   && timeout 20 "$TMP/linux_run.bin" >"$TMP/lr_n.out" 2>&1 \
   && diff -q "$TMP/lr_i.out" "$TMP/lr_n.out" >/dev/null \
   && grep -qF "done" "$TMP/lr_i.out"; then
    pass "linux: run statement interp==native"
else
    bad "linux: run statement interp==native"
    cat "$TMP/lr_i.out" "$TMP/lr_n.out" 2>/dev/null
fi
cat > "$TMP/spawn.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<thread/multiproc/asyncio>
build-> work(x: i64) -> i64 {
    return x * x;
  }
}
stack->main() {
    spawn work(9) as job;
    result of job as r;
    prt_("square={}", r);
  }
}
EOF
"$BIN" compile "$TMP/spawn.ro" -o "$TMP/spawn.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/spawn.ro" >"$TMP/sp_i.out" 2>&1 \
   && timeout 20 "$TMP/spawn.bin" >"$TMP/sp_n.out" 2>&1 \
   && diff -q "$TMP/sp_i.out" "$TMP/sp_n.out" >/dev/null \
   && grep -qF "square=81" "$TMP/sp_i.out"; then
    pass "concurrency: spawn shorthand interp==native"
else
    bad "concurrency: spawn shorthand interp==native"
    cat "$TMP/sp_i.out" "$TMP/sp_n.out" 2>/dev/null
fi
cat > "$TMP/regex_main.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<regex>
stack->main() {
    prt_("m={} m2={}", regex_match("abc123def", "[0-9]+"), regex_match("abc", "^z"));
    let all := regex_find("a1 b22 c333", "[0-9]+");
    prt_("found={} n={}", all, all.len);
    let g := regex_groups("2026-12-11", "([0-9]+)-([0-9]+)-([0-9]+)");
    prt_("y={} mo={} d={}", g[1], g[2], g[3]);
  }
}
EOF
"$BIN" compile "$TMP/regex_main.ro" -o "$TMP/regex_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/regex_main.ro" >"$TMP/rx_i.out" 2>&1 \
   && timeout 20 "$TMP/regex_main.bin" >"$TMP/rx_n.out" 2>&1 \
   && diff -q "$TMP/rx_i.out" "$TMP/rx_n.out" >/dev/null \
   && grep -qF "m=true m2=false" "$TMP/rx_i.out" \
   && grep -qF "y=2026 mo=12 d=11" "$TMP/rx_i.out"; then
    pass "regex: match/find/groups interp==native"
else
    bad "regex: match/find/groups interp==native"
    cat "$TMP/rx_i.out" "$TMP/rx_n.out" 2>/dev/null
fi
cat > "$TMP/regex_bad.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<regex>
stack->main() {
    prt_("{}", regex_match("x", "(["));
  }
}
EOF
"$BIN" compile "$TMP/regex_bad.ro" -o "$TMP/regex_bad.bin" >/dev/null 2>&1
"$BIN" run "$TMP/regex_bad.ro" >"$TMP/rxb_i.out" 2>"$TMP/rxb_i.err"; brc_i=$?
timeout 20 "$TMP/regex_bad.bin" >"$TMP/rxb_n.out" 2>"$TMP/rxb_n.err"; brc_n=$?
if [ "$brc_i" = 6 ] && [ "$brc_n" = 6 ] && diff -q "$TMP/rxb_i.err" "$TMP/rxb_n.err" >/dev/null \
   && grep -qF "error[parse]: invalid regular expression" "$TMP/rxb_i.err"; then
    pass "regex: invalid pattern is error[parse] exit 6 in both engines"
else
    bad "regex: invalid pattern is error[parse] exit 6 in both engines (i=$brc_i n=$brc_n)"
    cat "$TMP/rxb_i.err" "$TMP/rxb_n.err" 2>/dev/null
fi
cat > "$TMP/regex_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", regex_match("x", "y"));
  }
}
EOF
expect_error "regex: regex_match without import is rejected" "$TMP/regex_noimport.ro" \
    "'regex_match' needs the regex import"
cat > "$TMP/compress_main.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<compress>
stack->main() {
    let msg := "hello hello hello, compressible world!";
    let packed := compressed(msg);
    prt_("smaller={}", packed.len < msg.len * 2);
    prt_("roundtrip={}", decompressed(packed) == msg);
  }
}
EOF
"$BIN" compile "$TMP/compress_main.ro" -o "$TMP/compress_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/compress_main.ro" >"$TMP/cz_i.out" 2>&1 \
   && timeout 20 "$TMP/compress_main.bin" >"$TMP/cz_n.out" 2>&1 \
   && diff -q "$TMP/cz_i.out" "$TMP/cz_n.out" >/dev/null \
   && grep -qF "roundtrip=true" "$TMP/cz_i.out"; then
    pass "compress: compressed/decompressed round trip interp==native"
else
    bad "compress: compressed/decompressed round trip interp==native"
    cat "$TMP/cz_i.out" "$TMP/cz_n.out" 2>/dev/null
fi
cat > "$TMP/compress_bad.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<compress>
stack->main() {
    prt_("{}", decompressed("!!!not-base64!!!"));
  }
}
EOF
"$BIN" compile "$TMP/compress_bad.ro" -o "$TMP/compress_bad.bin" >/dev/null 2>&1
"$BIN" run "$TMP/compress_bad.ro" >"$TMP/czb_i.out" 2>"$TMP/czb_i.err"; brc_i=$?
timeout 20 "$TMP/compress_bad.bin" >"$TMP/czb_n.out" 2>"$TMP/czb_n.err"; brc_n=$?
if [ "$brc_i" = 6 ] && [ "$brc_n" = 6 ] && diff -q "$TMP/czb_i.err" "$TMP/czb_n.err" >/dev/null; then
    pass "compress: corrupt data is error[parse] exit 6 in both engines"
else
    bad "compress: corrupt data is error[parse] exit 6 in both engines (i=$brc_i n=$brc_n)"
    cat "$TMP/czb_i.err" "$TMP/czb_n.err" 2>/dev/null
fi
cat > "$TMP/compress_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", compressed("x"));
  }
}
EOF
expect_error "compress: compressed without import is rejected" "$TMP/compress_noimport.ro" \
    "'compressed' needs the compress import"
printf 'hello-from-file\n' > "$TMP/httpdata.txt"
cat > "$TMP/http_main.ro" <<EOF
rolang::import::<quickprt>
rolang::import::<http>
stack->main() {
    prt_("body={}", http_get("file://$TMP/httpdata.txt").trim());
  }
}
EOF
"$BIN" compile "$TMP/http_main.ro" -o "$TMP/http_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/http_main.ro" >"$TMP/ht_i.out" 2>&1 \
   && timeout 20 "$TMP/http_main.bin" >"$TMP/ht_n.out" 2>&1 \
   && diff -q "$TMP/ht_i.out" "$TMP/ht_n.out" >/dev/null \
   && grep -qF "body=hello-from-file" "$TMP/ht_i.out"; then
    pass "http: http_get over file:// interp==native"
else
    bad "http: http_get over file:// interp==native"
    cat "$TMP/ht_i.out" "$TMP/ht_n.out" 2>/dev/null
fi
cat > "$TMP/http_bad.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<http>
stack->main() {
    prt_("{}", http_get("http://127.0.0.1:29998/nope"));
  }
}
EOF
"$BIN" compile "$TMP/http_bad.ro" -o "$TMP/http_bad.bin" >/dev/null 2>&1
"$BIN" run "$TMP/http_bad.ro" >"$TMP/htb_i.out" 2>"$TMP/htb_i.err"; brc_i=$?
timeout 20 "$TMP/http_bad.bin" >"$TMP/htb_n.out" 2>"$TMP/htb_n.err"; brc_n=$?
if [ "$brc_i" = 8 ] && [ "$brc_n" = 8 ] && diff -q "$TMP/htb_i.err" "$TMP/htb_n.err" >/dev/null \
   && grep -qF "error[network]: http request to" "$TMP/htb_i.err"; then
    pass "http: unreachable URL is error[network] exit 8 in both engines"
else
    bad "http: unreachable URL is error[network] exit 8 in both engines (i=$brc_i n=$brc_n)"
    cat "$TMP/htb_i.err" "$TMP/htb_n.err" 2>/dev/null
fi
cat > "$TMP/http_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", http_get("http://127.0.0.1:9/"));
  }
}
EOF
expect_error "http: http_get without import is rejected" "$TMP/http_noimport.ro" \
    "'http_get' needs the http import"
# --- request import (Python requests in English, local server) -------
cat > "$TMP/request_server.py" <<'PYEOF'
import http.server, sys
class H(http.server.BaseHTTPRequestHandler):
    def log_message(self, *a): pass
    def _send(self, code, body, ctype="text/plain"):
        b = body if isinstance(body, bytes) else body.encode()
        self.send_response(code)
        self.send_header("Content-Type", ctype)
        self.send_header("X-Test", "yes")
        self.send_header("Content-Length", str(len(b)))
        self.end_headers()
        if self.command != "HEAD": self.wfile.write(b)
    def _body(self):
        n = int(self.headers.get("Content-Length", "0") or 0)
        return self.rfile.read(n) if n else b""
    def _hdr(self):
        return "auth=%s ct=%s body=%s" % (self.headers.get("X-Auth", ""), self.headers.get("Content-Type", ""), self._body().decode())
    def do_GET(self):
        if self.path.startswith("/missing"): self._send(404, "missing")
        elif self.path.startswith("/json"): self._send(200, '{"name": "Ada", "age": 36}', "application/json")
        elif self.path.startswith("/hdr"): self._send(200, "auth=%s ct=%s" % (self.headers.get("X-Auth", ""), self.headers.get("Content-Type", "")))
        elif self.path.startswith("/query"): self._send(200, self.path.split("?", 1)[1] if "?" in self.path else "")
        else: self._send(200, "root")
    def do_POST(self):
        if self.path.startswith("/hdr"): self._send(200, self._hdr())
        else: self._send(201, b"posted:" + self._body())
    def do_PUT(self): self._send(200, b"put:" + self._body())
    def do_PATCH(self): self._send(200, b"patch:" + self._body())
    def do_DELETE(self): self._send(200, b"delete:" + self._body())
    def do_HEAD(self): self._send(200, "head-body")
http.server.ThreadingHTTPServer(("127.0.0.1", int(sys.argv[1])), H).serve_forever()
PYEOF
python3 "$TMP/request_server.py" 18241 &
REQ_SERVER_PID=$!
for _ in $(seq 1 50); do
    if (echo > /dev/tcp/127.0.0.1/18241) 2>/dev/null; then break; fi
    sleep 0.1
done
cat > "$TMP/request_main.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    let base := "http://127.0.0.1:18241";
    let r := request_get(base + "/missing");
    prt_("miss {} {} {}", r.status_code, r.ok, r.text);
    let j := request_get(base + "/json");
    let d := j.json();
    prt_("json {} {}", d.name, d.age);
    let h := request_get(base + "/hdr");
    prt_("hdr {} {} {}", h.header("X-Test"), h.has_header("x-absent"), h.header_or("X-Absent", "fb"));
    let p := request_post(base + "/submit", "a=1");
    prt_("post {} {}", p.status_code, p.text);
    let s := make_session();
    session_header(s, "X-Auth", "tok");
    session_timeout(s, 5);
    let sr := session_get(s, base + "/hdr");
    prt_("sess auth={} st={}", sr.text.contains("auth=tok"), sr.status_code);
    let hd := request_head(base + "/json");
    prt_("head {} {} {}", hd.status_code, hd.content_length, hd.header("X-Test"));
    let pu := request_put(base + "/verb", "v1");
    prt_("put {}", pu.text);
    let de := request_delete(base + "/verb");
    prt_("delete {}", de.text);
    let sm := request_send("PATCH", base + "/verb", "v2");
    prt_("patch {}", sm.text);
  }
}
EOF
"$BIN" compile "$TMP/request_main.ro" -o "$TMP/request_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/request_main.ro" >"$TMP/rq_i.out" 2>&1 \
   && timeout 20 "$TMP/request_main.bin" >"$TMP/rq_n.out" 2>&1 \
   && diff -q "$TMP/rq_i.out" "$TMP/rq_n.out" >/dev/null \
   && grep -qF "miss 404 false missing" "$TMP/rq_i.out" \
   && grep -qF "json Ada 36" "$TMP/rq_i.out" \
   && grep -qF "hdr yes false fb" "$TMP/rq_i.out" \
   && grep -qF "post 201 posted:a=1" "$TMP/rq_i.out" \
   && grep -qF "sess auth=true st=200" "$TMP/rq_i.out" \
   && grep -qF "head 200 0 yes" "$TMP/rq_i.out" \
   && grep -qF "put put:v1" "$TMP/rq_i.out" \
   && grep -qF "patch patch:v2" "$TMP/rq_i.out"; then
    pass "request: function forms (get/json/headers/post/session/head/put/delete/send) interp==native"
else
    bad "request: function forms interp==native"
    cat "$TMP/rq_i.out" "$TMP/rq_n.out" 2>/dev/null
fi
cat > "$TMP/request_stmt.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    let base := "http://127.0.0.1:18241";
    request get base + "/query" with param "q" "hello world" with timeout 5 as r;
    prt_("query {} {}", r.status_code, r.text);
    request post base + "/hdr" with header "X-Auth" "tok2" with json "{\"a\": 1}" as p;
    prt_("jsonct {}", p.text.contains("ct=application/json"));
    prt_("auth {}", p.text.contains("auth=tok2"));
    request post base + "/submit" with text "plain" as t;
    prt_("text {}", t.text);
    request delete base + "/verb" as d;
    prt_("delete {}", d.text);
    request head base + "/json" as h;
    prt_("head {} {}", h.status_code, h.header("X-Test"));
  }
}
EOF
"$BIN" compile "$TMP/request_stmt.ro" -o "$TMP/request_stmt.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/request_stmt.ro" >"$TMP/rqs_i.out" 2>&1 \
   && timeout 20 "$TMP/request_stmt.bin" >"$TMP/rqs_n.out" 2>&1 \
   && diff -q "$TMP/rqs_i.out" "$TMP/rqs_n.out" >/dev/null \
   && grep -qF "query 200 q=hello+world" "$TMP/rqs_i.out" \
   && grep -qF "jsonct true" "$TMP/rqs_i.out" \
   && grep -qF "auth true" "$TMP/rqs_i.out" \
   && grep -qF "text posted:plain" "$TMP/rqs_i.out" \
   && grep -qF "delete delete:" "$TMP/rqs_i.out" \
   && grep -qF "head 200 yes" "$TMP/rqs_i.out"; then
    pass "request: English statements (param/header/timeout/json/text/delete/head) interp==native"
else
    bad "request: English statements interp==native"
    cat "$TMP/rqs_i.out" "$TMP/rqs_n.out" 2>/dev/null
fi
request_err() {
    "$BIN" run "$2" >"$TMP/rq_e_i.out" 2>"$TMP/rq_e_i.err"; local ic=$?
    "$BIN" compile "$2" -o "$TMP/rq_e.bin" >/dev/null 2>&1 || { bad "request: $1 (compile failed)"; return; }
    timeout 15 "$TMP/rq_e.bin" >"$TMP/rq_e_n.out" 2>"$TMP/rq_e_n.err"; local nc=$?
    if [ "$ic" = "$3" ] && [ "$nc" = "$3" ] \
       && diff -q "$TMP/rq_e_i.out" "$TMP/rq_e_n.out" >/dev/null \
       && diff -q "$TMP/rq_e_i.err" "$TMP/rq_e_n.err" >/dev/null \
       && grep -qF "$4" "$TMP/rq_e_i.err"; then
        pass "request: $1 is identical in both engines (exit $3)"
    else
        bad "request: $1 identical in both engines (i=$ic n=$nc)"
        echo "--- interp err"; cat "$TMP/rq_e_i.err" 2>/dev/null
        echo "--- native err"; cat "$TMP/rq_e_n.err" 2>/dev/null
    fi
}
cat > "$TMP/req_unreach.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    let r := request_get("http://127.0.0.1:29997/nope");
    prt_("{}", r.status_code);
  }
}
EOF
request_err "unreachable URL" "$TMP/req_unreach.ro" 8 "error[network]: request to 'http://127.0.0.1:29997/nope' failed:"
cat > "$TMP/req_nohdr.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    let r := request_get("http://127.0.0.1:18241/hdr");
    prt_("{}", r.header("X-Absent"));
  }
}
EOF
request_err "missing header" "$TMP/req_nohdr.ro" 5 "error[range]: response has no header 'X-Absent'"
cat > "$TMP/req_badjson.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    let r := request_get("http://127.0.0.1:18241/hdr");
    let d := r.json();
    prt_("{}", d);
  }
}
EOF
request_err "non-JSON body .json()" "$TMP/req_badjson.ro" 6 "error[parse]: invalid JSON"
cat > "$TMP/req_badsess.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    session_header(9999, "X-A", "b");
    prt_("unreached");
  }
}
EOF
request_err "bogus session handle" "$TMP/req_badsess.ro" 10 "session_header expects a session made by make_session()"
cat > "$TMP/req_negtime.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    request get "http://127.0.0.1:18241/hdr" with timeout -1 as r;
    prt_("{}", r.status_code);
  }
}
EOF
request_err "negative statement timeout" "$TMP/req_negtime.ro" 5 "error[range]: request timeout must not be negative"
cat > "$TMP/req_badmethod.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    let r := request_send("GE T", "http://127.0.0.1:18241/hdr", "");
    prt_("{}", r.status_code);
  }
}
EOF
request_err "invalid method" "$TMP/req_badmethod.ro" 10 "invalid request method"
cat > "$TMP/request_edge.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
build-> code_of(r: response) -> i64 {
    return r.status_code;
  }
}
build-> fetch(url: string) -> response {
    return request_get(url);
  }
}
stack->main() {
    let base := "http://127.0.0.1:18241";
    let typed: response = fetch(base + "/json");
    prt_("typed {} {}", code_of(typed), typed.json().name);
    let rs := [fetch(base + "/json"), fetch(base + "/missing")];
    prt_("arr {} {} {}", rs[1].status_code, rs.len, rs[0] == typed);
    let same := typed;
    prt_("alias {} {}", same.status_code, same == typed);
  }
}
EOF
"$BIN" compile "$TMP/request_edge.ro" -o "$TMP/request_edge.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/request_edge.ro" >"$TMP/rqe_i.out" 2>&1 \
   && timeout 20 "$TMP/request_edge.bin" >"$TMP/rqe_n.out" 2>&1 \
   && diff -q "$TMP/rqe_i.out" "$TMP/rqe_n.out" >/dev/null \
   && grep -qF "typed 200 Ada" "$TMP/rqe_i.out" \
   && grep -qF "arr 404 2 false" "$TMP/rqe_i.out" \
   && grep -qF "alias 200 true" "$TMP/rqe_i.out"; then
    pass "request: response values through functions, arrays, equality and aliasing interp==native"
else
    bad "request: response values through functions/arrays/equality interp==native"
    cat "$TMP/rqe_i.out" "$TMP/rqe_n.out" 2>/dev/null
fi
kill $REQ_SERVER_PID 2>/dev/null || true
cat > "$TMP/req_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let r := request_get("http://127.0.0.1:18241/hdr");
    prt_("{}", r.status_code);
  }
}
EOF
expect_error "request: request_get without import is rejected" "$TMP/req_noimport.ro" \
    "'request_get' needs the request import"
cat > "$TMP/req_noimport_stmt.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    request get "http://127.0.0.1:18241/hdr" as r;
    prt_("{}", r.status_code);
  }
}
EOF
expect_error "request: request statement without import is rejected" "$TMP/req_noimport_stmt.ro" \
    "request statements need the request import"
cat > "$TMP/req_bogusfield.ro" <<'EOF'
rolang::import::<request>
rolang::import::<quickprt>
stack->main() {
    let r := request_get("http://127.0.0.1:18241/hdr");
    prt_("{}", r.bogus);
  }
}
EOF
expect_error "request: unknown response field is rejected" "$TMP/req_bogusfield.ro" \
    "response has no field 'bogus'"

# --- netty import (networking toolkit; pcap fixture made here) --------
cat > "$TMP/make_pcap.py" <<'PYEOF'
import struct, sys
def eth(et): return bytes([0,17,34,51,68,85,102,119,136,153,170,187]) + struct.pack('>H', et)
def ip4(proto, pl): return struct.pack('>BBHHHBBH4s4s', 0x45, 0, 20+len(pl), 0, 0, 64, proto, 0, b'\x0a\x00\x00\x01', b'\x0a\x00\x00\x02') + pl
pkts = [eth(0x0800)+ip4(6, b'\0'*20), eth(0x0800)+ip4(17, b'\0'*8), eth(0x0800)+ip4(1, b'\0'*8),
        eth(0x0806)+b'\0'*28, eth(0x0800)+ip4(6, b'\0'*20)]
ts = [(1000,0),(1000,500000),(1001,0),(1001,250000),(1002,0)]
with open(sys.argv[1], 'wb') as f:
    f.write(struct.pack('<IHHiIII', 0xa1b2c3d4, 2, 4, 0, 0, 65535, 1))
    for (s, us), p in zip(ts, pkts):
        f.write(struct.pack('<IIII', s, us, len(p), len(p))); f.write(p)
PYEOF
python3 "$TMP/make_pcap.py" "$TMP/capture.pcap"
printf 'this is not a pcap\n' > "$TMP/not-a-capture.txt"
cat > "$TMP/netty_main.ro" <<EOF
rolang::import::<netty>
rolang::import::<quickprt>
stack->main() {
    prt_("parse {} {}", parse_ipv4("10.1.2.3"), int_to_ip(167838211));
    prt_("subnet {} {} {}", cidr_network("192.168.1.77/24"), cidr_broadcast("192.168.1.77/24"), cidr_count("192.168.1.77/24"));
    prt_("in {} {} {}", in_subnet("10.1.2.3", "10.0.0.0/8"), in_subnet("11.1.1.1", "10.0.0.0/8"), in_subnet("10.0.0.5", "::/0"));
    prt_("private {} {} {}", ip_is_private("192.168.0.1"), ip_is_private("8.8.8.8"), ip_is_private("::1"));
    prt_("version {} {} {}", ip_version("1.2.3.4"), ip_version("::1"), ip_version("nope"));
    prt_("iface lo {}", network_interfaces().contains("lo") || network_interfaces().contains("lo0"));
    prt_("pcap {} {} {:.1}", capture_packets("$TMP/capture.pcap"), capture_bytes("$TMP/capture.pcap"), capture_duration("$TMP/capture.pcap"));
    prt_("protos {}", capture_protocols("$TMP/capture.pcap"));
    netty resolve "localhost" as addrs;
    netty in subnet "10.0.0.5" inside "10.0.0.0/8" as yes;
    netty inspect capture "$TMP/capture.pcap" as summary;
    prt_("stmt {} {} {}", addrs.contains("127.0.0.1"), yes, summary.len);
  }
}
EOF
"$BIN" compile "$TMP/netty_main.ro" -o "$TMP/netty_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/netty_main.ro" >"$TMP/nt_i.out" 2>&1 \
   && timeout 20 "$TMP/netty_main.bin" >"$TMP/nt_n.out" 2>&1 \
   && diff -q "$TMP/nt_i.out" "$TMP/nt_n.out" >/dev/null \
   && grep -qF "parse 167838211 10.1.2.3" "$TMP/nt_i.out" \
   && grep -qF "subnet 192.168.1.0 192.168.1.255 256" "$TMP/nt_i.out" \
   && grep -qF "in true false false" "$TMP/nt_i.out" \
   && grep -qF "private true false true" "$TMP/nt_i.out" \
   && grep -qF "version 4 6 0" "$TMP/nt_i.out" \
   && grep -qF "iface lo true" "$TMP/nt_i.out" \
   && grep -qF "pcap 5 234 2.0" "$TMP/nt_i.out" \
   && grep -qF "protos [arp 1, icmp 1, tcp 2, udp 1]" "$TMP/nt_i.out" \
   && grep -qF "stmt true true 4" "$TMP/nt_i.out"; then
    pass "netty: interfaces, IP/subnet math, DNS and pcap summaries interp==native"
else
    bad "netty: interfaces, IP/subnet math, DNS and pcap summaries interp==native"
    cat "$TMP/nt_i.out" "$TMP/nt_n.out" 2>/dev/null
fi
netty_err() {
    "$BIN" run "$2" >"$TMP/nt_e_i.out" 2>"$TMP/nt_e_i.err"; local ic=$?
    "$BIN" compile "$2" -o "$TMP/nt_e.bin" >/dev/null 2>&1 || { bad "netty: $1 (compile failed)"; return; }
    timeout 15 "$TMP/nt_e.bin" >"$TMP/nt_e_n.out" 2>"$TMP/nt_e_n.err"; local nc=$?
    if [ "$ic" = "$3" ] && [ "$nc" = "$3" ] \
       && diff -q "$TMP/nt_e_i.out" "$TMP/nt_e_n.out" >/dev/null \
       && diff -q "$TMP/nt_e_i.err" "$TMP/nt_e_n.err" >/dev/null \
       && grep -qF "$4" "$TMP/nt_e_i.err"; then
        pass "netty: $1 is identical in both engines (exit $3)"
    else
        bad "netty: $1 identical in both engines (i=$ic n=$nc)"
        echo "--- interp err"; cat "$TMP/nt_e_i.err" 2>/dev/null
        echo "--- native err"; cat "$TMP/nt_e_n.err" 2>/dev/null
    fi
}
cat > "$TMP/netty_missing_cap.ro" <<'EOF'
rolang::import::<netty>
rolang::import::<quickprt>
stack->main() {
    prt_("{}", capture_packets("/tmp/opencode/netty-nope.pcap"));
  }
}
EOF
netty_err "missing capture" "$TMP/netty_missing_cap.ro" 2 "error[file]: could not read capture"
cat > "$TMP/netty_bad_cap.ro" <<EOF
rolang::import::<netty>
rolang::import::<quickprt>
stack->main() {
    prt_("{}", capture_packets("$TMP/not-a-capture.txt"));
  }
}
EOF
netty_err "not a pcap" "$TMP/netty_bad_cap.ro" 6 "is not a pcap capture"
cat > "$TMP/netty_bad_iface.ro" <<'EOF'
rolang::import::<netty>
rolang::import::<quickprt>
stack->main() {
    prt_("{}", interface_addresses("nope0"));
  }
}
EOF
netty_err "unknown interface" "$TMP/netty_bad_iface.ro" 5 "no network interface named 'nope0'"
cat > "$TMP/netty_bad_resolve.ro" <<'EOF'
rolang::import::<netty>
rolang::import::<quickprt>
stack->main() {
    prt_("{}", resolve("no-such-host.invalid"));
  }
}
EOF
netty_err "unresolvable host" "$TMP/netty_bad_resolve.ro" 8 "error[network]: could not resolve 'no-such-host.invalid'"
cat > "$TMP/netty_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", is_ip("1.2.3.4"));
  }
}
EOF
expect_error "netty: is_ip without import is rejected" "$TMP/netty_noimport.ro" \
    "'is_ip' needs the netty import"
cat > "$TMP/netty_noimport_stmt.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    netty resolve "localhost" as a;
    prt_("{}", a);
  }
}
EOF
expect_error "netty: statement without import is rejected" "$TMP/netty_noimport_stmt.ro" \
    "netty statements need the netty import"

# --- backend import (REST server, probe-driven, both engines) ----------------
cat > "$TMP/backend_probe.py" <<'PYEOF'
import socket, sys
port = int(sys.argv[1]); mode = sys.argv[2]
def connect():
    for _ in range(50):
        try: return socket.create_connection(("127.0.0.1", port), timeout=10)
        except OSError: 
            import time; time.sleep(0.1)
    raise RuntimeError("server did not start")
def req(raw):
    s = connect(); s.sendall(raw); data = b""
    try:
        while True:
            if b"\r\n\r\n" in data:
                head, body = data.split(b"\r\n\r\n", 1)
                cl = None
                for ln in head.decode("latin1").split("\r\n")[1:]:
                    if ln.lower().startswith("content-length:"): cl = int(ln.split(":",1)[1])
                if cl is not None and len(body) >= cl: break
            chunk = s.recv(65536)
            if not chunk: break
            data += chunk
    finally: s.close()
    head, body = data.split(b"\r\n\r\n", 1)
    st = head.decode("latin1").split("\r\n")[0]
    hd = {}
    for ln in head.decode("latin1").split("\r\n")[1:]:
        if ":" in ln:
            k, v = ln.split(":", 1); hd[k.strip().lower()] = v.strip()
    return st, hd, body
def show(label, raw):
    st, hd, body = req(raw)
    print(f"{label}: {st} ct={hd.get('content-type','')} loc={hd.get('location','')} acao={hd.get('access-control-allow-origin','')} body={body.decode()!r}")
if mode == "features":
    show("info_q", b"GET /info?q=hi HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    show("info_noq", b"GET /info HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    show("chunk", b"POST /chunk-echo HTTP/1.1\r\nHost: x\r\nTransfer-Encoding: chunked\r\nConnection: close\r\n\r\n10\r\nchunked-body-123\r\n0\r\n\r\n")
    show("static", b"GET /static/hello.txt HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    show("traversal", b"GET /static/../secret.txt HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    show("missing", b"GET /nope HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    show("options", b"OPTIONS /info HTTP/1.1\r\nHost: x\r\nOrigin: http://x.test\r\nAccess-Control-Request-Method: GET\r\nConnection: close\r\n\r\n")
    show("health", b"GET /health HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
elif mode == "api":
    show("no_key", b"GET /ping HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    show("wrong_key", b"GET /ping HTTP/1.1\r\nHost: x\r\nX-API-Key: nope\r\nConnection: close\r\n\r\n")
    show("good_key", b"GET /ping HTTP/1.1\r\nHost: x\r\nX-API-Key: s3cr3t\r\nConnection: close\r\n\r\n")
elif mode == "rate":
    for i in range(3):
        show(f"ping{i+1}", b"GET /ping HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    show("big", b"POST /ping HTTP/1.1\r\nHost: x\r\nContent-Length: 10\r\nConnection: close\r\n\r\n0123456789")
PYEOF
mkdir -p "$TMP/backend_public"
printf 'hello-static\n' > "$TMP/backend_public/hello.txt"
printf 'TOPSECRET\n' > "$TMP/secret.txt"
cat > "$TMP/backend_features.ro" <<EOF
rolang::import::<backend>
rolang::import::<json>
rolang::import::<quickprt>
build-> missing() -> void {
    reply_error(404, "gone fishing");
  }
}
build-> info() -> void {
    reply_json(200, json { "method": request_method(), "path": request_path(), "q": request_query_or("q", "none"), "ip": request_ip() });
  }
}
build-> chunk_echo() -> void {
    reply_text(200, request_body());
  }
}
stack->main() {
    let app = create_backend();
    add_health_check(app);
    on_get(app, "/info", info);
    on_post(app, "/chunk-echo", chunk_echo);
    on_not_found(app, missing);
    serve_files(app, "/static", "$TMP/backend_public");
    allow_any_origin(app);
    serve_requests(app, 18083, 8);
    prt_("features done");
  }
}
EOF
"$BIN" compile "$TMP/backend_features.ro" -o "$TMP/backend_features.bin" >/dev/null 2>&1
if command -v python3 >/dev/null 2>&1; then
    timeout 30 "$BIN" run "$TMP/backend_features.ro" >"$TMP/be_i_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_probe.py" 18083 features >"$TMP/be_i.out" 2>&1; BE_PRC=$?
    wait "$BE_PID" 2>/dev/null
    timeout 30 "$TMP/backend_features.bin" >"$TMP/be_n_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_probe.py" 18083 features >"$TMP/be_n.out" 2>&1; BE_NRC=$?
    wait "$BE_PID" 2>/dev/null
    if [ "$BE_PRC" = 0 ] && [ "$BE_NRC" = 0 ] && diff -q "$TMP/be_i.out" "$TMP/be_n.out" >/dev/null \
       && diff -q "$TMP/be_i_srv.out" "$TMP/be_n_srv.out" >/dev/null \
       && grep -qF '"q":"hi"' "$TMP/be_i.out" && grep -qF '"q":"none"' "$TMP/be_i.out" \
       && grep -qF "chunked-body-123" "$TMP/be_i.out" && grep -qF "hello-static" "$TMP/be_i.out" \
       && grep -qF "gone fishing" "$TMP/be_i.out" && grep -qF "acao=*" "$TMP/be_i.out" \
       && grep -qF '{"status":"ok"}' "$TMP/be_i.out" && ! grep -qF "TOPSECRET" "$TMP/be_i.out"; then
        pass "backend: params/query/chunked/static/CORS/404/health interp==native"
    else
        bad "backend: features probe interp==native (i=$BE_PRC n=$BE_NRC)"
        cat "$TMP/be_i.out" "$TMP/be_n.out" "$TMP/be_i_srv.out" "$TMP/be_n_srv.out" 2>/dev/null
    fi
else
    pass "backend: features probe interp==native (skipped: no python3)"
fi
cat > "$TMP/backend_api.ro" <<'EOF'
rolang::import::<backend>
rolang::import::<quickprt>
build-> ping() -> void {
    reply_text(200, "pong");
  }
}
stack->main() {
    let app = create_backend();
    on_get(app, "/ping", ping);
    require_api_key(app, "s3cr3t");
    serve_requests(app, 18084, 3);
  }
}
EOF
"$BIN" compile "$TMP/backend_api.ro" -o "$TMP/backend_api.bin" >/dev/null 2>&1
if command -v python3 >/dev/null 2>&1; then
    timeout 30 "$BIN" run "$TMP/backend_api.ro" >"$TMP/bea_i_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_probe.py" 18084 api >"$TMP/bea_i.out" 2>&1; BE_PRC=$?
    wait "$BE_PID" 2>/dev/null
    timeout 30 "$TMP/backend_api.bin" >"$TMP/bea_n_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_probe.py" 18084 api >"$TMP/bea_n.out" 2>&1; BE_NRC=$?
    wait "$BE_PID" 2>/dev/null
    if [ "$BE_PRC" = 0 ] && [ "$BE_NRC" = 0 ] && diff -q "$TMP/bea_i.out" "$TMP/bea_n.out" >/dev/null \
       && grep -qF "no_key: HTTP/1.1 401" "$TMP/bea_i.out" \
       && grep -qF "wrong_key: HTTP/1.1 401" "$TMP/bea_i.out" \
       && grep -qF "good_key: HTTP/1.1 200" "$TMP/bea_i.out"; then
        pass "backend: require_api_key gates requests in both engines"
    else
        bad "backend: require_api_key interp==native (i=$BE_PRC n=$BE_NRC)"
        cat "$TMP/bea_i.out" "$TMP/bea_n.out" 2>/dev/null
    fi
else
    pass "backend: require_api_key gates requests (skipped: no python3)"
fi
cat > "$TMP/backend_rate.ro" <<'EOF'
rolang::import::<backend>
rolang::import::<quickprt>
build-> ping() -> void {
    reply_text(200, "pong");
  }
}
stack->main() {
    let app = create_backend();
    on_get(app, "/ping", ping);
    limit_requests(app, 2);
    limit_body(app, 8);
    serve_requests(app, 18085, 4);
  }
}
EOF
"$BIN" compile "$TMP/backend_rate.ro" -o "$TMP/backend_rate.bin" >/dev/null 2>&1
if command -v python3 >/dev/null 2>&1; then
    timeout 30 "$BIN" run "$TMP/backend_rate.ro" >"$TMP/ber_i_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_probe.py" 18085 rate >"$TMP/ber_i.out" 2>&1; BE_PRC=$?
    wait "$BE_PID" 2>/dev/null
    timeout 30 "$TMP/backend_rate.bin" >"$TMP/ber_n_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_probe.py" 18085 rate >"$TMP/ber_n.out" 2>&1; BE_NRC=$?
    wait "$BE_PID" 2>/dev/null
    if [ "$BE_PRC" = 0 ] && [ "$BE_NRC" = 0 ] && diff -q "$TMP/ber_i.out" "$TMP/ber_n.out" >/dev/null \
       && grep -qF "ping3: HTTP/1.1 429" "$TMP/ber_i.out" \
       && grep -qF "big: HTTP/1.1 413" "$TMP/ber_i.out"; then
        pass "backend: limit_requests (429) and limit_body (413) in both engines"
    else
        bad "backend: rate/body limits interp==native (i=$BE_PRC n=$BE_NRC)"
        cat "$TMP/ber_i.out" "$TMP/ber_n.out" 2>/dev/null
    fi
else
    pass "backend: rate/body limits (skipped: no python3)"
fi
cat > "$TMP/backend_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let app = create_backend();
  }
}
EOF
expect_error "backend: create_backend without import is rejected" "$TMP/backend_noimport.ro" \
    "'create_backend' needs the backend import"
cat > "$TMP/uuid_main.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<uuid>
stack->main() {
    let u := make_uuid();
    let v := make_uuid();
    prt_("shape={} {} {} {} {}", u.len == 36, u[8] == '-' && u[13] == '-' && u[18] == '-' && u[23] == '-', u[14] == '4', u[19] == '8' || u[19] == '9' || u[19] == 'a' || u[19] == 'b', u != v);
  }
}
EOF
"$BIN" compile "$TMP/uuid_main.ro" -o "$TMP/uuid_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/uuid_main.ro" >"$TMP/uu_i.out" 2>&1 \
   && timeout 20 "$TMP/uuid_main.bin" >"$TMP/uu_n.out" 2>&1 \
   && diff -q "$TMP/uu_i.out" "$TMP/uu_n.out" >/dev/null \
   && grep -qF "shape=true true true true true" "$TMP/uu_i.out"; then
    pass "uuid: make_uuid shape (36 chars, dashes, v4, variant, unique)"
else
    bad "uuid: make_uuid shape (36 chars, dashes, v4, variant, unique)"
    cat "$TMP/uu_i.out" "$TMP/uu_n.out" 2>/dev/null
fi
cat > "$TMP/uuid_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", make_uuid());
  }
}
EOF
expect_error "uuid: make_uuid without import is rejected" "$TMP/uuid_noimport.ro" \
    "'make_uuid' needs the uuid import"
cat > "$TMP/match_main.ro" <<'EOF'
rolang::import::<quickprt>
const MAX: i64 = 100;
stack->main() {
    let s := sprint("n={} s={} f={:.2} hex={:#x}", 42, "hi", 3.14159, 255);
    prt_("sprint={}", s);
    match 2 {
        1 => {
            prt_("one");
          }
        }
        2 => {
            prt_("two");
          }
        }
        _ => {
            prt_("other");
          }
        }
      }
    }
    match "go" {
        "stop" => {
            prt_("stop");
          }
        }
        word => {
            prt_("word={}", word);
          }
        }
      }
    }
    prt_("max={}", MAX);
  }
}
EOF
"$BIN" compile "$TMP/match_main.ro" -o "$TMP/match_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/match_main.ro" >"$TMP/mt_i.out" 2>&1 \
   && timeout 20 "$TMP/match_main.bin" >"$TMP/mt_n.out" 2>&1 \
   && diff -q "$TMP/mt_i.out" "$TMP/mt_n.out" >/dev/null \
   && grep -qF "sprint=n=42 s=hi f=3.14 hex=0xff" "$TMP/mt_i.out" \
   && grep -qF "word=go" "$TMP/mt_i.out" \
   && grep -qF "max=100" "$TMP/mt_i.out"; then
    pass "match/sprint/const: sprint format, literal+binding arms, const interp==native"
else
    bad "match/sprint/const: sprint format, literal+binding arms, const interp==native"
    cat "$TMP/mt_i.out" "$TMP/mt_n.out" 2>/dev/null
fi
cat > "$TMP/gostmt_main.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<thread/multiproc/asyncio>
shared total = 0;
make event done;
build-> bump() -> i64 {
    lock guard;
    increase total by 5;
    unlock guard;
    signal done;
    return 0;
  }
}
make lock guard;
stack->main() {
    go bump();
    wait for signal done;
    read total as cur;
    prt_("total={}", cur);
  }
}
EOF
"$BIN" compile "$TMP/gostmt_main.ro" -o "$TMP/gostmt_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/gostmt_main.ro" >"$TMP/gow_i.out" 2>&1 \
   && timeout 20 "$TMP/gostmt_main.bin" >"$TMP/gow_n.out" 2>&1 \
   && diff -q "$TMP/gow_i.out" "$TMP/gow_n.out" >/dev/null \
   && grep -qF "total=5" "$TMP/gow_i.out"; then
    pass "concurrency: go statement (fire-and-forget) interp==native"
else
    bad "concurrency: go statement (fire-and-forget) interp==native"
    cat "$TMP/gow_i.out" "$TMP/gow_n.out" 2>/dev/null
fi
cat > "$TMP/map_main.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<map>
stack->main() {
    let m := make_map();
    prt_("new={} len={}", map_put(m, "a", 41), map_len(m));
    map_put(m, "a", 42);
    map_put(m, "b", "text");
    let n: i64 = map_get(m, "a");
    let s: string = map_get(m, "b");
    prt_("get a={} b={} or={} has={} len={}", n, map_get(m, "b"), map_get_or(m, "zz", -1), map_has(m, "b"), map_len(m));
    prt_("keys={}", map_keys(m));
    prt_("del={} has={}", map_delete(m, "a"), map_has(m, "a"));
  }
}
EOF
"$BIN" compile "$TMP/map_main.ro" -o "$TMP/map_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/map_main.ro" >"$TMP/mp_i.out" 2>&1 \
   && timeout 20 "$TMP/map_main.bin" >"$TMP/mp_n.out" 2>&1 \
   && diff -q "$TMP/mp_i.out" "$TMP/mp_n.out" >/dev/null \
   && grep -qF "get a=42 b=text or=-1 has=true len=2" "$TMP/mp_i.out" \
   && grep -qF "keys=[a, b]" "$TMP/mp_i.out"; then
    pass "map: put/get/get_or/has/keys/delete/len interp==native"
else
    bad "map: put/get/get_or/has/keys/delete/len interp==native"
    cat "$TMP/mp_i.out" "$TMP/mp_n.out" 2>/dev/null
fi
cat > "$TMP/map_bad.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<map>
stack->main() {
    let m := make_map();
    prt_("{}", map_get(m, "missing"));
  }
}
EOF
"$BIN" compile "$TMP/map_bad.ro" -o "$TMP/map_bad.bin" >/dev/null 2>&1
"$BIN" run "$TMP/map_bad.ro" >"$TMP/mpb_i.out" 2>"$TMP/mpb_i.err"; brc_i=$?
timeout 20 "$TMP/map_bad.bin" >"$TMP/mpb_n.out" 2>"$TMP/mpb_n.err"; brc_n=$?
if [ "$brc_i" = 5 ] && [ "$brc_n" = 5 ] && diff -q "$TMP/mpb_i.err" "$TMP/mpb_n.err" >/dev/null \
   && grep -qF "error[range]: map key not found" "$TMP/mpb_i.err"; then
    pass "map: missing key is error[range] exit 5 in both engines"
else
    bad "map: missing key is error[range] exit 5 in both engines (i=$brc_i n=$brc_n)"
    cat "$TMP/mpb_i.err" "$TMP/mpb_n.err" 2>/dev/null
fi
cat > "$TMP/map_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let m := make_map();
    prt_("{}", map_len(m));
  }
}
EOF
expect_error "map: make_map without import is rejected" "$TMP/map_noimport.ro" \
    "'make_map' needs the map import"
cat > "$TMP/byte_main.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let s := "héllo";
    let needle := "ll";
    prt_("len={} blen={} at={} find={} findvar={} slice={} lit={}", s.len, s.byte_len(), s.byte_at(1), s.find_byte("l", 0), s.find_byte(needle, 0), s.byte_slice(1, 3), "abc".byte_at(2));
    prt_("miss={} end_at={}", s.find_byte("z", 0), s.byte_len());
  }
}
EOF
"$BIN" compile "$TMP/byte_main.ro" -o "$TMP/byte_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/byte_main.ro" >"$TMP/bm_i.out" 2>&1 \
   && timeout 20 "$TMP/byte_main.bin" >"$TMP/bm_n.out" 2>&1 \
   && diff -q "$TMP/bm_i.out" "$TMP/bm_n.out" >/dev/null \
   && grep -qF "len=5 blen=6 at=195 find=3 findvar=3 slice=" "$TMP/bm_i.out" \
   && grep -qF "miss=-1 end_at=6" "$TMP/bm_i.out"; then
    pass "byte methods: byte_len/byte_at/find_byte/byte_slice interp==native"
else
    bad "byte methods: byte_len/byte_at/find_byte/byte_slice interp==native"
    cat "$TMP/bm_i.out" "$TMP/bm_n.out" 2>/dev/null
fi
cat > "$TMP/byte_bad.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let s := "hello";
    prt_("{}", s.byte_at(99));
  }
}
EOF
"$BIN" compile "$TMP/byte_bad.ro" -o "$TMP/byte_bad.bin" >/dev/null 2>&1
"$BIN" run "$TMP/byte_bad.ro" >"$TMP/bmb_i.out" 2>"$TMP/bmb_i.err"; brc_i=$?
timeout 20 "$TMP/byte_bad.bin" >"$TMP/bmb_n.out" 2>"$TMP/bmb_n.err"; brc_n=$?
cat > "$TMP/byte_bad2.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let s := "hello";
    prt_("{}", s.find_byte("l", 99));
  }
}
EOF
"$BIN" compile "$TMP/byte_bad2.ro" -o "$TMP/byte_bad2.bin" >/dev/null 2>&1
"$BIN" run "$TMP/byte_bad2.ro" >"$TMP/bmb2_i.out" 2>"$TMP/bmb2_i.err"; brc2_i=$?
timeout 20 "$TMP/byte_bad2.bin" >"$TMP/bmb2_n.out" 2>"$TMP/bmb2_n.err"; brc2_n=$?
if [ "$brc_i" = 5 ] && [ "$brc_n" = 5 ] && [ "$brc2_i" = 5 ] && [ "$brc2_n" = 5 ] \
   && diff -q "$TMP/bmb_i.err" "$TMP/bmb_n.err" >/dev/null \
   && diff -q "$TMP/bmb2_i.err" "$TMP/bmb2_n.err" >/dev/null \
   && grep -qF "error[range]: byte index 99 out of bounds for string of length 5 bytes" "$TMP/bmb_i.err" \
   && grep -qF "error[range]: byte index 99 out of bounds for string of length 5 bytes" "$TMP/bmb2_i.err"; then
    pass "byte methods: out-of-range byte_at/find_byte error[range] exit 5 both engines"
else
    bad "byte methods: out-of-range byte_at/find_byte error[range] exit 5 both engines (i=$brc_i n=$brc_n i2=$brc2_i n2=$brc2_n)"
    cat "$TMP/bmb_i.err" "$TMP/bmb_n.err" "$TMP/bmb2_i.err" "$TMP/bmb2_n.err" 2>/dev/null
fi
cat > "$TMP/bitwise_main.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let a: i64 = 12;
    let b: i64 = 10;
    prt_("and={} or={} xor={} not={} shl={} shr={}", a & b, a | b, a ^ b, ~a, a << 2, a >> 2);
    prt_("prec={} {} {} {}", 1 + 2 << 2, 8 >> 1 + 1, (5 & 3) == 1, 1 | 2 & 3);
    let mut x: i64 = 12;
    x &= 10;
    x |= 3;
    x ^= 5;
    prt_("x={}", x);
    let u: u64 = 18446744073709551615;
    prt_("uand={} ushr={} notu={}", u & 255, u >> 60, ~u);
    let s: i64 = -16;
    prt_("sar={} shl64={} shlneg={}", s >> 2, 1 << 64, 255 << -1);
    let small: i8 = 12;
    prt_("narrow={}", small & 10);
  }
}
EOF
"$BIN" compile "$TMP/bitwise_main.ro" -o "$TMP/bitwise_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/bitwise_main.ro" >"$TMP/bw_i.out" 2>&1 \
   && timeout 20 "$TMP/bitwise_main.bin" >"$TMP/bw_n.out" 2>&1 \
   && diff -q "$TMP/bw_i.out" "$TMP/bw_n.out" >/dev/null \
   && grep -qF "and=8 or=14 xor=6 not=-13 shl=48 shr=3" "$TMP/bw_i.out" \
   && grep -qF "prec=12 2 true 3" "$TMP/bw_i.out" \
   && grep -qF "x=14" "$TMP/bw_i.out" \
   && grep -qF "sar=-4 shl64=1 shlneg=-9223372036854775808" "$TMP/bw_i.out"; then
    pass "bitwise: & | ^ ~ << >>, precedence, compounds, narrow/u64 interp==native"
else
    bad "bitwise: & | ^ ~ << >>, precedence, compounds, narrow/u64 interp==native"
    cat "$TMP/bw_i.out" "$TMP/bw_n.out" 2>/dev/null
fi
cat > "$TMP/bitwise_bad.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let f: f64 = 1.5;
    prt_("{}", f & 1);
  }
}
EOF
"$BIN" run "$TMP/bitwise_bad.ro" >"$TMP/bwb_i.out" 2>"$TMP/bwb_i.err"; brc_i=$?
"$BIN" compile "$TMP/bitwise_bad.ro" -o "$TMP/bitwise_bad.bin" >"$TMP/bwb_n.out" 2>"$TMP/bwb_n.err"; brc_n=$?
if [ "$brc_i" = 4 ] && [ "$brc_n" = 4 ] && diff -q "$TMP/bwb_i.err" "$TMP/bwb_n.err" >/dev/null \
   && grep -qF "error[type]: operator '&' cannot be used on f64 and i64 values" "$TMP/bwb_i.err"; then
    pass "bitwise: float operand is error[type] exit 4 in both engines"
else
    bad "bitwise: float operand is error[type] exit 4 in both engines (i=$brc_i n=$brc_n)"
    cat "$TMP/bwb_i.err" "$TMP/bwb_n.err" 2>/dev/null
fi
cat > "$TMP/math_main.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("sqrt={} pow={} floor={} ceil={}", sqrt(2), pow(2, 10), floor(3.7), ceil(3.2));
    prt_("abs={} absf={} min={} max={} minf={}", abs(-42), abs(-2.5), min(7, 3), max(7, 3), min(2.5, 1.5));
    let big: i64 = -9223372036854775807;
    prt_("absbig={}", abs(big));
    prt_("mixed={} sqrtint={}", max(1.5, 2), sqrt(16));
  }
}
EOF
"$BIN" compile "$TMP/math_main.ro" -o "$TMP/math_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/math_main.ro" >"$TMP/mm_i.out" 2>&1 \
   && timeout 20 "$TMP/math_main.bin" >"$TMP/mm_n.out" 2>&1 \
   && diff -q "$TMP/mm_i.out" "$TMP/mm_n.out" >/dev/null \
   && grep -qF "sqrt=1.4142135623731 pow=1024 floor=3 ceil=4" "$TMP/mm_i.out" \
   && grep -qF "abs=42 absf=2.5 min=3 max=7 minf=1.5" "$TMP/mm_i.out" \
   && grep -qF "mixed=2 sqrtint=4" "$TMP/mm_i.out"; then
    pass "math builtins: sqrt/pow/floor/ceil/abs/min/max interp==native"
else
    bad "math builtins: sqrt/pow/floor/ceil/abs/min/max interp==native"
    cat "$TMP/mm_i.out" "$TMP/mm_n.out" 2>/dev/null
fi
cat > "$TMP/sort_main.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let mut xs: [i64] = [5, 2, 9, 1, 7, 2];
    xs.sort();
    prt_("sorted={}", xs);
    xs.reverse();
    prt_("rev={}", xs);
    prt_("has={} {} {}", xs.contains(9), xs.contains(4), xs.contains(2));
    let mut ss: [string] = ["pear", "apple", "kiwi"];
    ss.sort();
    prt_("strs={}", ss);
    let mut fs: [f64] = [2.5, -1.0, 0.5];
    fs.sort();
    prt_("floats={}", fs);
    prt_("rep={}", "ab".repeat(3));
  }
}
EOF
"$BIN" compile "$TMP/sort_main.ro" -o "$TMP/sort_main.bin" >/dev/null 2>&1
if "$BIN" run "$TMP/sort_main.ro" >"$TMP/so_i.out" 2>&1 \
   && timeout 20 "$TMP/sort_main.bin" >"$TMP/so_n.out" 2>&1 \
   && diff -q "$TMP/so_i.out" "$TMP/so_n.out" >/dev/null \
   && grep -qF "sorted=[1, 2, 2, 5, 7, 9]" "$TMP/so_i.out" \
   && grep -qF "rev=[9, 7, 5, 2, 2, 1]" "$TMP/so_i.out" \
   && grep -qF "strs=[apple, kiwi, pear]" "$TMP/so_i.out" \
   && grep -qF "rep=ababab" "$TMP/so_i.out"; then
    pass "sort/reverse/contains/repeat: int/string/float arrays interp==native"
else
    bad "sort/reverse/contains/repeat: int/string/float arrays interp==native"
    cat "$TMP/so_i.out" "$TMP/so_n.out" 2>/dev/null
fi
cat > "$TMP/sort_bad.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", "ab".repeat(-1));
  }
}
EOF
"$BIN" run "$TMP/sort_bad.ro" >"$TMP/sob_i.out" 2>"$TMP/sob_i.err"; brc_i=$?
"$BIN" compile "$TMP/sort_bad.ro" -o "$TMP/sort_bad.bin" >/dev/null 2>&1
timeout 20 "$TMP/sort_bad.bin" >"$TMP/sob_n.out" 2>"$TMP/sob_n.err"; brc_n=$?
if [ "$brc_i" = 5 ] && [ "$brc_n" = 5 ] && diff -q "$TMP/sob_i.err" "$TMP/sob_n.err" >/dev/null \
   && grep -qF "error[range]: repeat count -1 is negative" "$TMP/sob_i.err"; then
    pass "repeat: negative count is error[range] exit 5 in both engines"
else
    bad "repeat: negative count is error[range] exit 5 in both engines (i=$brc_i n=$brc_n)"
    cat "$TMP/sob_i.err" "$TMP/sob_n.err" 2>/dev/null
fi
cat > "$TMP/sort_immut.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let xs: [i64] = [2, 1];
    xs.sort();
    prt_("{}", xs);
  }
}
EOF
"$BIN" run "$TMP/sort_immut.ro" >"$TMP/soi_i.out" 2>"$TMP/soi_i.err"; brc_i=$?
"$BIN" compile "$TMP/sort_immut.ro" -o "$TMP/sort_immut.bin" >"$TMP/soi_n.out" 2>"$TMP/soi_n.err"; brc_n=$?
if [ "$brc_i" = 1 ] && [ "$brc_n" = 1 ] && diff -q "$TMP/soi_i.err" "$TMP/soi_n.err" >/dev/null \
   && grep -qF "cannot sort immutable variable 'xs'" "$TMP/soi_i.err"; then
    pass "sort: immutable array root is a checker error in both engines"
else
    bad "sort: immutable array root is a checker error in both engines (i=$brc_i n=$brc_n)"
    cat "$TMP/soi_i.err" "$TMP/soi_n.err" 2>/dev/null
fi
cat > "$TMP/sock_noimport.ro" <<'EOF'
stack->main() {
    set_client("127.0.0.1:9000") {
        connect;
      }
    }
  }
}
EOF
expect_error "socket: set_client without import is rejected" "$TMP/sock_noimport.ro" \
    "set_client/set_server blocks need the socket import"
cat > "$TMP/sock_wrongop.ro" <<'EOF'
rolang::import::<socket>
stack->main() {
    set_server("127.0.0.1:9000") {
        connect;
      }
    }
  }
}
EOF
expect_error "socket: connect in a server is rejected" "$TMP/sock_wrongop.ro" \
    "'connect;' is for clients"
cat > "$TMP/sock_host.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", hostname());
  }
}
EOF
expect_error "socket: hostname without import is rejected" "$TMP/sock_host.ro" \
    "'hostname' needs the socket import"
# Connect to a port nobody listens on: identical failure in both engines.
cat > "$TMP/sock_refused.ro" <<'EOF'
rolang::import::<socket>
stack->main() {
    set_client("127.0.0.1:19199") {
        connect;
      }
    }
  }
}
EOF
"$BIN" run "$TMP/sock_refused.ro" >"$TMP/sr_i.out" 2>"$TMP/sr_i.err"; srie=$?
"$BIN" compile "$TMP/sock_refused.ro" -o "$TMP/sock_refused.bin" >/dev/null 2>&1
"$TMP/sock_refused.bin" >"$TMP/sr_n.out" 2>"$TMP/sr_n.err"; srne=$?
if [ "$srie" = 8 ] && [ "$srne" = 8 ] && diff -q "$TMP/sr_i.err" "$TMP/sr_n.err" >/dev/null \
   && grep -q "error\[network\]: could not connect" "$TMP/sr_i.err"; then
    pass "socket: refused connection interp==native (exit 8)"
else
    bad "socket: refused connection parity (interp=$srie native=$srne)"
    cat "$TMP/sr_i.err" "$TMP/sr_n.err" 2>/dev/null
fi

# --- ESP32 mod (rolang::mod::<esp32>) --------------------------------------
cat > "$TMP/esp.ro" <<'EOF'
rolang::mod::<esp32>
rolang::import::<quickprt>
let mut boots: i64 = 0;
stack->main() {
    esp32 {
        pin 2 as output;
        led on pin 2;
        read pin 2 as level;
        prt_("led={}", level);
        set analog pin 34 to 2048;
        read analog pin 34 as raw;
        prt_("analog={}", raw);
        set temperature to 24.5;
        read temperature as temp;
        prt_("temp={}", temp);
        wifi connect "home" "secret";
        wifi status as ws;
        prt_("wifi={}", ws);
        simulate i2c 104 with "pong";
        i2c begin;
        i2c receive from 104 as data;
        prt_("i2c={}", data);
        spi begin;
        spi send "xy";
        spi receive as echoed;
        prt_("spi={}", echoed);
        touch pin 4;
        read touch pin 4 as touched;
        prt_("touch={}", touched);
        serial print "hello from ESP32";
        every 1 milliseconds 2 times {
            prt_("tick");
          }
        }
        boots += 1;
        if boots < 2 {
            restart;
          }
        }
        deep sleep;
        prt_("unreachable");
      }
    }
    prt_("boots={}", boots);
  }
}
EOF
"$BIN" run "$TMP/esp.ro" >"$TMP/esp_i.out" 2>"$TMP/esp_i.err"; eie=$?
"$BIN" compile "$TMP/esp.ro" -o "$TMP/esp.bin" >/dev/null 2>&1
"$TMP/esp.bin" >"$TMP/esp_n.out" 2>"$TMP/esp_n.err"; ene=$?
if [ "$eie" = "$ene" ] && diff -q "$TMP/esp_i.out" "$TMP/esp_n.out" >/dev/null \
   && diff -q "$TMP/esp_i.err" "$TMP/esp_n.err" >/dev/null \
   && grep -q "analog=2048" "$TMP/esp_i.out" \
   && grep -q "boots=2" "$TMP/esp_i.out"; then
    pass "ESP32: simulated device program interp==native (restart + deep sleep)"
else
    bad "ESP32: simulated device parity (interp=$eie native=$ene)"
    diff "$TMP/esp_i.out" "$TMP/esp_n.out" 2>/dev/null | head -10
    cat "$TMP/esp_n.err" 2>/dev/null | head -5
fi
cat > "$TMP/esp_badpin.ro" <<'EOF'
rolang::mod::<esp32>
stack->main() {
    esp32 {
        pin 99 as output;
      }
    }
  }
}
EOF
"$BIN" run "$TMP/esp_badpin.ro" >"$TMP/ebp_i.out" 2>"$TMP/ebp_i.err"; ebie=$?
"$BIN" compile "$TMP/esp_badpin.ro" -o "$TMP/esp_badpin.bin" >/dev/null 2>&1
"$TMP/esp_badpin.bin" >"$TMP/ebp_n.out" 2>"$TMP/ebp_n.err"; ebne=$?
if [ "$ebie" = 5 ] && [ "$ebne" = 5 ] && diff -q "$TMP/ebp_i.err" "$TMP/ebp_n.err" >/dev/null \
   && grep -q "error\[range\]: pin 99 is out of range" "$TMP/ebp_i.err"; then
    pass "ESP32: pin range error interp==native (exit 5)"
else
    bad "ESP32: pin range parity (interp=$ebie native=$ebne)"
    cat "$TMP/ebp_i.err" "$TMP/ebp_n.err" 2>/dev/null
fi
cat > "$TMP/esp_nomad.ro" <<'EOF'
stack->main() {
    esp32 {
        pin 2 as output;
      }
    }
  }
}
EOF
expect_error "ESP32: block without mod is rejected" "$TMP/esp_nomad.ro" \
    "rolang::mod::<esp32>"
cat > "$TMP/esp_duty.ro" <<'EOF'
rolang::mod::<esp32>
stack->main() {
    esp32 {
        pwm pin 4 duty 300;
      }
    }
  }
}
EOF
"$BIN" run "$TMP/esp_duty.ro" >"$TMP/ed_i.out" 2>"$TMP/ed_i.err"; edie=$?
"$BIN" compile "$TMP/esp_duty.ro" -o "$TMP/esp_duty.bin" >/dev/null 2>&1
"$TMP/esp_duty.bin" >"$TMP/ed_n.out" 2>"$TMP/ed_n.err"; edne=$?
if [ "$edie" = 5 ] && [ "$edne" = 5 ] && diff -q "$TMP/ed_i.err" "$TMP/ed_n.err" >/dev/null \
   && grep -q "pwm duty 300 is out of range" "$TMP/ed_i.err"; then
    pass "ESP32: pwm duty range error interp==native (exit 5)"
else
    bad "ESP32: pwm duty parity (interp=$edie native=$edne)"
    cat "$TMP/ed_i.err" "$TMP/ed_n.err" 2>/dev/null
fi

# --- Arduino + Raspberry Pi mods -------------------------------------------
cat > "$TMP/ard.ro" <<'EOF'
rolang::mod::<arduino>
rolang::import::<quickprt>
let mut blinks: i64 = 0;
stack->main() {
    arduino {
        setup {
            pin 13 as output;
            serial begin 9600;
            prt_("setup done");
          }
        }
        loop {
            led on pin 13;
            wait 1 milliseconds;
            led off pin 13;
            set analog A0 to 777;
            read analog A0 as raw;
            serial print raw;
            blinks += 1;
            if blinks >= 2 {
                deep sleep;
              }
            }
          }
        }
      }
    }
    prt_("stopped after {}", blinks);
  }
}
EOF
"$BIN" run "$TMP/ard.ro" >"$TMP/ard_i.out" 2>"$TMP/ard_i.err"; aie=$?
"$BIN" compile "$TMP/ard.ro" -o "$TMP/ard.bin" >/dev/null 2>&1
"$TMP/ard.bin" >"$TMP/ard_n.out" 2>"$TMP/ard_n.err"; ane=$?
if [ "$aie" = "$ane" ] && diff -q "$TMP/ard_i.out" "$TMP/ard_n.out" >/dev/null \
   && grep -q "777" "$TMP/ard_i.out" && grep -q "stopped after 2" "$TMP/ard_i.out"; then
    pass "Arduino: setup/loop sketch interp==native"
else
    bad "Arduino: sketch parity (interp=$aie native=$ane)"
    cat "$TMP/ard_i.out" "$TMP/ard_n.out" "$TMP/ard_n.err" 2>/dev/null | head -12
fi
cat > "$TMP/rpi.ro" <<'EOF'
rolang::mod::<raspberrypi>
rolang::import::<quickprt>
stack->main() {
    raspberrypi {
        pin 17 as output;
        led on pin 17;
        read pin 17 as level;
        prt_("gpio17={}", level);
        read temperature as cpu;
        prt_("cpu={}", cpu);
        camera capture "photo.jpg";
        camera last as shot;
        prt_("shot={}", shot);
        display text "hello pi";
        pwm pin 18 duty 200;
        deep sleep;
      }
    }
    prt_("done");
  }
}
EOF
"$BIN" run "$TMP/rpi.ro" >"$TMP/rpi_i.out" 2>"$TMP/rpi_i.err"; rie=$?
"$BIN" compile "$TMP/rpi.ro" -o "$TMP/rpi.bin" >/dev/null 2>&1
"$TMP/rpi.bin" >"$TMP/rpi_n.out" 2>"$TMP/rpi_n.err"; rne=$?
if [ "$rie" = "$rne" ] && diff -q "$TMP/rpi_i.out" "$TMP/rpi_n.out" >/dev/null \
   && grep -q "cpu=45" "$TMP/rpi_i.out" && grep -q "hello pi" "$TMP/rpi_i.out"; then
    pass "Raspberry Pi: gpio/camera/display interp==native"
else
    bad "Raspberry Pi: parity (interp=$rie native=$rne)"
    cat "$TMP/rpi_i.out" "$TMP/rpi_n.out" "$TMP/rpi_n.err" 2>/dev/null | head -12
fi
cat > "$TMP/rpi_analog.ro" <<'EOF'
rolang::mod::<raspberrypi>
stack->main() {
    raspberrypi {
        read analog pin 34 as raw;
      }
    }
  }
}
EOF
expect_error "Raspberry Pi: analog read is rejected (no ADC pins)" "$TMP/rpi_analog.ro" \
    "raspberrypi has no analog input pins"
cat > "$TMP/ard_touch.ro" <<'EOF'
rolang::mod::<arduino>
stack->main() {
    arduino {
        touch pin 4;
      }
    }
  }
}
EOF
expect_error "Arduino: touch pin is rejected (esp32 only)" "$TMP/ard_touch.ro" \
    "touch pins exist only on esp32"
cat > "$TMP/ard_range.ro" <<'EOF'
rolang::mod::<arduino>
stack->main() {
    arduino {
        pin 25 as output;
      }
    }
  }
}
EOF
"$BIN" run "$TMP/ard_range.ro" >"$TMP/ar_i.out" 2>"$TMP/ar_i.err"; arie=$?
"$BIN" compile "$TMP/ard_range.ro" -o "$TMP/ard_range.bin" >/dev/null 2>&1
"$TMP/ard_range.bin" >"$TMP/ar_n.out" 2>"$TMP/ar_n.err"; arne=$?
if [ "$arie" = 5 ] && [ "$arne" = 5 ] && diff -q "$TMP/ar_i.err" "$TMP/ar_n.err" >/dev/null \
   && grep -q "Arduino pins are 0-19" "$TMP/ar_i.err"; then
    pass "Arduino: pin range error interp==native (exit 5)"
else
    bad "Arduino: pin range parity (interp=$arie native=$arne)"
    cat "$TMP/ar_i.err" "$TMP/ar_n.err" 2>/dev/null
fi
printf 'rolang::mod::<pic>\nstack->main() {}\n' > "$TMP/badmod.ro"
"$BIN" run "$TMP/badmod.ro" >"$TMP/bm.out" 2>"$TMP/bm.err"; bmrc=$?
if [ "$bmrc" != 0 ] && grep -q "unknown mod 'pic'" "$TMP/bm.err" \
   && grep -q "eight mods, esp32, arduino, raspberrypi, code, flipper, colorgirl, web_dev and ninja_crypt" "$TMP/bm.err"; then
    pass "mods: unknown mod is rejected listing esp32/arduino/raspberrypi/code/flipper/colorgirl/web_dev"
else
    bad "mods: unknown mod message"
    cat "$TMP/bm.err" 2>/dev/null
fi

# --- colorgirl mod: ANSI colors/styles (SPEC 10.30) ------------------------
"$BIN" run "$ROOT/examples/colorgirl.ro" >"$TMP/cg.out" 2>"$TMP/cg.err"; cgec=$?
if [ "$cgec" = 0 ] \
   && grep -qF "$(printf '\033[91m')" "$TMP/cg.out" \
   && grep -qF "$(printf '\033[31m')" "$TMP/cg.out" \
   && grep -qF "$(printf '\033[105m')" "$TMP/cg.out" \
   && grep -qF "$(printf '\033[1m')" "$TMP/cg.out" \
   && grep -qF "$(printf '\033[0m')" "$TMP/cg.out"; then
    pass "colorgirl: example emits plain/neon/bg/style/reset codes"
else
    bad "colorgirl example (exit=$cgec)"; cat "$TMP/cg.err" | head -3
fi
if "$BIN" compile "$ROOT/examples/colorgirl.ro" -o "$TMP/cg.bin" >/dev/null 2>&1 \
   && "$TMP/cg.bin" >"$TMP/cg_native.out" 2>/dev/null \
   && diff -q "$TMP/cg.out" "$TMP/cg_native.out" >/dev/null; then
    pass "colorgirl: compiled parity (native == interpreted)"
else
    bad "colorgirl: compiled parity"
fi
cat > "$TMP/cg_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", color_red);
}}
EOF
expect_error "colorgirl color without the mod is rejected" "$TMP/cg_noimport.ro" \
    "is a colorgirl color (add the mod"
cat > "$TMP/cg_badmod.ro" <<'EOF'
rolang::import::<quickprt>
rolang::mod::<colorgirl>
stack->main() {
    prt_("{}", color_red::mod::<bold>);
}}
EOF
expect_error "unknown colorgirl mod is rejected (only neon)" "$TMP/cg_badmod.ro" \
    "unknown colorgirl mod 'bold'"
cat > "$TMP/cg_brightneon.ro" <<'EOF'
rolang::import::<quickprt>
rolang::mod::<colorgirl>
stack->main() {
    prt_("{}", color_bright_red::mod::<neon>);
}}
EOF
expect_error "neon on an already-bright color is rejected" "$TMP/cg_brightneon.ro" \
    "has no neon form"
cat > "$TMP/cg_alias.ro" <<'EOF'
rolang::import::<quickprt>
rolang::mod::<colorgirl>
stack->main() {
    sunny::mod::<neon> = color_yellow::mod::<neon>;
    prt_("{}x{}", sunny, color_reset);
}}
EOF
printf '\033[93mx\033[0m\n' > "$TMP/cg_alias.expected"
expect_run "colorgirl: sunny::mod::<neon> alias definition" "$TMP/cg_alias.ro" "$TMP/cg_alias.expected"

# --- nmap import: command maps (SPEC 10.32) -------------------------------
if command -v nmap >/dev/null 2>&1 && command -v python3 >/dev/null 2>&1; then
NM_PORT=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1]); s.close()')
NM_CLOSED=$(python3 -c 'import socket; s = socket.socket(); s.bind(("127.0.0.1", 0)); print(s.getsockname()[1]); s.close()')
python3 -m http.server "$NM_PORT" --bind 127.0.0.1 >/dev/null 2>&1 &
NMAPPID=$!
sleep 1
cat > "$TMP/nmap1.ro" <<EOF
rolang::import::<nmap>
rolang::import::<quickprt>
stack->main() {
    map_string{"nmap", "-p", "$NM_PORT", "127.0.0.1"};
    nmap = map_string;
    prt_(nmap.output);
}}
EOF
timeout 120 "$BIN" run "$TMP/nmap1.ro" >"$TMP/nm.out" 2>"$TMP/nm.err"; nmrc=$?
if [ "$nmrc" = 0 ] && grep -qF "$NM_PORT/tcp open" "$TMP/nm.out"; then
    pass "nmap: map_string ritual + .output scans an open port (interp)"
else
    bad "nmap ritual (exit=$nmrc)"; head -3 "$TMP/nm.out" "$TMP/nm.err"
fi
if timeout 120 "$BIN" compile "$TMP/nmap1.ro" -o "$TMP/nmap1.bin" >/dev/null 2>&1 \
   && timeout 120 "$TMP/nmap1.bin" >"$TMP/nm2.out" 2>/dev/null \
   && grep -qF "$NM_PORT/tcp open" "$TMP/nm2.out"; then
    pass "nmap: compiled binary scans too"
else
    bad "nmap: compiled binary"
fi
cat > "$TMP/nmap2.ro" <<EOF
rolang::import::<nmap>
rolang::import::<quickprt>
stack->main() {
    nmap = map_string{"nmap", "-sV", "-p", "$NM_PORT", "127.0.0.1"};
    prt_("{}", nmap.output);
}}
EOF
timeout 180 "$BIN" run "$TMP/nmap2.ro" >"$TMP/nm.out" 2>"$TMP/nm.err"; nmrc=$?
if [ "$nmrc" = 0 ] && grep -qE "$NM_PORT/tcp open +http" "$TMP/nm.out"; then
    pass "nmap: -sV service detection over .output"
else
    bad "nmap -sV (exit=$nmrc)"; head -3 "$TMP/nm.out" "$TMP/nm.err"
fi
cat > "$TMP/nmap3.ro" <<EOF
rolang::import::<nmap>
rolang::import::<quickprt>
stack->main() {
    nmap = map_string{"nmap", "-p", "$NM_CLOSED", "127.0.0.1"};
    prt_("{}", nmap.output);
}}
EOF
timeout 120 "$BIN" run "$TMP/nmap3.ro" >"$TMP/nm.out" 2>"$TMP/nm.err"; nmrc=$?
if [ "$nmrc" = 0 ] && grep -qF "$NM_CLOSED/tcp closed" "$TMP/nm.out"; then
    pass "nmap: closed port reported"
else
    bad "nmap closed port (exit=$nmrc)"; head -3 "$TMP/nm.out" "$TMP/nm.err"
fi
cat > "$TMP/nmap4.ro" <<EOF
rolang::import::<nmap>
rolang::import::<quickprt>
stack->main() {
    nmap = map_string{"nmap", "-A", "-p", "$NM_PORT", "127.0.0.1"};
    prt_("{}", nmap.output);
}}
EOF
timeout 300 "$BIN" run "$TMP/nmap4.ro" >"$TMP/nm.out" 2>"$TMP/nm.err"; nmrc=$?
if [ "$nmrc" = 0 ] && grep -qF "$NM_PORT/tcp open" "$TMP/nm.out"; then
    pass "nmap: -A aggressive scan completes"
else
    bad "nmap -A (exit=$nmrc)"; head -3 "$TMP/nm.out" "$TMP/nm.err"
fi
cat > "$TMP/nmap5.ro" <<'EOF'
rolang::import::<nmap>
rolang::import::<quickprt>
stack->main() {
    nmap = map_string{"nmap", "--top-ports", "5", "127.0.0.1"};
    prt_("{}", nmap.output);
}}
EOF
timeout 180 "$BIN" run "$TMP/nmap5.ro" >"$TMP/nm.out" 2>"$TMP/nm.err"; nmrc=$?
if [ "$nmrc" = 0 ] && grep -qF "80/tcp" "$TMP/nm.out"; then
    pass "nmap: --top-ports scan"
else
    bad "nmap --top-ports (exit=$nmrc)"; head -3 "$TMP/nm.out" "$TMP/nm.err"
fi
cat > "$TMP/nmap6.ro" <<'EOF'
rolang::import::<nmap>
rolang::import::<quickprt>
stack->main() {
    nmap = map_string{"definitely_not_a_real_cmd_xyz"};
    prt_("{}", nmap.output);
}}
EOF
timeout 60 "$BIN" run "$TMP/nmap6.ro" >"$TMP/nm.out" 2>"$TMP/nm.err"; nmrc=$?
if [ "$nmrc" = 10 ] && grep -qF "error[state]: could not run" "$TMP/nm.err"; then
    pass "nmap: missing binary is error[state], exit 10"
else
    bad "nmap missing binary (exit=$nmrc)"; cat "$TMP/nm.err"
fi
kill "$NMAPPID" 2>/dev/null
else
    pass "nmap tests (skipped: no nmap/python3)"
fi
cat > "$TMP/nmap_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    nmap = map_string{"nmap", "-p", "80", "127.0.0.1"};
    prt_("{}", nmap.output);
}}
EOF
expect_error "map_string without the nmap import is rejected" "$TMP/nmap_noimport.ro" \
    "needs the nmap import"
cat > "$TMP/nmap_plainmap.ro" <<'EOF'
rolang::import::<nmap>
rolang::import::<quickprt>
rolang::import::<map>
stack->main() {
    let m := make_map();
    prt_("{}", m.output);
}}
EOF
expect_error ".output on a plain map is rejected" "$TMP/nmap_plainmap.ro" \
    "needs a map_string{...} command map"

# --- string compound assignment (+= on var / field / element) -------------
cat > "$TMP/strcat.ro" <<'EOF'
rolang::import::<quickprt>
class C { mut s: string; }
}
stack->main() {
    let mut v := "a";
    v += "b";
    v += "c";
    let c := C("x");
    c.s += "y";
    let mut xs: [string] = ["p"];
    xs[0] += "q";
    prt_("{} {} {}", v, c.s, xs[0]);
  }
}
EOF
printf 'abc xy pq\n' > "$TMP/strcat_expected.txt"
expect_run "string += on var/field/element (interp)" "$TMP/strcat.ro" "$TMP/strcat_expected.txt"
"$BIN" compile "$TMP/strcat.ro" -o "$TMP/strcat.bin" >/dev/null 2>&1
"$TMP/strcat.bin" >"$TMP/strcat_native.out" 2>/dev/null
if diff -q "$TMP/strcat_expected.txt" "$TMP/strcat_native.out" >/dev/null; then
    pass "string += on var/field/element (native)"
else
    bad "string += (native)"
    diff "$TMP/strcat_expected.txt" "$TMP/strcat_native.out" 2>/dev/null | head -5
fi

# --- filesys import ---------------------------------------------------------
cat > "$TMP/fs_main.ro" <<EOF
rolang::import::<filesys>
rolang::import::<quickprt>
stack->main() {
    create_file("$TMP/fsdir/notes.txt");
    write_file("hello");
    write_file_newline(" world");
    write_file_newline("second");
    close_file;
    read_text("$TMP/fsdir/notes.txt") as content;
    prt_("content='{}'", content);
    file_exists("$TMP/fsdir/notes.txt") as ok;
    prt_("exists={}", ok);
    file_size("$TMP/fsdir/notes.txt") as sz;
    prt_("size={}", sz);
    copy_file("$TMP/fsdir/notes.txt", "$TMP/fsdir/copy.txt");
    list_files("$TMP/fsdir") as names;
    prt_("files={}", names);
    move_file("$TMP/fsdir/copy.txt", "$TMP/fsdir/moved.txt");
    delete_file("$TMP/fsdir/moved.txt");
    make_folder("$TMP/fsdir/sub");
    list_files("$TMP/fsdir") as names2;
    prt_("after={}", names2);
    remove_folder("$TMP/fsdir/sub");
  }
}
EOF
rm -rf "$TMP/fsdir"; mkdir -p "$TMP/fsdir"
"$BIN" run "$TMP/fs_main.ro" >"$TMP/fs_i.out" 2>"$TMP/fs_i.err"; fsie=$?
"$BIN" compile "$TMP/fs_main.ro" -o "$TMP/fs_main.bin" >/dev/null 2>&1
rm -rf "$TMP/fsdir"; mkdir -p "$TMP/fsdir"
"$TMP/fs_main.bin" >"$TMP/fs_n.out" 2>"$TMP/fs_n.err"; fsne=$?
if [ "$fsie" = "$fsne" ] && diff -q "$TMP/fs_i.out" "$TMP/fs_n.out" >/dev/null \
   && diff -q "$TMP/fs_i.err" "$TMP/fs_n.err" >/dev/null \
   && grep -q "size=19" "$TMP/fs_i.out" \
   && grep -q "files=\[copy.txt, notes.txt\]" "$TMP/fs_i.out" \
   && grep -q "after=\[notes.txt, sub\]" "$TMP/fs_i.out"; then
    pass "filesys: create/write/read/list/copy/move/delete interp==native"
else
    bad "filesys: parity (interp=$fsie native=$fsne)"
    diff "$TMP/fs_i.out" "$TMP/fs_n.out" 2>/dev/null | head -8
    cat "$TMP/fs_i.err" "$TMP/fs_n.err" 2>/dev/null | head -8
fi
cat > "$TMP/fs_noimport.ro" <<'EOF'
stack->main() {
    create_file("x.txt");
  }
}
EOF
expect_error "filesys: create_file without import is rejected" "$TMP/fs_noimport.ro" \
    "rolang::import::<filesys>"
cat > "$TMP/fs_nowriteopen.ro" <<'EOF'
rolang::import::<filesys>
stack->main() {
    write_file("nope");
  }
}
EOF
"$BIN" run "$TMP/fs_nowriteopen.ro" >"$TMP/fn_i.out" 2>"$TMP/fn_i.err"; fnie=$?
"$BIN" compile "$TMP/fs_nowriteopen.ro" -o "$TMP/fs_nowriteopen.bin" >/dev/null 2>&1
"$TMP/fs_nowriteopen.bin" >"$TMP/fn_n.out" 2>"$TMP/fn_n.err"; fnne=$?
if [ "$fnie" = 10 ] && [ "$fnne" = 10 ] && diff -q "$TMP/fn_i.err" "$TMP/fn_n.err" >/dev/null \
   && grep -q "no file is open" "$TMP/fn_i.err"; then
    pass "filesys: write with nothing open interp==native (exit 10)"
else
    bad "filesys: no-open write parity (interp=$fnie native=$fnne)"
    cat "$TMP/fn_i.err" "$TMP/fn_n.err" 2>/dev/null
fi
cat > "$TMP/fs_missing.ro" <<EOF
rolang::import::<filesys>
rolang::import::<quickprt>
stack->main() {
    read_text("$TMP/fsdir/definitely_missing.txt") as content;
    prt_("never {}", content);
  }
}
EOF
"$BIN" run "$TMP/fs_missing.ro" >"$TMP/fm_i.out" 2>"$TMP/fm_i.err"; fmie=$?
"$BIN" compile "$TMP/fs_missing.ro" -o "$TMP/fs_missing.bin" >/dev/null 2>&1
"$TMP/fs_missing.bin" >"$TMP/fm_n.out" 2>"$TMP/fm_n.err"; fmne=$?
if [ "$fmie" = 2 ] && [ "$fmne" = 2 ] && diff -q "$TMP/fm_i.err" "$TMP/fm_n.err" >/dev/null \
   && grep -q "error\[file\]: could not read file" "$TMP/fm_i.err"; then
    pass "filesys: missing read interp==native (exit 2)"
else
    bad "filesys: missing read parity (interp=$fmie native=$fmne)"
    cat "$TMP/fm_i.err" "$TMP/fm_n.err" 2>/dev/null
fi

# --- AI import (simulated model; real server exercised manually) ----------
cat > "$TMP/ai_main.ro" <<'EOF'
rolang::import::<ai>
rolang::import::<quickprt>
stack->main() {
    status as st;
    prt_("status={}", st);
    set system "Be terse.";
    ask "Say hello in one word" as reply;
    prt_("ask=[{}]", reply);
    stream "Count to three" as tale;
    prt_("");
    prt_("stream len={}", tale.len);
    embed "hello world" as v1;
    embed "hello world" as v2;
    similarity between v1 and v2 as score;
    prt_("dims={} sim={:.4}", v1.len, score);
    forget;
    ask "again" as reply2;
    prt_("again=[{}]", reply2);
  }
}
EOF
ROLANG_AI_SIM=1 "$BIN" run "$TMP/ai_main.ro" >"$TMP/ai_i.out" 2>"$TMP/ai_i.err"; aie=$?
"$BIN" compile "$TMP/ai_main.ro" -o "$TMP/ai_main.bin" >/dev/null 2>&1
ROLANG_AI_SIM=1 "$TMP/ai_main.bin" >"$TMP/ai_n.out" 2>"$TMP/ai_n.err"; ane=$?
if [ "$aie" = "$ane" ] && diff -q "$TMP/ai_i.out" "$TMP/ai_n.out" >/dev/null \
   && grep -q "status=simulated" "$TMP/ai_i.out" \
   && grep -q "sim=1.0000" "$TMP/ai_i.out"; then
    pass "AI: simulated ask/stream/embed/similarity interp==native"
else
    bad "AI: simulated parity (interp=$aie native=$ane)"
    diff "$TMP/ai_i.out" "$TMP/ai_n.out" 2>/dev/null | head -8
    cat "$TMP/ai_i.out" "$TMP/ai_n.err" 2>/dev/null | head -8
fi
cat > "$TMP/ai_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    ask "hi" as reply;
    prt_("{}", reply);
  }
}
EOF
expect_error "AI: ask without import is rejected" "$TMP/ai_noimport.ro" \
    "rolang::import::<ai>"
cat > "$TMP/ai_unreachable.ro" <<'EOF'
rolang::import::<ai>
rolang::import::<quickprt>
stack->main() {
    model "qwen2.5:0.5b" at "http://127.0.0.1:9";
    ask "hello" as reply;
    prt_("never {}", reply);
  }
}
EOF
"$BIN" run "$TMP/ai_unreachable.ro" >"$TMP/au_i.out" 2>"$TMP/au_i.err"; auie=$?
"$BIN" compile "$TMP/ai_unreachable.ro" -o "$TMP/ai_unreachable.bin" >/dev/null 2>&1
"$TMP/ai_unreachable.bin" >"$TMP/au_n.out" 2>"$TMP/au_n.err"; aune=$?
if [ "$auie" = 8 ] && [ "$aune" = 8 ] && diff -q "$TMP/au_i.err" "$TMP/au_n.err" >/dev/null \
   && grep -q "error\[network\]: could not reach the AI server" "$TMP/au_i.err"; then
    pass "AI: unreachable server interp==native (exit 8)"
else
    bad "AI: unreachable parity (interp=$auie native=$aune)"
    cat "$TMP/au_i.err" "$TMP/au_n.err" 2>/dev/null
fi

# --- SQL import -------------------------------------------------------------
cat > "$TMP/sql_main.ro" <<'EOF'
rolang::import::<sql>
rolang::import::<quickprt>
stack->main() {
    open_database(":memory:");
    create table users (id integer primary key, name text, age integer);
    insert into users values (1, "Ada", 36);
    let who := "Bob";
    insert into users (name, age) values (who, 31);
    insert into users (name, age) values ("Cid", 17);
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
EOF
"$BIN" run "$TMP/sql_main.ro" >"$TMP/sql_i.out" 2>"$TMP/sql_i.err"; sqie=$?
"$BIN" compile "$TMP/sql_main.ro" -o "$TMP/sql_main.bin" >/dev/null 2>&1
"$TMP/sql_main.bin" >"$TMP/sql_n.out" 2>"$TMP/sql_n.err"; sqne=$?
if [ "$sqie" = "$sqne" ] && diff -q "$TMP/sql_i.out" "$TMP/sql_n.out" >/dev/null \
   && diff -q "$TMP/sql_i.err" "$TMP/sql_n.err" >/dev/null \
   && grep -q "row Bob 31" "$TMP/sql_i.out" \
   && grep -q "count=2" "$TMP/sql_i.out"; then
    pass "SQL: create/insert/select/update/delete interp==native"
else
    bad "SQL: parity (interp=$sqie native=$sqne)"
    diff "$TMP/sql_i.out" "$TMP/sql_n.out" 2>/dev/null | head -8
    cat "$TMP/sql_n.err" 2>/dev/null | head -5
fi
cat > "$TMP/sql_noimport.ro" <<'EOF'
stack->main() {
    open_database(":memory:");
  }
}
EOF
expect_error "SQL: open_database without import is rejected" "$TMP/sql_noimport.ro" \
    "rolang::import::<sql>"
cat > "$TMP/sql_nodb.ro" <<'EOF'
rolang::import::<sql>
stack->main() {
    create table t (a integer);
  }
}
EOF
"$BIN" run "$TMP/sql_nodb.ro" >"$TMP/sq_i.out" 2>"$TMP/sq_i.err"; sqie2=$?
"$BIN" compile "$TMP/sql_nodb.ro" -o "$TMP/sql_nodb.bin" >/dev/null 2>&1
"$TMP/sql_nodb.bin" >"$TMP/sq_n.out" 2>"$TMP/sq_n.err"; sqne2=$?
if [ "$sqie2" = 10 ] && [ "$sqne2" = 10 ] && diff -q "$TMP/sq_i.err" "$TMP/sq_n.err" >/dev/null \
   && grep -q "no database is open" "$TMP/sq_i.err"; then
    pass "SQL: statement with no database open interp==native (exit 10)"
else
    bad "SQL: no-db parity (interp=$sqie2 native=$sqne2)"
    cat "$TMP/sq_i.err" "$TMP/sq_n.err" 2>/dev/null
fi
cat > "$TMP/sql_badsql.ro" <<'EOF'
rolang::import::<sql>
rolang::import::<quickprt>
stack->main() {
    open_database(":memory:");
    create table t (a integer);
    select a from missing_table {
        prt_("never {}", a);
      }
    }
  }
}
EOF
"$BIN" run "$TMP/sql_badsql.ro" >"$TMP/sb_i.out" 2>"$TMP/sb_i.err"; sbie=$?
"$BIN" compile "$TMP/sql_badsql.ro" -o "$TMP/sql_badsql.bin" >/dev/null 2>&1
"$TMP/sql_badsql.bin" >"$TMP/sb_n.out" 2>"$TMP/sb_n.err"; sbne=$?
if [ "$sbie" = 10 ] && [ "$sbne" = 10 ] && diff -q "$TMP/sb_i.err" "$TMP/sb_n.err" >/dev/null \
   && grep -q "sql error: no such table" "$TMP/sb_i.err"; then
    pass "SQL: bad table interp==native (exit 10)"
else
    bad "SQL: bad sql parity (interp=$sbie native=$sbne)"
    cat "$TMP/sb_i.err" "$TMP/sb_n.err" 2>/dev/null
fi

# --- systemproc import ------------------------------------------------------
cat > "$TMP/sys_main.ro" <<'EOF'
rolang::import::<systemproc>
rolang::import::<quickprt>
stack->main() {
    platform as p;
    machine as m;
    system name as sn;
    arguments as args;
    argument count as na;
    prt_("platform={} machine={} system={} argc={}", p, m, sn, na);
    prt_("args={}", args);
    set environment "ROLANG_TEST_VAR" to "hello-env";
    environment "ROLANG_TEST_VAR" as val;
    prt_("env={}", val);
    environment "ROLANG_TEST_MISSING_XYZ" as miss;
    prt_("missing='{}'", miss);
    join path "/tmp" "sub/file.txt" as joined;
    folder of "/a/b/c.txt" as dir;
    file name of "/a/b/c.txt" as base;
    prt_("joined={} dir={} base={}", joined, dir, base);
    is file "/tmp/opencode/sys1.ro" as isf;
    is folder "/tmp/opencode" as isdir;
    prt_("isfile={} isfolder={}", isf, isdir);
    run command "exit 3" as code;
    prt_("run code={}", code);
    rolang version as rv;
    prt_("rolang={}", rv);
    processor count as cpus;
    process id as pid;
    prt_("cpus>0={} pid>0={}", cpus > 0, pid > 0);
    sleep 1 milliseconds;
    prt_("done");
  }
}
EOF
"$BIN" run "$TMP/sys_main.ro" one two >"$TMP/sys_i.out" 2>"$TMP/sys_i.err"; syie=$?
"$BIN" compile "$TMP/sys_main.ro" -o "$TMP/sys_main.bin" >/dev/null 2>&1
"$TMP/sys_main.bin" one two >"$TMP/sys_n.out" 2>"$TMP/sys_n.err"; syne=$?
if [ "$syie" = "$syne" ] && diff -q "$TMP/sys_i.out" "$TMP/sys_n.out" >/dev/null \
   && diff -q "$TMP/sys_i.err" "$TMP/sys_n.err" >/dev/null \
   && grep -qE "platform=(linux|darwin|macos|windows)" "$TMP/sys_i.out" \
   && grep -q "args=\[one, two\]" "$TMP/sys_i.out" \
   && grep -q "run code=3" "$TMP/sys_i.out"; then
    pass "systemproc: platform/args/env/paths/run interp==native"
else
    bad "systemproc: parity (interp=$syie native=$syne)"
    diff "$TMP/sys_i.out" "$TMP/sys_n.out" 2>/dev/null | head -8
    cat "$TMP/sys_n.err" 2>/dev/null | head -5
fi
cat > "$TMP/sys_exit.ro" <<'EOF'
rolang::import::<systemproc>
stack->main() {
    exit with 7;
  }
}
EOF
"$BIN" run "$TMP/sys_exit.ro" >/dev/null 2>&1; syxe=$?
"$BIN" compile "$TMP/sys_exit.ro" -o "$TMP/sys_exit.bin" >/dev/null 2>&1
"$TMP/sys_exit.bin" >/dev/null 2>&1; syxe2=$?
if [ "$syxe" = 7 ] && [ "$syxe2" = 7 ]; then
    pass "systemproc: exit with 7 in both engines"
else
    bad "systemproc: exit code (interp=$syxe native=$syxe2)"
fi
cat > "$TMP/sys_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    platform as p;
    prt_("{}", p);
  }
}
EOF
expect_error "systemproc: platform without import is rejected" "$TMP/sys_noimport.ro" \
    "rolang::import::<systemproc>"

# --- code mod (foreign blocks) ----------------------------------------------
cat > "$TMP/code_main.ro" <<'EOF'
rolang::mod::<code>
rolang::import::<quickprt>
build-> editor() -> code {
    start_coding("python") {
        x = 41
        print("hello from python", x + 1)
    }
    end_code();
  }
}
stack->main() {
    let src: code = editor();
    prt_("returned {} chars", src.len);
    start_coding("c") {
        #include <stdio.h>
        int main(void) { printf("hello from c %d\n", 41 + 1); return 0; }
    }
    prt_("done");
  }
}
EOF
"$BIN" run "$TMP/code_main.ro" >"$TMP/code_i.out" 2>"$TMP/code_i.err"; cdie=$?
"$BIN" compile "$TMP/code_main.ro" -o "$TMP/code_main.bin" >/dev/null 2>&1
"$TMP/code_main.bin" >"$TMP/code_n.out" 2>"$TMP/code_n.err"; cdne=$?
if [ "$cdie" = "$cdne" ] && diff -q "$TMP/code_i.out" "$TMP/code_n.out" >/dev/null \
   && grep -q "hello from python 42" "$TMP/code_i.out" \
   && grep -q "hello from c 42" "$TMP/code_i.out" \
   && grep -q "returned 41 chars" "$TMP/code_i.out"; then
    pass "code mod: python+c blocks interp==native, end_code returns source"
else
    bad "code mod: parity (interp=$cdie native=$cdne)"
    diff "$TMP/code_i.out" "$TMP/code_n.out" 2>/dev/null | head -8
    cat "$TMP/code_n.err" 2>/dev/null | head -5
fi
cat > "$TMP/code_nomod.ro" <<'EOF'
rolang::import::<quickprt>
build-> f() -> code {
    start_coding("python") {
        print("hi")
    }
    end_code();
  }
}
stack->main() {
    prt_("{}", f());
  }
}
EOF
expect_error "code mod: start_coding without mod is rejected" "$TMP/code_nomod.ro" \
    "rolang::mod::<code>"
cat > "$TMP/code_anylang.ro" <<'EOF'
rolang::mod::<code>
rolang::import::<quickprt>
build-> grab() -> code {
    start_coding("brainfuck") {
        +++++[>++++<-]>.
    }
    end_code();
  }
}
stack->main() {
    let c := grab();
    prt_("captured={} len={}", c.contains("+++++"), c.len > 0);
  }
}
EOF
printf 'captured=true len=true\n' > "$TMP/code_anylang.expected"
expect_run "code mod: any language name is accepted (capture-only without a runner)" \
    "$TMP/code_anylang.ro" "$TMP/code_anylang.expected"

# --- web_dev mod: build_web_page + live preview (SPEC 10.32) ------------------
cat > "$TMP/webdev.expected" <<'EOF'
<!DOCTYPE html>
<html>
<head>
<meta charset="utf-8">
<style>
#title { color: #e07a2f; }
#btn { background: #2f7de0; color: #fff; }
</style>
</head>
<body>
<h1 id="title">Hello from RoLang</h1>
<button id="btn">Click me</button>
<p id="msg">not clicked yet</p>
<script>
document.getElementById("btn").addEventListener("click", () => {
    document.getElementById("msg").textContent = "clicked!";
});
</script>
</body>
</html>
EOF
# prt_ adds its newline after the page's own trailing newline, so the
# stdout form has one extra blank line vs the preview file form.
cp "$TMP/webdev.expected" "$TMP/webdev_stdout.expected"
printf '\n' >> "$TMP/webdev_stdout.expected"
expect_run "web_dev: examples/web_dev.ro prints the bound page" "$ROOT/examples/web_dev.ro" "$TMP/webdev_stdout.expected"
if "$BIN" preview "$ROOT/examples/web_dev.ro" -o "$TMP/webdev.html" >"$TMP/wd_prev.out" 2>"$TMP/wd_prev.err" \
   && diff -q "$TMP/webdev.html" "$TMP/webdev.expected" >/dev/null; then
    pass "web_dev: rolang preview writes the bound page file"
else
    bad "web_dev: preview file"; cat "$TMP/wd_prev.err" 2>/dev/null
fi
if "$BIN" preview "$ROOT/examples/web_dev.ro" --stdout >"$TMP/wd_stdout.out" 2>"$TMP/wd_stdout.err" \
   && diff -q "$TMP/wd_stdout.out" "$TMP/webdev.expected" >/dev/null; then
    pass "web_dev: rolang preview --stdout prints only the page"
else
    bad "web_dev: preview --stdout"; cat "$TMP/wd_stdout.err" 2>/dev/null
fi
# live view: editing the source and re-previewing updates the page (this is
# what RoStudio's Web Dev button does on its debounce while you type).
cp "$ROOT/examples/web_dev.ro" "$TMP/webdev_live.ro"
sed -i.bak 's/Hello from RoLang/Hello live world/' "$TMP/webdev_live.ro" && rm -f "$TMP/webdev_live.ro.bak"
if "$BIN" preview "$TMP/webdev_live.ro" -o "$TMP/webdev_live.html" >/dev/null 2>&1 \
   && grep -qF "<h1 id=\"title\">Hello live world</h1>" "$TMP/webdev_live.html"; then
    pass "web_dev: preview re-run picks up source edits (live view)"
else
    bad "web_dev: live re-preview after edit"
fi
# full-document injection + lexer edge cases (templates, regexes, # rules)
cat > "$TMP/web_edges.ro" <<'EOF'
rolang::mod::<code>
rolang::mod::<web_dev>
rolang::import::<quickprt>
build-> page_html() -> code {
    start_coding("html") {
        <!DOCTYPE html>
        <html>
        <head><title>T</title></head>
        <body>
        <!-- a { brace in a comment -->
        <p id="x">hi</p>
        </body>
        </html>
    }
    end_code();
  }
}
build-> page_css() -> code {
    start_coding("css") {
        #x { color: #fff; }
    }
    end_code();
  }
}
build-> page_js() -> code {
    start_coding("javascript") {
        const s = `template } ${1 + 2}`;
        const re = /}/g;
    }
    end_code();
  }
}
stack->main() {
    prt_("{}", build_web_page(page_html(), page_css(), page_js()));
  }
}
EOF
"$BIN" run "$TMP/web_edges.ro" >"$TMP/wd_edges_i.out" 2>"$TMP/wd_edges_i.err"; wd_ei=$?
"$BIN" compile "$TMP/web_edges.ro" -o "$TMP/web_edges.bin" >/dev/null 2>&1
"$TMP/web_edges.bin" >"$TMP/web_edges_n.out" 2>"$TMP/web_edges_n.err"; wd_en=$?
if [ "$wd_ei" = 0 ] && [ "$wd_ei" = "$wd_en" ] \
   && diff -q "$TMP/wd_edges_i.out" "$TMP/web_edges_n.out" >/dev/null \
   && grep -qF "<style>" "$TMP/wd_edges_i.out" \
   && grep -qF "/}/g" "$TMP/wd_edges_i.out"; then
    pass "web_dev: full-doc injection + template/regex/# lexer edges (interp==native)"
else
    bad "web_dev: edges parity (interp=$wd_ei native=$wd_en)"; cat "$TMP/wd_edges_i.err" 2>/dev/null
fi
# compiled example parity + $ROLANG_WEB_PREVIEW in the native binary
if "$BIN" compile "$ROOT/examples/web_dev.ro" -o "$TMP/webdev.bin" >/dev/null 2>&1 \
   && "$TMP/webdev.bin" >"$TMP/webdev_n.out" 2>/dev/null \
   && diff -q "$TMP/webdev_n.out" "$TMP/webdev_stdout.expected" >/dev/null \
   && ROLANG_WEB_PREVIEW="$TMP/webdev_env.html" "$TMP/webdev.bin" >/dev/null 2>&1 \
   && diff -q "$TMP/webdev_env.html" "$TMP/webdev.expected" >/dev/null; then
    pass "web_dev: compiled parity + ROLANG_WEB_PREVIEW file in native binary"
else
    bad "web_dev: compiled parity/preview env"
fi
cat > "$TMP/wd_codeonly.ro" <<'EOF'
rolang::mod::<code>
rolang::import::<quickprt>
build-> html() -> code {
    start_coding("html") {
        <p>captured</p>
    }
    end_code();
  }
}
stack->main() {
    prt_("got:{}", html());
  }
}
EOF
printf 'got:<p>captured</p>\n\n' > "$TMP/wd_codeonly.expected"
expect_run "web_dev: code mod alone captures html blocks (no execution)" "$TMP/wd_codeonly.ro" "$TMP/wd_codeonly.expected"
cat > "$TMP/wd_noweb.ro" <<'EOF'
rolang::mod::<code>
stack->main() {
    let p := build_web_page("", "", "");
  }
}
EOF
expect_error "web_dev: build_web_page without web_dev mod is rejected" "$TMP/wd_noweb.ro" \
    "rolang::mod::<web_dev>"
cat > "$TMP/wd_nocode.ro" <<'EOF'
rolang::mod::<web_dev>
stack->main() {
    let p := build_web_page("", "", "");
  }
}
EOF
expect_error "web_dev: build_web_page without code mod is rejected" "$TMP/wd_nocode.ro" \
    "rolang::mod::<code>"
cat > "$TMP/wd_webonly.ro" <<'EOF'
rolang::mod::<web_dev>
build-> html() -> code {
    start_coding("html") {
        <p>x</p>
    }
    end_code();
  }
}
stack->main() { }}
EOF
expect_error "web_dev: html block with web_dev but no code mod is rejected" "$TMP/wd_webonly.ro" \
    "rolang::mod::<code>"
cat > "$TMP/wd_badmod.ro" <<'EOF'
rolang::mod::<webdevv>
stack->main() { }}
EOF
expect_error "web_dev: unknown mod lists all eight mods" "$TMP/wd_badmod.ro" \
    "RoLang has eight mods, esp32, arduino, raspberrypi, code, flipper, colorgirl, web_dev and ninja_crypt"
cat > "$TMP/wd_nopage.ro" <<'EOF'
rolang::mod::<code>
rolang::mod::<web_dev>
rolang::import::<quickprt>
stack->main() {
    prt_("hello");
  }
}
EOF
"$BIN" preview "$TMP/wd_nopage.ro" -o "$TMP/wd_nopage.html" >/dev/null 2>"$TMP/wd_nopage.err"; wd_ncode=$?
if [ "$wd_ncode" = 1 ] && grep -qF "did not build a page" "$TMP/wd_nopage.err" && [ ! -e "$TMP/wd_nopage.html" ]; then
    pass "web_dev: preview without build_web_page fails with guidance, no file"
else
    bad "web_dev: preview without a page (exit=$wd_ncode)"; cat "$TMP/wd_nopage.err"
fi

# --- hashit import -----------------------------------------------------------
cat > "$TMP/hash_main.ro" <<'EOF'
rolang::import::<hashit>
rolang::import::<quickprt>
stack->main() {
    hash "sha256" of "hello" as h;
    prt_("sha256={}", h);
    hash "md5" of "hello" as m;
    prt_("md5={}", m);
    start hash "sha256" as acc;
    add to acc "hel";
    add to acc "lo";
    hex of acc as acchex;
    prt_("match={}", acchex == h);
    digest of acc as bytes;
    prt_("bytes len={} first={}", bytes.len, bytes[0]);
    copy hash acc as acc2;
    hex of acc2 as acc2hex;
    prt_("copy={}", acc2hex == acchex);
    derive key from "password" with salt "salt" for 100000 rounds as key;
    prt_("pbkdf2={}", key);
    derive scrypt key from "password" with salt "salt" as skey;
    prt_("scrypt len={}", skey.len);
  }
}
EOF
"$BIN" run "$TMP/hash_main.ro" >"$TMP/hash_i.out" 2>"$TMP/hash_i.err"; hie=$?
"$BIN" compile "$TMP/hash_main.ro" -o "$TMP/hash_main.bin" >/dev/null 2>&1
"$TMP/hash_main.bin" >"$TMP/hash_n.out" 2>"$TMP/hash_n.err"; hne=$?
if [ "$hie" = "$hne" ] && diff -q "$TMP/hash_i.out" "$TMP/hash_n.out" >/dev/null \
   && grep -q "sha256=2cf24dba5fb0a30e26e83b2ac5b9e29e1b161e5c1fa7425e73043362938b9824" "$TMP/hash_i.out" \
   && grep -q "pbkdf2=0394a2ede332c9a13eb82e9b24631604c31df978b4e2f0fbd2c549944f9d79a5" "$TMP/hash_i.out" \
   && grep -q "copy=true" "$TMP/hash_i.out"; then
    pass "hashit: oneshot/incremental/copy/pbkdf2/scrypt interp==native"
else
    bad "hashit: parity (interp=$hie native=$hne)"
    diff "$TMP/hash_i.out" "$TMP/hash_n.out" 2>/dev/null | head -8
    cat "$TMP/hash_n.err" 2>/dev/null | head -5
fi
cat > "$TMP/hash_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    hash "sha256" of "hello" as h;
    prt_("{}", h);
  }
}
EOF
expect_error "hashit: hash without import is rejected" "$TMP/hash_noimport.ro" \
    "rolang::import::<hashit>"
cat > "$TMP/hash_bad.ro" <<'EOF'
rolang::import::<hashit>
stack->main() {
    hash "nope1" of "hello" as h;
  }
}
EOF
"$BIN" run "$TMP/hash_bad.ro" >"$TMP/hb_i.out" 2>"$TMP/hb_i.err"; hbie=$?
"$BIN" compile "$TMP/hash_bad.ro" -o "$TMP/hash_bad.bin" >/dev/null 2>&1
"$TMP/hash_bad.bin" >"$TMP/hb_n.out" 2>"$TMP/hb_n.err"; hbne=$?
if [ "$hbie" = 10 ] && [ "$hbne" = 10 ] && diff -q "$TMP/hb_i.err" "$TMP/hb_n.err" >/dev/null \
   && grep -q "unknown hash algorithm" "$TMP/hb_i.err"; then
    pass "hashit: unknown algorithm interp==native (exit 10)"
else
    bad "hashit: unknown algorithm parity (interp=$hbie native=$hbne)"
    cat "$TMP/hb_i.err" "$TMP/hb_n.err" 2>/dev/null
fi
cat > "$TMP/hash_finished.ro" <<'EOF'
rolang::import::<hashit>
stack->main() {
    start hash "sha256" as acc;
    add to acc "x";
    hex of acc as done;
    add to acc "y";
  }
}
EOF
"$BIN" run "$TMP/hash_finished.ro" >"$TMP/hf_i.out" 2>"$TMP/hf_i.err"; hfie=$?
"$BIN" compile "$TMP/hash_finished.ro" -o "$TMP/hash_finished.bin" >/dev/null 2>&1
"$TMP/hash_finished.bin" >"$TMP/hf_n.out" 2>"$TMP/hf_n.err"; hfne=$?
if [ "$hfie" = 10 ] && [ "$hfne" = 10 ] && diff -q "$TMP/hf_i.err" "$TMP/hf_n.err" >/dev/null \
   && grep -q "hash is already finished" "$TMP/hf_i.err"; then
    pass "hashit: add after finish interp==native (exit 10)"
else
    bad "hashit: finished parity (interp=$hfie native=$hfne)"
    cat "$TMP/hf_i.err" "$TMP/hf_n.err" 2>/dev/null
fi

# --- json import -------------------------------------------------------------
cat > "$TMP/json_main.ro" <<'EOF'
rolang::import::<json>
rolang::import::<quickprt>
stack->main() {
    from json "{\"name\": \"Ada\", \"age\": 36, \"tags\": [\"math\", \"code\"]}" as data;
    let name: string = data.name;
    let age: i64 = data.age;
    let tag: string = data.tags[1];
    prt_("{} {} {} {} {}", name, age, tag, data.tags.len, data.age + 1);
    to json data as text;
    prt_("text={}", text);
    let lit = json {"ok": true, "score": 2.5};
    to pretty json lit as pretty;
    prt_("pretty ok={}", lit.ok);
    write json file "json_out.json" with lit;
    read json file "json_out.json" as loaded;
    let score: f64 = loaded.score;
    prt_("score={}", score);
  }
}
EOF
(cd "$TMP" && "$BIN" run "$TMP/json_main.ro" >"$TMP/json_i.out" 2>"$TMP/json_i.err"); jie=$?
"$BIN" compile "$TMP/json_main.ro" -o "$TMP/json_main.bin" >/dev/null 2>&1
(cd "$TMP" && "$TMP/json_main.bin" >"$TMP/json_n.out" 2>"$TMP/json_n.err"); jne=$?
if [ "$jie" = "$jne" ] && diff -q "$TMP/json_i.out" "$TMP/json_n.out" >/dev/null \
   && grep -q "Ada 36 code 2 37" "$TMP/json_i.out" \
   && grep -q "score=2.5" "$TMP/json_i.out"; then
    pass "json: parse/access/to/pretty/file round trip interp==native"
else
    bad "json: parity (interp=$jie native=$jne)"
    diff "$TMP/json_i.out" "$TMP/json_n.out" 2>/dev/null | head -8
    cat "$TMP/json_n.err" 2>/dev/null | head -5
fi
cat > "$TMP/json_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    from json "{}" as d;
    prt_("x");
  }
}
EOF
expect_error "json: from json without import is rejected" "$TMP/json_noimport.ro" \
    "rolang::import::<json>"
cat > "$TMP/json_parseerr.ro" <<'EOF'
rolang::import::<json>
stack->main() {
    from json "{bad}" as d;
  }
}
EOF
"$BIN" run "$TMP/json_parseerr.ro" >"$TMP/jp_i.out" 2>"$TMP/jp_i.err"; jpie=$?
"$BIN" compile "$TMP/json_parseerr.ro" -o "$TMP/json_parseerr.bin" >/dev/null 2>&1
"$TMP/json_parseerr.bin" >"$TMP/jp_n.out" 2>"$TMP/jp_n.err"; jpne=$?
if [ "$jpie" = 6 ] && [ "$jpne" = 6 ] && diff -q "$TMP/jp_i.err" "$TMP/jp_n.err" >/dev/null \
   && grep -q "error\[parse\]: invalid JSON at position 1" "$TMP/jp_i.err"; then
    pass "json: parse error interp==native (exit 6)"
else
    bad "json: parse error parity (interp=$jpie native=$jpne)"
    cat "$TMP/jp_i.err" "$TMP/jp_n.err" 2>/dev/null
fi
cat > "$TMP/json_missing.ro" <<'EOF'
rolang::import::<json>
stack->main() {
    from json "{}" as d;
    let x: string = d.name;
  }
}
EOF
"$BIN" run "$TMP/json_missing.ro" >"$TMP/jm_i.out" 2>"$TMP/jm_i.err"; jmie=$?
"$BIN" compile "$TMP/json_missing.ro" -o "$TMP/json_missing.bin" >/dev/null 2>&1
"$TMP/json_missing.bin" >"$TMP/jm_n.out" 2>"$TMP/jm_n.err"; jmne=$?
if [ "$jmie" = 5 ] && [ "$jmne" = 5 ] && diff -q "$TMP/jm_i.err" "$TMP/jm_n.err" >/dev/null \
   && grep -q "json object has no key" "$TMP/jm_i.err"; then
    pass "json: missing key interp==native (exit 5)"
else
    bad "json: missing key parity (interp=$jmie native=$jmne)"
    cat "$TMP/jm_i.err" "$TMP/jm_n.err" 2>/dev/null
fi

# --- concurrency import (thread/multiproc/asyncio) ---------------------------
cat > "$TMP/conc_main.ro" <<'EOF'
rolang::import::<thread/multiproc/asyncio>
rolang::import::<quickprt>
shared total = 0;
make lock guard;
make queue jobs;
build-> square(x: i64) -> i64 {
    return x * x;
  }
}
build-> bump(n: i64) -> i64 {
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
stack->main() {
    start thread square(7) as t1;
    result of t1 as a;
    start process square(9) as p1;
    wait for p1 as b;
    start task square(11) as a1;
    await a1 as c;
    gather jobs t1, p1, a1 as all;
    prt_("jobs {} {} {} {}", a, b, c, all);
    run square in parallel process over [1, 2, 3, 4] as squares;
    prt_("parallel={}", squares);
    start thread bump(25) as w1;
    start thread bump(25) as w2;
    wait for w1;
    wait for w2;
    start process bump(10) as wp;
    wait for wp;
    read total as cur;
    prt_("total={}", cur);
    start thread producer(3) as prod;
    wait for prod;
    take from jobs as first;
    size of jobs as left;
    prt_("queue {} left={}", first, left);
    worker count as cpus;
    prt_("cpus={}", cpus > 0);
    start timer square(2) after 1 milliseconds as tm;
    await tm as tv;
    prt_("timer={}", tv);
  }
}
EOF
"$BIN" run "$TMP/conc_main.ro" >"$TMP/conc_i.out" 2>"$TMP/conc_i.err"; cie=$?
"$BIN" compile "$TMP/conc_main.ro" -o "$TMP/conc_main.bin" >/dev/null 2>&1
timeout 60 "$TMP/conc_main.bin" >"$TMP/conc_n.out" 2>"$TMP/conc_n.err"; cne=$?
if [ "$cie" = "$cne" ] && diff -q "$TMP/conc_i.out" "$TMP/conc_n.out" >/dev/null \
   && grep -q "jobs 49 81 121 \[49, 81, 121\]" "$TMP/conc_i.out" \
   && grep -q "parallel=\[1, 4, 9, 16\]" "$TMP/conc_i.out" \
   && grep -q "total=60" "$TMP/conc_i.out" \
   && grep -q "queue 0 left=2" "$TMP/conc_i.out" \
   && grep -q "timer=4" "$TMP/conc_i.out"; then
    pass "concurrency: thread/process/task/gather/parallel/shared/queue/timer interp==native"
else
    bad "concurrency: parity (interp=$cie native=$cne)"
    diff "$TMP/conc_i.out" "$TMP/conc_n.out" 2>/dev/null | head -8
    cat "$TMP/conc_i.err" "$TMP/conc_n.err" 2>/dev/null | head -8
fi
cat > "$TMP/conc_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    start thread f() as j;
    prt_("x");
  }
}
EOF
expect_error "concurrency: start thread without import is rejected" "$TMP/conc_noimport.ro" \
    "rolang::import::<thread/multiproc/asyncio>"
cat > "$TMP/conc_cancel.ro" <<'EOF'
rolang::import::<thread/multiproc/asyncio>
build-> nap() -> i64 {
    sleep for 5000 milliseconds;
    return 99;
  }
}
stack->main() {
    start task nap() as j;
    cancel j;
    result of j as r;
  }
}
EOF
"$BIN" run "$TMP/conc_cancel.ro" >"$TMP/cc_i.out" 2>"$TMP/cc_i.err"; ccie=$?
"$BIN" compile "$TMP/conc_cancel.ro" -o "$TMP/conc_cancel.bin" >/dev/null 2>&1
timeout 30 "$TMP/conc_cancel.bin" >"$TMP/cc_n.out" 2>"$TMP/cc_n.err"; ccne=$?
if [ "$ccie" = 10 ] && [ "$ccne" = 10 ] && diff -q "$TMP/cc_i.err" "$TMP/cc_n.err" >/dev/null \
   && grep -q "task was canceled" "$TMP/cc_i.err"; then
    pass "concurrency: canceled task result interp==native (exit 10)"
else
    bad "concurrency: cancel parity (interp=$ccie native=$ccne)"
    cat "$TMP/cc_i.err" "$TMP/cc_n.err" 2>/dev/null
fi

# --- time import ---------------------------------------------------------------
cat > "$TMP/time_main.ro" <<'EOF'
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
    prt_("{}-{}-{} {}:{}:{} wd={} yd={}", y, mo, d, h, mi, se, wd, yd);
    format time "%Y-%m-%d" from t as text;
    readable time from t as read;
    prt_("fmt={} read={}", text, read);
    parse utc time "%Y-%m-%d %H:%M:%S" from "1970-01-01 00:00:00" as epoch;
    prt_("epoch={}", epoch);
    now as n;
    monotonic as m;
    performance counter as pc;
    now in nanoseconds as ns;
    prt_("clocks={}", n > 0 && m > 0 && pc > 0 && ns > 0);
    sleep for 1 milliseconds;
    sleep for 0.001 seconds;
    prt_("slept");
    timezone offset as tz;
    observes daylight as od;
    prt_("tz={}", tz == tz && od == od);
  }
}
EOF
"$BIN" run "$TMP/time_main.ro" >"$TMP/time_i.out" 2>"$TMP/time_i.err"; tie=$?
"$BIN" compile "$TMP/time_main.ro" -o "$TMP/time_main.bin" >/dev/null 2>&1
"$TMP/time_main.bin" >"$TMP/time_n.out" 2>"$TMP/time_n.err"; tne=$?
if [ "$tie" = "$tne" ] && diff -q "$TMP/time_i.out" "$TMP/time_n.out" >/dev/null \
   && grep -q "wd=0 yd=166" "$TMP/time_i.out" \
   && grep -q "epoch=0" "$TMP/time_i.out" \
   && grep -q "slept" "$TMP/time_i.out"; then
    pass "time: parse/parts/format/clocks/sleep interp==native"
else
    bad "time: parity (interp=$tie native=$tne)"
    diff "$TMP/time_i.out" "$TMP/time_n.out" 2>/dev/null | head -8
    cat "$TMP/time_n.err" 2>/dev/null | head -5
fi
cat > "$TMP/time_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    now as t;
    prt_("x");
  }
}
EOF
expect_error "time: now without import is rejected" "$TMP/time_noimport.ro" \
    "rolang::import::<time>"
cat > "$TMP/time_parseerr.ro" <<'EOF'
rolang::import::<time>
stack->main() {
    parse time "%Y-%m-%d" from "not a date" as t;
  }
}
EOF
"$BIN" run "$TMP/time_parseerr.ro" >"$TMP/tp_i.out" 2>"$TMP/tp_i.err"; tpie=$?
"$BIN" compile "$TMP/time_parseerr.ro" -o "$TMP/time_parseerr.bin" >/dev/null 2>&1
"$TMP/time_parseerr.bin" >"$TMP/tp_n.out" 2>"$TMP/tp_n.err"; tpne=$?
if [ "$tpie" = 6 ] && [ "$tpne" = 6 ] && diff -q "$TMP/tp_i.err" "$TMP/tp_n.err" >/dev/null \
   && grep -q "error\[parse\]: could not parse" "$TMP/tp_i.err"; then
    pass "time: parse error interp==native (exit 6)"
else
    bad "time: parse error parity (interp=$tpie native=$tpne)"
    cat "$TMP/tp_i.err" "$TMP/tp_n.err" 2>/dev/null
fi


# --- flipper mod ---------------------------------------------------------------
cat > "$TMP/flip_wrongdev.ro" <<'EOF'
rolang::mod::<flipper>
stack->main() {
    flipper one {
        listen for subghz signal as sig;
      }
    }
  }
}
EOF
expect_error "flipper: zero-only op inside flipper one is rejected" "$TMP/flip_wrongdev.ro" \
    "only on Flipper Zero"
cat > "$TMP/flip_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    flipper {
        listen for subghz signal as sig;
        prt_("{}", sig);
      }
    }
  }
}
EOF
expect_error "flipper: block without mod is rejected" "$TMP/flip_noimport.ro" \
    "rolang::mod::<flipper>"
cat > "$TMP/flip_acrange.ro" <<'EOF'
rolang::mod::<flipper>
stack->main() {
    flipper {
        control air conditioner at 99 degrees;
      }
    }
  }
}
EOF
"$BIN" run "$TMP/flip_acrange.ro" >"$TMP/fa_i.out" 2>"$TMP/fa_i.err"; faie=$?
"$BIN" compile "$TMP/flip_acrange.ro" -o "$TMP/flip_acrange.bin" >/dev/null 2>&1
"$TMP/flip_acrange.bin" >"$TMP/fa_n.out" 2>"$TMP/fa_n.err"; fane=$?
if [ "$faie" = 5 ] && [ "$fane" = 5 ] && diff -q "$TMP/fa_i.err" "$TMP/fa_n.err" >/dev/null \
   && grep -q "air conditioner temperature 99 is out of range" "$TMP/fa_i.err"; then
    pass "flipper: AC temperature range interp==native (exit 5)"
else
    bad "flipper: AC range parity (interp=$faie native=$fane)"
    cat "$TMP/fa_i.err" "$TMP/fa_n.err" 2>/dev/null
fi
cat > "$TMP/flip_badsig.ro" <<'EOF'
rolang::mod::<flipper>
stack->main() {
    flipper {
        replay subghz signal "bogus";
      }
    }
  }
}
EOF
"$BIN" run "$TMP/flip_badsig.ro" >"$TMP/fb_i.out" 2>"$TMP/fb_i.err"; fbie=$?
"$BIN" compile "$TMP/flip_badsig.ro" -o "$TMP/flip_badsig.bin" >/dev/null 2>&1
"$TMP/flip_badsig.bin" >"$TMP/fb_n.out" 2>"$TMP/fb_n.err"; fbne=$?
if [ "$fbie" = 10 ] && [ "$fbne" = 10 ] && diff -q "$TMP/fb_i.err" "$TMP/fb_n.err" >/dev/null \
   && grep -q "unknown subghz signal" "$TMP/fb_i.err"; then
    pass "flipper: unknown replay signal interp==native (exit 10)"
else
    bad "flipper: replay parity (interp=$fbie native=$fbne)"
    cat "$TMP/fb_i.err" "$TMP/fb_n.err" 2>/dev/null
fi


# --- linux execution (linux import) --------------------------------------
printf 'print("hello from python")\n' > "$TMP/hello.py"
printf '#!/bin/sh\necho hello from sh\n' > "$TMP/hello.sh"
printf '#include <stdio.h>\nint main(void) { puts("hello from c"); return 0; }\n' > "$TMP/hello.c"
cat > "$TMP/lx.ro" <<EOF
rolang::import::<quickprt>
rolang::import::<linux>
stack->main() {
    ex_cmd=["echo", "via cmd"];
    ex_lang({$TMP/hello.py});
    ex_lang=[{$TMP/hello.sh}];
    ex_lang({$TMP/hello.c});
    ex_cmd_&_lang=["echo", "combined", "{$TMP/hello.py}"];
    let bad := ex_cmd(["false"]);
    prt_("rc={}", bad);
  }
}
EOF
cat > "$TMP/lx.expected" <<'EOF'
via cmd
hello from python
hello from sh
hello from c
combined
hello from python
rc=1
EOF
if command -v python3 >/dev/null 2>&1 || command -v python >/dev/null 2>&1; then
    expect_run "linux: ex_cmd/ex_lang/combined (interpreted)" "$TMP/lx.ro" "$TMP/lx.expected"
    if "$BIN" compile "$TMP/lx.ro" -o "$TMP/lx.bin" >/dev/null 2>&1 \
       && "$TMP/lx.bin" >"$TMP/lx.native.out" 2>/dev/null \
       && diff -q "$TMP/lx.expected" "$TMP/lx.native.out" >/dev/null; then
        pass "linux: ex_cmd/ex_lang/combined (compiled parity)"
    else
        bad "linux: ex_cmd/ex_lang/combined (compiled parity)"; cat "$TMP/lx.native.out" 2>/dev/null
    fi
else
    pass "linux: ex_cmd/ex_lang/combined (skipped: no python)"
fi

lx_lang_test() {
    # $1 = tool, $2 = file, $3 = content, $4 = expected line, $5 = label
    if command -v "$1" >/dev/null 2>&1; then
        printf '%s\n' "$3" > "$TMP/$2"
        cat > "$TMP/lx_one.ro" <<EOF
rolang::import::<quickprt>
rolang::import::<linux>
stack->main() { ex_lang({$TMP/$2}); prt_("done"); }}
EOF
        printf '%s\ndone\n' "$4" > "$TMP/lx_one.expected"
        expect_run "linux: $5 (interpreted)" "$TMP/lx_one.ro" "$TMP/lx_one.expected"
        if "$BIN" compile "$TMP/lx_one.ro" -o "$TMP/lx_one.bin" >/dev/null 2>&1 \
           && "$TMP/lx_one.bin" >"$TMP/lx_one.native.out" 2>/dev/null \
           && diff -q "$TMP/lx_one.expected" "$TMP/lx_one.native.out" >/dev/null; then
            pass "linux: $5 (compiled parity)"
        else
            bad "linux: $5 (compiled parity)"; cat "$TMP/lx_one.native.out" 2>/dev/null
        fi
    else
        pass "linux: $5 (skipped: no $1)"
    fi
}
lx_lang_test go hello.go 'package main
import "fmt"
func main() { fmt.Println("hello from go") }' "hello from go" go
lx_lang_test node hello.js 'console.log("hello from js");' "hello from js" js
lx_lang_test ruby hello.rb 'puts "hello from ruby"' "hello from ruby" ruby
lx_lang_test perl hello.pl 'print "hello from perl\n";' "hello from perl" perl
lx_lang_test lua hello.lua 'print("hello from lua")' "hello from lua" lua
lx_lang_test c++ hello.cpp '#include <iostream>
int main() { std::cout << "hello from cpp\n"; return 0; }' "hello from cpp" cpp
lx_lang_test rustc hello.rs 'fn main() { println!("hello from rust"); }' "hello from rust" rust
lx_lang_test php hello.php '<?php echo "hello from php\n";' "hello from php" php

# --- ref-typed variable reassignment (codegen release-old-value) -------
cat > "$TMP/reassign.ro" <<'EOF'
rolang::import::<quickprt>
class P { v: i64; }}
stack->main() {
    let mut p := P(1);
    p = P(2);
    prt_("{}", p.v);
  }
}
EOF
cat > "$TMP/reassign.expected" <<'EOF'
2
EOF
expect_run "ref var reassignment (interpreted)" "$TMP/reassign.ro" "$TMP/reassign.expected"
if "$BIN" compile "$TMP/reassign.ro" -o "$TMP/reassign.bin" >/dev/null 2>&1 \
   && "$TMP/reassign.bin" >"$TMP/reassign.native.out" 2>/dev/null \
   && diff -q "$TMP/reassign.expected" "$TMP/reassign.native.out" >/dev/null; then
    pass "ref var reassignment (compiled parity)"
else
    bad "ref var reassignment parity"; cat "$TMP/reassign.native.out" 2>/dev/null
fi

# --- formatting parity (B12) -----------------------------------------------
cat > "$TMP/fmt.ro" <<'EOF'
rolang::import::<quickprt>
class Pt { x: i64; y: i64; }}
stack->main() {
    let neg := -255;
    let big: u64 = 18446744073709551615;
    let umax: u64 = 0 - 1;
    let small: u32 = 42;
    let pi := 3.14159265;
    let word := "héllo";
    let ch := 'A';
    prt_("w8={:8} zw8={:08} negzw={:08} smallw={:8} smallz={:08}", neg, neg, neg, small, small);
    prt_("big={} bigw={:24} bigz={:24}", big, big, big);
    prt_("hex={:x} HEX={:X} alt={:#x} bin={:b} oct={:o} neghex={:x} negalt={:#x}", 255, 255, 255, 5, 8, neg, neg);
    prt_("bighex={:x} umax={:x} prec={:.20x} negprec={:.5x}", big, umax, umax, neg);
    prt_("radprec={:.4x} radwidth={:8x} radzero={:08x} negz={:08x} negaltz={:#08x}", 255, 255, 255, neg, neg);
    prt_("precint={:.5} precneg={:.5} u64prec={:.5}", 42, neg, small);
    prt_("float={} f2={:.2} f={:f} e={:e} E={:.3E} fw={:10} fzw={:010.2}", pi, pi, pi, pi, pi, pi, pi);
    prt_("strw=[{:8}] strp={:.2} strwp=[{:8.2}] charw=[{:5}] charz={:05} boolw=[{:8}]", word, word, word, ch, ch, true);
    prt_("f32={} f32w={:10.3}", 1.5, 1.5);
    let fs: f32 = 0.1;
    prt_("f32v={} {:.3}", fs, fs);
    prt_("arr={} arrw=[{:10}] obj={}", [1, 2, 3], [1, 2], Pt(3, 4));
  }
}
EOF
cat > "$TMP/fmt.expected" <<'EOF'
w8=    -255 zw8=-0000255 negzw=-0000255 smallw=      42 smallz=00000042
big=9223372036854775807 bigw=     9223372036854775807 bigz=     9223372036854775807
hex=ff HEX=FF alt=0xff bin=101 oct=10 neghex=-ff negalt=-0xff
bighex=7fffffffffffffff umax=ffffffffffffffff prec=0000ffffffffffffffff negprec=-000ff
radprec=00ff radwidth=      ff radzero=000000ff negz=-00000ff negaltz=-0x000ff
precint=00042 precneg=-00255 u64prec=00042
float=3.14159265 f2=3.14 f=3.141593 e=3.141593e+00 E=3.142E+00 fw=3.14159265 fzw=0000003.14
strw=[héllo  ] strp=hé strwp=[hé     ] charw=[A    ] charz=A     boolw=[true    ]
f32=1.5 f32w=     1.500
f32v=0.100000001490116 0.100
arr=[1, 2, 3] arrw=[[1, 2]    ] obj=Pt{x: 3, y: 4}
EOF
expect_run "B12: format matrix (interpreted)" "$TMP/fmt.ro" "$TMP/fmt.expected"
if "$BIN" compile "$TMP/fmt.ro" -o "$TMP/fmt.bin" >/dev/null 2>&1 \
   && "$TMP/fmt.bin" >"$TMP/fmt.native.out" 2>/dev/null \
   && diff -q "$TMP/fmt.expected" "$TMP/fmt.native.out" >/dev/null; then
    pass "B12: format matrix (compiled parity)"
else
    bad "B12: format matrix compiled parity"; cat "$TMP/fmt.native.out" 2>/dev/null
fi

# Format-error parity: interp vs native stdout/stderr/exit must agree
# exactly (compile may reject at check time with the same diagnostic).
fmt_err_parity() {
    local name="$1" file="$2"
    "$BIN" run "$file" >"$TMP/fe_i.out" 2>"$TMP/fe_i.err"; local irc=$?
    rm -f "$TMP/fe.bin"
    if "$BIN" compile "$file" -o "$TMP/fe.bin" >"$TMP/fe_c.out" 2>"$TMP/fe_c.err" && [ -x "$TMP/fe.bin" ]; then
        "$TMP/fe.bin" >"$TMP/fe_n.out" 2>"$TMP/fe_n.err"; local nrc=$?
    else
        local nrc=$?
        cp "$TMP/fe_c.err" "$TMP/fe_n.err"
        cp "$TMP/fe_i.out" "$TMP/fe_n.out"
    fi
    if [ "$irc" = "$nrc" ] && diff -q "$TMP/fe_i.out" "$TMP/fe_n.out" >/dev/null \
       && diff -q "$TMP/fe_i.err" "$TMP/fe_n.err" >/dev/null; then
        pass "$name"
    else
        bad "$name (interp rc=$irc native rc=$nrc)"
        diff "$TMP/fe_i.err" "$TMP/fe_n.err" 2>/dev/null | head -5
    fi
}
cat > "$TMP/fmt_err1.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() { prt_("{:q}", 42); }}
EOF
fmt_err_parity "B12: literal bad spec error parity" "$TMP/fmt_err1.ro"
cat > "$TMP/fmt_err2.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() { prt_("{:x}", "hello"); }}
EOF
fmt_err_parity "B12: literal radix-on-string error parity" "$TMP/fmt_err2.ro"
cat > "$TMP/fmt_err3.ro" <<'EOF'
rolang::import::<quickprt>
build-> show(fmt: string, x: i64) -> void {
    defer prt_(fmt, x);
  }
}
stack->main() {
    show("{:x}", 42);
    show("{:q}", 42);
  }
}
EOF
fmt_err_parity "B12: dynamic deferred bad spec error parity" "$TMP/fmt_err3.ro"

# --- hardening: compile flags, quoting, TMPDIR (C) -------------------------
if "$BIN" compile "$TMP/fmt.ro" -O0 -o "$TMP/fmt_o0.bin" >/dev/null 2>&1 \
   && "$TMP/fmt_o0.bin" >"$TMP/fmt_o0.out" 2>/dev/null \
   && diff -q "$TMP/fmt.expected" "$TMP/fmt_o0.out" >/dev/null; then
    pass "C: compile -O0 parity"
else
    bad "C: compile -O0 parity"
fi
mkdir -p "$TMP/dir with spaces" "$TMP/ctmp"
if TMPDIR="$TMP/ctmp" "$BIN" compile "$TMP/fmt.ro" -Os -g -o "$TMP/dir with spaces/prog" >/dev/null 2>&1 \
   && "$TMP/dir with spaces/prog" >"$TMP/fmt_os.out" 2>/dev/null \
   && diff -q "$TMP/fmt.expected" "$TMP/fmt_os.out" >/dev/null \
   && [ -z "$(ls -A "$TMP/ctmp")" ]; then
    pass "C: compile -Os -g, TMPDIR temp cleanup, quoted paths"
else
    bad "C: compile -Os -g/TMPDIR/quoting"
fi

# --- rolang fmt (D) ----------------------------------------------------------
cat > "$TMP/fmt_in.ro" <<'EOF'
rolang::import::<quickprt>
enum SystemStatus {
Operational,
Warning,
Offline
  }
}
build-> describe(s: string) -> string {
if s == "x{" {
return "brace } in string";
}} else {
return "plain";
  }
}
  }
}
stack->main() {
let s := describe("x{");


prt_("{} // not comment", s);
  }
}
EOF
cat > "$TMP/fmt_expected.ro" <<'EOF'
rolang::import::<quickprt>
enum SystemStatus {
    Operational,
    Warning,
    Offline
}
build-> describe(s: string) -> string {
    if s == "x{" {
        return "brace } in string";
    } else {
        return "plain";
    }
}
stack->main() {
    let s := describe("x{");

    prt_("{} // not comment", s);
}
EOF
"$BIN" fmt --stdout "$TMP/fmt_in.ro" >"$TMP/fmt_got.ro" 2>/dev/null
if diff -q "$TMP/fmt_expected.ro" "$TMP/fmt_got.ro" >/dev/null; then
    pass "D: rolang fmt --stdout re-indents (braces in strings/comments safe)"
else
    bad "D: rolang fmt --stdout"; diff "$TMP/fmt_expected.ro" "$TMP/fmt_got.ro" 2>/dev/null | head -10
fi
if "$BIN" fmt --check "$TMP/fmt_in.ro" >/dev/null 2>&1; then
    bad "D: rolang fmt --check rejects messy file"
else
    pass "D: rolang fmt --check rejects messy file"
fi
cp "$TMP/fmt_in.ro" "$TMP/fmt_rw.ro"
if "$BIN" fmt "$TMP/fmt_rw.ro" >/dev/null 2>&1 \
   && "$BIN" fmt --check "$TMP/fmt_rw.ro" >/dev/null 2>&1 \
   && diff -q "$TMP/fmt_expected.ro" "$TMP/fmt_rw.ro" >/dev/null; then
    pass "D: rolang fmt in-place + idempotent --check"
else
    bad "D: rolang fmt in-place"
fi
cat > "$TMP/fmt_space_in.ro" <<'EOF'
rolang::import::<quickprt>
build->f<T>(xs:[T])->T{return xs[0];}}
struct_placeholder_never
stack->main(){
let x:=1+2*3;
let ok:=x<10&&true||false;
let f:=|v:i64|->i64{return v+1;}};
let arr:=[1,2,3];
prt_("{} {} {} {}",x,ok,f(41),arr[1]);
  }
}
EOF
sed '/struct_placeholder_never/d' "$TMP/fmt_space_in.ro" > "$TMP/fmt_space_in.tmp" && mv "$TMP/fmt_space_in.tmp" "$TMP/fmt_space_in.ro"
cat > "$TMP/fmt_space_expected.ro" <<'EOF'
rolang::import::<quickprt>
build-> f<T>(xs: [T]) -> T { return xs[0]; }
stack->main() {
    let x := 1 + 2 * 3;
    let ok := x < 10 && true || false;
    let f := |v: i64| -> i64 { return v + 1; };
    let arr := [1, 2, 3];
    prt_("{} {} {} {}", x, ok, f(41), arr[1]);
}
EOF
"$BIN" fmt --stdout "$TMP/fmt_space_in.ro" >"$TMP/fmt_space_got.ro" 2>/dev/null
if diff -q "$TMP/fmt_space_expected.ro" "$TMP/fmt_space_got.ro" >/dev/null; then
    pass "D: rolang fmt token spacing normalization"
else
    bad "D: rolang fmt token spacing normalization"; diff "$TMP/fmt_space_expected.ro" "$TMP/fmt_space_got.ro" 2>/dev/null | head -10
fi

cat > "$TMP/fmt_bad.ro" <<'EOF'
enum E {
    A
}
}
}
EOF
if "$BIN" fmt "$TMP/fmt_bad.ro" >/dev/null 2>&1; then
    bad "D: rolang fmt rejects unmatched brace"
elif grep -q "unmatched" "$TMP/fmt_bad.ro" 2>/dev/null; then
    bad "D: rolang fmt rejects unmatched brace"
else
    pass "D: rolang fmt rejects unmatched brace"
fi
if command -v tree-sitter >/dev/null 2>&1; then
    tsfail=0
    for f in "$ROOT"/examples/*.ro; do
        tsout=$(cd "$ROOT/editor/tree-sitter" && timeout 30 tree-sitter parse "$f" 2>/dev/null)
        if [ -z "$tsout" ] || echo "$tsout" | grep -q "(ERROR"; then
            tsfail=1
        fi
    done
    if [ "$tsfail" = "0" ]; then
        pass "D: tree-sitter grammar parses all examples"
    else
        bad "D: tree-sitter grammar parses all examples"
    fi
else
    pass "D: tree-sitter grammar parses all examples (skipped: no CLI)"
fi

# --- REPL (D) ------------------------------------------------------------------
printf '1 + 2\nlet x := 41;\nx + 1\nbuild-> add(a: i64, b: i64) -> i64 { return a + b; }}\nadd(x, 1)\nprt_("hi {}", x)\nlet bad := unknown_var;\nx\n1 / 0\nx + 100\n' \
  | "$BIN" repl >"$TMP/repl.out" 2>"$TMP/repl.err"; repl_rc=$?
cat > "$TMP/repl.expected" <<'EOF'
3
42
42
hi 41
41
141
EOF
if [ "$repl_rc" = "0" ] && diff -q "$TMP/repl.expected" "$TMP/repl.out" >/dev/null \
   && grep -q "undefined variable 'unknown_var'" "$TMP/repl.err" \
   && grep -q "error\[divzero\]" "$TMP/repl.err"; then
    pass "D: REPL persistence, echo, error recovery"
else
    bad "D: REPL persistence/echo/recovery"
    cat "$TMP/repl.out" "$TMP/repl.err" 2>/dev/null
fi
printf 'class Box<T> {\n    mut value: T;\n}}\nbuild->class Box {\n    build-> get(self) -> T { return self.value; }}\n}}\nBox(42).get()\nlet mut count := 0;\nlet inc := || -> i64 { count += 1; return count; }};\ninc()\ninc()\n' \
  | "$BIN" repl >"$TMP/repl2.out" 2>"$TMP/repl2.err"; repl2_rc=$?
cat > "$TMP/repl2.expected" <<'EOF'
42
1
2
EOF
if [ "$repl2_rc" = "0" ] && diff -q "$TMP/repl2.expected" "$TMP/repl2.out" >/dev/null; then
    pass "D: REPL multiline, generics, mutable captures"
else
    bad "D: REPL multiline/generics/captures"
    cat "$TMP/repl2.out" "$TMP/repl2.err" 2>/dev/null
fi

# REPL dot-commands + long lines
printf '.vars\nlet x := 41;\n.vars\n.type x + 1\n.defs\nbuild-> add(a: i64) -> i64 { return a; }}\n.defs\n.clear\n.vars\n' \
  | "$BIN" repl >"$TMP/repl3.out" 2>"$TMP/repl3.err"; repl3_rc=$?
cat > "$TMP/repl3.expected" <<'EOF'
  (no globals)
  x: i64 = 41
i64
functions:
classes:
enums:
interfaces:
functions: add
classes:
enums:
interfaces:
state cleared
  (no globals)
EOF
{ printf 'let s := "%5000s";\n' ""; printf 's.len\n'; } | "$BIN" repl >>"$TMP/repl3.out" 2>>"$TMP/repl3.err"
if [ "$repl3_rc" = "0" ] && diff -q "$TMP/repl3.expected" <(head -n 13 "$TMP/repl3.out") >/dev/null \
   && tail -1 "$TMP/repl3.out" | grep -q "^5000$"; then
    pass "D: REPL .vars/.defs/.type/.clear + long lines"
else
    bad "D: REPL dot-commands/long lines"; cat "$TMP/repl3.out" "$TMP/repl3.err" 2>/dev/null
fi

# --- LSP (D) -------------------------------------------------------------------
if command -v python3 >/dev/null 2>&1; then
python3 - "$BIN" <<'PYEOF'
import subprocess, json, sys
binpath = sys.argv[1]
p = subprocess.Popen([binpath, 'lsp'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
def send(obj):
    body = json.dumps(obj).encode()
    p.stdin.write(b'Content-Length: ' + str(len(body)).encode() + b'\r\n\r\n' + body)
    p.stdin.flush()
def readmsg():
    headers = {}
    while True:
        line = p.stdout.readline()
        if not line: return None
        line = line.strip()
        if not line: break
        k, v = line.decode().split(':', 1); headers[k.strip()] = v.strip()
    return json.loads(p.stdout.read(int(headers['Content-Length'])))
ok = True
send({"jsonrpc":"2.0","id":1,"method":"initialize","params":{}})
m = readmsg()
ok = ok and m is not None and m.get('result', {}).get('serverInfo', {}).get('name') == 'rolang'
send({"jsonrpc":"2.0","method":"initialized","params":{}})
send({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///tmp/t.ro","languageId":"rolang","version":1,"text":"stack->main() { prt_(\"{}\", unknown_var); }}\n"}}})
m = readmsg()
ok = ok and m is not None and len(m['params']['diagnostics']) >= 1 and 'quickprt' in m['params']['diagnostics'][0]['message']
send({"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":"file:///tmp/t.ro","version":2},"contentChanges":[{"text":"rolang::import::<quickprt>\nstack->main() { prt_(\"ok\"); }}\n"}]}})
m = readmsg()
ok = ok and m is not None and m['params']['diagnostics'] == []
# incremental edit: prt_ -> nope on line 1
send({"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":"file:///tmp/t.ro","version":3},"contentChanges":[{"range":{"start":{"line":1,"character":16},"end":{"line":1,"character":20}},"text":"nope"}]}})
m = readmsg()
ok = ok and m is not None and len(m['params']['diagnostics']) == 1 and 'nope' in m['params']['diagnostics'][0]['message']
# second document + hover over the add() call
doc2 = 'build-> add(a: i64, b: i64) -> i64 { return a + b; }}\nstack->main() { prt_("{}", add(1, 2)); }}\n'
send({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///tmp/h.ro","languageId":"rolang","version":1,"text":doc2}}})
m = readmsg()
send({"jsonrpc":"2.0","id":7,"method":"textDocument/hover","params":{"textDocument":{"uri":"file:///tmp/h.ro"},"position":{"line":1,"character":28}}})
m = readmsg()
ok = ok and m is not None and m.get('id') == 7 and 'build-> add' in str(m.get('result', {}).get('contents', {}).get('value', ''))
# multi-diagnostic: errors in two functions plus a top-level stmt
doc3 = 'build-> f(x: i64) -> i64 { return unknown_a; }}\nbuild-> g(y: i64) -> i64 { return unknown_b; }}\nlet z := unknown_c;\n'
send({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":"file:///tmp/m.ro","languageId":"rolang","version":1,"text":doc3}}})
m = readmsg()
msgs = ' '.join(d['message'] for d in m['params']['diagnostics']) if m else ''
ok = ok and m is not None and len(m['params']['diagnostics']) >= 3 and 'unknown_a' in msgs and 'unknown_b' in msgs and 'unknown_c' in msgs
send({"jsonrpc":"2.0","id":9,"method":"shutdown"})
m = readmsg()
ok = ok and m is not None and m.get('id') == 9 and m.get('result') is None
send({"jsonrpc":"2.0","method":"exit"})
rc = p.wait(timeout=10)
ok = ok and rc == 0
print("ok   - D: LSP initialize/diagnostics/shutdown" if ok else "FAIL - D: LSP initialize/diagnostics/shutdown")
sys.exit(0 if ok else 1)
PYEOF
    if [ "$?" = "0" ]; then :; else bad "D: LSP (see above)"; fi
else
    pass "D: LSP initialize/diagnostics/shutdown (skipped: no python3)"
fi

# --- LSP semantic resolution (D) -------------------------------------------
if command -v python3 >/dev/null 2>&1; then
python3 - "$BIN" <<'PYEOF'
import subprocess, json, sys, tempfile, os
binpath = sys.argv[1]
tmp = tempfile.mkdtemp(prefix="rolang-lsp-sem-")
lib = ('pub build-> helper(x: i64, y: i64) -> i64 { return x + y; }}\n'
       'pub let flavor := "vanilla";\n'
       'let secret := 1;\n'
       'build-> lib_main() -> i64 { return secret; }}\n')
main = ('rolang::import::<./lib>\n'
        'rolang::import::<quickprt>\n'
        'let total := 1;\n'
        'build->calc() -> i64 {\n'
        '    let total := 2;\n'
        '    let local_only := 3;\n'
        '    let helper := |x: i64| -> i64 { return x; };\n'
        '    return total + helper(total) + local_only;\n'
        '}\n'
        'build->other() -> i64 {\n'
        '    let other_local := 9;\n'
        '    return total + other_local;\n'
        '}\n'
        'stack->main() { prt_("{} {} {}", total, calc(), helper(1, 2) + helper(3, 4)); }}\n')
open(os.path.join(tmp, "lib.ro"), "w").write(lib)
open(os.path.join(tmp, "main.ro"), "w").write(main)
main_uri = "file://" + os.path.join(tmp, "main.ro")
lib_uri = "file://" + os.path.join(tmp, "lib.ro")
p = subprocess.Popen([binpath, 'lsp'], stdin=subprocess.PIPE, stdout=subprocess.PIPE)
def send(obj):
    body = json.dumps(obj).encode()
    p.stdin.write(b'Content-Length: ' + str(len(body)).encode() + b'\r\n\r\n' + body); p.stdin.flush()
def readmsg():
    headers = {}
    while True:
        line = p.stdout.readline()
        if not line: return None
        line = line.strip()
        if not line: break
        k, v = line.decode().split(':', 1); headers[k.strip()] = v.strip()
    return json.loads(p.stdout.read(int(headers['Content-Length'])))
_next = [10]
def req(method, params):
    _next[0] += 1
    rid = _next[0]
    send({"jsonrpc":"2.0","id":rid,"method":method,"params":params})
    while True:
        m = readmsg()
        if m is None or m.get('id') == rid: return m
def pos_of(text, needle, occurrence=1, skip=0):
    i = -1
    for _ in range(occurrence): i = text.index(needle, i + 1)
    i += skip
    return {"line": text[:i].count('\n'), "character": i - (text.rindex('\n', 0, i) + 1)}
ok = True
def check(cond):
    global ok
    ok = ok and bool(cond)
send({"jsonrpc":"2.0","id":1,"method":"initialize","params":{"rootUri":"file://" + tmp}})
readmsg()
send({"jsonrpc":"2.0","method":"initialized","params":{}})
send({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":lib_uri,"languageId":"rolang","version":1,"text":lib}}})
readmsg()
send({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":main_uri,"languageId":"rolang","version":1,"text":main}}})
readmsg()
def result(method, params):
    r = req(method, params)
    return r.get('result') if r else None
# scope-aware definition (shadowing respected)
res = result("textDocument/definition", {"textDocument":{"uri":main_uri},"position":pos_of(main, "return total", 1, 7)})
check(res and res['uri'] == main_uri and res['range']['start']['line'] == 4)
res = result("textDocument/definition", {"textDocument":{"uri":main_uri},"position":pos_of(main, "return total", 2, 7)})
check(res and res['range']['start']['line'] == 2)
res = result("textDocument/definition", {"textDocument":{"uri":main_uri},"position":pos_of(main, "helper(total)", 1)})
check(res and res['range']['start']['line'] == 6)
# cross-file definition into the pub module declaration
res = result("textDocument/definition", {"textDocument":{"uri":main_uri},"position":pos_of(main, "helper(1, 2)", 1)})
check(res and res['uri'] == lib_uri and res['range']['start']['line'] == 0)
# private (non-pub) module names do not resolve cross-file
main2 = main.replace('calc(), helper(1, 2)', 'calc(), secret + helper(1, 2)')
send({"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":main_uri,"version":2},"contentChanges":[{"text":main2}]}})
readmsg()
res = result("textDocument/definition", {"textDocument":{"uri":main_uri},"position":pos_of(main2, "secret", 1)})
check(res is None)
send({"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":main_uri,"version":3},"contentChanges":[{"text":main}]}})
readmsg()
# scope-aware references: outer total excludes the shadowing inner ones
res = result("textDocument/references", {"textDocument":{"uri":main_uri},"position":pos_of(main, "return total", 2, 7),"context":{"includeDeclaration":True}}) or []
check(sorted(x['range']['start']['line'] for x in res) == [2, 11, 13])
res = result("textDocument/references", {"textDocument":{"uri":main_uri},"position":pos_of(main, "return total", 1, 7),"context":{"includeDeclaration":True}}) or []
check(sorted(x['range']['start']['line'] for x in res) == [4, 7, 7])
# cross-file references: lib decl + both main() uses, local shadow excluded
res = result("textDocument/references", {"textDocument":{"uri":main_uri},"position":pos_of(main, "helper(1, 2)", 1),"context":{"includeDeclaration":True}}) or []
check(len(res) == 3 and any(x['uri'] == lib_uri for x in res))
# completion: in-scope locals and pub imports offered; sibling locals and
# private module names are not
pos = pos_of(main, "return total", 1)
res = result("textDocument/completion", {"textDocument":{"uri":main_uri},"position":{"line":pos['line'],"character":4}}) or []
labels = [x['label'] for x in res]
check("local_only" in labels and "flavor" in labels and "calc" in labels)
check("secret" not in labels and "other_local" not in labels)
# signature help: local lambda shadows the module function
p7 = pos_of(main, "helper(total)", 1)
res = result("textDocument/signatureHelp", {"textDocument":{"uri":main_uri},"position":{"line":p7['line'],"character":p7['character']+11}}) or {}
sig = (res.get('signatures') or [{}])[0]
check("|x: i64|" in sig.get('label', ''))
# signature help: module function, second parameter active
p13 = pos_of(main, "helper(3, 4)", 1)
res = result("textDocument/signatureHelp", {"textDocument":{"uri":main_uri},"position":{"line":p13['line'],"character":p13['character']+10}}) or {}
sig = (res.get('signatures') or [{}])[0]
check("helper(x: i64, y: i64)" in sig.get('label', '') and res.get('activeParameter') == 1)
# prepareRename + rename: cross-file for pub declarations, shadow-safe
res = result("textDocument/prepareRename", {"textDocument":{"uri":main_uri},"position":pos_of(main, "helper(1, 2)", 1)})
check(res is not None)
res = result("textDocument/rename", {"textDocument":{"uri":main_uri},"position":pos_of(main, "helper(1, 2)", 1),"newName":"assist"}) or {}
changes = res.get('changes') or {}
def edit_lines(uri):
    return sorted(e['range']['start']['line'] for e in changes.get(uri, []))
check(edit_lines(lib_uri) == [0] and edit_lines(main_uri) == [13, 13])
check(all(e['newText'] == 'assist' for v in changes.values() for e in v))
res = result("textDocument/rename", {"textDocument":{"uri":main_uri},"position":pos_of(main, "helper(total)", 1),"newName":"aid"}) or {}
changes = res.get('changes') or {}
check(set(changes.keys()) == {main_uri} and edit_lines(main_uri) == [6, 7])
res = result("textDocument/rename", {"textDocument":{"uri":main_uri},"position":pos_of(main, "return total", 1, 7),"newName":"subtotal"}) or {}
changes = res.get('changes') or {}
check(set(changes.keys()) == {main_uri} and edit_lines(main_uri) == [4, 7, 7])
main3 = main.replace('calc(), helper(1, 2)', 'calc(), secret + helper(1, 2)')
send({"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":main_uri,"version":4},"contentChanges":[{"text":main3}]}})
readmsg()
res = result("textDocument/prepareRename", {"textDocument":{"uri":main_uri},"position":pos_of(main3, "secret", 1)})
check(res is None)
res = result("textDocument/rename", {"textDocument":{"uri":main_uri},"position":pos_of(main3, "secret", 1),"newName":"treasure"})
check(res is None)
send({"jsonrpc":"2.0","method":"textDocument/didChange","params":{"textDocument":{"uri":main_uri,"version":5},"contentChanges":[{"text":main}]}})
readmsg()
# signature help: prt_ adds a newline, prt does not (and eprt_ / eprt to stderr)
prt_text = ('rolang::import::<quickprt>\n'
            'stack->main() {\n'
            '    prt_("a");\n'
            '    prt("b");\n'
            '    eprt_("c");\n'
            '    eprt("d");\n'
            '  }\n'
            '}\n')
prt_uri = "file://" + os.path.join(tmp, "prt.ro")
open(os.path.join(tmp, "prt.ro"), "w").write(prt_text)
send({"jsonrpc":"2.0","method":"textDocument/didOpen","params":{"textDocument":{"uri":prt_uri,"languageId":"rolang","version":1,"text":prt_text}}})
readmsg()
for needle, off, want in [('prt_("a")', 5, "prt_("),
                          ('prt("b")', 4, "prt("),
                          ('eprt_("c")', 6, "eprt_("),
                          ('eprt("d")', 5, "eprt(")]:
    pp = pos_of(prt_text, needle)
    res = result("textDocument/signatureHelp", {"textDocument":{"uri":prt_uri},"position":{"line":pp['line'],"character":pp['character']+off}}) or {}
    sig = (res.get('signatures') or [{}])[0]
    label = sig.get('label', '')
    check(label.startswith(want))
    if want.endswith("_("):
        check("with a newline" in label and "without" not in label)
    else:
        check("without a newline" in label)
    if want.startswith("eprt"):
        check("(stderr)" in label)
send({"jsonrpc":"2.0","id":99,"method":"shutdown"})
req("shutdown", {}) if False else None
while True:
    m = readmsg()
    if m is None or m.get('id') == 99: break
send({"jsonrpc":"2.0","method":"exit"})
rc = p.wait(timeout=10)
ok = ok and rc == 0
print("ok   - D: LSP semantic definition/references/completion/signature" if ok else "FAIL - D: LSP semantic definition/references/completion/signature")
sys.exit(0 if ok else 1)
PYEOF
    if [ "$?" = "0" ]; then :; else bad "D: LSP semantic (see above)"; fi
else
    pass "D: LSP semantic (skipped: no python3)"
fi

# --- project infrastructure (E) ----------------------------------------------
"$BIN" new "$TMP/myapp" >/dev/null 2>&1
if [ -f "$TMP/myapp/README.md" ] && [ -f "$TMP/myapp/.gitignore" ] \
   && "$BIN" run "$TMP/myapp" >"$TMP/proj.out" 2>/dev/null \
   && grep -q "hello from lib.ro" "$TMP/proj.out" \
   && (cd "$TMP/myapp" && "$BIN" run >"$TMP/proj2.out" 2>/dev/null) \
   && diff -q "$TMP/proj.out" "$TMP/proj2.out" >/dev/null; then
    pass "E: new scaffold + run project dir / in-dir"
else
    bad "E: new scaffold + run project dir / in-dir"
fi
if "$BIN" check "$TMP/myapp" >/dev/null 2>&1 \
   && "$BIN" compile "$TMP/myapp" -o "$TMP/myapp-bin" >/dev/null 2>&1 \
   && "$TMP/myapp-bin" >"$TMP/proj3.out" 2>/dev/null \
   && diff -q "$TMP/proj.out" "$TMP/proj3.out" >/dev/null; then
    pass "E: check/compile accept project dirs"
else
    bad "E: check/compile accept project dirs"
fi
if "$BIN" build "$TMP/myapp" -o "$TMP/custom.bundle.ro" >/dev/null 2>&1 \
   && "$BIN" run "$TMP/custom.bundle.ro" >"$TMP/proj4.out" 2>/dev/null \
   && diff -q "$TMP/proj.out" "$TMP/proj4.out" >/dev/null \
   && "$BIN" build "$TMP/myapp" --stdout >"$TMP/stdout.bundle.ro" 2>/dev/null \
   && head -1 "$TMP/stdout.bundle.ro" | grep -q "^//!ro" \
   && "$BIN" run "$TMP/stdout.bundle.ro" >"$TMP/proj5.out" 2>/dev/null \
   && diff -q "$TMP/proj.out" "$TMP/proj5.out" >/dev/null; then
    pass "E: build -o and --stdout bundles run"
else
    bad "E: build -o/--stdout"
fi
mkdir -p "$TMP/emptydir"
if "$BIN" run "$TMP/emptydir" >"$TMP/proj6.out" 2>"$TMP/proj6.err"; then
    bad "E: dir without rolang.toml is a clear error"
elif grep -q "no rolang.toml" "$TMP/proj6.err"; then
    pass "E: dir without rolang.toml is a clear error"
else
    bad "E: dir without rolang.toml is a clear error"; cat "$TMP/proj6.err"
fi
if command -v cc >/dev/null 2>&1; then
    if cc -std=c11 -O1 -g -DEM_FORCE_TMPFILE -o "$TMP/rolang-tmpf" "$ROOT/src/rolang.c" -lm 2>/dev/null \
       && "$TMP/rolang-tmpf" compile "$ROOT/examples/hello.ro" -o "$TMP/hello-tmpf" >/dev/null 2>&1 \
       && "$TMP/hello-tmpf" >"$TMP/hello-tmpf.out" 2>/dev/null \
       && diff -q "$TMP/hello.expected" "$TMP/hello-tmpf.out" >/dev/null; then
        pass "E: forced-tmpfile emitter fallback compiles and runs"
    else
        bad "E: forced-tmpfile emitter fallback"
    fi
else
    pass "E: forced-tmpfile emitter fallback (skipped: no cc)"
fi

# --- check mode ------------------------------------------------------------
if "$BIN" check "$ROOT/examples/hello.ro" >/dev/null 2>&1; then
    pass "rolang check accepts hello.ro"
else
    bad "rolang check accepts hello.ro"
fi

# --- init -------------------------------------------------------------------
( cd "$TMP" && "$BIN" init demo >/dev/null 2>&1 && "$BIN" run demo.ro > init_out.txt 2>&1 )
if grep -qF "Hello, world!" "$TMP/init_out.txt" 2>/dev/null; then
    pass "rolang init creates a runnable hello-world"
else
    bad "rolang init creates a runnable hello-world"
    cat "$TMP/init_out.txt" 2>/dev/null
fi

# --- editor files (F) ---------------------------------------------------------
if command -v python3 >/dev/null 2>&1; then
    if python3 - "$ROOT/editor/vscode" <<'PYEOF'
import json, re, sys
base = sys.argv[1]
pkg = json.load(open(f"{base}/package.json"))
grammar = json.load(open(f"{base}/syntaxes/rolang.tmLanguage.json"))
json.load(open(f"{base}/language-configuration.json"))
json.load(open(f"{base}/snippets/rolang.json"))
assert pkg["contributes"]["grammars"][0]["scopeName"] == grammar["scopeName"]
assert grammar["scopeName"] == "source.rolang"
def walk(o):
    if isinstance(o, dict):
        for k, v in o.items():
            if k in ("match", "begin", "end") and isinstance(v, str):
                re.compile(v)
            walk(v)
    elif isinstance(o, list):
        for x in o:
            walk(x)
walk(grammar)
PYEOF
    then
        pass "F: VS Code extension JSON valid, grammar scope matches"
    else
        bad "F: VS Code extension JSON valid, grammar scope matches"
    fi
else
    pass "F: VS Code extension JSON valid, grammar scope matches (skipped: no python3)"
fi
if sh -n "$ROOT/install.sh" >/dev/null 2>&1 && bash -n "$ROOT/packaging/PKGBUILD" >/dev/null 2>&1; then
    pass "F: install.sh and PKGBUILD parse"
else
    bad "F: install.sh and PKGBUILD parse"
fi

# --- interpreter hardening regressions ---------------------------------------
# Parser nesting guard: 5000-deep parentheses must be a clean parse
# error, not a crash (previously segfaulted the process).
{
    printf 'rolang::import::<quickprt>\nstack->main() {\n    let x := '
    for _ in $(seq 1 5000); do printf '('; done
    printf '1'
    for _ in $(seq 1 5000); do printf ')'; done
    printf ';\n    prt_("{}", x);\n  }\n}\n'
} > "$TMP/deepnest.ro"
expect_error "expression nesting over 1000 levels is a clean parse error" "$TMP/deepnest.ro" "too deeply"

{
    printf 'rolang::import::<quickprt>\nstack->main() {\n    let x := '
    for _ in $(seq 1 500); do printf '('; done
    printf '1'
    for _ in $(seq 1 500); do printf ')'; done
    printf ';\n    prt_("{}", x);\n  }\n}\n'
} > "$TMP/nestok.ro"
printf '1\n' > "$TMP/nestok.expected"
expect_run "moderate expression nesting (500) still runs" "$TMP/nestok.ro" "$TMP/nestok.expected"

# Signed overflow wraps (SPEC: two's-complement wrap, both engines);
# INT64_MIN / -1 wraps instead of trapping; shifts mask count mod 64.
cat > "$TMP/wrap.ro" <<'EOF2'
rolang::import::<quickprt>
stack->main() {
    let big: i64 = 9223372036854775807;
    let small: i64 = -9223372036854775807 - 1;
    prt_("wrap={}", big + 1);
    prt_("div={} mod={}", small / -1, small % -1);
    prt_("neg={}", -small);
    prt_("shl={}", 1 << 100);
    prt_("shr={}", 8 >> -1);
  }
}
EOF2
cat > "$TMP/wrap.expected" <<'EOF2'
wrap=-9223372036854775808
div=-9223372036854775808 mod=0
neg=-9223372036854775808
shl=68719476736
shr=0
EOF2
expect_run "i64 overflow wraps, INT64_MIN div wraps, shift counts mask mod 64" "$TMP/wrap.ro" "$TMP/wrap.expected"

# --- backend handler-fatal recovery (500 + server survives, both engines) ----
cat > "$TMP/backend_fatal_probe.py" <<'PYEOF'
import socket, sys, time
port = int(sys.argv[1]); mode = sys.argv[2]
def req(raw):
    s = None
    for _ in range(50):
        try: s = socket.create_connection(("127.0.0.1", port), timeout=10); break
        except OSError: time.sleep(0.1)
    if s is None: raise RuntimeError("server did not start")
    s.sendall(raw); data = b""
    try:
        while True:
            if b"\r\n\r\n" in data:
                head, body = data.split(b"\r\n\r\n", 1)
                cl = None
                for ln in head.decode("latin1").split("\r\n")[1:]:
                    if ln.lower().startswith("content-length:"): cl = int(ln.split(":",1)[1])
                if cl is not None and len(body) >= cl: break
            chunk = s.recv(65536)
            if not chunk: break
            data += chunk
    finally: s.close()
    head, body = (data.split(b"\r\n\r\n", 1) + [b""])[:2] if b"\r\n\r\n" in data else (data, b"")
    print(head.decode("latin1").split("\r\n")[0] + " body=" + body.decode().strip())
if mode == "fatal":
    req(b"POST /boom HTTP/1.1\r\nHost: x\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}")
    req(b"GET /safe HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
elif mode == "locktx":
    req(b"POST /txrisky HTTP/1.1\r\nHost: x\r\nContent-Length: 2\r\nConnection: close\r\n\r\n{}")
    req(b"GET /safe HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
    req(b"GET /count HTTP/1.1\r\nHost: x\r\nConnection: close\r\n\r\n")
PYEOF
cat > "$TMP/backend_fatal.ro" <<'EOF'
rolang::import::<backend>
rolang::import::<json>
rolang::import::<quickprt>
build-> boom() -> void {
    let b := request_body();
    from json b as d;
    let q: i64 = d.qty;
    reply_json(200, json {"qty": q});
  }
}
build-> safe() -> void {
    reply_text(200, "still-alive");
  }
}
stack->main() {
    let app = create_backend();
    on_post(app, "/boom", boom);
    on_get(app, "/safe", safe);
    serve_requests(app, 18086, 2);
    prt_("fatal probe survived");
  }
}
EOF
"$BIN" compile "$TMP/backend_fatal.ro" -o "$TMP/backend_fatal.bin" >/dev/null 2>&1
if command -v python3 >/dev/null 2>&1; then
    timeout 30 "$BIN" run "$TMP/backend_fatal.ro" >"$TMP/bf_i_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_fatal_probe.py" 18086 fatal >"$TMP/bf_i.out" 2>&1; BE_PRC=$?
    wait "$BE_PID" 2>/dev/null
    timeout 30 "$TMP/backend_fatal.bin" >"$TMP/bf_n_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_fatal_probe.py" 18086 fatal >"$TMP/bf_n.out" 2>&1; BE_NRC=$?
    wait "$BE_PID" 2>/dev/null
    if [ "$BE_PRC" = 0 ] && [ "$BE_NRC" = 0 ] && diff -q "$TMP/bf_i.out" "$TMP/bf_n.out" >/dev/null \
       && grep -qF 'HTTP/1.1 500 Internal Server Error body={"error":"internal error"}' "$TMP/bf_i.out" \
       && grep -qF "HTTP/1.1 200 OK body=still-alive" "$TMP/bf_i.out" \
       && grep -qF "fatal probe survived" "$TMP/bf_i_srv.out" \
       && grep -qF "fatal probe survived" "$TMP/bf_n_srv.out"; then
        pass "backend: handler fatal replies 500 and server survives (interp==native)"
    else
        bad "backend: handler fatal recovery interp==native (i=$BE_PRC n=$BE_NRC)"
        cat "$TMP/bf_i.out" "$TMP/bf_n.out" "$TMP/bf_i_srv.out" "$TMP/bf_n_srv.out" 2>/dev/null
    fi
else
    pass "backend: handler fatal recovery (skipped: no python3)"
fi
cat > "$TMP/backend_locktx.ro" <<'EOF'
rolang::import::<backend>
rolang::import::<json>
rolang::import::<quickprt>
rolang::import::<sql>
rolang::import::<thread/multiproc/asyncio>
make lock guard;
build-> txrisky() -> void {
    lock guard;
    begin transaction;
    insert into t values(1, "x");
    let b := request_body();
    from json b as d;
    let q: i64 = d.qty;
    commit;
    unlock guard;
    reply_text(200, "committed");
  }
}
build-> safe() -> void {
    lock guard;
    unlock guard;
    reply_text(200, "lock-free");
  }
}
build-> cnt() -> void {
    select count(*) as n from t {
        reply_text(200, sprint("count={}", n));
      }
    }
  }
}
stack->main() {
    open_database(":memory:");
    create table t(id integer primary key, v text);
    let app = create_backend();
    on_post(app, "/txrisky", txrisky);
    on_get(app, "/safe", safe);
    on_get(app, "/count", cnt);
    serve_requests(app, 18087, 3);
    prt_("locktx probe survived");
  }
}
EOF
"$BIN" compile "$TMP/backend_locktx.ro" -o "$TMP/backend_locktx.bin" >/dev/null 2>&1
if command -v python3 >/dev/null 2>&1; then
    timeout 30 "$BIN" run "$TMP/backend_locktx.ro" >"$TMP/bl_i_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_fatal_probe.py" 18087 locktx >"$TMP/bl_i.out" 2>&1; BE_PRC=$?
    wait "$BE_PID" 2>/dev/null
    timeout 30 "$TMP/backend_locktx.bin" >"$TMP/bl_n_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/backend_fatal_probe.py" 18087 locktx >"$TMP/bl_n.out" 2>&1; BE_NRC=$?
    wait "$BE_PID" 2>/dev/null
    if [ "$BE_PRC" = 0 ] && [ "$BE_NRC" = 0 ] && diff -q "$TMP/bl_i.out" "$TMP/bl_n.out" >/dev/null \
       && grep -qF 'HTTP/1.1 500 Internal Server Error body={"error":"internal error"}' "$TMP/bl_i.out" \
       && grep -qF "HTTP/1.1 200 OK body=lock-free" "$TMP/bl_i.out" \
       && grep -qF "HTTP/1.1 200 OK body=count=0" "$TMP/bl_i.out" \
       && grep -qF "locktx probe survived" "$TMP/bl_i_srv.out" \
       && grep -qF "locktx probe survived" "$TMP/bl_n_srv.out"; then
        pass "backend: fatal under lock+tx unwinds lock and rolls back (interp==native)"
    else
        bad "backend: fatal lock/tx unwind interp==native (i=$BE_PRC n=$BE_NRC)"
        cat "$TMP/bl_i.out" "$TMP/bl_n.out" "$TMP/bl_i_srv.out" "$TMP/bl_n_srv.out" 2>/dev/null
    fi
else
    pass "backend: fatal lock/tx unwind (skipped: no python3)"
fi
cat > "$TMP/fieldwrap.ro" <<'EOF2'
rolang::import::<quickprt>
class Box {
    mut v: i64;
  }
}
stack->main() {
    let b := Box(9223372036854775807);
    b.v++;
    prt_("after++ {}", b.v);
    b.v += 1;
    prt_("after+= {}", b.v);
    let mut x: i64 = 9223372036854775807;
    x++;
    prt_("local++ {}", x);
    x += 1;
    prt_("local+= {}", x);
    let mut arr = [9223372036854775807];
    arr[0]++;
    prt_("arr++ {}", arr[0]);
    arr[0] += 1;
    prt_("arr+= {}", arr[0]);
  }
}
EOF2
cat > "$TMP/fieldwrap.expected" <<'EOF2'
after++ -9223372036854775808
after+= -9223372036854775807
local++ -9223372036854775808
local+= -9223372036854775807
arr++ -9223372036854775808
arr+= -9223372036854775807
EOF2
expect_run "i64 field/local/array ++ and += wrap (interpreter)" "$TMP/fieldwrap.ro" "$TMP/fieldwrap.expected"
"$BIN" compile "$TMP/fieldwrap.ro" -o "$TMP/fieldwrap.bin" >/dev/null 2>&1
if "$TMP/fieldwrap.bin" >"$TMP/fieldwrap.out" 2>/dev/null && diff -q "$TMP/fieldwrap.expected" "$TMP/fieldwrap.out" >/dev/null; then
    pass "i64 field/local/array ++ and += wrap (compiled)"
else
    bad "i64 field/local/array ++ and += wrap (compiled)"
    cat "$TMP/fieldwrap.out" 2>/dev/null
fi

# --- ninja_crypt mod (encrypt traffic + files while active, both engines) --
cat > "$TMP/ninja_helpers.ro" <<'EOF'
rolang::mod::<ninja_crypt>
rolang::import::<quickprt>
build-> seal(x: string) -> string {
    return ninja_encrypt(x);
  }
}
stack->main() {
    go_ninja("suite-pass-1");
    let f := seal("attack at dawn");
    prt_("framed={} back={} on={}", f.starts_with("NINJA1:"), ninja_decrypt(f) == "attack at dawn", ninja_on());
    no_ninja();
    prt_("off={}", ninja_on());
  }
}
EOF
cat > "$TMP/ninja_helpers.expected" <<'EOF'
framed=true back=true on=true
off=false
EOF
expect_run "ninja_crypt: encrypt/decrypt helpers roundtrip (interpreter)" "$TMP/ninja_helpers.ro" "$TMP/ninja_helpers.expected"
"$BIN" compile "$TMP/ninja_helpers.ro" -o "$TMP/ninja_helpers.bin" >/dev/null 2>&1
if "$TMP/ninja_helpers.bin" >"$TMP/ninja_helpers.out" 2>/dev/null && diff -q "$TMP/ninja_helpers.expected" "$TMP/ninja_helpers.out" >/dev/null; then
    pass "ninja_crypt: encrypt/decrypt helpers roundtrip (compiled)"
else
    bad "ninja_crypt: encrypt/decrypt helpers roundtrip (compiled)"
    cat "$TMP/ninja_helpers.out" 2>/dev/null
fi
cat > "$TMP/ninja_tamper.ro" <<'EOF'
rolang::mod::<ninja_crypt>
rolang::import::<quickprt>
stack->main() {
    go_ninja("suite-pass-1");
    let f := ninja_encrypt("integrity check");
    prt_("ok={}", ninja_decrypt(f) == "integrity check");
    let bad = f + "QQ";
    prt_("bad framed={}", ninja_decrypt(bad).starts_with("NINJA1:"));
    prt_("still running");
  }
}
EOF
"$BIN" compile "$TMP/ninja_tamper.ro" -o "$TMP/ninja_tamper.bin" >/dev/null 2>&1
"$BIN" run "$TMP/ninja_tamper.ro" >"$TMP/nt_i.out" 2>"$TMP/nt_i.err"; NT_I=$?
timeout 20 "$TMP/ninja_tamper.bin" >"$TMP/nt_n.out" 2>"$TMP/nt_n.err"; NT_N=$?
if [ "$NT_I" = 0 ] && [ "$NT_N" = 0 ] && diff -q "$TMP/nt_i.out" "$TMP/nt_n.out" >/dev/null \
   && grep -qF "ok=true" "$TMP/nt_i.out" \
   && grep -qF "bad framed=true" "$TMP/nt_i.out" \
   && grep -qF "still running" "$TMP/nt_i.out" \
   && grep -qF "ninja_crypt: warning: authentication failed" "$TMP/nt_i.err" \
   && grep -qF "ninja_crypt: warning: authentication failed" "$TMP/nt_n.err"; then
    pass "ninja_crypt: tampered data warns + passes through, never fails (both engines)"
else
    bad "ninja_crypt: tamper never-fail (i=$NT_I n=$NT_N)"
    cat "$TMP/nt_i.out" "$TMP/nt_i.err" "$TMP/nt_n.out" "$TMP/nt_n.err" 2>/dev/null
fi
cat > "$TMP/ninja_nomap.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    prt_("{}", ninja_encrypt("x"));
  }
}
EOF
expect_error "ninja_crypt: helpers need the mod" "$TMP/ninja_nomap.ro" "needs the ninja_crypt mod"
cat > "$TMP/ninja_nogo.ro" <<'EOF'
rolang::mod::<ninja_crypt>
rolang::import::<quickprt>
stack->main() {
    prt_("{}", ninja_encrypt("x"));
  }
}
EOF
cat > "$TMP/ninja_nogo.expected" <<'EOF'
x
EOF
expect_run "ninja_crypt: mod without go_ninja passes data through (never fails)" "$TMP/ninja_nogo.ro" "$TMP/ninja_nogo.expected"
cat > "$TMP/ninja_badplace.ro" <<'EOF'
rolang::mod::<ninja_crypt>
rolang::import::<quickprt>
build-> arm() -> void {
    go_ninja();
  }
}
stack->main() {
    go_ninja();
    arm();
  }
}
EOF
expect_error "ninja_crypt: go_ninja outside main is rejected" "$TMP/ninja_badplace.ro" "only allowed directly inside stack->main()"
cat > "$TMP/ninja_neverfail.ro" <<'EOF'
rolang::mod::<ninja_crypt>
rolang::import::<quickprt>
stack->main() {
    go_ninja("pw-one");
    go_ninja("pw-two-ignored");
    prt_("roundtrip={}", ninja_decrypt(ninja_encrypt("secret")) == "secret");
    no_ninja();
    no_ninja();
    prt_("off={} enc={}", !ninja_on(), ninja_encrypt("plain"));
  }
}
EOF
cat > "$TMP/ninja_neverfail.expected" <<'EOF'
roundtrip=true
off=true enc=plain
EOF
expect_run "ninja_crypt: double go/no_ninja are no-ops, inactive is identity (interpreter)" "$TMP/ninja_neverfail.ro" "$TMP/ninja_neverfail.expected"
"$BIN" compile "$TMP/ninja_neverfail.ro" -o "$TMP/ninja_neverfail.bin" >/dev/null 2>&1
if "$TMP/ninja_neverfail.bin" >"$TMP/ninja_neverfail.out" 2>/dev/null && diff -q "$TMP/ninja_neverfail.expected" "$TMP/ninja_neverfail.out" >/dev/null; then
    pass "ninja_crypt: double go/no_ninja are no-ops, inactive is identity (compiled)"
else
    bad "ninja_crypt: never-fail no-ops (compiled)"
    cat "$TMP/ninja_neverfail.out" 2>/dev/null
fi
cat > "$TMP/ninja_files.ro" <<EOF
rolang::mod::<ninja_crypt>
rolang::import::<errors>
rolang::import::<filesys>
rolang::import::<io>
rolang::import::<quickprt>
stack->main() {
    go_ninja("suite-pass-3");
    let w := write_file("$TMP/ninja_secret.txt", "launch codes are 42");
    let r := read_file("$TMP/ninja_secret.txt");
    prt_("io ok={} val={}", w.ok && r.ok, r.value);
    make_folder("$TMP/ninjafs");
    create_file("$TMP/ninjafs/note.txt");
    write_file("chunk one ");
    write_file_newline("chunk two");
    close_file;
    read_text("$TMP/ninjafs/note.txt") as got;
    prt_("filesys same={}", got.starts_with("chunk one"));
    no_ninja();
  }
}
EOF
cat > "$TMP/ninja_files.expected" <<'EOF'
io ok=true val=launch codes are 42
filesys same=true
EOF
expect_run "ninja_crypt: io/filesys encrypted at rest, transparent read (interpreter)" "$TMP/ninja_files.ro" "$TMP/ninja_files.expected"
"$BIN" compile "$TMP/ninja_files.ro" -o "$TMP/ninja_files.bin" >/dev/null 2>&1
if "$TMP/ninja_files.bin" >"$TMP/ninja_files.out" 2>/dev/null && diff -q "$TMP/ninja_files.expected" "$TMP/ninja_files.out" >/dev/null \
   && grep -q "^NINJA1:" "$TMP/ninja_secret.txt" && ! grep -qF "launch codes" "$TMP/ninja_secret.txt" \
   && grep -q "^NINJA1:" "$TMP/ninjafs/note.txt" && ! grep -qF "chunk one" "$TMP/ninjafs/note.txt"; then
    pass "ninja_crypt: files framed on disk, compiled parity"
else
    bad "ninja_crypt: file encryption (compiled)"
    cat "$TMP/ninja_files.out" "$TMP/ninja_secret.txt" "$TMP/ninjafs/note.txt" 2>/dev/null
fi
cat > "$TMP/ninja_backend.ro" <<'EOF'
rolang::mod::<ninja_crypt>
rolang::import::<backend>
rolang::import::<quickprt>
build-> echo() -> void {
    reply_text(200, request_body());
  }
}
stack->main() {
    go_ninja("suite-pass-2");
    let app = create_backend();
    on_post(app, "/echo", echo);
    serve_requests(app, 18088, 3);
    prt_("ninja backend done");
  }
}
EOF
cat > "$TMP/ninja_backend_probe.py" <<'PYEOF'
import base64, hashlib, os, socket, sys, time
from cryptography.hazmat.primitives.ciphers.aead import ChaCha20Poly1305
KEY = hashlib.pbkdf2_hmac("sha256", b"suite-pass-2", b"RoLang ninja_crypt v1", 100000, 32)
ctr = [0]
def frame(pt):
    ctr[0] += 1
    nonce = os.urandom(12)
    payload = nonce + ctr[0].to_bytes(8, "little") + ChaCha20Poly1305(KEY).encrypt(nonce, pt, None)
    return b"NINJA1:" + base64.b64encode(payload)
def unframe(body):
    raw = base64.b64decode(body[7:])
    return ChaCha20Poly1305(KEY).decrypt(raw[:12], raw[20:], None)
def req(raw):
    s = None
    for _ in range(50):
        try: s = socket.create_connection(("127.0.0.1", 18088), timeout=10); break
        except OSError: time.sleep(0.1)
    if s is None: raise RuntimeError("server did not start")
    s.sendall(raw); data = b""
    try:
        while True:
            if b"\r\n\r\n" in data:
                head, body = data.split(b"\r\n\r\n", 1)
                cl = None
                for ln in head.decode("latin1").split("\r\n")[1:]:
                    if ln.lower().startswith("content-length:"): cl = int(ln.split(":",1)[1])
                if cl is not None and len(body) >= cl: break
            chunk = s.recv(65536)
            if not chunk: break
            data += chunk
    finally: s.close()
    head, body = (data.split(b"\r\n\r\n", 1) + [b""])[:2] if b"\r\n\r\n" in data else (data, b"")
    return head.decode("latin1").split("\r\n")[0], body
body = frame(b"hello ninja")
st, resp = req(b"POST /echo HTTP/1.1\r\nHost: x\r\nContent-Length: " + str(len(body)).encode() + b"\r\nConnection: close\r\n\r\n" + body)
print(f"framed-req: {st} framed={resp.startswith(b'NINJA1:')} plain={unframe(resp).decode()}")
st, resp = req(b"POST /echo HTTP/1.1\r\nHost: x\r\nContent-Length: 5\r\nConnection: close\r\n\r\nplain")
print(f"plain-req: {st} framed={resp.startswith(b'NINJA1:')} plain={unframe(resp).decode()}")
KEY2 = hashlib.pbkdf2_hmac("sha256", b"wrong-pass", b"RoLang ninja_crypt v1", 100000, 32)
nonce2 = os.urandom(12)
forged = b"NINJA1:" + base64.b64encode(nonce2 + (99).to_bytes(8, "little") + ChaCha20Poly1305(KEY2).encrypt(nonce2, b"forged", None))
st, resp = req(b"POST /echo HTTP/1.1\r\nHost: x\r\nContent-Length: " + str(len(forged)).encode() + b"\r\nConnection: close\r\n\r\n" + forged)
inner = unframe(resp)
print(f"wrongkey-req: {st} framed={resp.startswith(b'NINJA1:')} plainstarts={inner.startswith(b'NINJA1:')}")
PYEOF
"$BIN" compile "$TMP/ninja_backend.ro" -o "$TMP/ninja_backend.bin" >/dev/null 2>&1
if command -v python3 >/dev/null 2>&1 && python3 -c 'import cryptography' >/dev/null 2>&1; then
    timeout 30 "$BIN" run "$TMP/ninja_backend.ro" >"$TMP/nb_i_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/ninja_backend_probe.py" >"$TMP/nb_i.out" 2>&1; BE_PRC=$?
    wait "$BE_PID" 2>/dev/null
    timeout 30 "$TMP/ninja_backend.bin" >"$TMP/nb_n_srv.out" 2>&1 &
    BE_PID=$!
    python3 "$TMP/ninja_backend_probe.py" >"$TMP/nb_n.out" 2>&1; BE_NRC=$?
    wait "$BE_PID" 2>/dev/null
    if [ "$BE_PRC" = 0 ] && [ "$BE_NRC" = 0 ] && diff -q "$TMP/nb_i.out" "$TMP/nb_n.out" >/dev/null \
       && grep -qF "framed-req: HTTP/1.1 200 OK framed=True plain=hello ninja" "$TMP/nb_i.out" \
       && grep -qF "plain-req: HTTP/1.1 200 OK framed=True plain=plain" "$TMP/nb_i.out" \
       && grep -qF "wrongkey-req: HTTP/1.1 200 OK framed=True plainstarts=True" "$TMP/nb_i.out" \
       && grep -qF "ninja backend done" "$TMP/nb_i_srv.out" \
       && grep -qF "ninja backend done" "$TMP/nb_n_srv.out"; then
        pass "ninja_crypt: backend traffic framed + python-peer interop (interp==native)"
    else
        bad "ninja_crypt: backend traffic interp==native (i=$BE_PRC n=$BE_NRC)"
        cat "$TMP/nb_i.out" "$TMP/nb_n.out" "$TMP/nb_i_srv.out" "$TMP/nb_n_srv.out" 2>/dev/null
    fi
else
    pass "ninja_crypt: backend traffic (skipped: no python3/cryptography)"
fi

# --- polyglot import: cross-language calls + shared store -------------------
cat > "$TMP/polyglot.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<polyglot>
rolang::mod::<code>
build-> py_adder() -> code {
    start_coding("text") {
        def polyglot_fn(args):
            shared_set("demo", "from_py", {"sum": args["a"] + args["b"]})
            return {"sum": args["a"] + args["b"]}
    }
    end_code();
  }
}
stack->main() {
    let r := polyglot_call("python", py_adder(), "{\"a\": 20, \"b\": 22}");
    if r.ok {
        prt_("py={}", r.value);
    }
    } else {
        prt_("py err kind={} msg={}", r.kind, r.message);
    }
    }
    prt_("shared from_py={}", shared_get("demo", "from_py"));
    let bad := polyglot_call("python", "def polyglot_fn(args):\n    raise ValueError(\"boom\")\n", "{}");
    if bad.ok {
        prt_("bad unexpectedly ok");
    }
    } else {
        prt_("bad kind={} msg={}", bad.kind, bad.message);
    }
    }
    prt_("set={}", shared_set("demo", "n", "[1, 2, 3]"));
    prt_("get={} has={}", shared_get("demo", "n"), shared_has("demo", "n"));
    prt_("del={} has={}", shared_delete("demo", "n"), shared_has("demo", "n"));
    prt_("helpers={}", polyglot_helpers("python").len > 100);
  }
}
EOF
export ROLANG_POLYGLOT_STORE="$TMP/polyglot_store.tsv"
rm -f "$ROLANG_POLYGLOT_STORE"
cat > "$TMP/polyglot.expected" <<'EOF'
py={"sum": 42}
shared from_py={"sum": 42}
bad kind=state msg=python: boom
set=true
get=[1,2,3] has=true
del=true has=false
helpers=true
EOF
if command -v python3 >/dev/null 2>&1; then
    expect_run "polyglot: python call + unified error + shared store (interpreter)" "$TMP/polyglot.ro" "$TMP/polyglot.expected"
    rm -f "$ROLANG_POLYGLOT_STORE"
    if "$BIN" compile "$TMP/polyglot.ro" -o "$TMP/polyglot.bin" >/dev/null 2>&1 \
       && timeout 60 "$TMP/polyglot.bin" >"$TMP/polyglot_native.out" 2>"$TMP/polyglot_native.err" \
       && diff -q "$TMP/polyglot.expected" "$TMP/polyglot_native.out" >/dev/null; then
        pass "polyglot: python call + shared store (compiled, parity)"
    else
        bad "polyglot: compiled parity"
        cat "$TMP/polyglot_native.err" 2>/dev/null
    fi
else
    pass "polyglot: python call (skipped: no python3)"
fi
cat > "$TMP/polyglot_noimport.ro" <<'EOF'
rolang::import::<quickprt>
stack->main() {
    let r := polyglot_call("python", "x", "{}");
    prt_("{}", r.ok);
  }
}
EOF
expect_error "polyglot: call without the polyglot import is rejected" "$TMP/polyglot_noimport.ro" \
    "needs the polyglot import"
if command -v go >/dev/null 2>&1; then
    cat > "$TMP/polyglot_go.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<polyglot>
rolang::mod::<code>
build-> go_adder() -> code {
    start_coding("text") {
        package main

        import (
            "encoding/json"
        )

        func polyglot_fn(args string) (string, error) {
            var in struct {
                A int `json:"a"`
                B int `json:"b"`
            }
            if err := json.Unmarshal([]byte(args), &in); err != nil {
                return "", err
            }
            out, _ := json.Marshal(map[string]int{"sum": in.A + in.B})
            return string(out), nil
        }
    }
    end_code();
  }
}
stack->main() {
    let b := polyglot_build("golang", go_adder());
    if b.ok {
        prt_("build={}", b.value);
    }
    } else {
        prt_("build err kind={} msg={}", b.kind, b.message);
    }
    }
    let r := polyglot_call("go", go_adder(), "{\"a\": 1, \"b\": 2}");
    if r.ok {
        prt_("go={}", r.value);
    }
    } else {
        prt_("go err kind={} msg={}", r.kind, r.message);
    }
    }
  }
}
EOF
    cat > "$TMP/polyglot_go.expected" <<'EOF'
build=true
go={"sum":3}
EOF
    expect_run "polyglot: golang build + call (interpreter)" "$TMP/polyglot_go.ro" "$TMP/polyglot_go.expected"
else
    pass "polyglot: golang build + call (skipped: no go)"
fi
unset ROLANG_POLYGLOT_STORE

# --- extra stdlib imports (crypto/encoding/random/path/os/env/csv/log/test/bytes/url/process/datetime) ---
cat > "$TMP/extra.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<crypto>
rolang::import::<encoding>
rolang::import::<path>
rolang::import::<os>
rolang::import::<env>
rolang::import::<csv>
rolang::import::<bytes>
rolang::import::<url>
rolang::import::<test>
stack->main() {
    prt_("sha256={}", crypto_sha256("abc"));
    prt_("hmac={}", crypto_hmac_sha256("key", "The quick brown fox jumps over the lazy dog"));
    prt_("b64={}", base64_encode("hello"));
    prt_("hex={}", hex_encode("Hi"));
    prt_("quote={}", crypto_sha256("a'b $HOME `x` \\y"));
    prt_("base={}", path_base("/a/b/c.txt"));
    prt_("dir={}", path_dir("/a/b/c"));
    prt_("ext={}", path_ext("/a/b.txt"));
    prt_("join={}", path_join("/a", "b"));
    prt_("platform={}", os_platform());
    prt_("csv={}", csv_join("x\ny"));
    prt_("url={}", url_encode("a b&c"));
    prt_("bytes={}", bytes_len("hello"));
    env_set("ROLANG_EXTRA_TEST", "zz");
    prt_("env={}", env_get("ROLANG_EXTRA_TEST"));
    let enc = crypto_encrypt("secret data", "pw123");
    prt_("encdec={}", crypto_decrypt(enc, "pw123") == "secret data");
    let h = crypto_password_hash("hunter2");
    prt_("pw={}", crypto_password_verify("hunter2", h));
    prt_("pwb={}", crypto_password_verify("wrong", h));
    prt_("asserts={}", assert_true(1 == 1));
    prt_("asserteq={}", assert_eq(42, 42));
}
EOF
cat > "$TMP/extra.expected" <<'EOF'
sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad
hmac=f7bc83f430538424b13298e6aa6fb143ef4d59a14946175997479dbc2d1a3cd8
b64=aGVsbG8=
hex=4869
quote=1e2ada133dc08157fdfeecf99a67b7104ecc10d0d2952b6737233f664fc35e06
base=c.txt
dir=/a/b
ext=.txt
join=/a/b
platform=linux
csv=x,y
url=a%20b%26c
bytes=5
env=zz
encdec=true
pw=true
pwb=false
asserts=true
asserteq=true
EOF
expect_run "extra stdlib: crypto/encoding/path/os/env/csv/bytes/url/test (interpreter)" "$TMP/extra.ro" "$TMP/extra.expected"
if "$BIN" compile "$TMP/extra.ro" -o "$TMP/extra.bin" >"$TMP/cc.log" 2>&1 && "$TMP/extra.bin" >"$TMP/extra.native.out" 2>"$TMP/extra.native.err" && diff -q "$TMP/extra.expected" "$TMP/extra.native.out" >/dev/null; then
    pass "extra stdlib: compiled parity (native == interpreted)"
else
    bad "extra stdlib: compiled parity (native == interpreted)"
    cat "$TMP/cc.log" "$TMP/extra.native.err" 2>/dev/null
fi
cat > "$TMP/extra_assert.ro" <<'EOF'
rolang::import::<quickprt>
rolang::import::<test>
stack->main() { assert_true(1 == 2, "boom"); }
EOF
if "$BIN" run "$TMP/extra_assert.ro" >"$TMP/out.txt" 2>"$TMP/err.txt"; then bad "extra stdlib: assert_true failure exits 1 (interpreter)"; else pass "extra stdlib: assert_true failure exits 1 (interpreter)"; fi
if "$BIN" compile "$TMP/extra_assert.ro" -o "$TMP/extra_assert.bin" >"$TMP/cc.log" 2>&1 && "$TMP/extra_assert.bin" >"$TMP/out.txt" 2>"$TMP/err.txt"; then bad "extra stdlib: assert_true failure exits 1 (compiled)"; else pass "extra stdlib: assert_true failure exits 1 (compiled)"; fi

# --- summary ------------------------------------------------------------------
echo
if [ "$failures" = 0 ]; then
    echo "All RoLang tests passed."
    exit 0
else
    echo "$failures test(s) FAILED."
    exit 1
fi
                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                                 
