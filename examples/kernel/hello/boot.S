/* examples/kernel/hello/boot.S: the kernel's entry (keel-examples(7) TUTORIAL). A multiboot 1
 * loader (QEMU's -kernel, GRUB) starts it in 32-bit protected mode. It maps the first 1 GiB to
 * itself, enters 64-bit long mode, calls kmain, then ends QEMU through its debug-exit port with
 * status 33; on a machine without one, it halts. */
    .set MB_MAGIC, 0x1BADB002
    .set MB_FLAGS, 0x00010000 /* bit 16: the header's addresses say where to load the kernel */

    .section .multiboot, "a"
    .align 4
mb_header:
    .long MB_MAGIC, MB_FLAGS, -(MB_MAGIC + MB_FLAGS)
    .long mb_header, kernel_start, load_end, bss_end, _start

    .section .text.boot, "ax"
    .code32
    .globl _start
_start:
    cli
    mov $stack_top, %esp
    /* Page tables: PML4[0] -> PDPT, PDPT[0] -> PD, PD: 512 pages of 2 MiB, present and writable. */
    mov $pdpt, %eax
    or $3, %eax
    mov %eax, pml4
    mov $pd, %eax
    or $3, %eax
    mov %eax, pdpt
    xor %ecx, %ecx
1:  mov %ecx, %eax
    shl $21, %eax
    or $0x83, %eax
    mov %eax, pd(, %ecx, 8)
    inc %ecx
    cmp $512, %ecx
    jne 1b
    /* Long mode: PAE, the page tables, EFER.LME, then paging. */
    mov $pml4, %eax
    mov %eax, %cr3
    mov %cr4, %eax
    or $0x20, %eax
    mov %eax, %cr4
    mov $0xC0000080, %ecx
    rdmsr
    or $0x100, %eax
    wrmsr
    mov %cr0, %eax
    or $0x80000001, %eax
    mov %eax, %cr0
    lgdt gdt_ptr
    ljmp $8, $long_mode

    .code64
long_mode:
    mov $16, %ax
    mov %ax, %ds
    mov %ax, %es
    mov %ax, %ss
    mov $stack_top, %rsp
    call kmain
    mov $0xF4, %dx /* isa-debug-exit: QEMU's status is 2 * 0x10 + 1 = 33 */
    mov $0x10, %al
    out %al, %dx
2:  hlt
    jmp 2b

    .section .rodata
    .align 8
gdt:
    .quad 0                  /* null */
    .quad 0x00AF9A000000FFFF /* 8: 64-bit code */
    .quad 0x00CF92000000FFFF /* 16: data */
gdt_ptr:
    .word gdt_ptr - gdt - 1
    .long gdt

    .section .bss
    .align 4096
pml4: .skip 4096
pdpt: .skip 4096
pd:   .skip 4096
    .align 16
    .skip 16384
stack_top:
