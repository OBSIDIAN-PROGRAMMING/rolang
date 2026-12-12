#!/usr/bin/env python3
"""Generate the 64 MiB binary input for sha256stream.

Bytes are deterministic (seed 42) with NUL bytes replaced by
0x01 (hash input files in this suite are arbitrary bytes
except NUL, matching what all implementations hash).
"""
import random
import sys


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/sha_input.bin"
    data = random.Random(42).randbytes(64 * 1024 * 1024).replace(b"\x00", b"\x01")
    with open(path, "wb") as f:
        f.write(data)
    print(f"wrote {path} {len(data)} bytes")


if __name__ == "__main__":
    main()
