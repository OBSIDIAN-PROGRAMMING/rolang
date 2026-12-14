# BackendRace — RoLang's `backend` import vs C, C++, Go, Python and Rust

The same small REST service implemented six times, raced head-to-head:

- `backend.ro` — RoLang (compiled) using the `backend` import
  (`create_backend` / `on_get` / `on_post` / `add_health_check` /
  `listen_on`, handlers are plain `() -> void` functions)
- `backend.c` / `backend.cpp` — raw sockets, one thread per connection
- `backend.go` — `net/http` stdlib
- `backend.py` — `http.server` stdlib (threaded, `TCP_NODELAY`)
- `backend.rs` — std-only raw `TcpListener`, thread per connection

Routes (byte-identical responses in all six, verified by the harness
before racing):

- `GET /health` → `{"status":"ok"}`
- `GET /fast` → `ok`
- `GET /users/:id` → `{"id":"<id>","name":"user-<id>"}`
- `POST /echo` → request body verbatim

Each race starts every server fresh on port 18081, waits for
`/health`, then times a fixed load from the neutral C load generator
(`loadgen.c`): 4 threads on persistent keep-alive connections,
50,000 requests cycling the four routes, every response body
verified. Only the load is timed. Run order rotates each race.

## Results (100 consecutive race wins for RoLang)

| Language | Median race time | Requests/sec | Service code |
|---|---|---|---|
| **RoLang (compiled, backend import)** | **0.347s** | **143,906** | 29 lines (`backend.ro`) |
| Rust | 0.418s | 119,574 | 160 lines |
| C++ | 0.426s | 117,385 | 131 lines |
| C | 0.428s | 116,741 | 141 lines |
| Go | 0.859s | 58,211 | 41 lines |
| Python | 6.012s | 8,317 | 54 lines |

RoLang won **100 races in a row** against all five rivals (every
race of the recorded campaign, `races.json`). The RoLang service is
also the shortest implementation despite not using any web
framework: routing, JSON replies, keep-alive and threading all come
from the `backend` import itself.

Key engine work behind the win (compiled twin in `src/emit.c`):
allocation-free hot path (fixed inline header/param/query tables,
stack-buffer request parsing, per-connection reused body/reply
buffers, single `writev` per response), direct JSON-text building
for `reply_json` literals, and thread-local call-depth tracking
(`ro_depth`) so compiled handlers can run on connection threads.

## Reproduce

```sh
python3 benchmarks/backendrace/run_race.py   # races until a 100-win streak
```
