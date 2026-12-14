import os, sys
d = sys.argv[1]
names = [n for n in os.listdir(d) if not n.startswith(".")]
t = 0
for _rep in range(8):
    for n in names:
        with open(os.path.join(d, n), "rb") as f:
            t += len(f.read())
print(f"t={t} n={len(names)}")
