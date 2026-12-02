/*
 * pg_wave.c - the GTKWave-style page: toolbar, signals pane with values at the cursor, waves pane with
 * ruler, marker, cursor and trigger, overview bar. Waveform rows are WAVE commands built from the trace.
 * SPDX-License-Identifier: MIT
 */
#include "ui.h"
#include "model.h"
#include "fmt.h"
#include "hw.h"
#include "assets.h"

#define X0 122
#define X1 479
#define WW (X1 - X0 + 1)
#define PY 44
#define ROW0 57
#define RH 13
#define NROWS 15
#define NW 120

enum { F_ZOOM, F_PAGE, F_EDGE, F_RUN, F_TRIG, F_MARK, F_CURSOR, F_ROWS, NF };

static int32_t left;                    /* sample at the left edge */
static int zl = 3;                      /* zoom: 2^zl pixels per sample (zl < 0: 2^-zl samples per pixel) */
static int32_t cursor = -1, marker = -1;
static int sel, top;
static int follow = 1;
static uint8_t rows[NSIG];
static int nrows;
static uint32_t last_gen;

void wave_rows(void)
{
    nrows = 0;
    for (int i = 0; i < NSIG; i++) if (C.on[i]) rows[nrows++] = (uint8_t)i;
    if (sel >= nrows) sel = nrows ? nrows - 1 : 0;
}

static int32_t vis(void) { return zl >= 0 ? WW >> zl : WW << -zl; }
static int s2x(int32_t s) { int32_t d = s - left; return X0 + (zl >= 0 ? d << zl : d >> -zl); }
static int is_bit(int sg) { return SIGS[sg].width == 1; }

static void clamp_view(void)
{
    int32_t v = vis(), n = (int32_t)C.n;
    if (left > n - v / 2) left = n - v / 2;
    if (left < -v / 2) left = -v / 2;
    if (n <= v && zl >= 0) { }
    if (cursor >= n) cursor = n - 1;
}

static void zoom(int d)
{
    int32_t c = cursor >= 0 ? cursor : left + vis() / 2;
    int32_t off = c - left;
    int ozl = zl;
    zl += d;
    if (zl > 4) zl = 4;
    if (zl < -6) zl = -6;
    if (zl == ozl) return;
    /* keep the cursor where it is on the screen */
    off = (zl > ozl) ? off >> (zl - ozl) : off << (ozl - zl);
    left = c - off;
    follow = 0;
    clamp_view();
}

static void zoom_fit(void)
{
    int32_t n = (int32_t)C.n;
    zl = 4;
    while (zl > -6 && vis() < n) zl--;
    left = 0;
    follow = 0;
}

static void ensure_cursor_visible(void)
{
    if (cursor < left) left = cursor;
    if (cursor >= left + vis()) left = cursor - vis() + 1;
}

static int32_t edge(int sg, int32_t from, int dir)
{
    if (!C.n || !cap_has(sg)) return from;
    int32_t s = from < 0 ? 0 : from;
    uint64_t v = cap_field((uint32_t)s, sg);
    for (s += dir; s >= 0 && s < (int32_t)C.n; s += dir)
        if (cap_field((uint32_t)s, sg) != v) return dir > 0 ? s : s;
    return from;
}

static int32_t search_value(int sg, int32_t from)
{
    if (!C.n || !cap_has(sg) || from < 0) return from;
    uint64_t v = cap_field((uint32_t)from, sg);
    int32_t s = from + 1;
    while (s < (int32_t)C.n && cap_field((uint32_t)s, sg) == v) s++;      /* leave the current segment */
    for (; s < (int32_t)C.n; s++) if (cap_field((uint32_t)s, sg) == v) return s;
    toast("value not found after the cursor");
    return from;
}

void wave_key(int ev)
{
    int r = ui_rep;
    int sg = nrows ? rows[sel] : 0;
    if (cursor < 0 && C.n) cursor = left > 0 ? left : 0;
    switch (focus) {
    case F_ZOOM:
        if (ev == EV_S2) zoom(-1); else if (ev == EV_S3) zoom(1); else if (ev == EV_SEL) zoom_fit();
        break;
    case F_PAGE: {
        int32_t step = vis() / 8 * r;
        if (step < 1) step = 1;
        if (ev == EV_S2) { left -= step; follow = 0; }
        else if (ev == EV_S3) { left += step; follow = 0; }
        else if (ev == EV_SEL && C.trig_s >= 0) { left = C.trig_s - vis() / 2; cursor = C.trig_s; follow = 0; }
        clamp_view();
        break;
    }
    case F_EDGE:
        if (ev == EV_S2) cursor = edge(sg, cursor, -1);
        else if (ev == EV_S3) cursor = edge(sg, cursor, 1);
        else if (ev == EV_SEL) cursor = search_value(sg, cursor);
        follow = 0;
        ensure_cursor_visible();
        break;
    case F_RUN:
        if (ev == EV_S2) dbg_step(0, 1);
        else if (ev == EV_S3) dbg_step(1, 1);
        else if (ev == EV_SEL) { if (dbg_running()) dbg_halt(); else { dbg_run(); follow = 1; } }
        break;
    case F_TRIG:
        if (ev == EV_S2) { cap_stop(); toast("capture stopped"); }
        else if (ev == EV_S3) { cap_arm(); follow = 1; toast("armed: %d samples", C.depth); }
        else if (ev == EV_SEL) ui_goto(PG_TRIG);
        break;
    case F_MARK:
        if (ev == EV_S2) marker = cursor;
        else if (ev == EV_S3) { int32_t t = marker; marker = cursor; cursor = t; ensure_cursor_visible(); }
        else if (ev == EV_SEL && marker >= 0 && cursor >= 0 && marker != cursor) {
            int32_t a = marker < cursor ? marker : cursor, b = marker < cursor ? cursor : marker;
            zl = 4;
            while (zl > -6 && vis() < b - a + 2) zl--;
            left = a - 1;
            follow = 0;
        }
        break;
    case F_CURSOR: {
        int32_t step = r * (zl >= 0 ? 1 : (1 << -zl));
        if (ev == EV_S2) cursor -= step;
        else if (ev == EV_S3) cursor += step;
        else if (ev == EV_SEL) left = cursor - vis() / 2;
        if (cursor < 0) cursor = 0;
        if (cursor >= (int32_t)C.n) cursor = (int32_t)C.n - 1;
        follow = 0;
        ensure_cursor_visible();
        break;
    }
    case F_ROWS:
        if (ev == EV_S2 && sel > 0) sel--;
        else if (ev == EV_S3 && sel + 1 < nrows) sel++;
        else if (ev == EV_SEL && nrows) {
            static const uint8_t cyc[] = {RX_HEX, RX_DEC, RX_SDEC, RX_BIN, RX_ASCII, RX_MNEM, RX_STATE, RX_REG};
            int k = 0;
            while (k < 8 && cyc[k] != C.radix[sg]) k++;
            C.radix[sg] = cyc[(k + 1) % 8];
            toast("%s: radix %s", SIGS[sg].name, RADIX_NAMES[C.radix[sg]]);
        }
        if (sel < top) top = sel;
        if (sel >= top + NROWS) top = sel - NROWS + 1;
        break;
    }
}

/* ---------------- one waveform row ---------------- */
extern uint8_t host_buf[];
#define ent ((uint16_t *)(host_buf + 512))   /* 256 entries in the second half of the host buffer */

static int add(int n, int cap, int x, int kind)
{
    if (n > 0 && (ent[n - 1] & 511) == x) {          /* second change in this column: dense */
        ent[n - 1] = WE(x, kind, 1);
        return n;
    }
    if (n >= cap) return n;
    ent[n] = WE(x, kind, 0);
    return n + 1;
}

typedef struct { int x0, x1; uint64_t v; } seg_t;
static seg_t segs[6];

static void draw_row(int sg, int y, int cap_entries, uint16_t col)
{
    int bus = !is_bit(sg);
    int n = 0, nseg = 0;
    int32_t s0 = left < 0 ? 0 : left, s1 = left + vis();
    if (s1 > (int32_t)C.n - 1) s1 = (int32_t)C.n - 1;
    if (!C.n || !cap_has(sg) || s0 > s1) {
        n = add(0, cap_entries, X0, WK_X);
    } else {
        if (left < 0) n = add(n, cap_entries, X0, WK_X);
        uint64_t last = 0;
        int segx = 0;
        const sig_t *d = &SIGS[sg];
        int g = d->grp;
        uint64_t mk = sig_mask(sg);
        int lo32 = d->lsb + d->width <= 32;
        uint32_t k = C.k0 + (uint32_t)s0, m = (uint32_t)C.m;
        uint32_t bank = k % m, a = (k / m) & 511;
        int sl = C.slot[g];
        for (int32_t s = s0; s <= s1; s++) {
            int lane = (int)bank * C.ng + sl;
            uint64_t v;
            if (lo32) v = (TRACE(lane, a, 0) >> d->lsb) & (uint32_t)mk;      /* 32-bit shift: no barrel shifter */
            else v = ((TRACE(lane, a, 0) | ((uint64_t)(TRACE(lane, a, 1) & 15) << 32)) >> d->lsb) & mk;
            if (++bank == m) { bank = 0; a = (a + 1) & 511; }
            int x = s2x(s);
            if (x < X0) x = X0;
            if (s == s0 || v != last) {
                if (bus && s != s0 && nseg < 6) { segs[nseg].x0 = segx; segs[nseg].x1 = x; segs[nseg].v = last; nseg++; }
                n = add(n, cap_entries, x, bus ? WK_BUS : (v ? WK_HIGH : WK_LOW));
                segx = x;
                last = v;
            }
            if (n >= cap_entries) break;
        }
        int xe = s2x(s1 + 1);
        if (bus && nseg < 6) { segs[nseg].x0 = segx; segs[nseg].x1 = xe > X1 ? X1 : xe; segs[nseg].v = last; nseg++; }
        if (s1 == (int32_t)C.n - 1 && xe <= X1 && n < cap_entries) n = add(n, cap_entries, xe, WK_X);
    }
    int words = (n + 1) / 2;
    int list = g_alloc(words);
    if (list < 0) return;
    for (int i = 0; i < words; i++) g_gdw(list + i, (uint32_t)ent[2 * i] | ((uint32_t)(2 * i + 1 < n ? ent[2 * i + 1] : 0) << 16));
    g_wave(X0, X1, y, y + RH - 1, list, n, bus, col, C_XRED);
    /* value labels of a bus row, centred in the segments that are wide enough */
    for (int i = 0; i < nseg; i++) {
        char b[24];
        fmt_val(b, segs[i].v, SIGS[sg].width, C.radix[sg]);
        int tw = xstrlen(b) * 6, sw = segs[i].x1 - segs[i].x0;
        if (sw >= tw + 8) g_text((segs[i].x0 + segs[i].x1) / 2 - tw / 2, y + 1, F_MONO, C_WHITE, b, ALIGN_L);
    }
}

static const uint16_t SCOL[6] = {RGB(60, 224, 90), RGB(240, 220, 60), RGB(80, 210, 230), RGB(255, 160, 60),
                                 RGB(255, 90, 80), RGB(200, 140, 255)};

static void toolbar(void)
{
    g_box(0, 16, 480, 28, C_CH);
    g_box(0, 43, 480, 1, C_BRD);
    static const struct { const char *n; uint8_t ic[4]; uint8_t k; } G[6] = {
        {"Zoom", {IC_ZOUT, IC_ZFIT, IC_ZIN}, 3}, {"Page", {IC_FIRST, IC_LEFT, IC_RIGHT, IC_LAST}, 4},
        {"Edge", {IC_EDGEL, IC_EDGER}, 2}, {"Run", {IC_RUN, IC_STEPC, IC_STEPI}, 3}, {"Trig", {IC_TRIG}, 1},
        {"Mark", {IC_MARK}, 1}};
    int x = 3;
    for (int i = 0; i < 6; i++) {
        int w = G[i].k * 18 - 1, x0 = x;
        if (w < 27) { x0 += (27 - w) / 2; w = 27; }        /* room for the label */
        g_text(x + w / 2, 16, F_SMALL, C_DIM, G[i].n, ALIGN_C);
        for (int j = 0; j < G[i].k; j++) {
            int ic = G[i].ic[j];
            uint16_t c = C_TXT;
            if (ic == IC_RUN && dbg_running()) ic = IC_HALT;
            if (ic == IC_RUN) c = C_GREEN; else if (ic == IC_HALT) c = C_RED;
            else if (ic >= IC_FIRST && ic <= IC_LAST) c = RGB(46, 139, 87);
            else if (ic == IC_TRIG) c = C.armed ? C_TRG : RGB(140, 100, 40);
            else if (ic == IC_MARK) c = C_MARK;
            w_toolbtn(x0 + j * 18, 26, ic, c);
        }
        w_ring(x, 26, w, 16, i);
        x += w + 5;
    }
    char b[32];
    g_text(x + 2, 16, F_SMALL, C_DIM, "Cursor", ALIGN_L);
    xsprintf(b, sizeof b, "%Q", cursor >= 0 && C.n ? cap_tick((uint32_t)cursor) : 0ull);
    g_box(x, 27, 64, 15, C_BRD);
    g_box(x + 1, 28, 62, 13, C_WHITE);
    g_text(x + 61, 29, F_MONO, C_TXT, b, ALIGN_R);
    w_ring(x, 27, 64, 15, F_CURSOR);
    x += 70;
    g_text(x + 2, 16, F_SMALL, C_DIM, "Marker   delta", ALIGN_L);
    g_box(x, 27, 480 - x - 3, 15, C_BRD);
    g_box(x + 1, 28, 480 - x - 5, 13, C_WHITE);
    xsprintf(b, sizeof b, "-");
    if (marker >= 0 && C.n) {
        int32_t dlt = cursor - marker;
        xsprintf(b, sizeof b, "%u  %c%d", (unsigned)(cap_tick((uint32_t)marker) % 100000u), dlt < 0 ? '-' : '+', dlt < 0 ? -dlt : dlt);
    }
    g_text(477, 29, F_MONO, C_TXT, b, ALIGN_R);
}

void wave_draw(void)
{
    ui_nfocus = NF;
    wave_rows();
    if (C.gen != last_gen) {
        last_gen = C.gen;
        if (follow && C.n) { left = (int32_t)C.n - vis(); if (left < 0) left = 0; cursor = (int32_t)C.n - 1; }
        if (cursor >= (int32_t)C.n) cursor = (int32_t)C.n - 1;
    }
    toolbar();
    /* panes */
    g_box(0, PY, NW, 215, C_WHITE);
    g_box(NW, PY, 1, 215, C_BRD);
    g_box(0, PY, NW, 13, C_CH2);
    g_text(4, PY, F_SMALL, C_TXT, "Signals", ALIGN_L);
    g_text(NW - 4, PY, F_SMALL, C_DIM, "@cursor", ALIGN_R);
    g_box(NW + 1, PY, 480 - NW - 1, 215, C_BLACK);
    g_box(NW + 1, PY, 480 - NW - 1, 13, RGB(28, 28, 28));
    /* ruler: a label every 64..127 pixels */
    if (C.n) {
        int32_t m10 = 1, dg = 1, step = 1;
        while ((zl >= 0 ? step << zl : step >> -zl) < 64) {
            if (dg == 1) dg = 2; else if (dg == 2) dg = 5; else { dg = 1; m10 *= 10; }
            step = dg * m10;
        }
        int32_t s = left < 0 ? 0 : left;
        s = ((s + step - 1) / step) * step;
        int lab = 0;
        for (; s < left + vis() && lab < 7; s += step, lab++) {
            int x = s2x(s);
            g_box(x, PY + 7, 1, 6, RGB(200, 200, 200));
            char b[16];
            xsprintf(b, sizeof b, "%u", (unsigned)(cap_tick((uint32_t)s) % 1000000u));
            g_text(x + 2, PY + 1, F_MONO, RGB(232, 232, 232), b, ALIGN_L);
        }
    }
    /* rows */
    int sg_sel = nrows ? rows[sel] : -1;
    int left_rows = nrows - top < NROWS ? nrows - top : NROWS;
    for (int i = 0; i < left_rows; i++) {
        int sg = rows[top + i], y = ROW0 + i * RH;
        int is_sel = (top + i == sel);
        if (is_sel) {
            g_box(0, y, NW, RH, C_SEL);
            g_box(X0 - 1, y, 480 - X0 + 1, RH, C_SELBG);
        }
        g_textn(3, y, 82, F_SMALL, is_sel ? C_WHITE : C_TXT, SIGS[sg].name, xstrlen(SIGS[sg].name));
        if (cursor >= 0 && C.n && cap_has(sg)) {
            char b[24];
            fmt_val(b, cap_field((uint32_t)cursor, sg), SIGS[sg].width, C.radix[sg]);
            int l = xstrlen(b);
            if (l > 8) { b[0] = '~'; memcpy(b + 1, b + l - 7, 8); }
            g_text(NW - 3, y + 1, F_MONO, is_sel ? C_LBLUE : C_BLUE, b, ALIGN_R);
        }
        int budget = g_free_words() - 40 * (left_rows - i);
        int capn = budget * 2 / (left_rows - i);
        if (capn > 256) capn = 256;
        if (capn < 4) capn = 4;
        draw_row(sg, y, capn, SCOL[SIGS[sg].colour % 6]);
        if ((i & 3) == 3 && !g_sink) { host_poll(); con_poll(); }   /* not while the LCD mirror uses the buffer */
    }
    if (focus == F_ROWS && nrows) w_ring(1, ROW0 + (sel - top) * RH, NW - 2, RH, F_ROWS);
    /* trigger, marker, cursor */
    int yb = ROW0 + NROWS * RH - 1;
    if (C.trig_s >= 0) {
        int x = s2x(C.trig_s);
        if (x >= X0 && x <= X1) { g_box(x, PY, 1, yb - PY, C_TRG); g_box(x - 2, PY, 5, 3, C_TRG); }
    }
    if (marker >= 0) {
        int x = s2x(marker);
        if (x >= X0 && x <= X1) { g_box(x, PY + 6, 1, yb - PY - 6, C_MARK); g_box(x - 2, PY + 6, 5, 4, C_MARK); }
    }
    if (cursor >= 0 && C.n) {
        int x = s2x(cursor) + (zl > 0 ? (1 << zl) / 2 : 0);
        if (x >= X0 && x <= X1) { g_box(x, PY + 6, 1, yb - PY - 6, C_CUR); g_box(x - 2, PY + 6, 5, 4, C_CUR); }
    }
    /* overview bar */
    g_box(0, 252, NW, 7, C_CH2);
    char b[48];
    xsprintf(b, sizeof b, "%d of %d", nrows, NSIG);
    g_box(NW + 1, 252, 480 - NW - 1, 7, RGB(42, 42, 42));
    if (C.n) {
        int ow = 480 - X0;
        int vx = X0 + (int)((left < 0 ? 0 : left) * ow / (int32_t)C.n);
        int vw = (int)(vis() * ow / (int32_t)C.n);
        if (vw < 3) vw = 3;
        if (vx + vw > 479) vw = 479 - vx;
        g_box(vx, 253, vw, 5, RGB(130, 130, 130));
        if (C.trig_s >= 0) g_box(X0 + (int)(C.trig_s * ow / (int32_t)C.n), 252, 2, 7, C_TRG);
    }
    /* status */
    if (sg_sel >= 0 && cursor >= 0 && C.n && cap_has(sg_sel)) {
        char v[24];
        fmt_val(v, cap_field((uint32_t)cursor, sg_sel), SIGS[sg_sel].width, C.radix[sg_sel]);
        ui_status("%s = %s @ %q", SIGS[sg_sel].name, v, cap_tick((uint32_t)cursor));
    } else if (!C.n) ui_status(C.armed ? "armed, waiting for samples" : "no capture: Trig S3 arms");
    else ui_status("%s", b);
    if (C.n) ui_status_r("%u smp %d grp %s", C.n, C.ng, C.armed ? (C.mode == CM_ROLL ? "roll" : C.trig ? "post" : "armed") : C.trig_s >= 0 ? "trig" : "");
}

int wave_cursor(void) { return cursor; }
void wave_set_cursor(int32_t s) { cursor = s; ensure_cursor_visible(); follow = 0; }
