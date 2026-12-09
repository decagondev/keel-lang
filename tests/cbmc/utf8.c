/* RT-003 (KEEL-110): CBMC proves keel_rt.c's keel_utf8_ok, the check that each argument of
 * `fn main(args: &[str])` is UTF-8, equal to UTF-8's definition for every input of up to N bytes.
 * The reference below decodes code points and checks their ranges (no overlong forms, no
 * surrogates, nothing past U+10FFFF), where keel_utf8_ok checks byte ranges, as std.str's utf8
 * does: two formulations, proven the same. `cbmc utf8.c --function harness_utf8`. */
#include "keel_rt.c"

#include <assert.h>

#define N 5

static int reference(const uint8_t* p, size_t len) {
    size_t i = 0;
    while (i < len) {
        const uint8_t b = p[i];
        size_t w;
        uint32_t cp;
        if ((b & 0x80) == 0) {
            w = 1;
            cp = b;
        } else if ((b & 0xE0) == 0xC0) {
            w = 2;
            cp = b & 0x1F;
        } else if ((b & 0xF0) == 0xE0) {
            w = 3;
            cp = b & 0x0F;
        } else if ((b & 0xF8) == 0xF0) {
            w = 4;
            cp = b & 0x07;
        } else {
            return 0; /* a continuation byte, or 0xF8 and above */
        }
        if (len - i < w) {
            return 0;
        }
        for (size_t k = 1; k < w; ++k) {
            if ((p[i + k] & 0xC0) != 0x80) {
                return 0;
            }
            cp = (cp << 6) | (p[i + k] & 0x3F);
        }
        const uint32_t least[5] = {0, 0, 0x80, 0x800, 0x10000};
        if (cp < least[w] || cp > 0x10FFFF || (cp >= 0xD800 && cp <= 0xDFFF)) {
            return 0;
        }
        i += w;
    }
    return 1;
}

size_t nondet_size(void);

void harness_utf8(void) {
    uint8_t p[N];
    const size_t len = nondet_size();
    __CPROVER_assume(len <= N);
    assert(keel_utf8_ok(p, len) == reference(p, len));
}
