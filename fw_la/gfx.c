/*
 * gfx.c - turns rectangles, text, icons and waveform rows into display-list commands
 * SPDX-License-Identifier: MIT
 */
#include "gfx.h"
#include "hw.h"
#include "assets.h"
#include "fmt.h"

static volatile uint32_t *dl, *gd;
static int ncmd, gbyte, gtop;           /* commands, gdata bytes used from the bottom, words from the top */
int g_sink;                             /* also send the frame to the host (LCD mirror) */
void sink_cmd(int i, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3);
void sink_gd(int addr, uint32_t v);

void g_gdw(int addr, uint32_t v)
{
    gd[addr] = v;
    if (g_sink) sink_gd(addr, v);
}

void g_begin(int bank)
{
    dl = DL_BASE(bank);
    gd = GD_BASE(bank);
    ncmd = 0;
    gbyte = 0;
    gtop = GD_WORDS;
}

int g_count(void) { return ncmd; }
int g_free_words(void) { return gtop - (gbyte + 3) / 4; }

static void emit(uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    if (ncmd >= DL_CMDS - 1) return;
    volatile uint32_t *p = dl + 4 * ncmd;
    p[0] = w0; p[1] = w1; p[2] = w2; p[3] = w3;
    if (g_sink) sink_cmd(ncmd, w0, w1, w2, w3);
    ncmd++;
}

void g_end(void)
{
    volatile uint32_t *p = dl + 4 * ncmd;
    p[0] = 0; p[1] = 0; p[2] = 0; p[3] = 0;
    if (g_sink) sink_cmd(ncmd, 0, 0, 0, 0);
}

static int box(int op, int x0, int y0, int x1, int y1, uint16_t col, int opa, uint32_t w2, uint32_t w3)
{
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > SCR_W - 1) x1 = SCR_W - 1;
    if (y1 > SCR_H - 1) y1 = SCR_H - 1;
    if (x0 > x1 || y0 > y1 || opa <= 0) return 0;
    emit(W0(op, x0, y0, y1), W1(x1, opa, col), w2, w3);
    return 1;
}

void g_shape2(int cx2, int cy2, int hw2, int hh2, int r2, int t2, uint16_t col, int opa)
{
    if (r2 < 1) r2 = 1;
    if (r2 > hw2) r2 = hw2;
    if (r2 > hh2) r2 = hh2;
    if (r2 < 1) return;
    if (t2 >= r2) t2 = r2 - 1;
    int ex = hw2 - r2, ey = hh2 - r2;
    int x0 = (cx2 - hw2 - 1) >> 1, x1 = (cx2 + hw2) >> 1;
    int y0 = (cy2 - hh2 - 1) >> 1, y1 = (cy2 + hh2) >> 1;
    uint32_t lo = (uint32_t)(cx2 & 2047) | ((uint32_t)(cy2 & 1023) << 11) | ((uint32_t)(ex & 1023) << 21);
    lo |= (uint32_t)(ey & 1) << 31;
    uint32_t hi = ((uint32_t)(ey & 1023) >> 1) | ((uint32_t)(r2 & 255) << 9) | ((uint32_t)(t2 & 255) << 17);
    box(OP_SHAPE, x0, y0, x1, y1, col, opa, lo, hi);
}

void g_rect(int x, int y, int w, int h, int r, uint16_t col)
{
    if (r == 0) { g_box(x, y, w, h, col); return; }
    g_shape2(2 * x + w, 2 * y + h, w, h, 2 * r, 0, col, 16);
}

void g_frame(int x, int y, int w, int h, int r, int t, uint16_t col)
{
    if (r <= t) r = t + 1;
    g_shape2(2 * x + w, 2 * y + h, w, h, 2 * r, 2 * t, col, 16);
}

/* a sharp box: SHAPE with radius 1 (half a pixel) and no extent rounding */
void g_box(int x, int y, int w, int h, uint16_t col)
{
    if (w <= 0 || h <= 0) return;
    g_shape2(2 * x + w, 2 * y + h, w, h, 1, 0, col, 16);
}

void g_hline(int x0, int x1, int y, uint16_t col) { g_box(x0, y, x1 - x0 + 1, 1, col); }
void g_vline(int x, int y0, int y1, uint16_t col) { g_box(x, y0, 1, y1 - y0 + 1, col); }

static int glyph(unsigned char c)
{
    if (c == 0xB0) return 95;
    if (c < 32 || c > 126) return 0;
    return c - 32;
}

int g_text_w(int font, const char *s)
{
    int w = 0;
    for (; *s; s++) w += (font == F_MONO) ? FONT_M_W : font_w[glyph((unsigned char)*s)];
    return w;
}

/* text of n characters from s; clipped at x1 (x1 < 0: no clip); gdata bytes are packed four per word */
int g_textn(int x, int y, int x1, int font, uint16_t col, const char *s, int n)
{
    if (n <= 0) return 0;
    if (n > 127) n = 127;
    if ((gbyte + n + 3) / 4 > gtop) return 0;
    int start = gbyte, w = 0;
    uint32_t word = 0;
    for (int i = 0; i < n; i++) {
        int g = glyph((unsigned char)s[i]);
        w += (font == F_MONO) ? FONT_M_W : font_w[g];
        word |= (uint32_t)g << (8 * (gbyte & 3));
        gbyte++;
        if ((gbyte & 3) == 0) { g_gdw((gbyte >> 2) - 1, word); word = 0; }
    }
    if (gbyte & 3) { g_gdw(gbyte >> 2, word); gbyte = (gbyte + 3) & ~3; }
    int h = (font == F_MONO) ? FONT_M_H : FONT_S_H;
    box(OP_TEXT, x, y, x1 < 0 ? x + w - 1 : x1, y + h - 1, col, 16,
        (uint32_t)start | ((uint32_t)n << 12) | ((uint32_t)font << 19), 0);
    return w;
}

int g_text(int x, int y, int font, uint16_t col, const char *s, int align)
{
    int n = 0;
    while (s[n]) n++;
    if (align != ALIGN_L) {
        int w = g_text_w(font, s);
        x -= (align == ALIGN_C) ? w / 2 : w;
    }
    return g_textn(x, y, -1, font, col, s, n);
}

void g_icon(int x, int y, int idx, uint16_t col)
{
    box(OP_ICON, x, y, x + ICON_SZ - 1, y + ICON_SZ - 1, col, 16, (uint32_t)idx, 0);
}

int g_alloc(int nwords)
{
    if (gtop - nwords < (gbyte + 3) / 4) return -1;
    gtop -= nwords;
    return gtop;
}

void g_wave(int x0, int x1, int y0, int y1, int list, int n, int bus, uint16_t col, uint16_t xcol)
{
    if (n <= 0) return;
    box(OP_WAVE, x0, y0, x1, y1, col, 16,
        (uint32_t)list | ((uint32_t)n << 10) | ((uint32_t)bus << 19) | (1u << 25), (uint32_t)xcol);
}

int g_printf(int x, int y, int font, uint16_t col, int align, const char *fmt, ...)
{
    char b[96];
    va_list ap;
    va_start(ap, fmt);
    xvsprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    return g_text(x, y, font, col, b, align);
}
