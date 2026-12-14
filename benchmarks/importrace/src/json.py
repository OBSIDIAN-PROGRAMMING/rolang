import json
arr = [i * 7 % 1000 for i in range(200)]
parts = [json.dumps(arr, separators=(",", ":")) for _ in range(30000)]
t = sum(len(p) for p in parts)
data = json.loads(parts[123])
print(f"t={t} v={data[3]}")
