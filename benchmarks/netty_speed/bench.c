#include <stdio.h>
#include <stdint.h>
int main(void) {
    int64_t total = 0;
    for (int64_t i = 0; i < 30000000; i++) {
        int64_t x = i % 1000;
        total += x * x;
    }
    printf("%lld\n", (long long)total);
    return 0;
}
