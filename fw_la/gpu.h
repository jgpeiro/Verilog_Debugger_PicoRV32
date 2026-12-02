/*
 * gpu.h - display-list renderer command format (shared by the firmware, host/raster.c and rtl/la/gpu.v)
 * SPDX-License-Identifier: MIT
 *
 * A command is 4 words (128 bits):
 *   w0  [31:28] op  [27:19] y0  [18:10] y1  [9:1] x0             (bounding box, inclusive)
 *   w1  [31:23] x1  [22:18] opacity 0..16   [15:0] colour (RGB565)
 *   w2, w3  parameters p[63:0] = {w3, w2}
 *
 *   op 0  END
 *   op 1  SHAPE  rounded rectangle / circle (half-pixel units)
 *                p[10:0] cx  p[20:11] cy  p[30:21] ex  p[40:31] ey  p[48:41] r  p[56:49] t
 *   op 2  ARC    ring segment (see Sat Signal Lab)
 *   op 3  TEXT   p[11:0] byte address in gdata  p[18:12] length  p[20:19] font (0 small Inter, 2 mono 6 x 11)
 *   op 4  ICON   p[4:0] icon number; 12 x 12 at (x0, y0), clipped at x1
 *   op 5  SPAN   p[9:0] word address in gdata; column x uses word addr + (x - x0): [15:0] top, [31:16] bottom
 *                in 1/16 pixel (absolute y); p[10] fill to the bottom of the box
 *   op 7  WAVE   one waveform row: p[9:0] word address of the entry list in gdata, p[18:10] N entries,
 *                p[19] bus row, p[24:20] slope (0 = half height), p[25] hatch X, p[47:32] X colour
 *                entry (16 bits, two per word, low half first): [8:0] first column of the segment,
 *                [10:9] kind 0 low 1 high 2 bus value 3 X/Z, [11] dense column
 *                the first entry starts at x0; ytop = y0 + 2, ybot = y1 - 2
 */
#pragma once
#include <stdint.h>

#define OP_END   0
#define OP_SHAPE 1
#define OP_ARC   2
#define OP_TEXT  3
#define OP_ICON  4
#define OP_SPAN  5
#define OP_WAVE  7

#define WK_LOW  0
#define WK_HIGH 1
#define WK_BUS  2
#define WK_X    3
#define WE(x, kind, dense) ((uint16_t)(((x) & 511) | ((kind) << 9) | ((dense) << 11)))

#define SCR_W 480
#define SCR_H 272
#define DL_CMDS 256
#define GD_WORDS 1024

#define W0(op, x0, y0, y1) (((uint32_t)(op) << 28) | ((uint32_t)(y0) << 19) | ((uint32_t)(y1) << 10) | ((uint32_t)(x0) << 1))
#define W1(x1, opa, col)   (((uint32_t)(x1) << 23) | ((uint32_t)(opa) << 18) | (uint32_t)(col))
#define RGB(r, g, b) ((uint16_t)((((r) >> 3) << 11) | (((g) >> 2) << 5) | ((b) >> 3)))
