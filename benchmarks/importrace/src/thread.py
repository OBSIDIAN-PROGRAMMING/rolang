from concurrent.futures import ThreadPoolExecutor
def work(x):
    s = 0
    for i in range(x):
        s += i % 7
    return s
with ThreadPoolExecutor(max_workers=8) as ex:
    s = sum(ex.map(work, [30000000]*8))
print(f"s={s}")
