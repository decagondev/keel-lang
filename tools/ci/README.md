# tools/ci

| File | Purpose |
|---|---|
| `lane.sh` | Every CI lane: `deps`, `build`, `test`, `format`, `site`, `living`, `fuzz`, `gate`. CI calls it, and so can you. |
| `protect-main.sh` | One-time (idempotent) branch protection for `main`: required check `ci-ok`, code-owner review, linear history. |

```sh
tools/ci/lane.sh build dev && tools/ci/lane.sh test dev    # what linux-gcc-dev does
CXX=clang++ tools/ci/lane.sh build dev                      # what linux-clang-dev does (fresh build dir)
tools/ci/lane.sh format
tools/ci/lane.sh site
tools/ci/lane.sh fuzz source_map 60                          # what nightly does, for 60 s instead of 600
NEEDS='{"build-test":{"result":"success"}}' tools/ci/lane.sh gate
tools/ci/protect-main.sh <owner/repo> --dry-run
```

Design: [ADR-0013](../../docs/adr/0013-ci-design.md) · Lanes: [Testing Strategy §6](../../docs/04-testing-strategy.md#6-ci-lanes).
