total = 0
for i in range(30000000):
    x = i % 1000
    total += x * x
print(total)
