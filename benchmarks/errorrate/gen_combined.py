#!/usr/bin/env python3
"""Generate the combined-log input for errorrate.

Lines (Apache combined style):
  10.0.0.1 - - [11/Dec/2026:18:51:34 +0000] "GET /api/v1/users?id=42 HTTP/1.1" 200 5123 "ua-string-linux-x86"

Deterministic (seed 20261220). Usage: gen_combined.py <output-path>
"""
import random
import sys

PATHS = [
    "/api/v1/users", "/api/v1/orders", "/api/v1/search", "/api/v2/users",
    "/api/v2/search/suggest", "/api/v1/auth/login", "/api/v1/auth/refresh",
    "/api/v1/files/upload", "/api/v1/metrics/ingest", "/static/app.js",
    "/cdn/assets/logo.png", "/api/v1/orders/history", "/web/docs",
    "/api/v1/payments", "/api/v1/geo/lookup", "/api/v2/orders",
    "/api/v1/admin/stats", "/health", "/internal/healthz", "/api/v1/cart",
]
METHODS = ["GET", "POST", "PUT", "DELETE"]
UAS = [
    "Mozilla/5.0 (X11; Linux x86_64)",
    "curl/8.5.0 (Linux; x86_64)",
    "PostmanRuntime/7.32.3 (Linux)",
    "okhttp/4.9.3 (Android 13)",
]
STATUS = [200] * 70 + [301] * 5 + [404] * 15 + [500] * 10


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/combined.log"
    rng = random.Random(20261220)
    with open(path, "w") as f:
        for _ in range(1_000_000):
            ip = f"10.{rng.randrange(4)}.{rng.randrange(256)}.{rng.randrange(256)}"
            hh = rng.randrange(24); mm = rng.randrange(60); ss = rng.randrange(60)
            method = METHODS[rng.randrange(len(METHODS))]
            pth = PATHS[rng.randrange(len(PATHS))]
            if rng.random() < 0.4:
                pth += f"?id={rng.randrange(100000)}"
            st = STATUS[rng.randrange(len(STATUS))]
            byt = rng.randrange(10000)
            ua = UAS[rng.randrange(len(UAS))]
            f.write(f'{ip} - - [11/Dec/2026:{hh:02d}:{mm:02d}:{ss:02d} +0000] "{method} {pth} HTTP/1.1" {st} {byt} "{ua}"\n')
    print(f"wrote {path} 1000000 lines")


if __name__ == "__main__":
    main()
