---
title: keel-examples(7)
section: manual
man: "7"
summary: Annotated example programs, from hello world to a bootable kernel.
---

# keel-examples(7)

## NAME

keel-examples: example programs

## DESCRIPTION

All examples live in [`examples/`](../examples/README.md) and are proven in CI.

### Ring buffer (W3)

A fixed-capacity FIFO. The struct invariant `head < CAP && len <= CAP` makes every index provably in bounds without a single run-time check.

```keel
pub struct Ring {
    buf:  [u32; CAP]
    head: usize
    len:  usize
} invariant head < CAP && len <= CAP

pub fn push(&mut self, x: u32) -> bool
    ensures result == (old(self.len) < CAP)
{
    if self.len == CAP { return false }
    self.buf[(self.head + self.len) % CAP] = x
    self.len += 1
    true
}
```

### Frame allocator (W4)

```keel
pub fn free(&mut self, f: usize)
    requires f < FRAMES && self.used[f]     // double free = compile error
    ensures !self.used[f]
```

### State machine laws (W3)

```keel
law no_lock_while_open(e: Event): step(Open, e) != Locked
law locked_needs_unlock(e: Event): e != Unlock ==> step(Locked, e) == Locked
```

### Bootable kernel (W5)

`examples/kernel/hello` boots under QEMU and prints over the serial port. Its only trusted code is two one-line functions, `outb` and `inb`. TUTORIAL walks through it.

## TUTORIAL: A BOOTABLE KERNEL

`examples/kernel/hello` is an x86_64 kernel in four files. A multiboot 1 loader starts it, it prints `hello from keel` on the first serial port, and it ends QEMU. Everything after the first instructions is Keel, and all of it but two one-line functions is proven.

### 1. The package

```toml
[package]
name = "hello-kernel"
version = "0.1.0"
keel = "0.0"

[build]
target = "freestanding-x86_64"
linker_script = "link.ld" # the kernel at 1 MiB, the multiboot header first
boot = "boot.S"           # multiboot header, 64-bit mode, then kmain

[deps]
std = { builtin = true }
```

A freestanding target has no `main` and no operating system (keel-build(1) TARGETS). With a linker script, `keel build` links `boot.S` and the program into `.keel/build/hello-kernel.elf`.

### 2. The boot stub

A multiboot 1 loader, such as QEMU's `-kernel` or GRUB, finds the header in `boot.S`, loads the kernel at the addresses the header gives, and jumps to `_start` in 32-bit mode. Then `boot.S`:
1. maps the first 1 GiB to itself with 2 MiB pages;
2. turns on PAE, long mode and paging, loads a GDT with a 64-bit code segment, and jumps to it;
3. sets a 16 KiB stack and calls `kmain`;
4. when `kmain` returns, writes 0x10 to port 0xF4, QEMU's `isa-debug-exit` device, which ends QEMU with status 33. On a machine without one, it halts.

`link.ld` puts the kernel at 1 MiB with the header first, since a loader looks for it in the first 8 KiB. It keeps code, constants and data in one loaded image, as the header describes it, and drops the linker's notes.

### 3. The driver

The serial port is reached by port I/O, two instructions that only assembly has. They are the trusted code (keel-trusted(7)):

<!-- test: check W5 -->
```keel
const COM1: u16 = 0x3F8

const LSR: u16 = 0x3FD // COM1 + 5: line status

const TX_EMPTY: u8 = 0x20 // LSR bit 5: the transmitter can take a byte

trusted fn outb(port: u16, v: u8) {
    asm("outb %al, %dx", in("al") v, in("dx") port)
}

trusted fn inb(port: u16) -> u8 {
    var v: u8 = 0
    asm("inb %dx, %al", out("al") v, in("dx") port)
    v
}

/// Sends `b` once the transmitter is free, asking at most `tries` times. False if it never was.
fn put(b: u8, tries: u32) -> bool {
    var left = tries
    while left > 0
        decreases left
    {
        if inb(LSR) & TX_EMPTY != 0 {
            outb(COM1, b)
            return true
        }
        left = left - 1
    }
    false
}
```

`put` is proven like any function. A loop needs a `decreases`, so the wait for a busy port is bounded, and the caller learns when a byte was not sent. `write_all` sends a byte array the same way. `serial_init` sets 115200 baud, 8N1, through `outb`.

`kmain` is exported for `boot.S` to call. `@panic_handler` ends QEMU with status 35, so a test can tell a panic from a normal end (keel-layout(7)):

```keel
@export("kmain")
fn kmain() {
    serial_init()
    let hello: [u8; 16] = [b'h', b'e', b'l', b'l', b'o', b' ', b'f', b'r', b'o', b'm', b' ', b'k',
                           b'e', b'e', b'l', b'\n']
    let _ = write_all(&hello, 100000)
}

@panic_handler
fn on_panic(msg: str, at: str) {
    outb(0xF4, 0x11)
}
```

### 4. Build and boot

```sh
cd examples/kernel/hello
keel build
qemu-system-x86_64 -kernel .keel/build/hello-kernel.elf -serial stdio -display none \
    -device isa-debug-exit,iobase=0xf4,iosize=0x04
# hello from keel
echo $?   # 33
```

`keel build` proves the program first, as always. CI boots it in `tools/ci/lane.sh boot`, which fails unless the serial output is `hello from keel` and QEMU's status is 33.

### Where to go next

- A memory-mapped device instead of a port: std.mmio(3), and examples/uart.kl, the 16550 driver of qemu's riscv64 `virt` machine.
- `keel build --paranoid` checks at run time what the proofs assumed, so a trusted function's false contract reaches the panic handler, and QEMU's status is 35 (keel-build(1)).

## FULL LIST

| Example | Concepts |
|---|---|
| hello | program structure |
| basics | contracts, expression bodies, chained comparisons |
| overflow_bug | reading a failed proof |
| sum | loop invariants with arithmetic |
| max_of | slices, `forall`, `exists` |
| binary_search | `while`, `decreases`, `spec fn`, `Option` |
| ring | structs, invariants, methods, tests |
| door | enums, `match`, laws |
| bitmap_alloc | `&mut self`, frame conditions, kernel-style API |
| parse_u32 | `Result`, `?`, string specs |
| uart | MMIO driver: a 16550 UART over std.mmio(3) |
| kernel/hello | freestanding boot |

## SEE ALSO

[keel-tour(7)](keel-tour.7.md), [keel-build(1)](keel-build.1.md), [keel-trusted(7)](keel-trusted.7.md), [keel-layout(7)](keel-layout.7.md), [std.mmio(3)](std.mmio.3.md)
