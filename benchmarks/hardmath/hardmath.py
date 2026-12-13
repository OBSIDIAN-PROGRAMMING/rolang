#!/usr/bin/env python3
import sys
sys.setrecursionlimit(100000)

FIBN = 34
W = 560
H = 560
MAX_ITER = 350
NB = 240
STEPS = 54


def fib(n):
    if n < 2:
        return n
    return fib(n - 1) + fib(n - 2)


def tdiv(a, b):
    q = abs(a) // b
    return -q if a < 0 else q


def nbody(nb, steps):
    xs = []
    ys = []
    vxs = []
    vys = []
    axs = []
    ays = []
    seed = 88172645463325252
    M = (1 << 64) - 1
    for _ in range(nb):
        seed = (seed * 6364136223846793005 + 1442695040888963407) & M
        xs.append((seed >> 33) % 200000 - 100000)
        seed = (seed * 6364136223846793005 + 1442695040888963407) & M
        ys.append((seed >> 33) % 200000 - 100000)
        vxs.append(0)
        vys.append(0)
        axs.append(0)
        ays.append(0)
    g = 1000000000
    soft = 1000000000
    for _step in range(steps):
        for i in range(nb):
            axs[i] = 0
            ays[i] = 0
        for i in range(nb):
            xi = xs[i]
            yi = ys[i]
            ax = 0
            ay = 0
            for j in range(nb):
                if j == i:
                    continue
                dx = xs[j] - xi
                dy = ys[j] - yi
                d2 = dx * dx + dy * dy + soft
                ax += tdiv(dx * g, d2)
                ay += tdiv(dy * g, d2)
            axs[i] = ax
            ays[i] = ay
        for i in range(nb):
            vxs[i] += axs[i]
            vys[i] += ays[i]
            xs[i] += tdiv(vxs[i], 1024)
            ys[i] += tdiv(vys[i], 1024)
    total = 0
    for i in range(nb):
        total = (total + (xs[i] & M) * (i + 1) + (ys[i] & M) * (131 * i + 7)) & M
    return total


def main():
    f = fib(FIBN)
    total_iters = 0
    escaped = 0
    for py in range(H):
        y = -1.5 + 3.0 * py / 559.0
        for px in range(W):
            x = -2.0 + 3.0 * px / 559.0
            zx = 0.0
            zy = 0.0
            it = 0
            while it < MAX_ITER and zx * zx + zy * zy <= 4.0:
                nx = zx * zx - zy * zy + x
                zy = 2.0 * zx * zy + y
                zx = nx
                it += 1
            total_iters += it
            if it < MAX_ITER:
                escaped += 1
    nbv = nbody(NB, STEPS)
    print(f"fib={f} mandel_iters={total_iters} escaped={escaped} nbody={nbv}")


main()
