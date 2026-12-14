import hashlib
chunk = b"0123456789abcdef0123456789abcdef0123456789abcdef0123456789abcdef"
t = 0
for _ in range(6000):
    h = hashlib.sha256()
    for _ in range(200):
        h.update(chunk)
    hx = h.hexdigest()
    t += len(hx) + ord(hx[0])
print(f"t={t}")
