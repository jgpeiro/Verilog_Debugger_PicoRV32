/* start.S - DUT reset and interrupt entry (PROGADDR_RESET = 0, PROGADDR_IRQ = 0x10)
 * The interrupt entry saves the caller-saved registers on the current stack, reads the pending IRQ
 * mask from q1 (getq a0, q1), calls irq(pending) and returns with retirq.   SPDX-License-Identifier: MIT */
    .section .text.start
    .option norvc
    .global _start
_start:
    j    reset
    .balign 16
irq_entry:                      /* 0x10 */
    addi sp, sp, -64
    sw   ra, 0(sp)
    sw   t0, 4(sp)
    sw   t1, 8(sp)
    sw   t2, 12(sp)
    sw   a0, 16(sp)
    sw   a1, 20(sp)
    sw   a2, 24(sp)
    sw   a3, 28(sp)
    sw   a4, 32(sp)
    sw   a5, 36(sp)
    sw   a6, 40(sp)
    sw   a7, 44(sp)
    sw   t3, 48(sp)
    sw   t4, 52(sp)
    sw   t5, 56(sp)
    sw   t6, 60(sp)
    .word 0x0000C50B            /* getq a0, q1: funct7 0, rs1 = q1, funct3 100, rd = a0 */
    call irq
    lw   ra, 0(sp)
    lw   t0, 4(sp)
    lw   t1, 8(sp)
    lw   t2, 12(sp)
    lw   a0, 16(sp)
    lw   a1, 20(sp)
    lw   a2, 24(sp)
    lw   a3, 28(sp)
    lw   a4, 32(sp)
    lw   a5, 36(sp)
    lw   a6, 40(sp)
    lw   a7, 44(sp)
    lw   t3, 48(sp)
    lw   t4, 52(sp)
    lw   t5, 56(sp)
    lw   t6, 60(sp)
    addi sp, sp, 64
    .word 0x0400000B            /* retirq */
reset:
    la   sp, _stack_top
    la   t0, _bss_start
    la   t1, _bss_end
1:  bgeu t0, t1, 2f
    sw   zero, 0(t0)
    addi t0, t0, 4
    j    1b
2:  call main
3:  ebreak
    j    3b
