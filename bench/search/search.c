/* bench/search (KEEL-061): a hand-written binary search, 2^23 lookups in 2^18 sorted u32s, as
 * search.kl does with std.slice.binary_search (the same midpoint, so the same index is found). */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>

#define N 262144
#define LOOKUPS 8388608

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

/* The index of an element equal to x, or -1. */
static long search(const uint32_t *a, size_t n, uint32_t x) {
    size_t lo = 0, hi = n;
    while (lo < hi) {
        size_t mid = lo + (hi - lo) / 2;
        if (a[mid] < x) {
            lo = mid + 1;
        } else if (a[mid] > x) {
            hi = mid;
        } else {
            return (long)mid;
        }
    }
    return -1;
}

static uint32_t a[N];

int main(void) {
    uint64_t seed = 88172645463325252ULL, check = 0;
    for (size_t i = 0; i < N; ++i) {
        seed = next(seed);
        a[i] = (uint32_t)(seed >> 46);
    }
    qsort(a, N, sizeof a[0], cmp); /* not timed against keel's: the lookups dominate */
    for (uint32_t k = 0; k < LOOKUPS; ++k) {
        seed = next(seed);
        long at = search(a, N, (uint32_t)(seed >> 46));
        check = at >= 0 ? check + (uint64_t)at + 1 : check * 3;
    }
    printf("%llu\n", (unsigned long long)check);
    return 0;
}
