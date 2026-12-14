#!/usr/bin/env python3
"""BackendRace: the same REST service in RoLang (backend import) vs
C, C++, Go, Python and Rust, raced on raw throughput.

Service (all six byte-identical responses, verified before racing):
  GET  /health     -> {"status":"ok"}            application/json
  GET  /fast       -> ok                         text/plain
  GET  /users/:id  -> {"id":"<id>","name":"user-<id>"}
  POST /echo       -> request body verbatim      application/json

A race starts each server fresh on port 18081, waits for /health,
then times a fixed load from the neutral C load generator
(loadgen.c): 4 threads, each on its own persistent keep-alive
connection, 50000 requests total cycling the four routes and
verifying every response body. Only the load is timed (not startup).
The winner of a race is the fastest server. Run order rotates each
race. The campaign races until RoLang wins `target` races in a row
(default 100).

Usage: python3 run_race.py [--requests N] [--workers N] [--target N] [--max-races N]
State (resumes is unnecessary: races are cheap) is saved to races.json.
"""
import json
import os
import socket
import statistics
import subprocess
import sys
import tempfile
import threading
import time

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.dirname(os.path.dirname(HERE))
ROLANG = os.path.join(ROOT, "rolang")
PORT = 18081
LANGS = ["RoLang", "C", "C++", "Go", "Python", "Rust"]
ECHO_BODY = b'{"hello":"world"}'
ROUTES = []  # filled in: (raw_request, expected_body)


def build_routes():
    def req(method, path, body=b""):
        r = f"{method} {path} HTTP/1.1\r\nHost: 127.0.0.1\r\n".encode()
        if method == "POST":
            r += b"Content-Type: application/json\r\n"
            r += f"Content-Length: {len(body)}\r\n".encode()
        r += b"\r\n" + body
        return r

    return [
        (req("GET", "/fast"), b"ok"),
        (req("GET", "/health"), b'{"status":"ok"}'),
        (req("GET", "/users/42"), b'{"id":"42","name":"user-42"}'),
        (req("POST", "/echo", ECHO_BODY), ECHO_BODY),
    ]


def build_all(work):
    def run(cmd):
        r = subprocess.run(cmd, capture_output=True, text=True)
        if r.returncode != 0:
            raise RuntimeError(f"build failed: {cmd}\n{r.stdout}\n{r.stderr}")

    cmds = {}
    ro = os.path.join(work, "backend_ro")
    run([ROLANG, "compile", os.path.join(HERE, "backend.ro"), "-O2", "-o", ro])
    cmds["RoLang"] = [ro]
    cbin = os.path.join(work, "backend_c")
    run(["cc", "-O3", "-pthread", "-o", cbin, os.path.join(HERE, "backend.c")])
    cmds["C"] = [cbin]
    cppbin = os.path.join(work, "backend_cpp")
    run(["c++", "-O3", "-pthread", "-o", cppbin, os.path.join(HERE, "backend.cpp")])
    cmds["C++"] = [cppbin]
    gobin = os.path.join(work, "backend_go")
    run(["go", "build", "-o", gobin, os.path.join(HERE, "backend.go")])
    cmds["Go"] = [gobin]
    cmds["Python"] = [sys.executable, os.path.join(HERE, "backend.py")]
    rsbin = os.path.join(work, "backend_rs")
    run(["rustc", "-C", "opt-level=3", "-o", rsbin, os.path.join(HERE, "backend.rs")])
    cmds["Rust"] = [rsbin]
    loadgen = os.path.join(work, "loadgen")
    run(["cc", "-O3", "-pthread", "-o", loadgen, os.path.join(HERE, "loadgen.c")])
    cmds["_loadgen"] = [loadgen]
    return cmds


class Client:
    def __init__(self):
        self.sock = socket.create_connection(("127.0.0.1", PORT), timeout=30)
        self.buf = b""

    def close(self):
        try:
            self.sock.close()
        except OSError:
            pass

    def _fill(self):
        data = self.sock.recv(65536)
        if not data:
            raise ConnectionError("server closed connection")
        self.buf += data

    def request(self, raw, expected_status=200):
        self.sock.sendall(raw)
        while b"\r\n\r\n" not in self.buf:
            self._fill()
        head, self.buf = self.buf.split(b"\r\n\r\n", 1)
        lines = head.decode("latin1").split("\r\n")
        status = int(lines[0].split(" ")[1])
        headers = {}
        for ln in lines[1:]:
            if ":" in ln:
                k, v = ln.split(":", 1)
                headers[k.strip().lower()] = v.strip()
        clen = int(headers.get("content-length", "0"))
        if "chunked" in headers.get("transfer-encoding", ""):
            raise AssertionError("chunked response not supported by harness")
        while len(self.buf) < clen:
            self._fill()
        body, self.buf = self.buf[:clen], self.buf[clen:]
        if status != expected_status:
            raise AssertionError(f"status {status}, expected {expected_status}: {lines[0]}")
        return body


def wait_ready(proc, timeout=20):
    deadline = time.time() + timeout
    while time.time() < deadline:
        if proc.poll() is not None:
            raise RuntimeError(f"server exited early with {proc.returncode}")
        try:
            c = Client()
            body = c.request(b"GET /health HTTP/1.1\r\nHost: 127.0.0.1\r\nConnection: close\r\n\r\n")
            c.close()
            if body == b'{"status":"ok"}':
                return
        except OSError:
            time.sleep(0.05)
    raise RuntimeError("server did not become ready")


def server_cmd(lang, cmds):
    base = cmds[lang]
    if lang == "RoLang":
        return base  # port baked into backend.ro (18081)
    return base + [str(PORT)]


def stop_server(proc):
    proc.terminate()
    try:
        proc.wait(timeout=5)
    except subprocess.TimeoutExpired:
        proc.kill()
        proc.wait(timeout=5)
    # Wait for the port to be free again.
    deadline = time.time() + 10
    while time.time() < deadline:
        try:
            s = socket.create_connection(("127.0.0.1", PORT), timeout=0.3)
            s.close()
            time.sleep(0.05)
        except OSError:
            return


def parity_check(cmds, routes):
    for lang in LANGS:
        proc = subprocess.Popen(server_cmd(lang, cmds), stdout=subprocess.DEVNULL,
                                stderr=subprocess.DEVNULL)
        try:
            wait_ready(proc)
            c = Client()
            for raw, expected in routes:
                body = c.request(raw)
                assert body == expected, f"{lang} parity mismatch: got {body!r} want {expected!r}"
            c.close()
            print(f"parity OK: {lang} (all 4 routes byte-identical)", flush=True)
        finally:
            stop_server(proc)


def run_load(workers, total, loadgen):
    r = subprocess.run([loadgen, str(PORT), str(workers), str(total)],
                       capture_output=True, text=True, timeout=300)
    out = r.stdout.strip()
    if r.returncode != 0 or "errors=0" not in out:
        raise RuntimeError(f"loadgen failed (rc={r.returncode}): {out} {r.stderr[:300]}")
    for tok in out.split():
        if tok.startswith("elapsed="):
            return float(tok.split("=", 1)[1])
    raise RuntimeError(f"loadgen output unparseable: {out!r}")


def main():
    workers, total, target, max_races = 4, 50000, 100, 1000
    args = sys.argv[1:]
    i = 0
    while i < len(args):
        if args[i] == "--workers":
            workers = int(args[i + 1]); i += 2
        elif args[i] == "--requests":
            total = int(args[i + 1]); i += 2
        elif args[i] == "--target":
            target = int(args[i + 1]); i += 2
        elif args[i] == "--max-races":
            max_races = int(args[i + 1]); i += 2
        else:
            i += 1

    routes = build_routes()
    work = tempfile.mkdtemp(prefix="backendrace_")
    cmds = build_all(work)
    print(f"build dir: {work}", flush=True)
    parity_check(cmds, routes)

    races = []
    streak = 0
    order = list(LANGS)
    race_no = 0
    while streak < target and race_no < max_races:
        race_no += 1
        times = {}
        # Rotate run order each race (load servers one at a time).
        seq = order[race_no % len(order):] + order[:race_no % len(order)]
        for lang in seq:
            proc = subprocess.Popen(server_cmd(lang, cmds), stdout=subprocess.DEVNULL,
                                    stderr=subprocess.DEVNULL)
            try:
                wait_ready(proc)
                wall = run_load(workers, total, cmds["_loadgen"][0])
                times[lang] = wall
            finally:
                stop_server(proc)
        winner = min(times, key=times.get)
        win = winner == "RoLang"
        streak = streak + 1 if win else 0
        rps = {l: round(total / t) for l, t in times.items()}
        races.append({"race": race_no, "win": win, "streak": streak,
                      "times": {l: round(t, 4) for l, t in times.items()}, "rps": rps})
        print(f"race {race_no}: " +
              "  ".join(f"{l} {times[l]:.3f}s ({rps[l]:,} req/s)" for l in LANGS) +
              f"  -> winner {winner} (RoLang streak {streak})", flush=True)
        with open(os.path.join(HERE, "races.json"), "w") as f:
            json.dump({"workers": workers, "requests_per_race": total,
                       "target_streak": target, "races": races,
                       "final_streak": streak}, f, indent=1)

    med = {l: statistics.median([r["times"][l] for r in races]) for l in LANGS}
    print("\ndone: median race times " +
          ", ".join(f"{l} {med[l]:.3f}s" for l in sorted(LANGS, key=med.get)) +
          f" | RoLang final streak {streak} after {len(races)} races", flush=True)
    return 0 if streak >= target else 1


if __name__ == "__main__":
    sys.exit(main())
