#!/bin/sh
# Build a throwaway repo for check_living_docs.py: base commit on `main`, then a `pr` branch with the
# changes named by the arguments. Usage: scenario.sh <dir> <change>...
#   code | doc | test   touch a file under compiler/ | docs/ | tests/
#   entry               add a complete DEVLOG entry (dated heading + Learned)
#   heading-only        add a dated heading without a Learned line
#   learned-only        add a Learned line without a dated heading
set -eu
dir=$1; shift
git init -q -b main "$dir" && cd "$dir"
g() { git -c user.name=t -c user.email=t@example.org "$@"; }
mkdir -p compiler docs tests living
echo base > compiler/a.cpp; echo base > docs/a.md; echo base > tests/a.kl
printf '# Devlog\n\n## 2026-01-01: older entry\n**Learned:** old.\n' > living/DEVLOG.md
g add -A && g commit -qm base && g checkout -qb pr
for change in "$@"; do
    case $change in
    code) echo change >> compiler/a.cpp ;;
    doc) echo change >> docs/a.md ;;
    test) echo change >> tests/a.kl ;;
    entry) printf '\n## 2026-11-17: KEEL-008 a change\n**Learned:** something.\n' >> living/DEVLOG.md ;;
    heading-only) printf '\n## 2026-11-17: KEEL-008 a change\n' >> living/DEVLOG.md ;;
    learned-only) printf '\n**Learned:** something.\n' >> living/DEVLOG.md ;;
    esac
done
g add -A && g commit -qm change
