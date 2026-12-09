/* bench/sort (KEEL-061): std.slice's heap sort written by hand in C, on the same 2^18 pseudo-random
 * u32s, 20 times: the same algorithm, so the ratio measures keel's code. */
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#define N 262144
#define ROUNDS 20
static uint64_t next(uint64_t x) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}
static size_t larger_child(const uint32_t* a, size_t i, size_t n) {
    size_t c = 2 * i + 1;
    if (c + 1 < n && a[c] < a[c + 1])
        return c + 1;
    return c;
}
static void sift_down(uint32_t* a, size_t s, size_t n) {
    size_t i = s;
    while (i < n / 2) {
        size_t c = larger_child(a, i, n);
        if (!(a[i] < a[c]))
            return;
        uint32_t t = a[i];
        a[i] = a[c];
        a[c] = t;
        i = c;
    }
}
static void heap_sort(uint32_t* a, size_t n) {
    if (n < 2)
        return;
    for (size_t s = n / 2; s > 0;) {
        --s;
        sift_down(a, s, n);
    }
    for (size_t end = n; end > 1;) {
        --end;
        uint32_t t = a[0];
        a[0] = a[end];
        a[end] = t;
        if (end > 1)
            sift_down(a, 0, end);
    }
}
static uint32_t a[N];
int main(void) {
    uint64_t seed = 88172645463325252ULL, check = 0;
    for (int r = 0; r < ROUNDS; ++r) {
        for (size_t i = 0; i < N; ++i) {
            seed = next(seed);
            a[i] = (uint32_t)(seed >> 32);
        }
        heap_sort(a, N);
        check = check * 31 + a[0] + a[N / 2] + a[N - 1];
    }
    printf("%llu\n", (unsigned long long)check);
    return 0;
}
