---
title: ADR-0007: Braces for blocks, newlines end statements
section: adr
summary: Surface syntax choice.
---

# ADR-0007: Braces for blocks, newlines end statements

**Status:** Accepted · **Date:** 2026-11-17

## Context
Syntax must be easy for humans, LLMs and tools. Significant indentation is fragile under generation and paste. Mandatory semicolons are noise.

## Decision
We will use **braces for blocks** and **newlines to end statements**, with three continuation rules (see `keel-lexical(7)`). `;` is allowed to put two statements on one line.

## Consequences
- Good: robust under copy-paste and LLM output, and quiet to read.
- Cost: the continuation rules must be implemented identically in parser, fmt and LSP. They share one function.
