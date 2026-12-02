/*
 * hw.h - memory map of the Verilog_Debugger analyzer (rtl/la/la_soc.v)   SPDX-License-Identifier: MIT
 */
#pragma once
#include <stdint.h>

#define REG32(a) (*(volatile uint32_t *)(a))
#define DL_BASE(b) ((volatile uint32_t *)(0x10000000u + (b) * 4096u))
#define GD_BASE(b) ((volatile uint32_t *)(0x20000000u + (b) * 4096u))
#define IO(n)      REG32(0x30000000u + (n))
#define CAP(n)     REG32(0x50000000u + (n))
#define DBG(n)     REG32(0x60000000u + (n))
#define DUTRAM     ((volatile uint32_t *)0x70000000u)
#define BITMAP     ((volatile uint32_t *)0x71000000u)
#define HU(n)      REG32(0x80000000u + (n))
#define TRACE(lane, a, hi) REG32(0x40000000u + ((uint32_t)(lane) << 12) + ((uint32_t)(a) << 3) + ((hi) << 2))

/* I/O */
#define IO_FRAME   0x00
#define IO_KEYS    0x04
#define IO_BANK    0x08
#define IO_BG      0x0C
#define IO_GSTAT   0x10
#define IO_CYCLES  0x14
#define IO_RGB     0x18
#define IO_DIP     0x1C
#define IO_LCDCTL  0x20

/* host UART */
#define HU_DATA    0x00
#define HU_STATUS  0x04
#define HU_BAUD    0x08
#define HU_CONS    0x0C

/* DBG (rtl/dbg/dbg_ctrl.v) */
#define D_CTRL     0x00
#define D_STATUS   0x04
#define D_DIV      0x08
#define D_STEPN    0x0C
#define D_TICK     0x10
#define D_RET      0x18
#define D_RUNTO    0x20
#define D_HALTEN   0x28
#define D_HALTPC   0x2C
#define D_HTICK    0x30
#define D_LASTPC   0x3C
#define D_WP(w)    (0x40 + 0x10 * (w))
#define D_REGSEL   0x60
#define D_X(r)     (0x100 + 4 * (r))
#define CTRL_RUN   1
#define CTRL_HALT  2
#define CTRL_STEP  4
#define CTRL_RESET 8
#define CTRL_HOR   16
#define CTRL_SINSN 32

/* CAP (rtl/dbg/cap.v) */
#define C_CTRL     0x00
#define C_STATUS   0x04
#define C_BANKS    0x08
#define C_POST     0x0C
#define C_WPTR     0x10
#define C_TRIGK    0x14
#define C_TTICK    0x18
#define C_RPTR     0x20
#define C_THRESH   0x24
#define C_PRE      0x28
#define C_GMASK    0x2C
#define C_LANE(l)  (0x40 + 4 * (l))
#define C_MU(i)    (0x80 + 0x10 * (i))
#define C_SEQ(l)   (0xC0 + 8 * (l))
#define NLANES     8
#define NLANES_MAX 8

#define CLK_HZ     27000000u          /* system clock: CPUs, debug, capture (the renderer has 54 MHz) */
