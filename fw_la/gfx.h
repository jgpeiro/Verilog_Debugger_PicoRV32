/* gfx.h - drawing API on top of the display list (gpu.h)   SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include "gpu.h"

enum { ALIGN_L = 0, ALIGN_C = 1, ALIGN_R = 2 };
#define F_SMALL 0
#define F_MONO 2

void g_begin(int bank);
void g_end(void);
int  g_count(void);
int  g_free_words(void);
void g_shape2(int cx2, int cy2, int hw2, int hh2, int r2, int t2, uint16_t col, int opa);
void g_rect(int x, int y, int w, int h, int r, uint16_t col);
void g_frame(int x, int y, int w, int h, int r, int t, uint16_t col);
void g_box(int x, int y, int w, int h, uint16_t col);            /* sharp rectangle */
void g_hline(int x0, int x1, int y, uint16_t col);
void g_vline(int x, int y0, int y1, uint16_t col);
int  g_text(int x, int y, int font, uint16_t col, const char *s, int align);
int  g_printf(int x, int y, int font, uint16_t col, int align, const char *fmt, ...);
int  g_textn(int x, int y, int x1, int font, uint16_t col, const char *s, int n);
int  g_text_w(int font, const char *s);
void g_icon(int x, int y, int idx, uint16_t col);
/* WAVE row: entries already in gdata at word address list */
void g_wave(int x0, int x1, int y0, int y1, int list, int n, int bus, uint16_t col, uint16_t xcol);
/* reserve n gdata words for a WAVE entry list, returns the word address or -1 */
int  g_alloc(int nwords);
void g_gdw(int addr, uint32_t v);             /* gdata word write (also to the LCD mirror) */
extern int g_sink;
