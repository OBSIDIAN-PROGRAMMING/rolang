import uuid
t = 0
v = 0
for _ in range(1000000):
    s = str(uuid.uuid4())
    if s[14] == '4':
        t += 1
    if s[19] in '89ab':
        v += 1
    t += len(s)
print(f"t={t} v={v}")
