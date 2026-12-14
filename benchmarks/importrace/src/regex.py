import re
text = "abc123def456ghi789jkl012" * 150
total = 0
lens = 0
for _ in range(3000):
    found = re.findall(r"[0-9]+", text)
    total += len(found)
    lens += sum(len(f) for f in found)
print(f"total={total} lens={lens}")
