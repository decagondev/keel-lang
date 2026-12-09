/* Loaded at 1 MiB; start.S's _start first. The linker's build-id note is dropped, as kernels'
 * scripts do, so nothing comes before it. */
ENTRY(_start)
SECTIONS {
    . = 0x100000;
    .text : { *(.text.boot) *(.text .text.*) }
    .rodata : { *(.rodata .rodata.*) }
    .data : { *(.data .data.*) }
    .bss : { *(.bss .bss.* COMMON) }
    . = ALIGN(16);
    . += 0x4000;
    stack_top = .;
    /DISCARD/ : { *(.note .note.*) }
}
