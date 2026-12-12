#!/usr/bin/env python3
# matmul.py -- matrix multiplication in Python.
# Two 500x500 wrapping-u64 matrices from an LCG, C = A x B,
# prints the wrapping total plus the corners.
# Same output as the other versions.
MASK = (1 << 64) - 1


def main() -> None:
    n = 500
    state = 88172645463325252

    def nxt():
        nonlocal state
        state = (state * 6364136223846793005 + 1442695040888963407) & MASK
        return (state // 8589934592) % 250

    a = [[nxt() for _ in range(n)] for _ in range(n)]
    b = [[nxt() for _ in range(n)] for _ in range(n)]
    bt = list(zip(*b))
    c = [[sum(x * y for x, y in zip(row, col)) & MASK for col in bt] for row in a]
    total = 0
    for row in c:
        for v in row:
            total = (total + v) & MASK
    print(f"sum={total} c00={c[0][0]} c01={c[0][1]} c10={c[1][0]} clast={c[n - 1][n - 1]}")


if __name__ == "__main__":
    main()
