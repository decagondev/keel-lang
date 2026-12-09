#!/bin/sh
# KEEL-039's acceptance: every .smt2 that `keel prove --smt-out` writes replays with the z3 binary
# to keel's own verdict, which the file's `; keel:` line records (unsat proven, sat failed,
# unknown V0011; z3 says `unknown` or `timeout` for that).
# Usage: smt-replay.sh [--proven] <keel> <z3> <file.kl>...    (run in a scratch directory)
# --proven: every query is meant to be proven (must_pass), so each gets 20 s, not keel's 2 s: what
# this checks is that the printed query means what keel asked, not how fast a loaded machine is.
# Both sides get it, since the .smt2 sets the timeout it was asked with (BUG-0069).
set -u
budget=""
if [ "$1" = "--proven" ]; then
    budget="--timeout=20000"
    shift
fi
keel=$1
z3=$2
shift 2
n=0
for f in "$@"; do
    extra=$budget
    case "$f" in *timeout*) extra="--timeout=300" ;; esac
    rm -rf q
    # shellcheck disable=SC2086
    "$keel" prove --no-cache $extra --smt-out q "$f" > /dev/null 2>&1
    for s in q/*.smt2; do
        [ -e "$s" ] || continue
        want=$(sed -n 's/^; keel: \([a-z]*\).*/\1/p' "$s")
        got=$("$z3" "$s" 2>&1 | head -1)
        [ "$got" = "timeout" ] && got=unknown
        if [ "$want" != "$got" ]; then
            echo "FAIL: $s from $f: keel says $want, z3 says $got"
            exit 1
        fi
        n=$((n + 1))
    done
done
echo "$n queries replayed to keel's verdict"
