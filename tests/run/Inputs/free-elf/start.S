/* The entry: a stack, then kmain, then halt. */
    .section .text.boot, "ax"
    .globl _start
_start:
    lea stack_top(%rip), %rsp
    call kmain
1:  hlt
    jmp 1b
