#!/bin/sh
# Stands in for cgendump in run/sanitizers-*.ktest and run/differential-*.ktest (KEEL-058): writes C with one defect instead of
# keel's C, to show run_matrix.sh catches it (sanitizers, or output that differs). <name>.kl picks the defect.
# Usage: bad_c.sh <file.kl> <dir> [--paranoid]   (the same C either way)
name=$(basename "$1" .kl)
mkdir -p "$2"
echo 'int keel_rt_unused;' > "$2/keel_rt.c"
case "$name" in
    overflow) # UBSan: signed overflow. volatile keeps the compiler from folding it.
        printf '#include <limits.h>\nint main(void) {\n    volatile int x = INT_MAX;\n    x = x + 1;\n    return x == 0;\n}\n' ;;
    out_of_bounds) # ASan: a read one past a heap block.
        printf '#include <stdlib.h>\nint main(void) {\n    volatile int *p = malloc(4 * sizeof(int));\n    volatile int i = 4;\n    int r = p[i];\n    free((void *)p);\n    return r == 12345;\n}\n' ;;
    differs_by_opt) # Prints whether it was optimized: -O0 and -O1 disagree.
        printf '#include <stdio.h>\nint main(void) {\n#ifdef __OPTIMIZE__\n    puts("optimized");\n#else\n    puts("not optimized");\n#endif\n    return 0;\n}\n' ;;
    differs_by_compiler) # Prints which compiler built it: gcc and clang disagree.
        printf '#include <stdio.h>\nint main(void) {\n#ifdef __clang__\n    puts("clang");\n#else\n    puts("gcc");\n#endif\n    return 0;\n}\n' ;;
    exits_nonzero) # Fails quietly: an exit status, nothing on stderr.
        printf 'int main(void) {\n    return 3;\n}\n' ;;
    warns) # -Wall warns about an unused variable: with -Werror, no build.
        printf 'int main(void) {\n    int unused;\n    return 0;\n}\n' ;;
esac > "$2/$name.c"
