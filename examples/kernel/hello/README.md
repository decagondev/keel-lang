---
title: Hello kernel example
section: examples
summary: A bootable x86_64 kernel written in Keel that prints over serial.
---

# Hello kernel

A minimal x86_64 kernel. A multiboot 1 loader starts `boot.S`, which enters 64-bit mode and calls `kmain` in `src/main.kl`; everything from there is Keel. keel-examples(7) TUTORIAL walks through it.

```sh
keel build
qemu-system-x86_64 -kernel .keel/build/hello-kernel.elf -serial stdio -display none \
    -device isa-debug-exit,iobase=0xf4,iosize=0x04
# hello from keel
```

When `kmain` returns, QEMU exits with status 33; after a panic, 35. CI boots it in `tools/ci/lane.sh boot`.

| File | What |
|---|---|
| `keel.toml` | the freestanding-x86_64 target, the linker script and the boot file |
| `boot.S` | the multiboot header, page tables, long mode, the call of `kmain`, QEMU's exit |
| `link.ld` | the kernel at 1 MiB, the header first |
| `src/main.kl` | the serial driver and `kmain`, proven |

Trusted surface: `outb` and `inb`, one asm line each.
