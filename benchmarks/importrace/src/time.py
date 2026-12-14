import datetime
parts = []
for i in range(800000):
    parts.append(datetime.datetime.utcfromtimestamp(1700000000).strftime("%Y-%m-%d %H:%M:%S"))
t = sum(len(p) for p in parts)
print(f"t={t}")
