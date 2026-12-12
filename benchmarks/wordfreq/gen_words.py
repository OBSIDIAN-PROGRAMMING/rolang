#!/usr/bin/env python3
"""Generate the word-frequency input for wordfreq.

Each of 1,000,000 lines holds 10 words drawn uniformly from
the 36-word vocabulary below, joined by single spaces.
Deterministic (seed 20261216). Usage: gen_words.py <output-path>
"""
import random
import sys

VOCAB = ['request', 'completed', 'failed', 'timeout', 'retry', 'queue', 'cache', 'miss', 'hit', 'slow', 'upstream', 'db', 'lock', 'token', 'session', 'payment', 'invoice', 'delivery', 'worker', 'job', 'batch', 'index', 'query', 'connection', 'gateway', 'auth', 'user', 'profile', 'media', 'static', 'asset', 'config', 'deploy', 'health', 'check', 'packet']


def main():
    path = sys.argv[1] if len(sys.argv) > 1 else "/tmp/opencode/words.log"
    rng = random.Random(20261216)
    with open(path, "w") as f:
        for _ in range(1_000_000):
            f.write(" ".join(VOCAB[rng.randrange(len(VOCAB))] for _ in range(10)) + "\n")
    print(f"wrote {path} 1000000 lines")


if __name__ == "__main__":
    main()
