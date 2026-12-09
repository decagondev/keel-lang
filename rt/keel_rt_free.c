/* keel_rt_free.c: the freestanding runtime (keel-build(1) TARGETS, KEEL-084).
 * What C compilers call even in freestanding code (memcpy, memmove, memset, memcmp), and the panic
 * entry points: they call the program's @panic_handler through keel_panic_hook, which the
 * generated C defines, and then halt. No libc, no allocation, and one piece of global state: a
 * guard, so a panic inside the handler halts at once. Proven memory-safe and correct with CBMC
 * (tests/cbmc/, RT-001). Part of the trusted base: kept small, read in full.
 */
#include "keel_rt.h"

#include <stdint.h>

/* GCC may turn the loops below back into calls of the very function they define, even with
 * -ffreestanding; this stops it. Clang does not do so in freestanding code. */
#if defined(__GNUC__) && !defined(__clang__)
#define KEEL_NO_IDIOM __attribute__((optimize("no-tree-loop-distribute-patterns")))
#else
#define KEEL_NO_IDIOM
#endif

KEEL_NO_IDIOM void* memcpy(void* restrict dst, const void* restrict src, size_t n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    for (size_t i = 0; i < n; ++i) {
        d[i] = s[i];
    }
    return dst;
}

/* Overlap allowed: forward when the destination starts below the source, else backward, so
 * no byte is read after it was written. The addresses are compared as integers, which C defines
 * for any two pointers. */
KEEL_NO_IDIOM void* memmove(void* dst, const void* src, size_t n) {
    unsigned char* d = (unsigned char*)dst;
    const unsigned char* s = (const unsigned char*)src;
    if ((uintptr_t)d < (uintptr_t)s) {
        for (size_t i = 0; i < n; ++i) {
            d[i] = s[i];
        }
    } else {
        for (size_t i = n; i > 0; --i) {
            d[i - 1] = s[i - 1];
        }
    }
    return dst;
}

KEEL_NO_IDIOM void* memset(void* dst, int c, size_t n) {
    unsigned char* d = (unsigned char*)dst;
    for (size_t i = 0; i < n; ++i) {
        d[i] = (unsigned char)c;
    }
    return dst;
}

/* The difference of the first bytes that differ, as unsigned chars, or 0. */
int memcmp(const void* a, const void* b, size_t n) {
    const unsigned char* x = (const unsigned char*)a;
    const unsigned char* y = (const unsigned char*)b;
    for (size_t i = 0; i < n; ++i) {
        if (x[i] != y[i]) {
            return (int)x[i] - (int)y[i];
        }
    }
    return 0;
}

static size_t keel_strlen(const char* s) {
    size_t len = 0;
    while (s[len] != '\0') {
        ++len;
    }
    return len;
}

/* Set while the handler runs: a panic inside it halts at once. */
static int keel_panicking = 0;

#ifdef __CPROVER__
/* tests/cbmc: checks what a harness claims about the halt, then ends the path, which a loop that
 * never ends cannot do for a bounded model checker. In no build. */
void keel_cbmc_halt(void);
#endif

static _Noreturn void keel_halt(void) {
#ifdef __CPROVER__
    keel_cbmc_halt();
#endif
    for (;;) {
    }
}

static _Noreturn void keel_handle(keel_str msg, keel_str at) {
    if (keel_panicking == 0) {
        keel_panicking = 1;
        keel_panic_hook(msg, at);
    }
    keel_halt();
}

static keel_str keel_cstr(const char* s) {
    return (keel_str){(const uint8_t*)s, keel_strlen(s)};
}

_Noreturn void keel_panic(const char* msg) {
    keel_handle(keel_cstr(msg), keel_cstr(""));
}

_Noreturn void keel_panic_str(keel_str msg) {
    keel_handle(msg, keel_cstr(""));
}

_Noreturn void keel_trap(const char* what, const char* where) {
    keel_handle(keel_cstr(what), keel_cstr(where));
}

_Noreturn void keel_unreachable(void) {
    keel_panic("reached unreachable(), which keel prove proved impossible: a keel bug");
}
