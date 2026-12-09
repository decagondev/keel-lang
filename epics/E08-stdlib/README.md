---
title: "E08: Standard Library"
section: epics
summary: "A small, fully contracted, mostly proven standard library that shows off the language."
---

# E08: Standard Library

**Goal:** A small, fully contracted, mostly proven standard library that shows off the language.

## User stories

- **US-08.1**: As a Keel programmer, I want every std function to carry a contract, so that I never read std source to know what it does.
- **US-08.2**: As a Keel programmer, I want verified collections and algorithms, so that my code inherits their guarantees.
- **US-08.3**: As a Keel programmer, I want strings, parsing and I/O, so that I can write real CLI tools.

## Tickets

| Ticket | Title | Wave | Slice | Depends on |
|---|---|---|---|---|
| [KEEL-094](KEEL-094-std-io-minimal-print-println.md) | std.io minimal: print/println | W1 | S1.5 | KEEL-054 |
| [KEEL-096](KEEL-096-std-spec-seq-set-map-lemma-library.md) | std.spec: seq, set, map lemma library | W3 | S3.2 | KEEL-041 |
| [KEEL-090](KEEL-090-std-core-std-option-std-result.md) | std.core, std.option, std.result | W3 | S3.3 | KEEL-041, KEEL-025 |
| [KEEL-091](KEEL-091-std-num-and-std-mem.md) | std.num and std.mem | W4 | S4.4 | KEEL-027 |
| [KEEL-092](KEEL-092-std-slice-verified-algorithms.md) | std.slice verified algorithms | W4 | S4.4 | KEEL-091, KEEL-096, KEEL-028 |
| [KEEL-093](KEEL-093-std-str-utf-8-views-and-parsing.md) | std.str: UTF-8 views and parsing | W6 | S6.2 | KEEL-074, KEEL-092 |
| [KEEL-095](KEEL-095-std-map-verified-hashmap.md) | std.map: verified HashMap | W6 | S6.2 | KEEL-074 |
| [KEEL-127](KEEL-127-std-io-in-keel.md) | std.io in Keel, and standard input | W7 | S7.3 | KEEL-110 |
| [KEEL-128](KEEL-128-hash-and-ord-for-str.md) | Hash and Ord for str | W7 | S7.2 | KEEL-095, KEEL-110 |
| [KEEL-130](KEEL-130-std-process.md) | std.process: commands and the environment | W7 | S7.3 | KEEL-110 |
| [KEEL-132](KEEL-132-map-with-owned-values.md) | HashMap with owned values | W7 | S7.2 | KEEL-095, KEEL-110 |
| [KEEL-134](KEEL-134-laws-proven-by-lemmas.md) | Laws proven by lemmas, and Ord for str | W7 | S7.2 | KEEL-128 |

## Dependency graph

```mermaid
flowchart LR
    KEEL_094["KEEL-094: std.io minimal: print/println"]
    KEEL_096["KEEL-096: std.spec: seq, set, map lemma libr"]
    KEEL_090["KEEL-090: std.core, std.option, std.result"]
    KEEL_091["KEEL-091: std.num and std.mem"]
    KEEL_092["KEEL-092: std.slice verified algorithms"]
    KEEL_093["KEEL-093: std.str: UTF-8 views and parsing"]
    KEEL_095["KEEL-095: std.map: verified HashMap"]
    KEEL_054(["KEEL-054"]) -.-> KEEL_094
    KEEL_041(["KEEL-041"]) -.-> KEEL_096
    KEEL_041(["KEEL-041"]) -.-> KEEL_090
    KEEL_025(["KEEL-025"]) -.-> KEEL_090
    KEEL_027(["KEEL-027"]) -.-> KEEL_091
    KEEL_091 --> KEEL_092
    KEEL_096 --> KEEL_092
    KEEL_028(["KEEL-028"]) -.-> KEEL_092
    KEEL_074(["KEEL-074"]) -.-> KEEL_093
    KEEL_092 --> KEEL_093
    KEEL_074(["KEEL-074"]) -.-> KEEL_095
    KEEL_127["KEEL-127: std.io in Keel, and standard inp"]
    KEEL_128["KEEL-128: Hash and Ord for str"]
    KEEL_130["KEEL-130: std.process: commands and the en"]
    KEEL_132["KEEL-132: HashMap with owned values"]
    KEEL_134["KEEL-134: Laws proven by lemmas, and Ord fo"]
    KEEL_095 --> KEEL_128
    KEEL_095 --> KEEL_132
    KEEL_128 --> KEEL_134
```
