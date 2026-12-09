/* qemu virt: a stack, then kmain(trap); when it returns, end qemu through sifive_test with status 0. */
    .section .text.boot, "ax"
    .globl _start
_start:
    la sp, stack_top
    li a0, 0                 /* kmain's trap: tests/boot sets it to 1 */
    call kmain
    li t0, 0x100000
    li t1, 0x5555
    sw t1, 0(t0)
1:  j 1b
