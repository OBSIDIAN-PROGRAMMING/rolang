red = "\x1b[31m"
blue = "\x1b[44m"
reset = "\x1b[0m"
yellow = "\x1b[93m"
parts = []
for _ in range(200000):
    parts.append(f"{red}red {blue} on blue{reset} and bright {yellow}")
t = sum(len(p) for p in parts)
print(f"t={t}")
