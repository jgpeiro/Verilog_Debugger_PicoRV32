/* dut.h - registers of the DUT SoC (rtl/dut/dut_top.v)  SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#define REG(a) (*(volatile uint32_t *)(a))
#define UART_DATA  REG(0x10000000u)
#define UART_DIV   REG(0x10000004u)
#define TMR_COUNT  REG(0x20000000u)
#define TMR_PERIOD REG(0x20000004u)
#define TMR_CTRL   REG(0x20000008u)
#define TMR_STATUS REG(0x2000000Cu)
#define GPIO_OUT   REG(0x30000000u)
#define GPIO_IN    REG(0x30000004u)

/* PicoRV32 custom instruction: maskirq zero, rs1 (1 = masked); returns nothing */
static inline void irq_setmask(uint32_t m)
{
    register uint32_t a0 asm("a0") = m;
    /* maskirq x0, a0: funct7 0000011, rs1 = x10, funct3 110, rd = x0, opcode 0001011 */
    asm volatile(".word 0x0605600B" : : "r"(a0) : "memory");
}
static inline uint32_t rdcycle(void) { uint32_t v; asm volatile("rdcycle %0" : "=r"(v)); return v; }
static inline uint32_t rdinstret(void) { uint32_t v; asm volatile("rdinstret %0" : "=r"(v)); return v; }
