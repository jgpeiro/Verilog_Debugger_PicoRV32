/* save-restore.S - prologue/epilogue helpers for -msave-restore (RV32, ilp32): __riscv_save_N stores ra and
 * s0..s(N-1) in a frame of 16-byte aligned size and returns through t0; __riscv_restore_N reloads them,
 * frees the frame and returns to the caller's caller.   SPDX-License-Identifier: MIT */
    .text
    .section .text.__riscv_save_12,"ax"
    .globl __riscv_save_12
__riscv_save_12:
    addi sp, sp, -64
    sw   ra, 60(sp)
    sw   s0, 56(sp)
    sw   s1, 52(sp)
    sw   s2, 48(sp)
    sw   s3, 44(sp)
    sw   s4, 40(sp)
    sw   s5, 36(sp)
    sw   s6, 32(sp)
    sw   s7, 28(sp)
    sw   s8, 24(sp)
    sw   s9, 20(sp)
    sw   s10, 16(sp)
    sw   s11, 12(sp)
    jr   t0
    .section .text.__riscv_save_11,"ax"
    .globl __riscv_save_11
__riscv_save_11:
    addi sp, sp, -48
    sw   ra, 44(sp)
    sw   s0, 40(sp)
    sw   s1, 36(sp)
    sw   s2, 32(sp)
    sw   s3, 28(sp)
    sw   s4, 24(sp)
    sw   s5, 20(sp)
    sw   s6, 16(sp)
    sw   s7, 12(sp)
    sw   s8, 8(sp)
    sw   s9, 4(sp)
    sw   s10, 0(sp)
    jr   t0
    .section .text.__riscv_save_10,"ax"
    .globl __riscv_save_10
__riscv_save_10:
    addi sp, sp, -48
    sw   ra, 44(sp)
    sw   s0, 40(sp)
    sw   s1, 36(sp)
    sw   s2, 32(sp)
    sw   s3, 28(sp)
    sw   s4, 24(sp)
    sw   s5, 20(sp)
    sw   s6, 16(sp)
    sw   s7, 12(sp)
    sw   s8, 8(sp)
    sw   s9, 4(sp)
    jr   t0
    .section .text.__riscv_save_9,"ax"
    .globl __riscv_save_9
__riscv_save_9:
    addi sp, sp, -48
    sw   ra, 44(sp)
    sw   s0, 40(sp)
    sw   s1, 36(sp)
    sw   s2, 32(sp)
    sw   s3, 28(sp)
    sw   s4, 24(sp)
    sw   s5, 20(sp)
    sw   s6, 16(sp)
    sw   s7, 12(sp)
    sw   s8, 8(sp)
    jr   t0
    .section .text.__riscv_save_8,"ax"
    .globl __riscv_save_8
__riscv_save_8:
    addi sp, sp, -48
    sw   ra, 44(sp)
    sw   s0, 40(sp)
    sw   s1, 36(sp)
    sw   s2, 32(sp)
    sw   s3, 28(sp)
    sw   s4, 24(sp)
    sw   s5, 20(sp)
    sw   s6, 16(sp)
    sw   s7, 12(sp)
    jr   t0
    .section .text.__riscv_save_7,"ax"
    .globl __riscv_save_7
__riscv_save_7:
    addi sp, sp, -32
    sw   ra, 28(sp)
    sw   s0, 24(sp)
    sw   s1, 20(sp)
    sw   s2, 16(sp)
    sw   s3, 12(sp)
    sw   s4, 8(sp)
    sw   s5, 4(sp)
    sw   s6, 0(sp)
    jr   t0
    .section .text.__riscv_save_6,"ax"
    .globl __riscv_save_6
__riscv_save_6:
    addi sp, sp, -32
    sw   ra, 28(sp)
    sw   s0, 24(sp)
    sw   s1, 20(sp)
    sw   s2, 16(sp)
    sw   s3, 12(sp)
    sw   s4, 8(sp)
    sw   s5, 4(sp)
    jr   t0
    .section .text.__riscv_save_5,"ax"
    .globl __riscv_save_5
__riscv_save_5:
    addi sp, sp, -32
    sw   ra, 28(sp)
    sw   s0, 24(sp)
    sw   s1, 20(sp)
    sw   s2, 16(sp)
    sw   s3, 12(sp)
    sw   s4, 8(sp)
    jr   t0
    .section .text.__riscv_save_4,"ax"
    .globl __riscv_save_4
__riscv_save_4:
    addi sp, sp, -32
    sw   ra, 28(sp)
    sw   s0, 24(sp)
    sw   s1, 20(sp)
    sw   s2, 16(sp)
    sw   s3, 12(sp)
    jr   t0
    .section .text.__riscv_save_3,"ax"
    .globl __riscv_save_3
__riscv_save_3:
    addi sp, sp, -16
    sw   ra, 12(sp)
    sw   s0, 8(sp)
    sw   s1, 4(sp)
    sw   s2, 0(sp)
    jr   t0
    .section .text.__riscv_save_2,"ax"
    .globl __riscv_save_2
__riscv_save_2:
    addi sp, sp, -16
    sw   ra, 12(sp)
    sw   s0, 8(sp)
    sw   s1, 4(sp)
    jr   t0
    .section .text.__riscv_save_1,"ax"
    .globl __riscv_save_1
__riscv_save_1:
    addi sp, sp, -16
    sw   ra, 12(sp)
    sw   s0, 8(sp)
    jr   t0
    .section .text.__riscv_save_0,"ax"
    .globl __riscv_save_0
__riscv_save_0:
    addi sp, sp, -16
    sw   ra, 12(sp)
    jr   t0
    .section .text.__riscv_restore_12,"ax"
    .globl __riscv_restore_12
__riscv_restore_12:
    lw   ra, 60(sp)
    lw   s0, 56(sp)
    lw   s1, 52(sp)
    lw   s2, 48(sp)
    lw   s3, 44(sp)
    lw   s4, 40(sp)
    lw   s5, 36(sp)
    lw   s6, 32(sp)
    lw   s7, 28(sp)
    lw   s8, 24(sp)
    lw   s9, 20(sp)
    lw   s10, 16(sp)
    lw   s11, 12(sp)
    addi sp, sp, 64
    ret
    .section .text.__riscv_restore_11,"ax"
    .globl __riscv_restore_11
__riscv_restore_11:
    lw   ra, 44(sp)
    lw   s0, 40(sp)
    lw   s1, 36(sp)
    lw   s2, 32(sp)
    lw   s3, 28(sp)
    lw   s4, 24(sp)
    lw   s5, 20(sp)
    lw   s6, 16(sp)
    lw   s7, 12(sp)
    lw   s8, 8(sp)
    lw   s9, 4(sp)
    lw   s10, 0(sp)
    addi sp, sp, 48
    ret
    .section .text.__riscv_restore_10,"ax"
    .globl __riscv_restore_10
__riscv_restore_10:
    lw   ra, 44(sp)
    lw   s0, 40(sp)
    lw   s1, 36(sp)
    lw   s2, 32(sp)
    lw   s3, 28(sp)
    lw   s4, 24(sp)
    lw   s5, 20(sp)
    lw   s6, 16(sp)
    lw   s7, 12(sp)
    lw   s8, 8(sp)
    lw   s9, 4(sp)
    addi sp, sp, 48
    ret
    .section .text.__riscv_restore_9,"ax"
    .globl __riscv_restore_9
__riscv_restore_9:
    lw   ra, 44(sp)
    lw   s0, 40(sp)
    lw   s1, 36(sp)
    lw   s2, 32(sp)
    lw   s3, 28(sp)
    lw   s4, 24(sp)
    lw   s5, 20(sp)
    lw   s6, 16(sp)
    lw   s7, 12(sp)
    lw   s8, 8(sp)
    addi sp, sp, 48
    ret
    .section .text.__riscv_restore_8,"ax"
    .globl __riscv_restore_8
__riscv_restore_8:
    lw   ra, 44(sp)
    lw   s0, 40(sp)
    lw   s1, 36(sp)
    lw   s2, 32(sp)
    lw   s3, 28(sp)
    lw   s4, 24(sp)
    lw   s5, 20(sp)
    lw   s6, 16(sp)
    lw   s7, 12(sp)
    addi sp, sp, 48
    ret
    .section .text.__riscv_restore_7,"ax"
    .globl __riscv_restore_7
__riscv_restore_7:
    lw   ra, 28(sp)
    lw   s0, 24(sp)
    lw   s1, 20(sp)
    lw   s2, 16(sp)
    lw   s3, 12(sp)
    lw   s4, 8(sp)
    lw   s5, 4(sp)
    lw   s6, 0(sp)
    addi sp, sp, 32
    ret
    .section .text.__riscv_restore_6,"ax"
    .globl __riscv_restore_6
__riscv_restore_6:
    lw   ra, 28(sp)
    lw   s0, 24(sp)
    lw   s1, 20(sp)
    lw   s2, 16(sp)
    lw   s3, 12(sp)
    lw   s4, 8(sp)
    lw   s5, 4(sp)
    addi sp, sp, 32
    ret
    .section .text.__riscv_restore_5,"ax"
    .globl __riscv_restore_5
__riscv_restore_5:
    lw   ra, 28(sp)
    lw   s0, 24(sp)
    lw   s1, 20(sp)
    lw   s2, 16(sp)
    lw   s3, 12(sp)
    lw   s4, 8(sp)
    addi sp, sp, 32
    ret
    .section .text.__riscv_restore_4,"ax"
    .globl __riscv_restore_4
__riscv_restore_4:
    lw   ra, 28(sp)
    lw   s0, 24(sp)
    lw   s1, 20(sp)
    lw   s2, 16(sp)
    lw   s3, 12(sp)
    addi sp, sp, 32
    ret
    .section .text.__riscv_restore_3,"ax"
    .globl __riscv_restore_3
__riscv_restore_3:
    lw   ra, 12(sp)
    lw   s0, 8(sp)
    lw   s1, 4(sp)
    lw   s2, 0(sp)
    addi sp, sp, 16
    ret
    .section .text.__riscv_restore_2,"ax"
    .globl __riscv_restore_2
__riscv_restore_2:
    lw   ra, 12(sp)
    lw   s0, 8(sp)
    lw   s1, 4(sp)
    addi sp, sp, 16
    ret
    .section .text.__riscv_restore_1,"ax"
    .globl __riscv_restore_1
__riscv_restore_1:
    lw   ra, 12(sp)
    lw   s0, 8(sp)
    addi sp, sp, 16
    ret
    .section .text.__riscv_restore_0,"ax"
    .globl __riscv_restore_0
__riscv_restore_0:
    lw   ra, 12(sp)
    addi sp, sp, 16
    ret
