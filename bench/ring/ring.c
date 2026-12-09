/* bench/ring (KEEL-061): the bounded FIFO of ring.kl in C, with the same 2^25 pseudo-random
 * pushes and pops. */
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

#define CAP 1024
#define STEPS 33554432u

struct ring {
    uint32_t buf[CAP];
    size_t head, len;
};

static bool push(struct ring *r, uint32_t x) {
    if (r->len == CAP) return false;
    r->buf[(r->head + r->len) % CAP] = x;
    r->len += 1;
    return true;
}

static bool pop(struct ring *r, uint32_t *x) {
    if (r->len == 0) return false;
    *x = r->buf[r->head];
    r->head = (r->head + 1) % CAP;
    r->len -= 1;
    return true;
}

static uint64_t next(uint64_t x) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

int main(void) {
    static struct ring r;
    uint64_t seed = 88172645463325252ULL, check = 0;
    for (uint32_t k = 0; k < STEPS; ++k) {
        seed = next(seed);
        if (seed % 8 < 5) {
            if (!push(&r, (uint32_t)(seed >> 32))) check += 1;
        } else {
            uint32_t x;
            check = pop(&r, &x) ? check * 31 + x : check + 7;
        }
    }
    printf("%llu\n", (unsigned long long)check);
    return 0;
}
