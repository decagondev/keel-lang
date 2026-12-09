/* bench/insertion (KEEL-061): a hand-written insertion sort (swapping, as std.slice's does) on
 * 2^17 arrays of 32 pseudo-random u32s, as insertion.kl does. */
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

#define ROUNDS 131072

static uint64_t next(uint64_t x) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

static void insertion_sort(uint32_t *a, size_t n) {
    for (size_t i = 1; i < n; ++i) {
        for (size_t j = i; j > 0 && a[j - 1] > a[j]; --j) {
            uint32_t t = a[j - 1];
            a[j - 1] = a[j];
            a[j] = t;
        }
    }
}

int main(void) {
    uint32_t a[32];
    uint64_t seed = 88172645463325252ULL, check = 0;
    for (uint32_t r = 0; r < ROUNDS; ++r) {
        for (size_t i = 0; i < 32; ++i) {
            seed = next(seed);
            a[i] = (uint32_t)(seed >> 32);
        }
        insertion_sort(a, 32);
        check = check * 31 + a[0] + a[16] + a[31];
    }
    printf("%llu\n", (unsigned long long)check);
    return 0;
}
