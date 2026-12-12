/* matmul.c -- matrix multiplication in C.
 * Two 500x500 wrapping-u64 matrices from an LCG, C = A x B in
 * i-j-k order, prints the wrapping total plus the corners.
 * Same output as the other versions. */
#include <stdio.h>
#include <stdlib.h>
#include <stdint.h>

int main(void) {
    const long n = 500;
    uint64_t *a = malloc((size_t)n * n * sizeof(uint64_t));
    uint64_t *b = malloc((size_t)n * n * sizeof(uint64_t));
    uint64_t *c = calloc((size_t)n * n, sizeof(uint64_t));
    if (!a || !b || !c) return 1;
    uint64_t state = 88172645463325252ULL;
    for (long i = 0; i < n * n; i++) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        a[i] = (state / 8589934592ULL) % 250;
    }
    for (long i = 0; i < n * n; i++) {
        state = state * 6364136223846793005ULL + 1442695040888963407ULL;
        b[i] = (state / 8589934592ULL) % 250;
    }
    for (long i = 0; i < n; i++) {
        for (long j = 0; j < n; j++) {
            uint64_t s = 0;
            for (long k = 0; k < n; k++) s += a[i * n + k] * b[k * n + j];
            c[i * n + j] = s;
        }
    }
    uint64_t sum = 0;
    for (long t = 0; t < n * n; t++) sum += c[t];
    printf("sum=%llu c00=%llu c01=%llu c10=%llu clast=%llu\n",
           (unsigned long long)sum, (unsigned long long)c[0],
           (unsigned long long)c[1], (unsigned long long)c[n],
           (unsigned long long)c[n * n - 1]);
    return 0;
}
