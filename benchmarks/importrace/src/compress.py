import zlib, base64
msg = b"hello hello hello, compressible world! " * 200
ok = 0
t = 0
for _ in range(8000):
    packed = base64.b64encode(zlib.compress(msg))
    back = zlib.decompress(base64.b64decode(packed))
    t += len(back)
    if back == msg:
        ok += 1
print(f"ok={ok} t={t}")
