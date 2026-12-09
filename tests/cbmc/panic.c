/* RT-001 (KEEL-084): CBMC proves keel_rt_free.c's panic paths. Whichever entry point a program
 * reaches (keel_panic, keel_panic_str, keel_trap, keel_unreachable), the @panic_handler hook is
 * called once, with the message and position it was given, as whole strings; the runtime then
 * halts and never returns; and a panic inside the handler halts at once, with no second call.
 * `cbmc panic.c --function harness_panic`, from run.sh. */
#include "keel_rt_free.c"

#include <assert.h>

static unsigned hook_calls = 0;
static keel_str want_msg;
static keel_str want_at;
static _Bool nested = 0; /* the handler panics in turn */

_Bool nondet_bool(void);
unsigned nondet_unsigned(void);

static _Bool same(keel_str a, keel_str b) {
    if (a.len != b.len) {
        return 0;
    }
    for (size_t i = 0; i < a.len; ++i) {
        if (a.ptr[i] != b.ptr[i]) {
            return 0;
        }
    }
    return 1;
}

void keel_panic_hook(keel_str msg, keel_str at) {
    ++hook_calls;
    assert(same(msg, want_msg));
    assert(same(at, want_at));
    if (nested) {
        keel_panic("again"); /* must halt, not call the hook a second time */
    }
}

/* The only way out of a panic: the hook ran exactly once. */
void keel_cbmc_halt(void) {
    assert(hook_calls == 1);
    __CPROVER_assume(0);
}

static keel_str lit(const char* s, size_t n) {
    return (keel_str){(const uint8_t*)s, n};
}

void harness_panic(void) {
    nested = nondet_bool();
    static const char empty[] = "";
    static const char msg[] = "attempt to divide by zero";
    static const char where[] = "src/main.kl:12:5";
    const unsigned entry = nondet_unsigned() % 4;
    if (entry == 0) {
        want_msg = lit(msg, sizeof msg - 1);
        want_at = lit(empty, 0);
        keel_panic(msg);
    } else if (entry == 1) {
        /* a keel str may hold any bytes, NUL included, and carries its length */
        static const char bytes[] = {'a', '\0', 'b'};
        want_msg = lit(bytes, sizeof bytes);
        want_at = lit(empty, 0);
        keel_panic_str(want_msg);
    } else if (entry == 2) {
        want_msg = lit(msg, sizeof msg - 1);
        want_at = lit(where, sizeof where - 1);
        keel_trap(msg, where);
    } else {
        static const char u[] =
            "reached unreachable(), which keel prove proved impossible: a keel bug";
        want_msg = lit(u, sizeof u - 1);
        want_at = lit(empty, 0);
        keel_unreachable();
    }
    assert(0); /* not reached: a panic does not return */
}
