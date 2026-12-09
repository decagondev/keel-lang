#!/bin/sh
# A stand-in C compiler for the keel build tests. It records its arguments in cc_args.txt, then
#   FAKE_CC=fail:  prints an error and exits 1 (keel must report C0001 and exit 4);
#   FAKE_CC=argv:  builds print_args.c into the -o output instead (keel run passes arguments).
printf '%s\n' "$*" > cc_args.txt
out=""
while [ $# -gt 0 ]; do
    [ "$1" = "-o" ] && out=$2
    shift
done
if [ "$FAKE_CC" = "fail" ]; then
    echo "fake.c:1:1: error: something keel generated is not C" >&2
    exit 1
fi
exec cc -o "$out" "$(dirname "$0")/print_args.c"
