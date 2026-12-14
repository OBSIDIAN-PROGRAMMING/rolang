import sys
for i in range(200000):
    print(f"error[file]: bad {i} {i}", file=sys.stderr)
