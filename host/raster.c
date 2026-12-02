/*
 * raster.c - C reference of the hardware renderer (rtl/la/gpu.v), bit for bit
 * SPDX-License-Identifier: MIT
 */
#include <stdint.h>
#include "raster.h"
#include "../fw_la/gpu.h"
#include "assets_data.h"
#include "rec.h"

static inline int clamp16(int a) { return a < 0 ? 0 : (a > 16 ? 16 : a); }

static inline uint16_t blend(uint16_t d, uint16_t s, int a)
{
    if (a <= 0) return d;
    int dr = d >> 11, dg = (d >> 5) & 63, db = d & 31;
    int sr = s >> 11, sg = (s >> 5) & 63, sb = s & 31;
    int r = (dr * (16 - a) + sr * a + 8) >> 4;
    int g = (dg * (16 - a) + sg * a + 8) >> 4;
    int b = (db * (16 - a) + sb * a + 8) >> 4;
    return (uint16_t)((r << 11) | (g << 5) | b);
}

static inline int cov(int r, int d2)
{
    int diff = (r + 1) * (r + 1) - d2;
    if (diff <= 0) return 0;
    long long v = ((long long)diff * rec_tab[r]) >> 12;
    return v > 16 ? 16 : (int)v;
}

static inline int a4to16(int a) { return a + (a >> 3); }
static inline int sx7(uint32_t v) { v &= 127; return (v & 64) ? (int)v - 128 : (int)v; }

static void wave_line(const uint32_t *gd, uint64_t p, int x0, int x1, int y0, int y1, int y, uint16_t col, int opa,
                      uint16_t *line, int *cost)
{
    int list = p & 1023, n = (p >> 10) & 511, bus = (p >> 19) & 1, slope = (p >> 20) & 31, hatch = (p >> 25) & 1;
    uint16_t xcol = (p >> 32) & 0xFFFF;
    if (n == 0) return;
    int ytop = (y0 + 2) & 511, ybot = (y1 - 2) & 511, ymid = ((ytop + ybot) & 511) >> 1;
    int ady = y > ymid ? y - ymid : ymid - y;
    int hh = ((ybot - ytop) & 511) >> 1;
    int s = slope ? slope : (hh > 31 ? 31 : hh);
#define ENT(i) ((uint16_t)(gd[(list + ((i) >> 1)) & 1023] >> (((i) & 1) * 16)))
    uint16_t e = ENT(0);
    int cx = e & 511, ck = (e >> 9) & 3, cd = (e >> 11) & 1, pk = ck, first = 1;
    int ni = 1;
    int ontop = (y == ytop), onbot = (y == ybot), inbox = (y >= ytop && y <= ybot);
    for (int x = x0; x <= x1; x++) {
        (*cost)++;
        int hasn = ni < n;
        int nx = hasn ? (ENT(ni) & 511) : 0;
        int lit;
        if (ck == 3) lit = inbox && (!hatch || ((x + y) & 3) == 0 || ontop || onbot);
        else if (cd && x == cx) lit = inbox;
        else if (!bus) {
            if (!first && x == cx && pk != ck) lit = inbox;
            else lit = (ck == 0) ? onbot : ontop;
        } else {
            int da = first ? 1023 : ((x - cx) & 1023);
            int db = hasn ? ((nx - x) & 1023) : 1023;
            int dm = da < db ? da : db;
            if (dm < s) lit = (ady == dm);
            else lit = ontop || onbot;
        }
        if (lit) line[x] = blend(line[x], ck == 3 ? xcol : col, opa);
        if (x < x1 && hasn && x + 1 >= nx) {
            uint16_t q = ENT(ni);
            pk = ck; cx = q & 511; ck = (q >> 9) & 3; cd = (q >> 11) & 1; first = 0;
            ni++;
            *cost += 2;
        }
    }
#undef ENT
}

int raster_line(const uint32_t *dl, const uint32_t *gd, uint16_t bg, int y, uint16_t *line)
{
    int cost = 0;
    for (int x = 0; x < SCR_W; x++) line[x] = bg;
    const uint8_t *gb = (const uint8_t *)gd;
    for (int i = 0; i < DL_CMDS; i++) {
        uint32_t w0 = dl[4 * i], w1 = dl[4 * i + 1], w2 = dl[4 * i + 2], w3 = dl[4 * i + 3];
        uint64_t p = ((uint64_t)w3 << 32) | w2;
        int op = w0 >> 28;
        cost += 1;
        if (op == OP_END) break;
        int y0 = (w0 >> 19) & 511, y1 = (w0 >> 10) & 511, x0 = (w0 >> 1) & 511;
        int x1 = w1 >> 23, opa = (w1 >> 18) & 31;
        uint16_t col = w1 & 0xFFFF;
        if (y < y0 || y > y1) continue;
        cost += GPU_COST_ACTIVE;
        int py = 2 * y + 1;
        if (op == OP_ARC || op == OP_SPAN) continue;          /* not in this renderer (gpu.v) */
        if (op == OP_SHAPE) {
            int cx, cy, ex, ey, r, t, big = 0, sxv = 0, syv = 0, exv = 0, eyv = 0;
            cx = p & 2047; cy = (p >> 11) & 1023;
            if (op == OP_SHAPE) {
                ex = (p >> 21) & 1023; ey = (p >> 31) & 1023; r = (p >> 41) & 255; t = (p >> 49) & 255;
            } else {
                ex = ey = 0; r = (p >> 21) & 127; t = (p >> 28) & 127; big = (p >> 35) & 1;
                sxv = sx7(p >> 36); syv = sx7(p >> 43); exv = sx7(p >> 50); eyv = sx7(p >> 57);
            }
            int ady = py - cy; if (ady < 0) ady = -ady;
            int dy = ady - ey; if (dy < 0) dy = 0; if (dy > 255) dy = 255;
            int dys = py - cy;
            for (int x = x0; x <= x1; x++) {
                cost++;
                int px = 2 * x + 1;
                int adx = px - cx; if (adx < 0) adx = -adx;
                int dx = adx - ex; if (dx < 0) dx = 0; if (dx > 255) dx = 255;
                int d2 = dx * dx + dy * dy;
                int a = cov(r, d2);
                if (t) { a -= cov(r - t, d2); if (a < 0) a = 0; }
                if (op == OP_ARC) {
                    int dxs = px - cx;
                    int c1 = sxv * dys - syv * dxs;
                    int c2 = dxs * eyv - dys * exv;
                    int in = big ? (c1 >= 0 || c2 >= 0) : (c1 >= 0 && c2 >= 0);
                    if (!in) a = 0;
                }
                a = (a * opa) >> 4;
                line[x] = blend(line[x], col, a);
            }
        } else if (op == OP_TEXT) {
            int addr = p & 4095, len = (p >> 12) & 127, mono = ((p >> 19) & 3) == 2;
            int H = mono ? FONT_M_H : FONT_S_H, row = y - y0;
            if (row >= H) continue;
            int xc = x0;
            for (int k = 0; k < len && xc <= x1; k++) {
                int g = gb[(addr + k) & 4095];
                if (g > 95) g = 0;
                int w = mono ? FONT_M_W : font_w[g];
                cost += GPU_COST_CHAR;
                for (int c = 0; c < w; c++) {
                    int x = xc + c;
                    if (x > x1) break;
                    cost++;
                    int gm = g == 95 ? 0 : g;                  /* no degree sign in the mono font */
                    int a4 = mono ? (((font_m_rows[gm * FONT_M_H + row] >> c) & 1) ? 15 : 0)
                                  : 5 * font_s_bm[(g * FONT_S_H + row) * FONT_S_W + c];
                    int a = (a4to16(a4) * opa) >> 4;
                    line[x] = blend(line[x], col, a);
                }
                xc += w;
            }
        } else if (op == OP_ICON) {
            int idx = p & 31, row = y - y0;
            if (row >= ICON_SZ) continue;
            for (int c = 0; c < ICON_SZ; c++) {
                int x = x0 + c;
                if (x > x1) break;
                cost++;
                int a4 = (idx * ICON_SZ + row) * ICON_SZ + c < (int)sizeof icon_bm ? 5 * icon_bm[(idx * ICON_SZ + row) * ICON_SZ + c] : 0;
                int a = (a4to16(a4) * opa) >> 4;
                line[x] = blend(line[x], col, a);
            }
        } else if (op == OP_SPAN) {
            int addr = p & 1023, fill = (p >> 10) & 1;
            int top = 16 * y, bot = top + 16;
            for (int x = x0; x <= x1; x++) {
                cost++;
                uint32_t w = gd[(addr + x - x0) & 1023];
                int lo = w & 0xFFFF, hi = fill ? 16 * (y1 + 1) : (int)(w >> 16);
                int a = (hi < bot ? hi : bot) - (lo > top ? lo : top);
                a = (clamp16(a) * opa) >> 4;
                line[x] = blend(line[x], col, a);
            }
        } else if (op == OP_WAVE) {
            wave_line(gd, p, x0, x1, y0, y1, y, col, opa, line, &cost);
        }
    }
    return cost;
}

int raster_frame(const uint32_t *dl, const uint32_t *gd, uint16_t bg, uint16_t *fb)
{
    int worst = 0;
    for (int y = 0; y < SCR_H; y++) {
        int c = raster_line(dl, gd, bg, y, fb + y * SCR_W);
        if (c > worst) worst = c;
    }
    return worst;
}
