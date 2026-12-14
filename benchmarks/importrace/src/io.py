import sys
s = 0
with open(sys.argv[1]) as f:
    for line in f:
        line = line.strip()
        if line:
            s += int(line)
print(f"s={s}")
