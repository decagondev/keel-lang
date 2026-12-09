/* The C side of export-from-c.ktest (KEEL-081): calls Keel's exported `k_half` as any C code
 * would, through a prototype of its own. The first calls keep its `requires` (x < 1000); the
 * last breaks it, and the export's entry check stops the program with exit status 101. */
#include <stdint.h>
#include <stdio.h>

uint32_t k_half(uint32_t x);

int32_t c_main(int32_t n) {
    uint32_t sum = 0;
    for (int32_t i = 0; i < n; ++i) {
        sum += k_half((uint32_t)(10 * (i + 1)));
    }
    printf("c saw %u\n", sum);
    fflush(stdout);
    if (n == 3) {
        (void)k_half(5000);
    }
    return (int32_t)sum;
}
