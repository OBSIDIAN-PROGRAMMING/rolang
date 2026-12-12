#!/usr/bin/env python3
"""Generate the calendar input for calendar.

Lines: <YYYY-MM-DD> <value> with valid dates in 1900..2100.
Deterministic (seed 20261221). Usage: gen_calendar.py <output-path>
"""
import datetime
import random
import sys


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/calendar.log"
    rng = random.Random(20261221)
    base = datetime.date(1900, 1, 1)
    span = (datetime.date(2100, 12, 31) - base).days
    with open(path, "w") as f:
        for _ in range(1_000_000):
            d = base + datetime.timedelta(days=rng.randrange(span + 1))
            f.write(f"{d.isoformat()} {rng.randrange(1000000)}\n")
    print(f"wrote {path} 1000000 lines")


if __name__ == "__main__":
    main()
