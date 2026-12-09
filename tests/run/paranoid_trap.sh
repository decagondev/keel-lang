#!/bin/sh
# --paranoid's run-time checks (KEEL-059, keel-build(1) PARANOID) on a program that is *not*
# proven: cgendump emits its C with the checks, as keel would for a proven one. Until `trusted fn`
# (W5) a Keel program cannot otherwise reach run time with a false obligation; these programs
# stand in for one. Builds it with gcc and clang at -O0 and -O2 (-Werror -pedantic), runs each,
# and checks they all stop the same way; then prints that once: what reached stdout, then
# `exit <status>: <stderr>`, the path in the message cut to the file's name.
# Usage: paranoid_trap.sh <cgendump> <file.kl>    (run in a scratch directory)
set -u
cgendump=$1
file=$2
name=$(basename "$file" .kl)
warn="-std=c11 -Wall -Wextra -Werror -pedantic"
"$cgendump" "$file" c --paranoid > err.txt 2>&1 || { echo "FAIL: cgendump exited $?" >&2; cat err.txt >&2; exit 1; }
first=""
for cc in gcc clang; do
    if ! command -v "$cc" > /dev/null 2>&1; then
        [ "${KEEL_CI:-}" = "1" ] && { echo "FAIL: $cc is required under KEEL_CI=1" >&2; exit 1; }
        continue
    fi
    for opt in -O0 -O2; do
        # shellcheck disable=SC2086 # the flags are word lists on purpose
        $cc $warn $opt "c/$name.c" c/keel_rt.c -o prog > err.txt 2>&1 ||
            { echo "FAIL: $cc $opt did not compile" >&2; cat err.txt >&2; exit 1; }
        ./prog > out.txt 2> err.txt
        status=$?
        result="$(cat out.txt)
exit $status: $(sed 's| at .*/| at |' err.txt)"
        if [ -z "$first" ]; then
            first=$result
        elif [ "$result" != "$first" ]; then
            echo "FAIL: $cc $opt stopped differently:" >&2
            echo "$result" >&2
            exit 1
        fi
    done
done
[ -n "$first" ] || { echo "FAIL: no C compiler found" >&2; exit 1; }
echo "$first"
