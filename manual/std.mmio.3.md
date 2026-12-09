---
title: std.mmio(3)
section: manual
man: "3"
summary: Memory-mapped device registers.
---

# std.mmio(3)

## NAME

std.mmio: memory-mapped device registers

**Available:** W5

## SYNOPSIS

```keel
use std.mmio
use std.mmio.{Reg}
```

## DESCRIPTION

`Reg<T>` is one hardware register of `T`'s width: `u8`, `u16`, `u32` or `u64`. A driver describes a device as a `@repr(C)` struct of `Reg`s, the register block, and gets one at the device's address with `mmio.at`. Each `read` and each `write` is one volatile access of exactly that width: the C compiler never merges, splits, repeats, removes or reorders it against another register access.

In proofs, a read returns a value nothing is known about, a new one each time, and a write changes nothing the proof can see. So a driver is proven for whatever the device does. Its loops still need a `decreases`, so a driver that waits for a device bounds the wait.

The compiler writes `Reg`'s functions and `at`, as it writes std.vec(3)'s. What is trusted is their contracts, and the one claim no proof checks: that the address given to `at` is that device's. Everything a driver builds on them is proven.

A `Reg` cannot be made, copied or moved out: it exists only inside a register block that `at` returned. A register block's own fields may be `Reg`s, padding and other register blocks. It takes `Reg`'s size and alignment, `T`'s, so its layout is the datasheet's (keel-layout(7)).

Volatile accesses are ordered against each other by the C compiler, not by the processor. A device that needs a memory barrier between two accesses gets one from inline assembly, such as `fence` on riscv64 (keel-trusted(7) INLINE ASSEMBLY).

## API

### `Reg`

```keel
pub trusted struct Reg<T>
```

`T` is written out as `u8`, `u16`, `u32` or `u64`. Any other type, a type parameter included, is `T0001`.

### `read`

```keel
pub trusted fn read(&self) -> T
```

One volatile load.

### `write`

```keel
pub trusted fn write(&self, v: T)
```

One volatile store. It takes `&self`: a register is written through the shared reference that `at` gives.

### `at`

```keel
pub trusted fn at<R>(addr: usize) -> &R
    requires addr != 0 && addr % align_of::<R>() == 0
```

The register block `R` at the device address `addr`. This is the one place where an address becomes a reference.
- `R` has a C layout: `T0001` at the call otherwise.
- The reference borrows nothing, like a constant's (keel-ownership(7) rule 5), so a driver may pass it on and return it.
- A call whose address is not provably non-zero and aligned for `R` is `V0001`.

## EXAMPLES

A 16550 UART, the serial port of qemu's riscv64 `virt` machine (examples/uart.kl):

<!-- test: check W5 -->
```keel
use std.mmio
use std.mmio.{Reg}

@repr(C)
pub struct Uart {
    data: Reg<u8> // THR when written, RBR when read
    ier: Reg<u8>
    iir: Reg<u8>
    lcr: Reg<u8>
    mcr: Reg<u8>
    status: Reg<u8> // LSR
}

const TX_EMPTY: u8 = 0x20 // LSR bit 5: the holding register can take a byte

/// The UART at qemu virt's 0x1000_0000.
pub fn virt_uart() -> &Uart {
    mmio.at(0x1000_0000)
}

/// Sends `b` once the transmitter is free, trying at most `tries` times. False if it never was.
pub fn put(u: &Uart, b: u8, tries: u32) -> bool {
    var left = tries
    while left > 0
        decreases left
    {
        if u.status.read() & TX_EMPTY != 0 {
            u.data.write(b)
            return true
        }
        left = left - 1
    }
    false
}
```

## DIAGNOSTICS

- `T0001`: a `Reg` of a type other than `u8`, `u16`, `u32` or `u64`; `mmio.at` of a type with no C layout.
- `V0001`: `mmio.at`'s address not proven non-zero and aligned.

## SEE ALSO

[keel-trusted(7)](keel-trusted.7.md), [keel-layout(7)](keel-layout.7.md), [keel-build(1)](keel-build.1.md), [keel-examples(7)](keel-examples.7.md)
