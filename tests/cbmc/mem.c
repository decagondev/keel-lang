/* RT-001 (KEEL-084): CBMC proves keel_rt_free.c's memcpy, memmove, memset and memcmp memory-safe
 * and correct, for every length up to N and every content: each harness below states the
 * function's C11 meaning as assertions over the bytes. run.sh checks it with
 * --bounds-check --pointer-check and the overflow checks, unwinding every loop fully.
 * One harness per run: `cbmc mem.c --function <harness>`. */
#include "keel_rt_free.c"

#include <assert.h>

#define N 6

void keel_panic_hook(keel_str msg, keel_str at) {
    (void)msg;
    (void)at;
}
void keel_cbmc_halt(void) {
    __CPROVER_assume(0);
}

size_t nondet_size(void);
int nondet_int(void);

void harness_memcpy(void) {
    unsigned char src[N];
    unsigned char dst[N];
    unsigned char before[N];
    for (size_t i = 0; i < N; ++i) {
        before[i] = dst[i];
    }
    const size_t n = nondet_size();
    __CPROVER_assume(n <= N);
    void* r = memcpy(dst, src, n);
    assert(r == dst);
    for (size_t i = 0; i < N; ++i) {
        assert(dst[i] == (i < n ? src[i] : before[i]));
    }
}

/* Source and destination in one buffer, at any offsets: every overlap, either way round. */
void harness_memmove(void) {
    unsigned char buf[2 * N];
    unsigned char before[2 * N];
    for (size_t i = 0; i < 2 * N; ++i) {
        before[i] = buf[i];
    }
    const size_t n = nondet_size();
    const size_t d = nondet_size();
    const size_t s = nondet_size();
    __CPROVER_assume(n <= N && d <= N && s <= N);
    void* r = memmove(buf + d, buf + s, n);
    assert(r == buf + d);
    for (size_t i = 0; i < 2 * N; ++i) {
        if (i >= d && i < d + n) {
            assert(buf[i] == before[s + (i - d)]);
        } else {
            assert(buf[i] == before[i]);
        }
    }
}

void harness_memset(void) {
    unsigned char dst[N];
    unsigned char before[N];
    for (size_t i = 0; i < N; ++i) {
        before[i] = dst[i];
    }
    const size_t n = nondet_size();
    const int c = nondet_int();
    __CPROVER_assume(n <= N);
    void* r = memset(dst, c, n);
    assert(r == dst);
    for (size_t i = 0; i < N; ++i) {
        assert(dst[i] == (i < n ? (unsigned char)c : before[i]));
    }
}

/* 0 exactly when the first n bytes agree; else the sign of the first differing pair, compared
 * as unsigned char. */
void harness_memcmp(void) {
    unsigned char a[N];
    unsigned char b[N];
    const size_t n = nondet_size();
    __CPROVER_assume(n <= N);
    const int r = memcmp(a, b, n);
    size_t k = 0;
    while (k < n && a[k] == b[k]) {
        ++k;
    }
    if (k == n) {
        assert(r == 0);
    } else {
        assert(a[k] < b[k] ? r < 0 : r > 0);
    }
}
