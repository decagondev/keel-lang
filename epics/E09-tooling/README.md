---
title: "E09: Developer Tooling"
section: epics
summary: "Make Keel pleasant: formatter, docs, editor support, diagnostics for machines, and first-class agent support."
---

# E09: Developer Tooling

**Goal:** Make Keel pleasant: formatter, docs, editor support, diagnostics for machines, and first-class agent support.

## User stories

- **US-09.1**: As a Keel programmer, I want one canonical format, so that code reviews are about logic, not style.
- **US-09.2**: As a Keel programmer, I want live proof status in my editor, so that I see what's proven as I type.
- **US-09.3**: As an AI agent, I want a guide and stable JSON output, so that I can write Keel and proofs autonomously.
- **US-09.4**: As a Keel programmer, I want `keel explain CODE`, so that every error teaches me something.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-103](KEEL-103-keel-explain-and-the-errors-manual.md) | keel explain and the errors manual | W2 | S2.3 | KEEL-004 |
| [KEEL-100](KEEL-100-keel-fmt.md) | keel fmt | W6 | S6.1 | KEEL-014 |
| [KEEL-101](KEEL-101-keel-doc.md) | keel doc | W6 | S6.1 | KEEL-090 |
| [KEEL-102](KEEL-102-keel-lsp-mvp.md) | keel lsp MVP | W6 | S6.1 | KEEL-100, KEEL-038 |
| [KEEL-104](KEEL-104-sarif-renderer.md) | SARIF renderer | W6 | S6.3 | KEEL-004 |
| [KEEL-105](KEEL-105-agent-kit.md) | Agent kit | W6 | S6.3 | KEEL-055, KEEL-039 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_103["KEEL-103: keel explain and the errors manual"]
    KEEL_100["KEEL-100: keel fmt"]
    KEEL_101["KEEL-101: keel doc"]
    KEEL_102["KEEL-102: keel lsp MVP"]
    KEEL_104["KEEL-104: SARIF renderer"]
    KEEL_105["KEEL-105: Agent kit"]
    KEEL_004(["KEEL-004"]) -.-> KEEL_103
    KEEL_014(["KEEL-014"]) -.-> KEEL_100
    KEEL_090(["KEEL-090"]) -.-> KEEL_101
    KEEL_100 --> KEEL_102
    KEEL_038(["KEEL-038"]) -.-> KEEL_102
    KEEL_004(["KEEL-004"]) -.-> KEEL_104
    KEEL_055(["KEEL-055"]) -.-> KEEL_105
    KEEL_039(["KEEL-039"]) -.-> KEEL_105
```
