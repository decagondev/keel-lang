// Smoke: a binary linked against Z3 starts, loads the shared library, and sees the version
// that configure detected (catches rpath and ABI problems on day one rather than in KEEL-031).
#include <cstdio>
#include <z3.h>

int main() {
    unsigned major = 0, minor = 0, build = 0, rev = 0;
    Z3_get_version(&major, &minor, &build, &rev);
    std::printf("z3 %u.%u.%u\n", major, minor, build);
    return 0;
}
