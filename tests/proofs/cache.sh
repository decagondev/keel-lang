#!/bin/sh
# KEEL-038 (PROOF-001, cache transparency): for every file given, `keel prove` prints the same
# thing cold (an empty cache), warm (the cache the cold run left), and without the cache, in human
# and JSON form; and a warm run of a file whose obligations all proved leaves the cache as it was.
# Usage: cache.sh <keel> <file.kl>...    (run in a scratch directory)
set -u
keel=$1
shift
n=0
for f in "$@"; do
    # A long timeout but for the timeout test: this compares outputs, not speed (determinism.sh).
    extra="--timeout=10000"
    case "$f" in *timeout*) extra="--timeout=300" ;; esac
    for opts in "" "--diag=json"; do
        rm -rf .keel
        # shellcheck disable=SC2086 # opts is a word list on purpose
        "$keel" prove $opts $extra "$f" > cold.txt 2>&1
        s1=$?
        ls -R .keel > before.txt 2>/dev/null
        # shellcheck disable=SC2086
        "$keel" prove $opts $extra "$f" > warm.txt 2>&1
        s2=$?
        ls -R .keel > after.txt 2>/dev/null
        # shellcheck disable=SC2086
        "$keel" prove --no-cache $opts $extra "$f" > none.txt 2>&1
        s3=$?
        if [ "$s1" -ne "$s2" ] || [ "$s1" -ne "$s3" ] || ! cmp -s cold.txt warm.txt ||
           ! cmp -s cold.txt none.txt; then
            echo "FAIL: $f with '$opts': cold, warm and --no-cache differ (exit $s1, $s2, $s3)"
            diff cold.txt warm.txt | head -10
            exit 1
        fi
        if ! cmp -s before.txt after.txt; then
            echo "FAIL: $f: the warm run changed the cache"
            exit 1
        fi
        n=$((n + 1))
    done
done
echo "same output in $n cold, warm and uncached runs"
