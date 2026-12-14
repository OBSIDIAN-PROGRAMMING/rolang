s = 0
pin27 = 0
for _ in range(1000000):
    pin27 = 1
    s += pin27
    s += int(52.25)
print(f"s={s}")
