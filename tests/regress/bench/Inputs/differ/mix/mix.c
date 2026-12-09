/* A fixture benchmark (KEEL-061): one step fewer than mix.kl takes. */
#include <stdint.h>
#include <stdio.h>
int main(void) {
    uint64_t x = 88172645463325252ULL;
    for (uint32_t k = 0; k < 3999999; ++k) {
        x ^= x << 13;
        x ^= x >> 7;
        x ^= x << 17;
    }
    printf("%llu\n", (unsigned long long)x);
    return 0;
}
