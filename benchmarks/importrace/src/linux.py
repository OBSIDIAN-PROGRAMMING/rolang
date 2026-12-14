import subprocess
s = 0
for _ in range(500):
    s += subprocess.run(["/bin/true"]).returncode
print(f"s={s}")
