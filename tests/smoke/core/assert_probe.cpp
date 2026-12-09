// Probe for KEEL_ASSERT / KEEL_UNREACHABLE (architecture/01 §1.1): run with "assert" or
// "unreachable"; it must abort with "<file>:<line>: assertion failed: <expr>: <msg>".
#include "keel/support.h"

#include <cstring>

int main(int argc, char** argv) {
    if (argc > 1 && std::strcmp(argv[1], "assert") == 0) {
        KEEL_ASSERT(argc == 99, "probe message");
        return 0; // reached only when assertions are compiled out
    }
    KEEL_UNREACHABLE("probe unreachable");
}
