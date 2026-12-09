/* examples/kernel/hello/link.ld: the kernel at 1 MiB, the multiboot header first (a loader looks
 * for it in the first 8 KiB). Code, constants and data are one loaded image, as the header's
 * addresses describe it; then the zeroed bss. The linker's notes are dropped. */
ENTRY(_start)
SECTIONS {
    . = 0x100000;
    kernel_start = .;
    .text : {
        *(.multiboot)
        *(.text.boot)
        *(.text .text.*)
        *(.rodata .rodata.*)
        *(.data .data.*)
    }
    load_end = .;
    .bss : { *(.bss .bss.* COMMON) }
    bss_end = .;
    /DISCARD/ : { *(.note .note.*) *(.eh_frame*) *(.comment) }
}
