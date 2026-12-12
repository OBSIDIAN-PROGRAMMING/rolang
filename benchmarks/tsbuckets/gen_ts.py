#!/usr/bin/env python3
"""Generate the timestamp-bucket input for tsbuckets.

Lines: <host> <YYYY-MM-DDTHH:MM:SSZ> <value>
  host   web-00 .. web-119
  ts     random second in 2026 (UTC)
  value  integer 0 .. 999999

Deterministic (seed 20261215). Usage: gen_ts.py <output-path>
"""
import random
import sys
import time


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/ts.log"
    rng = random.Random(20261215)
    base = 1767225600  # 2026-01-01T00:00:00Z
    out = []
    for _ in range(1_000_000):
        host = f"web-{rng.randrange(120):02d}"
        ts = time.strftime("%Y-%m-%dT%H:%M:%SZ", time.gmtime(base + rng.randrange(365 * 86400)))
        out.append(f"{host} {ts} {rng.randrange(1000000)}\n")
    with open(path, "w") as f:
        f.writelines(out)
    print(f"wrote {path} 1000000 lines")


if __name__ == "__main__":
    main()
