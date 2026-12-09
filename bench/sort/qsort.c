/* bench/sort (KEEL-061): C's own qsort on 2^18 pseudo-random u32s, 20 times, as sort.kl does with
 * std.slice.sort: the library each language comes with. */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define N 262144
#define ROUNDS 20

static uint64_t next(uint64_t x) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

static int cmp(const void *p, const void *q) {
    uint32_t a = *(const uint32_t *)p, b = *(const uint32_t *)q;
    return (a > b) - (a < b);
}

static uint32_t a[N];

int main(void) {
    uint64_t seed = 88172645463325252ULL, check = 0;
    for (int r = 0; r < ROUNDS; ++r) {
        for (size_t i = 0; i < N; ++i) {
            seed = next(seed);
            a[i] = (uint32_t)(seed >> 32);
        }
        qsort(a, N, sizeof a[0], cmp);
        check = check * 31 + a[0] + a[N / 2] + a[N - 1];
    }
    printf("%llu\n", (unsigned long long)check);
    return 0;
}
