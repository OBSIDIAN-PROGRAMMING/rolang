s = 0
for i in range(500000):
    f = 433920000 + (i % 1000)
    s += f % 100000
    s += 1
print(f"s={s}")
