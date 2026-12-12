#!/usr/bin/env python3
"""Generate the events CSV for LogShipper.

Valid lines: <id>,<ts>,<user>,<action>,<value>
Ids 0..399999 arrive in groups (1-4 versions each, ascending);
the shipper keeps the LAST valid version of each id. About
0.2% of lines are malformed (missing field / non-numeric
value / empty id) and must be skipped.

Deterministic (seed 20261214). Usage: gen_events.py <output-path>
"""
import random
import sys

ACTIONS = ["login", "logout", "click", "view", "buy", "refund", "ship", "support"]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/events.csv"
    rng = random.Random(20261214)
    out = []
    for gid in range(400000):
        r = rng.random()
        versions = 1 if r < 0.4 else (2 if r < 0.7 else (3 if r < 0.9 else 4))
        for v in range(versions):
            ts = 1700000000 + gid * 13 + v * 7
            user = f"user{rng.randrange(50000)}"
            action = ACTIONS[rng.randrange(len(ACTIONS))]
            value = rng.randrange(1000000)
            if rng.random() < 0.002:
                kind = rng.randrange(3)
                if kind == 0:
                    out.append(f"{gid},{ts},{user},{action}\n")  # missing value
                elif kind == 1:
                    out.append(f"{gid},{ts},{user},{action},12a3\n")  # bad value
                else:
                    out.append(f",{ts},{user},{action},{value}\n")  # empty id
            else:
                out.append(f"{gid},{ts},{user},{action},{value}\n")
    with open(path, "w") as f:
        f.writelines(out)
    print(f"wrote {path} {len(out)} lines")


if __name__ == "__main__":
    main()
