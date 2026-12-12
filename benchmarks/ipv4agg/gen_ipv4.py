#!/usr/bin/env python3
"""Generate the IPv4 aggregation input for ipv4agg.

Lines: <ipv4> <status> <bytes>
  o1 in {10,172,192,203}, o2 in 0..63, o3/o4 in 0..255
  status weighted 200/404/500/301, bytes 0..9999

Deterministic (seed 20261218). Usage: gen_ipv4.py <output-path>
"""
import random
import sys

O1 = [10, 172, 192, 203]
STATUS = [200] * 70 + [404] * 15 + [500] * 10 + [301] * 5


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/ipv4.log"
    rng = random.Random(20261218)
    with open(path, "w") as f:
        for _ in range(1_000_000):
            ip = f"{O1[rng.randrange(len(O1))]}.{rng.randrange(64)}.{rng.randrange(256)}.{rng.randrange(256)}"
            f.write(f"{ip} {STATUS[rng.randrange(len(STATUS))]} {rng.randrange(10000)}\n")
    print(f"wrote {path} 1000000 lines")


if __name__ == "__main__":
    main()
