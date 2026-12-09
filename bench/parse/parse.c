/* bench/parse (KEEL-061): the decimal parser of parse.kl in C, over the same 1 MiB of digits and
 * spaces, 128 times. */
#include <stdint.h>
#include <stdio.h>
#include <stddef.h>

#define SIZE 1048576
#define ROUNDS 128
#define MAX 4294967295ULL

static uint64_t next(uint64_t x) {
    x ^= x << 13;
    x ^= x >> 7;
    x ^= x << 17;
    return x;
}

static uint64_t parse_all(const uint8_t *text, size_t n) {
    uint64_t sum = 0;
    size_t i = 0;
    while (i < n) {
        if (text[i] < '0' || text[i] > '9') {
            i += 1;
            continue;
        }
        uint64_t v = (uint64_t)(text[i] - '0'); /* the first digit */
        int fits = 1;
        i += 1;
        while (i < n && text[i] >= '0' && text[i] <= '9') {
            uint64_t d = (uint64_t)(text[i] - '0');
            if (fits && v <= (MAX - d) / 10) {
                v = v * 10 + d;
            } else {
                fits = 0;
            }
            i += 1;
        }
        sum += fits ? v : 1000;
    }
    return sum;
}

static uint8_t text[SIZE];

int main(void) {
    uint64_t seed = 88172645463325252ULL, check = 0;
    for (size_t i = 0; i < SIZE; ++i) {
        seed = next(seed);
        uint64_t c = (seed >> 40) % 12;
        text[i] = c < 10 ? (uint8_t)('0' + c) : ' ';
    }
    for (int r = 0; r < ROUNDS; ++r) check = check * 31 + parse_all(text, SIZE);
    printf("%llu\n", (unsigned long long)check);
    return 0;
}
