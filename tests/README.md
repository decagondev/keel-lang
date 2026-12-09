# tests/

| Dir | Kind | Tool | ctest label |
|---|---|---|---|
| smoke/ | End-to-end and guardrail checks (layering, CI, no-exceptions, Z3, ktest self-test) | CMake scripts, small probes, ktest files | `smoke` |
| regress/ | One test per bug and per diagnostic, golden output | ktest(1): one `.kl`/`.ktest` file per test | `regress` |
| unit/ | C++ examples and edge cases (pruned as laws take over) | doctest | `unit` |
| prop/ | Laws as properties, 10,000 cases each | RapidCheck | `prop` |
| fuzz/ | Fuzz targets, seed corpora, crash regressions (Testing Strategy §8) | libFuzzer (`fuzz` preset); replay in every build | `smoke` (replay) |
| proofs/ | must_pass, must_fail, mutation | keel prove | — |
| harness/ | Shared `main.cpp` and `law.h` | — | — |

See [Testing Strategy](../docs/04-testing-strategy.md).

## Writing a law

```cpp
#include "law.h"

LAW("SUP-001", "str(intern(s)) == s, even after the caller's buffer changes", [](const std::string& s) {
    keel::Interner names;
    std::string buffer = s;
    const keel::Symbol sym = names.intern(buffer);
    buffer.assign(buffer.size(), '\x01');
    RC_ASSERT(names.str(sym) == s);
});
```

Rules:
1. The ID must have a row in `living/ASSURANCE_LEDGER.md` at level `Property` or higher, and the text should match it. `ledger_is_consistent` fails otherwise (LEDGER-003).
2. **Vary what the implementation might rely on** (BUG-0005). Change or destroy inputs after handing them over, grow containers, and mix edge-case pieces (empty, NUL, CRLF, multi-byte, invalid UTF-8).
3. Mutation-test a new law once: plant the bug it should catch and watch it fail (Definition of Done).
4. A failing law prints a RapidCheck `reproduce` string. Re-run with `RC_PARAMS="reproduce=..." ctest -R <id>`.

## Keeping the ledger honest

`living/ASSURANCE_LEDGER.md` is checked on every build by `ledger_is_consistent` (laws LEDGER-001 to LEDGER-006, Testing Strategy §2.1). In practice:

| You did this | Do this to the ledger |
|---|---|
| Added a `LAW("X-NNN", ...)` | Add a row with level `Property` and `` `<lib>/X-NNN` `` in *Enforced by* |
| Added a guardrail or example test for a law | Name it in backticks in *Enforced by*. Raise `Stated` to `Tested` |
| Renamed or deleted a test | Update every row that names it, or the check fails with LEDGER-005 |
| Stated a new law in a design doc | Add a `Stated` row with `—` in *Enforced by* |

```sh
python3 tests/smoke/ledger/check_ledger.py --ledger living/ASSURANCE_LEDGER.md \
    --laws-dir tests/prop --build-dir build/dev
```

## Adding a regression test

Drop a file into `tests/regress/<area>/`. It is picked up on the next build, with no CMake edit needed:

```keel
// RUN: %{keel} prove %s --diag=json
// EXPECT-CODE: V0003 @ 2:5
// EXPECT-EXIT: 1
fn add(a: u32, b: u32) -> u32 {
    a + b
}
```

Directives and substitutions are specified in [ktest(1)](../manual/ktest.1.md). Available substitutions are defined in `KEEL_KTEST_DEFS` (`tests/CMakeLists.txt`).

## Golden files

A golden test is a ktest file with `EXPECT-OUT-FILE: golden/<name>.txt`. After a deliberate change, run:

```sh
build/dev/tools/ktest/ktest --update -D diag_fixture=$PWD/build/dev/tests/smoke/keel_diag_fixture tests/regress/diag
git diff tests/              # READ the new golden before committing
```

**Read every new or changed golden line by line** (BUG-0007). A golden generated from buggy output makes the bug look correct.

## Choosing test inputs

Inputs must not be shaped like a bug's output. A list given in reversed order hides a "reverse instead of sort" bug (BUG-0008). A buffer that never changes hides a dangling pointer (BUG-0005). Rotate, shuffle, mutate after handing over, and grow containers.

## Testing "must abort"

ctest marks every aborted process as failed before checking its output. Use `smoke/core/expect_abort.cmake`, which requires both the abort and the expected message.
