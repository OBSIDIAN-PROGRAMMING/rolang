#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>

static int64_t fib(int64_t n) {
    if (n < 2) return n;
    return fib(n - 1) + fib(n - 2);
}

int main(void) {
    int64_t f = fib(34);

    const int64_t W = 560, H = 560, MAX_ITER = 350;
    uint64_t total_iters = 0;
    int64_t escaped = 0;
    for (int64_t py = 0; py < H; py++) {
        double y = -1.5 + 3.0 * py / 559.0;
        for (int64_t px = 0; px < W; px++) {
            double x = -2.0 + 3.0 * px / 559.0;
            double zx = 0.0, zy = 0.0;
            int64_t iter = 0;
            while (iter < MAX_ITER && zx * zx + zy * zy <= 4.0) {
                double nx = zx * zx - zy * zy + x;
                zy = 2.0 * zx * zy + y;
                zx = nx;
                iter++;
            }
            total_iters += (uint64_t)iter;
            if (iter < MAX_ITER) escaped++;
        }
    }

    const int64_t NB = 240, STEPS = 54;
    int64_t *xs = malloc(NB * sizeof(int64_t));
    int64_t *ys = malloc(NB * sizeof(int64_t));
    int64_t *vxs = calloc(NB, sizeof(int64_t));
    int64_t *vys = calloc(NB, sizeof(int64_t));
    int64_t *axs = calloc(NB, sizeof(int64_t));
    int64_t *ays = calloc(NB, sizeof(int64_t));
    uint64_t seed = 88172645463325252ULL;
    for (int64_t i = 0; i < NB; i++) {
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        xs[i] = (int64_t)((seed >> 33) % 200000ULL) - 100000;
        seed = seed * 6364136223846793005ULL + 1442695040888963407ULL;
        ys[i] = (int64_t)((seed >> 33) % 200000ULL) - 100000;
    }
    const int64_t G = 1000000000LL, SOFT = 1000000000LL;
    for (int64_t step = 0; step < STEPS; step++) {
        for (int64_t i = 0; i < NB; i++) {
            int64_t ax = 0, ay = 0;
            for (int64_t j = 0; j < NB; j++) {
                if (j == i) continue;
                int64_t dx = xs[j] - xs[i];
                int64_t dy = ys[j] - ys[i];
                int64_t d2 = dx * dx + dy * dy + SOFT;
                ax += dx * G / d2;
                ay += dy * G / d2;
            }
            axs[i] = ax;
            ays[i] = ay;
        }
        for (int64_t i = 0; i < NB; i++) {
            vxs[i] += axs[i];
            vys[i] += ays[i];
            xs[i] += vxs[i] / 1024;
            ys[i] += vys[i] / 1024;
        }
    }
    uint64_t total = 0;
    for (int64_t i = 0; i < NB; i++) {
        total += (uint64_t)xs[i] * (uint64_t)(i + 1) + (uint64_t)ys[i] * (uint64_t)(131 * i + 7);
    }
    printf("fib=%lld mandel_iters=%llu escaped=%lld nbody=%llu\n",
           (long long)f, (unsigned long long)total_iters,
           (long long)escaped, (unsigned long long)total);
    return 0;
}
