import sys, urllib.request
url = f"http://127.0.0.1:{sys.argv[1]}/"
t = 0
for _ in range(6000):
    with urllib.request.urlopen(url) as r:
        t += len(r.read())
print(f"t={t}")
