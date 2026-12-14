pins = [0]*64
analogv = [0]*64
def led(p, on):
    pins[p] = 1 if on else 0
def analog_read(p):
    return analogv[p]
s = 0
for _ in range(2000000):
    analogv[34] = 3000
    led(2, True)
    s += analog_read(34)
    led(2, False)
print(f"s={s}")
