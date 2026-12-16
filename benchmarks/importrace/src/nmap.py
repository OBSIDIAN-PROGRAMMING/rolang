import subprocess
out = subprocess.run(["nmap", "-p", "22,80,443", "--open", "-T4", "127.0.0.1"],
                     capture_output=True, text=True).stdout
def b(x): return "true" if x else "false"
print(f"p22={b('22/tcp' in out)} p80={b('80/tcp' in out)} p443={b('443/tcp' in out)} len={b(len(out) > 0)}")
