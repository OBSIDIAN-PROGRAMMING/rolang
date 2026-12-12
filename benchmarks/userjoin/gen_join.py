#!/usr/bin/env python3
"""Generate the two-section join input for userjoin.

Section U: 100000 lines "U <id> <name>" (id 1..100000)
then a line "E", then 1,000,000 event lines "<id> <value>".

Deterministic (seed 20261222). Usage: gen_join.py <output-path>
"""
import random
import sys

WORDS = [
    "amber", "birch", "cedar", "delta", "ember", "falcon", "granite",
    "harbor", "iron", "juniper", "keepsake", "linden", "maple", "north",
    "onyx", "prairie", "quartz", "rowan", "sable", "tundra", "umbra",
    "velvet", "willow", "xenon", "yonder", "zephyr", "atlas", "basil",
    "cobalt", "dune", "elm", "fjord", "garnet", "hazel", "indigo",
    "jasper", "krill", "lotus", "magnet", "nimbus", "opal", "pumice",
    "quartz", "russet", "saffron", "topaz", "umber", "vale", "walnut",
    "yarrow", "zinc",
]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/join.csv"
    rng = random.Random(20261222)
    with open(path, "w") as f:
        for uid in range(1, 100001):
            f.write(f"U {uid} {WORDS[rng.randrange(len(WORDS))]}-{uid}\n")
        f.write("E\n")
        for _ in range(1_000_000):
            f.write(f"{rng.randrange(1, 100001)} {rng.randrange(1000)}\n")
    print(f"wrote {path} 1100001 lines")


if __name__ == "__main__":
    main()
