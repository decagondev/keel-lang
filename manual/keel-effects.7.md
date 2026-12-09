---
title: keel-effects(7)
section: manual
man: "7"
summary: Planned design for effect annotations and interrupt rules (wave 8).
---

# keel-effects(7)

## NAME

keel-effects: declaring what a function may do

**Available:** W8 (design, subject to change; the syntax is reserved now)

## SYNOPSIS

```keel
@irq_handler
fn on_timer() effects(!block, !alloc, !panic) { ... }
```

## DESCRIPTION

An effect is something a function may do besides computing a value:

| Effect | Meaning |
|---|---|
| `block` | may sleep or wait on a lock |
| `alloc` | may allocate |
| `panic` | may panic |
| `irq` | may enable interrupts |

`effects(!x)` declares that the function **cannot** do `x`, directly or through any callee. The compiler infers effects inside a module and checks declarations at module boundaries. A call that would introduce a forbidden effect is a compile error.

`with_irqs_off { ... }` runs a block with interrupts disabled. Inside it, the `irq` effect is forbidden.

## SEE ALSO

[std.sync(3)](std.sync.3.md), [keel-trusted(7)](keel-trusted.7.md)
