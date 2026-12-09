#!/bin/sh
# KEEL-035's acceptance (PROOF-002): `keel prove` prints the same thing with -j1 and -j16, for
# every file of the proof corpus, with and without --fail-fast, in human and JSON form. Without the
# cache, which PROOF-001 tests apart (cache.sh).
# Usage: determinism.sh <keel> <file.kl>...    (run in a scratch directory)
# Three ktests (must_pass, must_fail, Inputs) share it, each within ktest's per-command limit.
set -u
keel=$1
shift
n=0
for f in "$@"; do
    # The timeout test waits out its timeout in every run: give it a short one (the same at -j1
    # and -j16, which is all the comparison needs; its query cannot be decided in 300 ms either).
    # Every other file gets a long one: this compares outputs, not speed, and an obligation that
    # proves in 0.6 s alone can pass 2 s with -j16 under ASan beside two more suites (KEEL-091).
    extra="--timeout=10000"
    case "$f" in *timeout*) extra="--timeout=300" ;; esac
    for opts in "" "--fail-fast" "--diag=json" "--diag=json --fail-fast"; do
        opts="$opts $extra"
        # shellcheck disable=SC2086 # opts is a word list on purpose
        "$keel" prove --no-cache -j1 $opts "$f" > one.txt 2>&1
        s1=$?
        # shellcheck disable=SC2086
        "$keel" prove --no-cache -j16 $opts "$f" > many.txt 2>&1
        s16=$?
        if [ "$s1" -ne "$s16" ] || ! cmp -s one.txt many.txt; then
            echo "FAIL: $f with '$opts': -j1 and -j16 differ (exit $s1 vs $s16)"
            diff one.txt many.txt | head -20
            exit 1
        fi
        n=$((n + 1))
    done
done
echo "same output in $n runs"
