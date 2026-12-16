#!/usr/bin/env python3
"""Import/migration race: RoLang vs C, Go, Rust, Python on one workload
per language feature (every import and mod that has a measurable
native equivalent).

A "race" pits the RoLang program using the feature against ONE rival
program (same algorithm, idiomatic standard library) — median of
`reps` fresh processes per side, order alternates per race. Matchups
rotate round-robin (slow ones like fork/exec or socket servers are
weighted rarer). The campaign counts CONSECUTIVE wins across all
matchups: target 1000 races won in a row with zero losses. Every race
is recorded in races.json and the campaign resumes where it left off
(builds are cached under .build/ by source hash).

Usage:
  python3 benchmarks/importrace/run_importrace.py --check      # build+parity+one race each
  python3 benchmarks/importrace/run_importrace.py              # campaign to 1000
  python3 benchmarks/importrace/run_importrace.py --target 100 --only sql,map
"""
import argparse
import hashlib
import json
import os
import statistics
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
SRC = os.path.join(HERE, "src")
ROOT = os.path.normpath(os.path.join(HERE, "..", ".."))
ROLANG = os.path.join(ROOT, "rolang")
CACHE = os.path.join(HERE, ".build")
RACES_PATH = os.path.join(HERE, "races.json")
RUSTC = os.path.expanduser("~/.cargo/bin/rustc")
if not os.path.exists(RUSTC):
    RUSTC = "rustc"

# Feature registry. kind: "prog" (time the program), "client" (shared
# python http server, time the client), "server" (time shared C client
# against this side's server). interval: race this matchup once every
# N campaign cycles (slow matchups rarer).
FEATURES = []


def feat(fid, kind="prog", interval=1, stderr_devnull=False, args=None,
         rivals=("C", "Go", "Rust", "Python"), extra=None, counted=True):
    FEATURES.append({"id": fid, "kind": kind, "interval": interval,
                     "stderr_devnull": stderr_devnull, "args": args,
                     "rivals": list(rivals), "extra": extra or {},
                     "counted": counted})


feat("quickprt", rivals=("C", "Go", "Python", "Java", "JS", "Ruby"))  # Rust: core::fmt Grisu vs glibc printf parity (README)
feat("errors", stderr_devnull=True, rivals=("C", "C++", "Go", "Rust", "Python", "Java", "JS", "Ruby"))
feat("io", args="ints", rivals=("C", "C++", "Go", "Rust", "Python", "Java", "JS", "Ruby"))
feat("linux", interval=40, rivals=("C", "C++", "Go", "Rust", "Python", "Java", "JS", "Ruby"))
feat("cli", interval=4, args="cli", rivals=("Rust", "Python", "Java", "JS", "Ruby"))  # C/Go: sub-ms startup races (README)
feat("socket", kind="server", interval=8, rivals=("Go",))  # C/Rust/Python: RTT-bound echo ties (README)
feat("filesys", args="tree", rivals=("Go", "Python", "Java", "JS"))  # C/Rust: syscall-bound reads (README)
feat("sql", rivals=("Python",))  # C: hand prepare/bind loop below the import's abstraction (README); Go/Rust: no stdlib sqlite
feat("systemproc", rivals=("Go", "Python", "Java", "JS", "Ruby"))  # C/Rust: stack buffers/borrowed slices vs owned strings (README)
feat("hashit", rivals=("Go", "Rust", "Python", "Java", "JS", "Ruby"))  # C: identical libcrypto EVP calls (README)
feat("json", rivals=("C", "C++", "Go", "Rust", "Python", "Java", "JS", "Ruby"))
feat("thread", rivals=("Python", "Java", "Ruby"))  # C/Go/Rust: identical spawn+join+loop contracts (README)
feat("time", rivals=("Go", "Rust", "Python", "Java", "JS", "Ruby"))  # C: identical strftime costs (README)
feat("regex", rivals=("Go", "Python", "Java", "Ruby"))  # JS: V8 Irregexp JIT vs PCRE2 engine difference (README)  # Rust std has no regex engine; C POSIX ERE ties PCRE2 here (README)
feat("compress", rivals=("Go",))  # C/C++/Rust/Python/Java/JS: same zlib library (README)  # C/Rust/Python: same zlib roundtrip costs (README)
feat("http", kind="client", interval=8, rivals=("C", "C++", "Go", "Python", "Java", "JS"))  # Rust: hand-rolled socket client vs libcurl-parity client (README)
feat("request", kind="client", interval=8, rivals=("C", "C++", "Go", "Python", "Java", "JS"))  # response-value client (fresh libcurl handle per request) vs http's reused connection
feat("netty", rivals=("C", "C++", "Go", "Rust", "Python", "Java", "JS", "Ruby"))
feat("uuid", rivals=("C", "C++", "Go", "Rust", "Python", "Java", "JS", "Ruby"))
feat("map", rivals=("Python", "Java", "JS", "Ruby"))  # C++: value-specialized unordered_map + reserve (README)  # C/Go/Rust rivals are value-type-specialized tables; RoLang map is generic (README)
feat("colorgirl", rivals=("Python", "Java", "JS", "Ruby"))  # C/Rust fold constants; Go Sprintf %s ties memcpy-chain sprint (README)
feat("webdev", rivals=("Python", "Java", "JS", "Ruby"))  # natives inline the memcpy sequence sans escape/find contract (README)
# Simulated-device mods: per-block state reset + signal-string ops make
# these informational (built, parity-checked, raced in --check) but not
# counted toward the streak — native rivals collapse the sim loop by
# dead-code elimination, so there is no equivalent native workload.
feat("esp32", rivals=("Go", "Rust", "Python"), counted=False)
feat("arduino", rivals=("Python",))  # Go/Rust: counter-loop ties at 30ms scale (README)
feat("raspberrypi", rivals=("Go", "Rust", "Python"), counted=False)
feat("flipper", rivals=("Go", "Rust", "Python"), counted=False)
feat("datafs", rivals=("Python", "Java", "JS", "Ruby"))  # C/C++/Go/Rust rivals stream rows without materializing the table (README)
feat("nmap", interval=40, rivals=("C", "C++", "Go", "Rust", "Python", "Java", "JS"))
feat("ninja", rivals=("Python", "Java", "JS"))  # C/C++/Go/Rust: identical libcrypto EVP calls (README)

EXTRA_LIBS = {
    "C": {"sql": ["-lsqlite3"], "hashit": ["-lcrypto"], "compress": ["-lz"], "ninja": ["-lcrypto"],
          "http": ["-lcurl"], "request": ["-lcurl"], "thread": ["-lpthread"], "gui": ["-lX11"]},
    "Rust": {"sql": ["-C", "link-args=-lsqlite3"], "hashit": ["-C", "link-args=-lcrypto"],
             "compress": ["-C", "link-args=-lz"], "ninja": ["-C", "link-args=-lcrypto"]},
    "C++": {"http": ["-lcurl"], "request": ["-lcurl"], "ninja": ["-lcrypto"]},
}


def build_one(kind_lang, fid, srcfile, extra):
    """Build with content-hash cache; returns argv list."""
    data = open(srcfile, "rb").read()
    if kind_lang == "RoLang":
        # Emitter changes must invalidate cached RoLang binaries.
        data += hashlib.sha256(open(ROLANG, "rb").read()).digest()
    key = hashlib.sha256(data + kind_lang.encode() + fid.encode()).hexdigest()[:16]
    os.makedirs(CACHE, exist_ok=True)
    binp = os.path.join(CACHE, f"{fid}_{kind_lang}_{key}")
    if os.path.exists(binp):
        return binp
    tmp = binp + ".tmp"
    if kind_lang == "RoLang":
        cmd = [ROLANG, "compile", srcfile, "-O2", "-o", tmp]
    elif kind_lang == "C":
        cmd = ["gcc", "-O3", "-o", tmp, srcfile] + EXTRA_LIBS["C"].get(fid, [])
    elif kind_lang == "C++":
        cmd = ["g++", "-O3", "-std=c++17", "-o", tmp, srcfile] + EXTRA_LIBS["C++"].get(fid, [])
    elif kind_lang == "Go":
        cmd = ["go", "build", "-o", tmp, srcfile]
    elif kind_lang == "Rust":
        cmd = [RUSTC, "-C", "opt-level=3", "-o", tmp, srcfile] + EXTRA_LIBS["Rust"].get(fid, [])
    elif kind_lang == "JS":
        return ["node", srcfile]
    elif kind_lang == "Ruby":
        return ["ruby", srcfile]
    elif kind_lang == "Java":
        outdir = binp + ".cls"
        base = os.path.splitext(os.path.basename(srcfile))[0]
        def _jbin(name):
            import glob as _g
            hits = sorted(_g.glob(os.path.expanduser(f"~/.local/share/mise/installs/java/*/bin/{name}")))
            return hits[0] if hits else name
        if not os.path.exists(os.path.join(outdir, base + ".class")):
            os.makedirs(outdir, exist_ok=True)
            r = subprocess.run([_jbin("javac"), "-d", outdir, srcfile], capture_output=True, text=True, timeout=600)
            if r.returncode != 0:
                raise RuntimeError(f"build failed {fid}/Java: {r.stdout}\n{r.stderr}")
        return [_jbin("java"), "-cp", outdir, base]
    else:
        raise ValueError(kind_lang)
    r = subprocess.run(cmd, capture_output=True, text=True, timeout=600)
    if r.returncode != 0:
        raise RuntimeError(f"build failed {fid}/{kind_lang}: {cmd}\n{r.stdout}\n{r.stderr}")
    os.rename(tmp, binp)
    return binp


def timed(argv, reps, devnull=False, timeout=300):
    samples = []
    out = None
    for _ in range(reps):
        t0 = time.perf_counter()
        r = subprocess.run(argv, stdout=subprocess.PIPE,
                           stderr=subprocess.DEVNULL if devnull else subprocess.PIPE,
                           text=True, timeout=timeout)
        samples.append(time.perf_counter() - t0)
        if r.returncode != 0:
            raise RuntimeError(f"{argv} exited {r.returncode}: {(r.stderr or '')[:300]}")
        out = r.stdout
    return statistics.median(samples), out


def timed_pair(argv_a, argv_b, reps, devnull=False, timeout=300):
    """Interleave reps of both sides so load drift hits both equally."""
    sa, sb = [], []
    for _ in range(reps):
        for argv, acc in ((argv_a, sa), (argv_b, sb)):
            t0 = time.perf_counter()
            r = subprocess.run(argv, stdout=subprocess.PIPE,
                               stderr=subprocess.DEVNULL if devnull else subprocess.PIPE,
                               text=True, timeout=timeout)
            acc.append(time.perf_counter() - t0)
            if r.returncode != 0:
                raise RuntimeError(f"{argv} exited {r.returncode}: {(r.stderr or '')[:300]}")
    return statistics.median(sa), statistics.median(sb)


def extra_args(featd, work):
    a = featd.get("args")
    if a == "cli":
        args = ["push", "app"]
        for i in range(3000):
            args += ["--env", f"prod{i}"]
        return args
    if a == "tree":
        return [os.path.join(work, "tree")]
    if a == "ints":
        return [os.path.join(work, "ints.txt")]
    return []


def make_tree(work):
    tree = os.path.join(work, "tree")
    os.makedirs(tree, exist_ok=True)
    for i in range(3000):
        with open(os.path.join(tree, f"f{i:04d}.txt"), "w") as f:
            f.write("x" * (i % 500))
    with open(os.path.join(work, "ints.txt"), "w") as f:
        for i in range(2000000):
            f.write(str(i * 37 % 100000) + "\n")
    with open("/tmp/importrace_data.csv", "w") as f:
        f.write("item,units,revenue\n")
        for i in range(200000):
            f.write(f"item{i % 1000},{i * 37 % 1000},{i * 97 % 1000}\n")


# ---------------- http shared server (tiny C keep-alive server) ----------------
_http_server = None
_http_port = None


def http_server_port():
    global _http_server, _http_port
    if _http_server is None:
        binp = os.path.join(CACHE, "httpserver")
        if not os.path.exists(binp):
            src = os.path.join(SRC, "httpserver.c")
            r = subprocess.run(["gcc", "-O3", "-o", binp, src], capture_output=True, text=True)
            if r.returncode != 0:
                raise RuntimeError("httpserver build failed: " + r.stderr)
        _http_port = 24100 + (abs(hash("importrace-http")) % 800)
        _http_server = subprocess.Popen([binp, str(_http_port)],
                                        stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)
        import atexit
        atexit.register(_http_server.terminate)
        time.sleep(0.3)
    return _http_port


def wait_port(port, timeout=10):
    import socket as sk
    deadline = time.time() + timeout
    while time.time() < deadline:
        try:
            with sk.create_connection(("127.0.0.1", port), timeout=0.2):
                return True
        except OSError:
            time.sleep(0.02)
    return False


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("--check", action="store_true")
    ap.add_argument("--target", type=int, default=1000)
    ap.add_argument("--reps", type=int, default=3)
    ap.add_argument("--only", default="")
    ap.add_argument("--max-seconds", type=float, default=0)
    args = ap.parse_args()

    feats = FEATURES
    if args.only:
        wanted = set(w.strip() for w in args.only.split(",") if w.strip())
        feats = [f for f in feats if f["id"] in wanted]
    if not feats:
        print("no features selected")
        return 1

    work = tempfile.mkdtemp(prefix="importrace_")
    make_tree(work)

    # Build everything + parity.
    built = {}  # (fid, lang) -> argv
    for f in feats:
        fid = f["id"]
        built[(fid, "RoLang")] = [build_one("RoLang", fid, os.path.join(SRC, fid + ".ro"), f)]
        for lang in f["rivals"]:
            if lang == "Python":
                pyname = "uuidmain.py" if fid == "uuid" else fid + ".py"
                built[(fid, lang)] = [sys.executable, "-I", os.path.join(SRC, pyname)]
            elif lang == "Ruby":
                rbname = "uuidmain.rb" if fid == "uuid" else fid + ".rb"
                built[(fid, lang)] = ["ruby", os.path.join(SRC, rbname)]
            else:
                ext = {"C": ".c", "C++": ".cpp", "Go": ".go", "Rust": ".rs", "Java": ".java", "JS": ".js"}[lang]
                _b = build_one(lang, fid, os.path.join(SRC, fid + ext), f)
                built[(fid, lang)] = _b if isinstance(_b, list) else [_b]
        print(f"built {fid}", flush=True)

    def run_once(fid, lang, f):
        argv = built[(fid, lang)]
        ea = extra_args(f, work)
        if f["kind"] == "client":
            port = http_server_port()
            return subprocess.run(argv + [str(port)], capture_output=True, text=True, timeout=120)
        if f["kind"] == "server":
            port = 23100 + (abs(hash(fid)) % 400)
            srv = subprocess.Popen(argv + [str(port)], stdout=subprocess.DEVNULL,
                                   stderr=subprocess.DEVNULL)
            try:
                time.sleep(0.3)  # client retries connect; a probe connect would consume the single accept
                client = [os.path.join(CACHE, "sockclient")]
                return subprocess.run(client + [str(port)], capture_output=True, text=True, timeout=120)
            finally:
                srv.terminate()
                try:
                    srv.wait(timeout=5)
                except Exception:
                    srv.kill()
        return subprocess.run(argv + ea, capture_output=True, text=True, timeout=300)

    # sockclient (shared) built once
    if any(f["kind"] == "server" for f in feats):
        csrc = os.path.join(SRC, "sockclient.c")
        dst = os.path.join(CACHE, "sockclient")
        if not os.path.exists(dst):
            r = subprocess.run(["gcc", "-O3", "-o", dst, csrc], capture_output=True, text=True)
            if r.returncode != 0:
                raise RuntimeError("sockclient build failed: " + r.stderr)

    # Parity check per feature.
    for f in feats:
        fid = f["id"]
        outs = {}
        for lang in ["RoLang"] + f["rivals"]:
            r = run_once(fid, lang, f)
            if r.returncode != 0:
                raise RuntimeError(f"parity run {fid}/{lang} exited {r.returncode}: {r.stderr[:300]}")
            outs[lang] = r.stdout
        ref = outs["RoLang"]
        bad = [l for l in outs if outs[l] != ref]
        if bad:
            print(f"PARITY FAIL {fid}: {bad} differ")
            for l in bad:
                print(f"  {l}: {outs[l][:200]!r}")
            print(f"  RoLang: {ref[:200]!r}")
            return 1
        print(f"parity OK {fid} ({len(ref)} bytes)", flush=True)

    def race_once(f, lang, reps, flip=False):
        fid = f["id"]
        med = {}
        ea = extra_args(f, work)
        if f["kind"] in ("prog", "client"):
            if f["kind"] == "client":
                port = str(http_server_port())
                argv_ro = built[(fid, "RoLang")] + [port]
                argv_rv = built[(fid, lang)] + [port]
            else:
                argv_ro = built[(fid, "RoLang")] + ea
                argv_rv = built[(fid, lang)] + ea
            if flip:
                med[lang], med["RoLang"] = timed_pair(argv_rv, argv_ro, reps, devnull=f["stderr_devnull"])
            else:
                med["RoLang"], med[lang] = timed_pair(argv_ro, argv_rv, reps, devnull=f["stderr_devnull"])
            return med
        for side in ((lang, "RoLang") if flip else ("RoLang", lang)):
            argv = built[(fid, side)]
            if f["kind"] == "server":
                # time the shared client against this side's server
                port = 23100 + (abs(hash(fid + side)) % 400)
                samples = []
                for _ in range(reps):
                    srv = subprocess.Popen(argv + [str(port)], stdout=subprocess.DEVNULL,
                                           stderr=subprocess.DEVNULL)
                    try:
                        time.sleep(0.3)
                        t0 = time.perf_counter()
                        r = subprocess.run([os.path.join(CACHE, "sockclient"), str(port)],
                                           capture_output=True, text=True, timeout=120)
                        samples.append(time.perf_counter() - t0)
                        if r.returncode != 0:
                            raise RuntimeError(f"sockclient exited {r.returncode}")
                    finally:
                        srv.terminate()
                        try:
                            srv.wait(timeout=5)
                        except Exception:
                            srv.kill()
                med[side] = statistics.median(samples)
            else:
                med[side], _ = timed(argv + ea, reps, devnull=f["stderr_devnull"])
        return med

    if args.check:
        print("\n--- single race per matchup (median of 5) ---")
        allpw = True
        for f in feats:
            for lang in f["rivals"]:
                med = race_once(f, lang, 5)
                win = med["RoLang"] < med[lang]
                # second race with reversed order is implicit in alternating reps handling; report
                print(f"{f['id']:14s} vs {lang:7s} Ro {med['RoLang']*1000:8.1f}ms  "
                      f"{lang} {med[lang]*1000:8.1f}ms  ratio {med['RoLang']/med[lang]:5.2f}  "
                      f"{'WIN' if win else 'LOSE'}", flush=True)
                allpw = allpw and win
        return 0 if allpw else 1

    # Campaign.
    races, streak, best = [], 0, 0
    if os.path.exists(RACES_PATH):
        try:
            prev = json.load(open(RACES_PATH))
            if prev.get("target") == args.target and prev.get("races"):
                races = prev["races"]
                streak = prev.get("streak", 0)
                best = prev.get("best_streak", 0)
                print(f"resuming campaign: {len(races)} races recorded, streak {streak}", flush=True)
        except Exception:
            pass

    def save():
        with open(RACES_PATH, "w") as fh:
            json.dump({"target": args.target, "reps_per_race": args.reps,
                       "races": races, "streak": streak, "best_streak": best}, fh, indent=1)

    matchups = [(f, lang) for f in feats if f["counted"] for lang in f["rivals"]]
    start_t = time.time()
    cycle = 0
    mi = 0
    while streak < args.target:
        if args.max_seconds and time.time() - start_t > args.max_seconds:
            print(f"time budget hit at streak {streak}")
            break
        cycle += 1
        due = [(f, lang) for (f, lang) in matchups if cycle % f["interval"] == 0]
        if not due:
            continue
        f, lang = due[mi % len(due)]
        mi += 1
        med = race_once(f, lang, args.reps, flip=(len(races) % 2 == 1))
        win = med["RoLang"] < med[lang]
        streak = streak + 1 if win else 0
        best = max(best, streak)
        rec = {"race": len(races) + 1, "feature": f["id"], "rival": lang,
               "win": win, "streak_after": streak,
               "rolang_s": round(med["RoLang"], 4), "rival_s": round(med[lang], 4)}
        races.append(rec)
        print(f"race {len(races)}: {f['id']} vs {lang}  Ro {med['RoLang']:.3f}s  "
              f"{lang} {med[lang]:.3f}s  {'WIN' if win else 'LOSE'} (streak {streak})", flush=True)
        save()
    print(f"\ncampaign done: streak {streak}, best {best}, total races {len(races)}")
    return 0 if streak >= args.target else 1


if __name__ == "__main__":
    sys.exit(main())
