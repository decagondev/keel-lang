---
title: ADR-0009: Manual-first development
section: adr
summary: The UNIX approach: write the man page, then implement it.
---

# ADR-0009: Manual-first development

**Status:** Accepted · **Date:** 2026-11-17

## Decision
Every user-visible feature starts as a man page in `manual/`, reviewed before implementation. Examples in the manual are extracted and run as tests (`tests/manual/`), so the manual cannot drift from the compiler.

## Consequences
- Good: design problems are found in prose, where they are cheap to fix.
- Good: adopters always have current documentation.
- Cost: slower to start a feature. Accepted, because rework costs more.
