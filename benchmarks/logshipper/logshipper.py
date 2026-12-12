#!/usr/bin/env python3
# logshipper.py -- event shipper in Python (standard library).
# Validates CSV lines, keeps the last valid record per id,
# emits deduped JSONL + incremental SHA-256.
# Same output as the other versions.
import hashlib
import sys


def main() -> None:
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/events.csv"
    h = hashlib.sha256()
    have = False
    pid = pts = pval = 0
    puser = paction = ""
    out = sys.stdout

    def emit() -> None:
        line = '{"id":%d,"ts":%d,"user":"%s","action":"%s","value":%d}' % (
            pid, pts, puser, paction, pval)
        out.write(line + "\n")
        h.update((line + "\n").encode())

    with open(path) as f:
        for raw in f:
            line = raw.rstrip("\n")
            if not line:
                continue
            parts = line.split(",")
            if len(parts) != 5 or any(p == "" for p in parts):
                continue
            if not (parts[0].isdigit() and parts[1].isdigit() and parts[4].isdigit()):
                continue
            rid = int(parts[0])
            if have and rid != pid:
                emit()
            have = True
            pid = rid
            pts = int(parts[1])
            puser = parts[2]
            paction = parts[3]
            pval = int(parts[4])
    if have:
        emit()
    print("sha256=" + h.hexdigest())


if __name__ == "__main__":
    main()
