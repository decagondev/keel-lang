---
title: "KEEL-110: Self-hosting gap audit"
section: tickets
summary: "List language/std features the compiler needs; close gaps before porting."
---

# KEEL-110: Self-hosting gap audit

| Field | Value |
|---|---|
| Epic | [E10 Self-Hosting](README.md) |
| Wave | W7 Self-Hosting |
| Slice | S7.1 Self-host the lexer |
| Story | US-10.1: as a maintainer, I want the compiler written in Keel, so that we dogfood the language every day |
| Depends on | [KEEL-095](../E08-stdlib/KEEL-095-std-map-verified-hashmap.md), [KEEL-093](../E08-stdlib/KEEL-093-std-str-utf-8-views-and-parsing.md) |
| Status | Done |

## Summary

List language/std features the compiler needs; close gaps before porting.

## Manual first

Internal component with no user-facing manual page. Update the matching architecture doc in `docs/architecture/` instead.

## Subtasks

- [x] Inventory compiler data structures
- [x] Map to Keel features
- [x] Tickets for each gap
- [x] Freeze syntax (4 weeks no breaking change)
- [x] Update `living/DEVLOG.md`, `living/ASSURANCE_LEDGER.md` (if laws changed) and `living/CHANGELOG.md` (if user-visible)

## Acceptance criteria

- Gap list empty or ticketed
- Definition of Done in [Living Documents](../../docs/05-living-documents.md#definition-of-done) is met

## Laws and tests

- Regression tests for every diagnostic and behaviour added

## Outcome

Done on 2026-11-27. The project lead's decisions:
- safety is proven everywhere, and trusted code is audited under a per-stage `keel audit --max-trusted` budget;
- the compiler's trees are index arenas, with recursive types through `Box` ticketed;
- the syntax is frozen now with a CI guard, and no four-week wait;
- the lexer's blockers are closed in this ticket.

**What was built:**
- **The audit,** docs/architecture/13-bootstrap.md section 6: the inventory of 86 files and 44,349 lines, each facility mapped to Keel, and the per-stage trusted budget.
- **Gaps ticketed:**
  - KEEL-127: std.io in Keel, and `read_line`;
  - KEEL-128: `Hash` and `Ord` for `str`;
  - KEEL-129: recursive types through `Box` and `Vec`;
  - KEEL-130: std.process;
  - KEEL-131: function types;
  - KEEL-132: map values that own memory;
  - KEEL-133: threads and a clock.

  KEEL-113, KEEL-114 and KEEL-115 depend on the ones they need. KEEL-111, the lexer, needs none.
- **Gaps closed:**
  - **`StrBuf.push_u64` and `push_i64`,** whose contracts state the exact bytes;
  - **std.fs's `read_file` and `write_file`,** with every loop proven to end;
  - **`fn main() -> i32` and `fn main(args: &[str]) -> i32`,** documented before but never built (BUG-0065), with each argument checked to be UTF-8 (CBMC: RT-003).
- **The syntax freeze:** 122 files frozen in `tests/smoke/syntax-freeze/`, their syntax trees pinned, and keel-syntax(7) STABILITY.
- **BUG-0064 fixed:** a Z3 crash, and Z3 refusing queries with an `if` in a trigger. Both were found by the new std.str code.
- **BUG-0061 reproduced and fixed:** cvc5's heap corruption on several threads at once. The fix serializes the cvc5 checks.
- **Tests:**
  - `run/fs.kl`, `run/decimal.kl` and `run/main-forms.ktest`;
  - `proofs/must_pass/decimal.kl` and `proofs/must_fail/decimal-wrong.kl`;
  - `cbmc/rt-utf8.ktest`;
  - `smoke/syntax-freeze/freeze.ktest`;
  - unit tests for BUG-0064 in logic and smt.
- **Mutation:** 15 mutants, all caught: decimal formatting, std.fs and the runtime under it, the UTF-8 check of arguments, the entry point, both BUG-0064 fixes, and a renamed keyword, which the syntax freeze catches.
