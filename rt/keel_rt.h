/* keel_rt.h: the hosted runtime shim's interface (docs/architecture/11-runtime-and-std.md).
 * Generated C includes this and nothing else. Part of the trusted base: kept small, read in full.
 */
#ifndef KEEL_RT_H
#define KEEL_RT_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#if __STDC_HOSTED__
#include <stdlib.h> /* malloc, realloc, free: std.vec and std.box (KEEL-074) */
#else
/* Freestanding (`-ffreestanding`, keel-trusted(7) INLINE ASSEMBLY): no libc headers. The
 * allocator std.vec and std.box call is the platform's, declared here; the freestanding runtime
 * of KEEL-084 supplies it. */
void* malloc(size_t size);
void* realloc(void* ptr, size_t size);
void free(void* ptr);
#endif

/* A Keel `str`: UTF-8 bytes, not NUL-terminated. */
typedef struct keel_str {
    const uint8_t* ptr;
    size_t len;
} keel_str;

/* A string literal as a keel_str; embedded NUL bytes count (sizeof, not strlen). */
#define KEEL_STR(lit) ((keel_str){(const uint8_t*)(lit), sizeof(lit) - 1})

/* `a == b` on two strs (KEEL-128): the same bytes. A loop, not memcmp: no libc is assumed. */
static inline int keel_str_eq(keel_str a, keel_str b) {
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

/* Writes all `len` bytes to file descriptor `fd` (1: stdout, 2: stderr), retrying short writes. */
void keel_write(int fd, const uint8_t* ptr, size_t len);

/* std.fs(3)'s files (KEEL-110). Each returns a file descriptor or a count >= 0, or an error:
 * -1 no such file, -2 refused, -3 anything else. A path is `len` bytes with no NUL in them and
 * at most 4095 of them. No allocation: the path is copied into a buffer on the stack. */
int64_t keel_fs_open(const uint8_t* path, size_t len, int32_t write);
int64_t keel_fs_size(int64_t fd);
int64_t keel_fs_read(int64_t fd, uint8_t* buf, size_t n);
int64_t keel_fs_write(int64_t fd, const uint8_t* buf, size_t n);
int32_t keel_fs_close(int64_t fd);

/* Prints `msg` to stderr and exits with status 101. Never returns. */
_Noreturn void keel_panic(const char* msg);

/* Keel's `panic(msg)` (keel-functions(7) BUILT-INS): `panic: <msg>` on stderr, exit status 101. */
_Noreturn void keel_panic_str(keel_str msg);

/* Keel's `unreachable()`: proven never reached (V0014), so this is only a last line of defence.
   Says so on stderr and exits with status 101. */
_Noreturn void keel_unreachable(void);

/* An extern's C symbol as the platform's assembler spells it (keel-trusted(7) EXTERN C, KEEL-081):
 * `KEEL_SYM("write")` is "write", or "_write" where C symbols carry an underscore. Each extern is
 * declared under its own Keel name and bound to the symbol, so a header's prototype never meets it.
 */
#define KEEL_STR_(x) #x
#define KEEL_XSTR_(x) KEEL_STR_(x)
#define KEEL_SYM(name) KEEL_XSTR_(__USER_LABEL_PREFIX__) name

/* Every Keel function's C linkage (KEEL-061): internal to the program's one C file, so the C
 * compiler may inline a function into its only caller, as it does a hand-written `static` one.
 * `unused`: a function nothing calls is no warning. What C calls from outside (`@export`'s wrapper,
 * keel_program_main, keel_panic_hook) and naked or `@section` functions keep external linkage. */
#if defined(__GNUC__) || defined(__clang__)
#define KEEL_FN static __attribute__((unused))
#else
#define KEEL_FN static
#endif

/* A failed run-time check of `--paranoid` (keel-build(1) PARANOID, KEEL-059):
 * `panic: <what> at <where>` on stderr, exit status 101, as a panic. */
_Noreturn void keel_trap(const char* what, const char* where);

/* keel test (KEEL-060, keel-test(1)): runs the `n` tests in order, each printing `ok <name>` or
 * `FAILED <name>` on stdout, then `<n> tests: <p> passed, <f> failed` (and `, <k> filtered out`
 * when `filtered` is not 0); exits 0 when every test passed, 1 otherwise. A failed expect, a panic
 * or a failed --paranoid check stops the test it is in, and the next one runs. */
_Noreturn void keel_test_main(const char* const* names, void (*const* tests)(void), uint64_t n,
                              uint64_t filtered);

/* A test's `expect(cond)` was false: `expect failed at <where>` on stderr; the test stops. */
_Noreturn void keel_expect_failed(const char* where);

/* std.io(3), W1. */
void keel_std_io_print(keel_str s);
void keel_std_io_println(keel_str s);
void keel_std_io_eprintln(keel_str s);
void keel_std_io_print_u64(uint64_t n);
void keel_std_io_println_u64(uint64_t n);
void keel_std_io_print_i64(int64_t n);
void keel_std_io_println_i64(int64_t n);

/* Freestanding (keel-build(1) TARGETS, KEEL-084): defined by the generated C, it calls the
 * program's @panic_handler with the message and the source position (empty when unknown), or
 * does nothing. keel_rt_free.c calls it once, then halts. */
void keel_panic_hook(keel_str msg, keel_str at);

/* Defined by the generated C: the program's `fn main()`. The runtime's main() calls it. */
void keel_program_main(void);

/* The program's arguments for `fn main(args: &[str]) -> i32` (keel-functions(7) ENTRY POINT,
 * KEEL-110): argv[0] first, each checked to be UTF-8, as every str is. `n` is set to their
 * number. An argument that is not UTF-8 ends the program with status 2 and a message. */
keel_str* keel_args(uint64_t* n);

/* Ends the program with `status`: the value of `fn main() -> i32`. */
_Noreturn void keel_exit(int32_t status);

#endif
