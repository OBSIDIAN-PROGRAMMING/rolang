n = 0
s = 0
while True:
    raw = 777 + (n % 251)
    s += raw
    n += 1
    if n >= 20000000:
        break
print(f"s={s} n={n}")
