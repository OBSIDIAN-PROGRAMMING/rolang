#!/usr/bin/env python3
"""Generate the NDJSON input for ndjson.

Lines: {"id":<n>,"user":"<word>","action":"<word>","value":<n>}
with keys in exactly that order, no spaces.
Deterministic (seed 20261217). Usage: gen_ndjson.py <output-path>
"""
import random
import sys

ACTIONS = ["login", "logout", "click", "view", "buy", "refund", "ship", "support"]


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/events.jsonl"
    rng = random.Random(20261217)
    with open(path, "w") as f:
        for i in range(1_000_000):
            user = f"user{rng.randrange(50000)}"
            action = ACTIONS[rng.randrange(len(ACTIONS))]
            value = rng.randrange(1000000)
            f.write('{"id":%d,"user":"%s","action":"%s","value":%d}\n' % (i, user, action, value))
    print(f"wrote {path} 1000000 lines")


if __name__ == "__main__":
    main()
