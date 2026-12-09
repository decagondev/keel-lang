#!/usr/bin/env bash
# CI-006: the gate behind `ci-ok` passes only when every job succeeded. Usage: check_gate.sh <repo-root>
set -uo pipefail
gate() { NEEDS="$1" "$2/tools/ci/lane.sh" gate >/dev/null 2>&1; }
fail=0
expect() {  # expect <pass|block> <json>
    if gate "$2" "$root"; then got=pass; else got=block; fi
    if [[ "$got" != "$1" ]]; then echo "FAIL: expected $1, got $got for $2"; fail=1; fi
}
root="$1"
ok='"result":"success"'
expect pass  "{\"build-test\":{$ok},\"format\":{$ok},\"site\":{$ok}}"
expect block "{\"build-test\":{\"result\":\"failure\"},\"format\":{$ok},\"site\":{$ok}}"
expect block "{\"build-test\":{$ok},\"format\":{\"result\":\"cancelled\"},\"site\":{$ok}}"
expect block "{\"build-test\":{$ok},\"format\":{$ok},\"site\":{\"result\":\"skipped\"}}"
expect block "{}"
[[ $fail -eq 0 ]] && echo "gate OK: passes all-green, blocks failure/cancelled/skipped/empty"
exit $fail
