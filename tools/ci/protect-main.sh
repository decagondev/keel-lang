#!/usr/bin/env bash
# Protect `main` so that only green, reviewed PRs merge (KEEL-002, ADR-0013). Idempotent.
#
#   tools/ci/protect-main.sh <owner/repo>            apply (needs `gh auth login` with admin rights)
#   tools/ci/protect-main.sh <owner/repo> --dry-run  print the request instead
#
# Note: GitHub cannot require *two* approvals for specific paths. The two-reviewer rule for TCB
# directories (docs/06-engineering-standards.md §5) is enforced by CODEOWNERS plus review practice.
set -euo pipefail
repo="${1:?usage: protect-main.sh <owner/repo> [--dry-run]}"

payload='{
  "required_status_checks": { "strict": true, "checks": [ { "context": "ci-ok" } ] },
  "enforce_admins": true,
  "required_pull_request_reviews": {
    "required_approving_review_count": 1,
    "require_code_owner_reviews": true,
    "dismiss_stale_reviews": true
  },
  "restrictions": null,
  "required_linear_history": true,
  "allow_force_pushes": false,
  "allow_deletions": false
}'

if [[ "${2:-}" == "--dry-run" ]]; then
    echo "PUT repos/${repo}/branches/main/protection"
    echo "$payload"
else
    gh api --method PUT "repos/${repo}/branches/main/protection" --input - <<<"$payload" >/dev/null
    echo "main is protected on ${repo}: required check ci-ok, 1 code-owner review, linear history"
fi
