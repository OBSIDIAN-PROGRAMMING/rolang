import os
t = 0
for i in range(600000):
    joined = os.path.join("/tmp/a/b", f"file{i}.txt")
    t += len(joined) + len(os.path.dirname(joined)) + len(os.path.basename(joined))
print(f"t={t}")
