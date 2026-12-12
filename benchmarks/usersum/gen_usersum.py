#!/usr/bin/env python3
"""Generate the user-sum input for usersum.

Lines: <ts> <user_id> <value>
  ts       epoch seconds in 2026
  user_id  1..50000
  value    0..999999

Deterministic (seed 20261219). Usage: gen_usersum.py <output-path>
"""
import random
import sys


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/usersum.csv"
    rng = random.Random(20261219)
    with open(path, "w") as f:
        for _ in range(1_000_000):
            ts = 1767225600 + rng.randrange(31536000)
            f.write(f"{ts} {rng.randrange(1, 50001)} {rng.randrange(1000000)}\n")
    print(f"wrote {path} 1000000 lines")


if __name__ == "__main__":
    main()
