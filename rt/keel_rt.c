/* keel_rt.c: the hosted runtime shim (docs/architecture/11-runtime-and-std.md, KEEL-054).
 * The C entry point, output, std.io's W1 functions over keel_write, std.fs(3)'s files, and the
 * arguments of `fn main(args: &[str])` (KEEL-110). Trusted: no undefined behaviour. One
 * allocation, the arguments' array, made once and never freed. Global state: the test keel test
 * is running, so a panic in it ends that test (KEEL-060), and argc and argv, set by main.
 * Verified with CBMC from W5.
 */
#define _POSIX_C_SOURCE 200809L /* -std=c11 hides POSIX: open, fstat, O_CLOEXEC */

#include "keel_rt.h"

#include <errno.h>
#include <fcntl.h>
#include <setjmp.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

void keel_write(int fd, const uint8_t* ptr, size_t len) {
    while (len > 0) {
        const ssize_t n = write(fd, ptr, len);
        if (n < 0) {
            if (errno == EINTR) {
                continue;
            }
            return; /* a closed pipe: the output has nowhere to go */
        }
        ptr += (size_t)n;
        len -= (size_t)n;
    }
}

/* ---- std.fs(3) (KEEL-110) */

static int64_t keel_fs_error(void) {
    if (errno == ENOENT || errno == ENOTDIR) {
        return -1;
    }
    return errno == EACCES || errno == EPERM || errno == EROFS ? -2 : -3;
}

int64_t keel_fs_open(const uint8_t* path, size_t len, int32_t write) {
    char name[4096];
    if (len >= sizeof name || memchr(path, 0, len) != NULL) {
        return -3;
    }
    memcpy(name, path, len);
    name[len] = '\0';
    int fd;
    do {
        fd = write != 0 ? open(name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666)
                        : open(name, O_RDONLY | O_CLOEXEC);
    } while (fd < 0 && errno == EINTR);
    return fd < 0 ? keel_fs_error() : (int64_t)fd;
}

int64_t keel_fs_size(int64_t fd) {
    struct stat st;
    if (fstat((int)fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 0) {
        return -3; /* a directory, a pipe or a device has no size to read */
    }
    return (int64_t)st.st_size;
}

int64_t keel_fs_read(int64_t fd, uint8_t* buf, size_t n) {
    ssize_t got;
    do {
        got = read((int)fd, buf, n);
    } while (got < 0 && errno == EINTR);
    return got < 0 ? -3 : (int64_t)got;
}

int64_t keel_fs_write(int64_t fd, const uint8_t* buf, size_t n) {
    ssize_t put;
    do {
        put = write((int)fd, buf, n);
    } while (put < 0 && errno == EINTR);
    return put < 0 ? -3 : (int64_t)put;
}

int32_t keel_fs_close(int64_t fd) {
    return close((int)fd) == 0 ? 0 : -3;
}

/* Where a panic in a test goes back to (keel_test_main), or null outside a test. */
static jmp_buf* keel_test_jump = NULL;

/* Stops the running test, if there is one; otherwise returns, and the caller exits. */
static void keel_end_test(void) {
    if (keel_test_jump != NULL) {
        longjmp(*keel_test_jump, 1);
    }
}

_Noreturn void keel_panic(const char* msg) {
    size_t len = 0;
    while (msg[len] != '\0') {
        ++len;
    }
    keel_write(2, (const uint8_t*)"panic: ", 7);
    keel_write(2, (const uint8_t*)msg, len);
    keel_write(2, (const uint8_t*)"\n", 1);
    keel_end_test();
    _Exit(101);
}

_Noreturn void keel_panic_str(keel_str msg) {
    keel_write(2, (const uint8_t*)"panic: ", 7);
    keel_write(2, msg.ptr, msg.len);
    keel_write(2, (const uint8_t*)"\n", 1);
    keel_end_test();
    _Exit(101);
}

static size_t keel_strlen(const char* s) {
    size_t len = 0;
    while (s[len] != '\0') {
        ++len;
    }
    return len;
}

_Noreturn void keel_trap(const char* what, const char* where) {
    keel_write(2, (const uint8_t*)"panic: ", 7);
    keel_write(2, (const uint8_t*)what, keel_strlen(what));
    keel_write(2, (const uint8_t*)" at ", 4);
    keel_write(2, (const uint8_t*)where, keel_strlen(where));
    keel_write(2, (const uint8_t*)"\n", 1);
    keel_end_test();
    _Exit(101);
}

_Noreturn void keel_unreachable(void) {
    keel_panic("reached unreachable(), which keel prove proved impossible: a keel bug");
}

static const uint8_t newline = '\n';

void keel_std_io_print(keel_str s) {
    keel_write(1, s.ptr, s.len);
}

void keel_std_io_println(keel_str s) {
    keel_write(1, s.ptr, s.len);
    keel_write(1, &newline, 1);
}

void keel_std_io_eprintln(keel_str s) {
    keel_write(2, s.ptr, s.len);
    keel_write(2, &newline, 1);
}

/* The decimal digits of `n` at the end of `buf` (20 digits are enough for 2^64 - 1). */
static size_t decimal(uint64_t n, uint8_t buf[20]) {
    size_t at = 20;
    do {
        buf[--at] = (uint8_t)('0' + (n % 10));
        n /= 10;
    } while (n != 0);
    return at;
}

void keel_std_io_print_u64(uint64_t n) {
    uint8_t buf[20];
    const size_t at = decimal(n, buf);
    keel_write(1, buf + at, 20 - at);
}

void keel_std_io_println_u64(uint64_t n) {
    keel_std_io_print_u64(n);
    keel_write(1, &newline, 1);
}

void keel_std_io_print_i64(int64_t n) {
    /* The magnitude in unsigned arithmetic: -INT64_MIN does not fit int64_t. */
    const uint64_t magnitude = n < 0 ? (uint64_t)0 - (uint64_t)n : (uint64_t)n;
    if (n < 0) {
        keel_write(1, (const uint8_t*)"-", 1);
    }
    keel_std_io_print_u64(magnitude);
}

void keel_std_io_println_i64(int64_t n) {
    keel_std_io_print_i64(n);
    keel_write(1, &newline, 1);
}

_Noreturn void keel_expect_failed(const char* where) {
    keel_write(2, (const uint8_t*)"expect failed at ", 17);
    keel_write(2, (const uint8_t*)where, keel_strlen(where));
    keel_write(2, (const uint8_t*)"\n", 1);
    keel_end_test();
    _Exit(101); /* expect outside a test: the checker forbids it */
}

static void keel_test_line(const char* verdict, const char* name) {
    keel_write(1, (const uint8_t*)verdict, keel_strlen(verdict));
    keel_write(1, (const uint8_t*)name, keel_strlen(name));
    keel_write(1, &newline, 1);
}

_Noreturn void keel_test_main(const char* const* names, void (*const* tests)(void), uint64_t n,
                              uint64_t filtered) {
    /* volatile: kept across longjmp (C11 7.13.2.1) */
    volatile uint64_t failed = 0;
    for (volatile uint64_t i = 0; i < n; ++i) {
        jmp_buf here;
        if (setjmp(here) == 0) {
            keel_test_jump = &here;
            tests[i]();
            keel_test_jump = NULL;
            keel_test_line("ok ", names[i]);
        } else {
            keel_test_jump = NULL;
            keel_test_line("FAILED ", names[i]);
            failed = failed + 1;
        }
    }
    keel_std_io_print_u64(n);
    keel_write(1, (const uint8_t*)(n == 1 ? " test: " : " tests: "), n == 1 ? 7 : 8);
    keel_std_io_print_u64(n - failed);
    keel_write(1, (const uint8_t*)" passed, ", 9);
    keel_std_io_print_u64(failed);
    keel_write(1, (const uint8_t*)" failed", 7);
    if (filtered != 0) {
        keel_write(1, (const uint8_t*)", ", 2);
        keel_std_io_print_u64(filtered);
        keel_write(1, (const uint8_t*)" filtered out", 13);
    }
    keel_write(1, &newline, 1);
    _Exit(failed == 0 ? 0 : 1);
}

/* argc and argv, for keel_args: set once, by main, before any Keel code runs. */
static int keel_argc = 0;
static char** keel_argv = NULL;

/* Is p[0..len) UTF-8? The same rule as std.str's utf8: no overlong forms, no surrogates, nothing
 * past U+10FFFF. */
static int keel_utf8_ok(const uint8_t* p, size_t len) {
    size_t i = 0;
    while (i < len) {
        const uint8_t b = p[i];
        size_t w;
        uint8_t lo = 0x80, hi = 0xBF; /* the second byte's range */
        if (b < 0x80) {
            w = 1;
        } else if (b >= 0xC2 && b <= 0xDF) {
            w = 2;
        } else if (b >= 0xE0 && b <= 0xEF) {
            w = 3;
            lo = b == 0xE0 ? 0xA0 : 0x80;
            hi = b == 0xED ? 0x9F : 0xBF;
        } else if (b >= 0xF0 && b <= 0xF4) {
            w = 4;
            lo = b == 0xF0 ? 0x90 : 0x80;
            hi = b == 0xF4 ? 0x8F : 0xBF;
        } else {
            return 0;
        }
        if (w > len - i) {
            return 0;
        }
        for (size_t k = 1; k < w; ++k) {
            const uint8_t c = p[i + k];
            if (k == 1 ? (c < lo || c > hi) : (c < 0x80 || c > 0xBF)) {
                return 0;
            }
        }
        i += w;
    }
    return 1;
}

keel_str* keel_args(uint64_t* n) {
    const size_t count = keel_argc > 0 ? (size_t)keel_argc : 0;
    keel_str* out = malloc((count == 0 ? 1 : count) * sizeof *out);
    if (out == NULL) {
        keel_panic("out of memory for the program's arguments");
    }
    for (size_t i = 0; i < count; ++i) {
        const uint8_t* a = (const uint8_t*)keel_argv[i];
        const size_t len = strlen(keel_argv[i]);
        if (!keel_utf8_ok(a, len)) {
            static const char msg[] = "keel: an argument is not UTF-8\n";
            keel_write(2, (const uint8_t*)msg, sizeof msg - 1);
            _Exit(2);
        }
        out[i] = (keel_str){a, len};
    }
    *n = count;
    return out; /* never freed: it lives as long as the program */
}

_Noreturn void keel_exit(int32_t status) {
    exit(status);
}

int main(int argc, char** argv) {
    keel_argc = argc;
    keel_argv = argv;
    keel_program_main();
    return 0;
}
