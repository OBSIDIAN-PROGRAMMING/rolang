keys = [f"key{i}" for i in range(300000)]
m = {}
for i, k in enumerate(keys):
    m[k] = i
s = 0
for k in keys:
    s += m.get(k, -1)
print(f"s={s}")
