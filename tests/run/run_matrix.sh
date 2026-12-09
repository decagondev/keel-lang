#!/bin/sh
# Differential and sanitizer run (KEEL-058, docs/architecture/09-codegen.md section 6). Builds a
# .kl program under every C compiler configuration and checks every build prints the same thing,
# then prints that output once, for ktest to compare:
#   - `keel run`, `keel run --release` and `keel run --paranoid` themselves, with the default C
#     compiler: the driver's path;
#   - keel's emitted C (`keel build --emit c`) with gcc and clang at -O0, -O1 and -O2;
#   - the same C with gcc and clang under ASan and UBSan at -O0 and -O2, -fno-sanitize-recover=all,
#     so any sanitizer report fails the run (CG-001);
#   - the --paranoid C (KEEL-059) with gcc and clang at -O1, and under the sanitizers at -O2: on a
#     correct program its checks never fire, so it prints the same.
# Every build uses -std=c11 -Wall -Wextra -Werror -pedantic.
# Usage: run_matrix.sh <keel> <file.kl> [<cgendump>]    (run in a scratch directory)
#   With cgendump, the program is not proven: tests/tools/cgendump.cpp emits the same C files
#   without proving. That is for tests/run/unproven/, codegen tested ahead of the prover.
# A compiler that is not installed is skipped, except under KEEL_CI=1, where gcc and clang are
# both required (the `codegen` lane).
set -u
keel=$1
file=$2
cgendump=${3:-}
name=$(basename "$file" .kl)
warn="-std=c11 -Wall -Wextra -Werror -pedantic"
san="-fsanitize=address,undefined -fno-sanitize-recover=all -fno-omit-frame-pointer"
ran=0
# 10 s per obligation, as the proof corpus has: these programs prove std in full beside other
# tests, and the 2 s default was exceeded under load (BUG-0077).
limit=--timeout=10000

fail() {
    echo "FAIL: $1" >&2
    [ -f err.txt ] && cat err.txt >&2
    exit 1
}

# check <label>: compares out.txt with the first output (files, not shell variables: those drop
# NUL bytes).
check() {
    if [ "$ran" -eq 0 ]; then
        mv out.txt reference.txt
    elif ! cmp -s out.txt reference.txt; then
        echo "FAIL: $1 printed something else:" >&2
        cat out.txt >&2
        exit 1
    fi
    ran=$((ran + 1))
}

# 1. The C, twice: plain and with --paranoid's run-time checks (KEEL-059), proven and emitted by
#    keel, or emitted unproven by cgendump.
if [ -z "$cgendump" ]; then
    "$keel" build --emit c $limit "$file" > err.txt 2>&1 || fail "keel build --emit c exited $?"
    rm -rf plain && cp -r .keel/build/c plain
    "$keel" build --emit c --paranoid $limit "$file" > err.txt 2>&1 ||
        fail "keel build --emit c --paranoid exited $?"
    rm -rf paranoid && cp -r .keel/build/c paranoid
    # 2. keel run itself, debug, release and paranoid, with the default compiler and its warnings.
    for flags in "" "--release" "--paranoid"; do
        CC="cc $warn" "$keel" run $flags $limit "$file" > out.txt 2> err.txt || fail "keel run $flags exited $?"
        [ -s err.txt ] && fail "keel run $flags wrote to stderr"
        check "keel run $flags"
    done
else
    "$cgendump" "$file" plain > err.txt 2>&1 || fail "cgendump exited $?"
    "$cgendump" "$file" paranoid --paranoid > err.txt 2>&1 || fail "cgendump --paranoid exited $?"
fi

# 3. The matrix over the emitted C.
for cc in gcc clang; do
    if ! command -v "$cc" > /dev/null 2>&1; then
        [ "${KEEL_CI:-}" = "1" ] && fail "$cc is required under KEEL_CI=1"
        continue
    fi
    # the paranoid C at -O1 and under the sanitizers: its checks must neither fire nor add UB
    for config in "plain -O0" "plain -O1" "plain -O2" "plain -O0 $san" "plain -O2 $san" \
        "paranoid -O1" "paranoid -O2 $san"; do
        c=${config%% *}
        flags=${config#* }
        # shellcheck disable=SC2086 # the flags are word lists on purpose
        $cc $warn $flags "$c/$name.c" "$c/keel_rt.c" -o prog > err.txt 2>&1 ||
            fail "$cc $config did not compile"
        ./prog > out.txt 2> err.txt || fail "$cc $config: the program exited $?"
        [ -s err.txt ] && fail "$cc $config wrote to stderr"
        check "$cc $config"
    done
done
[ "$ran" -gt 0 ] || fail "no C compiler found"
cat reference.txt
