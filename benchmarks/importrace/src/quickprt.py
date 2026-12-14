parts = []
for i in range(300000):
    parts.append(f"{i:08d}|{i:x}|{i*0.5:.2f}|{i}")
t = sum(len(p) for p in parts)
print(f"t={t}")
