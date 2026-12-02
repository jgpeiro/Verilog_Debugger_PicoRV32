/*
 * pages.c - Signals, Trigger, Run, Memory, Regs and UART pages, and the page table
 * SPDX-License-Identifier: MIT
 */
#include "ui.h"
#include "model.h"
#include "fmt.h"
#include "hw.h"
#include "assets.h"

void wave_draw(void);
void wave_key(int ev);
extern int wave_cursor(void);
int disasm(uint32_t pc, uint32_t word, char *out);

/* ======================================================================== Signals */
static int s_sel, s_top;
static uint16_t s_coll;                 /* collapsed groups */

static int sig_items(int *it)           /* items: -1 - g = group header, s = signal */
{
    int n = 0;
    for (int g = 0; g < NGRP; g++) {
        it[n++] = -1 - g;
        if (s_coll & (1u << g)) continue;
        for (int i = 0; i < NSIG; i++) if (SIGS[i].grp == g) it[n++] = i;
    }
    return n;
}

static void sig_key(int ev)
{
    int it[NSIG + NGRP];
    int n = sig_items(it);
    if (focus == 0) {
        if (ev == EV_S2 && s_sel > 0) s_sel -= ui_rep < 4 ? 1 : 4;
        else if (ev == EV_S3) s_sel += ui_rep < 4 ? 1 : 4;
        else if (ev == EV_SEL) {
            int x = it[s_sel];
            if (x < 0) {
                int g = -1 - x, any = 0;
                for (int i = 0; i < NSIG; i++) if (SIGS[i].grp == g && C.on[i]) any = 1;
                for (int i = 0; i < NSIG; i++) if (SIGS[i].grp == g && !(SIGS[i].flags & SF_VIEW)) C.on[i] = !any;
            } else C.on[x] = !C.on[x];
        }
        if (s_sel < 0) s_sel = 0;
        if (s_sel >= n) s_sel = n - 1;
    } else if (focus == 1) {
        int x = it[s_sel];
        if (x < 0) {
            if (ev == EV_SEL || ev == EV_S2 || ev == EV_S3) s_coll ^= (uint16_t)(1u << (-1 - x));
        } else if (ev == EV_S2) C.radix[x] = (uint8_t)((C.radix[x] + 8) % 9);
        else if (ev == EV_S3 || ev == EV_SEL) C.radix[x] = (uint8_t)((C.radix[x] + 1) % 9);
    } else if (focus == 2 && ev == EV_SEL) {
        for (int i = 0; i < NSIG; i++) C.on[i] = SIGS[i].flags & SF_DEFAULT;
        toast("default signal set");
    } else if (focus == 3 && ev == EV_SEL) {
        cap_arm();
        toast("armed with %d groups, depth %d", C.ng, C.depth);
    }
}

static void sig_draw(void)
{
    ui_nfocus = 4;
    int it[NSIG + NGRP];
    int n = sig_items(it);
    if (s_sel >= n) s_sel = n - 1;
    int ng = cap_groups_for_set(), ne = 0;
    for (int i = 0; i < NSIG; i++) ne += C.on[i];
    g_box(0, 16, 480, 22, C_CH);
    g_box(0, 38, 480, 1, C_BRD);
    char b[64];
    g_text(5, 21, F_SMALL, C_TXT, "Capture set", ALIGN_L);
    g_printf(80, 21, F_SMALL, C_DIM, ALIGN_L, "%d signals in %d groups -> depth %d", ne, ng, cap_depth_for(ng));
    w_button(352, 20, 62, 15, "defaults", 0, 2);
    w_button(420, 20, 56, 15, "ARM", 0, 3);
    g_box(0, 39, 480, 220, C_WHITE);
    g_box(262, 39, 1, 220, C_BRD);
    const int RHS = 12, NR = 18;
    if (s_sel < s_top) s_top = s_sel;
    if (s_sel >= s_top + NR) s_top = s_sel - NR + 1;
    for (int r = 0; r < NR && s_top + r < n; r++) {
        int x = it[s_top + r], y = 42 + r * RHS;
        if (s_top + r == s_sel) g_box(1, y - 1, 260, RHS, C_LBLUE);
        if (x < 0) {
            int g = -1 - x, any = 0;
            for (int i = 0; i < NSIG; i++) if (SIGS[i].grp == g && C.on[i]) any = 1;
            g_icon(3, y - 1, (s_coll & (1u << g)) ? IC_TRIR : IC_TRID, C_DIM);
            w_check(17, y + 1, any);
            g_printf(30, y - 1, F_SMALL, C_TXT, ALIGN_L, "G%d %s", g, GRP_NAMES[g]);
        } else {
            w_check(31, y + 1, C.on[x]);
            g_text(44, y - 1, F_SMALL, (SIGS[x].flags & SF_VIEW) ? C_DIM : C_TXT, SIGS[x].name, ALIGN_L);
            g_printf(255, y, F_MONO, C_DIM, ALIGN_R, "%d", SIGS[x].width);
        }
    }
    if (focus == 0) w_ring(2, 42 + (s_sel - s_top) * RHS - 1, 258, RHS, 0);
    /* details */
    int x = it[s_sel];
    if (x >= 0) {
        const sig_t *d = &SIGS[x];
        g_text(270, 44, F_SMALL, C_TXT, d->name, ALIGN_L);
        static const char *const L[5] = {"group", "bits", "scope", "radix", "capture"};
        for (int i = 0; i < 5; i++) g_text(270, 62 + i * 14, F_SMALL, C_DIM, L[i], ALIGN_L);
        g_printf(330, 62, F_SMALL, C_TXT, ALIGN_L, "G%d %s", d->grp, GRP_NAMES[d->grp]);
        xsprintf(b, sizeof b, "%d..%d (%d)", d->lsb + d->width - 1, d->lsb, d->width);
        g_text(330, 76, F_SMALL, C_TXT, b, ALIGN_L);
        g_text(330, 90, F_SMALL, C_TXT, d->scope, ALIGN_L);
        w_field(328, 103, 70, RADIX_NAMES[C.radix[x]], 1, 0);
        g_text(330, 118, F_SMALL, C_TXT, C.on[x] ? "yes (S2+S3 toggles)" : "no (S2+S3 toggles)", ALIGN_L);
    } else {
        g_text(270, 44, F_SMALL, C_TXT, GRP_NAMES[-1 - x], ALIGN_L);
        g_text(270, 62, F_SMALL, C_DIM, "36-bit probe group", ALIGN_L);
        w_field(328, 103, 70, (s_coll & (1u << (-1 - x))) ? "collapsed" : "expanded", 1, 0);
    }
    g_text(270, 150, F_SMALL, C_TXT, "Trace depth by groups captured", ALIGN_L);
    g_text(270, 166, F_MONO, C_DIM, "1: 4096  2: 2048  3-4: 1024", ALIGN_L);
    g_text(270, 179, F_MONO, C_DIM, "5-8: 512 samples (8 lanes)", ALIGN_L);
    ui_status("S2/S3 move  S2+S3 toggle  S1 next control");
    ui_status_r("hash %08X", SIGTAB_HASH);
}

/* ======================================================================== Trigger */
static const char *const EXPRS[10] = {"m0", "m1", "m2", "m3", "m0&m1", "m0|m1", "m0&!m1", "m1&!m2", "!m0", "off"};
static int t_digit;

static int expr_idx(const char *e)
{
    for (int i = 0; i < 10; i++) if (!xstrcmp(EXPRS[i], e)) return i;
    return 0;
}

static void lv_set(int l, int k)
{
    if (k == 9) { if (l > 0) C.nlv = l; return; }
    xstrcpy(C.lv[l].expr, EXPRS[k], sizeof C.lv[l].expr);
    trig_compile(EXPRS[k], &C.lv[l].tt);
    if (C.nlv <= l) C.nlv = l + 1;
}

static void trig_key(int ev)
{
    int d = (ev == EV_S3) ? 1 : (ev == EV_S2) ? -1 : 0;
    if (focus == 0 && ev == EV_SEL) { if (C.armed) cap_stop(); else cap_arm(); }
    else if (focus == 1 && d) C.mode = (C.mode + 3 + d) % 3;
    else if (focus == 2 && d) C.store = (C.store + 4 + d) % 4;
    else if (focus == 3 && d) { C.pos += 5 * d * ui_rep; if (C.pos < 0) C.pos = 0; if (C.pos > 100) C.pos = 100; }
    else if (focus == 4 && (d || ev == EV_SEL)) { int a = C.halt_on_trig | (C.halt_on_done << 1); a = (a + 4 + (d ? d : 1)) % 4; C.halt_on_trig = a & 1; C.halt_on_done = a >> 1; }
    else if (focus >= 5 && focus < 17) {
        int i = (focus - 5) / 3, f = (focus - 5) % 3;
        mu_t *m = &C.mu[i];
        if (f == 0 && d) {
            do { m->sig = (m->sig + NSIG + d) % NSIG; } while (SIGS[m->sig].flags & SF_VIEW);
            m->mask = sig_mask(m->sig);
            m->val = 0;
        } else if (f == 1 && d) m->op = (m->op + 8 + d) % 8;
        else if (f == 2) {
            int w = SIGS[m->sig].width, nd = (w + 3) / 4;
            if (C.radix[m->sig] == RX_MNEM && d) { m->val = (m->val + NINSN + d) % NINSN; }
            else if (ev == EV_SEL) { edit = !edit; t_digit = nd - 1; }
            else if (edit && ev == EV_S1) { t_digit = t_digit ? t_digit - 1 : nd - 1; }
            else if (d) {
                if (!edit && w == 1) m->val ^= 1;
                else {
                    int sh = 4 * (edit ? t_digit : 0);
                    uint64_t nib = (m->val >> sh) & 15;
                    nib = (nib + 16 + d) & 15;
                    m->val = (m->val & ~(15ull << sh)) | (nib << sh);
                    m->val &= sig_mask(m->sig);
                }
            }
        }
        cap_set_mu(i, m->sig, m->op, m->val, m->mask);
    } else if (focus >= 17 && focus < 25) {
        int l = (focus - 17) / 2, f = (focus - 17) % 2;
        if (f == 0 && d) {
            int k = l >= C.nlv ? 9 : expr_idx(C.lv[l].expr);
            k = (k + 10 + d) % 10;
            if (k == 9 && l == 0) k = d > 0 ? 0 : 8;
            lv_set(l, k);
        } else if (f == 1 && d) {
            int c = C.lv[l].cnt + d * ui_rep;
            C.lv[l].cnt = (uint16_t)(c < 1 ? 1 : c > 9999 ? 9999 : c);
        }
    }
}

static void trig_draw(void)
{
    ui_nfocus = 25;
    char b[48];
    static const char *const MODES[3] = {"single", "roll", "stream"};
    static const char *const STORES[4] = {"every", "change", "qual. M3", "transfers"};
    static const char *const ACTS[4] = {"stop", "stop + halt", "halt at end", "halt both"};
    g_box(0, 16, 480, 44, C_CH);
    g_box(0, 60, 480, 1, C_BRD);
    const char *stn = C.armed ? (C.trig ? "POST" : "ARMED") : C.done ? "DONE" : "IDLE";
    uint16_t sc = C.armed ? C_TRG : C.done ? C_GREEN : C_DIM;
    g_rect(5, 21, 64, 15, 7, sc);
    g_printf(37, 22, F_SMALL, C_WHITE, ALIGN_C, C.armed && !C.trig ? "%s L%d" : "%s", stn, C.level);
    w_ring(5, 21, 64, 15, 0);
    g_text(80, 17, F_SMALL, C_DIM, "mode", ALIGN_L);
    w_field(80, 30, 62, MODES[C.mode], 1, 0);
    g_text(150, 17, F_SMALL, C_DIM, "store", ALIGN_L);
    w_field(150, 30, 70, STORES[C.store], 2, 0);
    g_text(228, 17, F_SMALL, C_DIM, "pre-trigger", ALIGN_L);
    xsprintf(b, sizeof b, "%d %%", C.pos);
    w_field(228, 30, 60, b, 3, 0);
    g_text(296, 17, F_SMALL, C_DIM, "action", ALIGN_L);
    w_field(296, 30, 90, ACTS[C.halt_on_trig | (C.halt_on_done << 1)], 4, 0);
    xsprintf(b, sizeof b, "depth %d", cap_depth_for(cap_groups_for_set()));
    g_text(474, 31, F_SMALL, C_DIM, b, ALIGN_R);
    g_box(0, 61, 480, 198, C_CH);
    g_text(6, 63, F_SMALL, C_TXT, "Match units", ALIGN_L);
    g_text(30, 77, F_SMALL, C_DIM, "signal", ALIGN_L);
    g_text(146, 77, F_SMALL, C_DIM, "op", ALIGN_L);
    g_text(186, 77, F_SMALL, C_DIM, "value", ALIGN_L);
    g_text(330, 77, F_SMALL, C_DIM, "mask", ALIGN_L);
    for (int i = 0; i < 4; i++) {
        mu_t *m = &C.mu[i];
        int y = 91 + i * 18;
        g_printf(6, y, F_SMALL, C_TXT, ALIGN_L, "M%d", i);
        w_field(30, y, 110, SIGS[m->sig].name, 5 + 3 * i, 0);
        w_field(146, y, 34, OP_NAMES[m->op], 6 + 3 * i, 0);
        char v[24];
        if (C.radix[m->sig] == RX_MNEM) fmt_val(v, m->val, SIGS[m->sig].width, RX_MNEM);
        else { v[0] = '0'; v[1] = 'x'; fmt_val(v + 2, m->val, SIGS[m->sig].width, RX_HEX); }
        w_field(186, y, 138, v, 7 + 3 * i, 1);
        if (edit && focus == 7 + 3 * i) {
            int nd = (SIGS[m->sig].width + 3) / 4;
            g_box(186 + 3 + 6 * (2 + nd - 1 - t_digit), y + 12, 6, 2, C_EDIT);
        }
        fmt_val(v, m->mask, SIGS[m->sig].width, RX_HEX);
        g_text(330, y + 2, F_MONO, C_DIM, v, ALIGN_L);
    }
    g_text(6, 166, F_SMALL, C_TXT, "Sequence", ALIGN_L);
    for (int l = 0; l < 4; l++) {
        int x = 6 + l * 118, y = 180;
        int act = C.armed && !C.trig && (int)C.level == l;
        g_rect(x, y, 108, 34, 3, act ? C_EDIT : C_BRD);
        g_rect(x + 1, y + 1, 106, 32, 3, act ? RGB(255, 243, 224) : C_WHITE);
        g_printf(x + 5, y + 2, F_SMALL, C_DIM, ALIGN_L, "L%d", l);
        int on = l < C.nlv;
        g_text(x + 5, y + 17, F_MONO, on ? C_TXT : C_DIM, on ? C.lv[l].expr : "off", ALIGN_L);
        w_ring(x + 4, y + 16, 60, 13, 17 + 2 * l);
        g_printf(x + 102, y + 17, F_MONO, on ? C_TXT : C_DIM, ALIGN_R, "x%d", C.lv[l].cnt);
        w_ring(x + 70, y + 16, 34, 13, 18 + 2 * l);
    }
    /* trace buffer bar */
    g_text(6, 222, F_SMALL, C_TXT, "Trace buffer", ALIGN_L);
    g_rect(6, 236, 468, 14, 2, RGB(32, 32, 32));
    int pre = 468 * C.pos / 100;
    uint32_t st = CAP(C_STATUS), k = CAP(C_WPTR);
    int fill = C.depth ? (int)((k > (uint32_t)C.depth ? (uint32_t)C.depth : k) * 468 / (uint32_t)C.depth) : 0;
    if (fill > 0) g_rect(6, 236, fill, 14, 2, (st & 4) ? RGB(60, 110, 160) : RGB(60, 122, 74));
    g_box(6 + pre, 234, 2, 18, C_TRG);
    g_printf(12, 237, F_SMALL, C_WHITE, ALIGN_L, "%u samples written", k);
    ui_status(edit ? "S2/S3 change the nibble, S1 next nibble, S2+S3 done" : "S1 next field  S2/S3 change  S2+S3 select");
    ui_status_r("level %d  %s", C.level, (st & 4) ? "triggered" : "");
}

/* ======================================================================== Run */
int run_step_insn = 1, run_step_n = 1;
static int r_speed, r_step = 1, r_hsel, r_bpsel;

static void run_key(int ev)
{
    int d = (ev == EV_S3) ? 1 : (ev == EV_S2) ? -1 : 0;
    switch (focus) {
    case 0: if (d) { r_speed = (r_speed + NSPEED + d) % NSPEED; } else if (ev == EV_SEL) { dbg_set_speed(r_speed); toast("clock %s", r_speed == 7 ? "manual" : "set"); } break;
    case 1:
        if (d) r_step = (r_step + 4 + d) % 4;
        else if (ev == EV_SEL) {
            if (r_step == 3) { int c = wave_cursor(); if (c >= 0) dbg_runto_tick(cap_tick((uint32_t)c)); }
            else dbg_step(r_step >= 1, r_step == 2 ? 10 : 1);
        }
        run_step_insn = r_step >= 1;
        run_step_n = r_step == 2 ? 10 : 1;
        break;
    case 2: if (d) r_hsel = (r_hsel + 6 + d) % 6; else if (ev == EV_SEL) dbg_halt_en(T.halt_en ^ (1u << r_hsel)); break;
    case 3: if (ev == EV_SEL) { dbg_reset(0); toast("DUT reset"); } break;
    case 4: if (ev == EV_SEL) { dbg_reset(1); toast("DUT reset, halted at 0"); } break;
    case 5:
        if (d && T.nbp) r_bpsel = (int)((r_bpsel + (int)T.nbp + d) % (int)T.nbp);
        else if (ev == EV_SEL && T.nbp) { dbg_bp_set(T.bp[r_bpsel], 0); if (r_bpsel >= (int)T.nbp && r_bpsel) r_bpsel--; }
        break;
    case 6: if (ev == EV_SEL) { if (dbg_running()) dbg_halt(); else dbg_run(); } break;
    }
}

static void run_draw(void)
{
    ui_nfocus = 7;
    char b[48];
    g_box(0, 16, 480, 243, C_CH);
    w_panel(6, 22, 228, 60);
    g_text(14, 25, F_SMALL, C_DIM, "DUT", ALIGN_L);
    static const char *const SN[4] = {"RESET", "HALTED", "RUNNING", "STEPPING"};
    g_text(14, 40, F_SMALL, T.state == ST_HALTED ? C_RED : C_GREEN, SN[T.state & 3], ALIGN_L);
    if (T.state == ST_HALTED) {
        g_printf(14, 58, F_SMALL, C_DIM, ALIGN_L, "after %s", CAUSE_NAMES[T.cause < 10 ? T.cause : 0]);
    }
    g_printf(228, 26, F_MONO, C_TXT, ALIGN_R, "pc 0x%08X", T.state == ST_HALTED ? T.halt_pc : T.last_pc);
    g_printf(228, 40, F_MONO, C_TXT, ALIGN_R, "tick %Q", T.tick);
    g_printf(228, 54, F_MONO, C_TXT, ALIGN_R, "insns %Q", T.ret);
    g_text(8, 86, F_SMALL, C_TXT, "Clock", ALIGN_L);
    static const char *const SP[NSPEED] = {"27 MHz", "13.5 MHz", "1 MHz", "100 kHz", "1 kHz", "10 Hz", "1 Hz", "manual"};
    for (int i = 0; i < NSPEED; i++) {
        int x = 8 + (i % 4) * 57, y = 100 + (i / 4) * 18;
        g_rect(x, y, 53, 15, 2, C_BRD);
        g_rect(x + 1, y + 1, 51, 13, 2, i == T.speed ? C_SEL : (i == r_speed ? C_LBLUE : RGB(246, 246, 246)));
        g_text(x + 26, y + 1, F_SMALL, i == T.speed ? C_WHITE : C_TXT, SP[i], ALIGN_C);
    }
    w_ring(8 + (r_speed % 4) * 57, 100 + (r_speed / 4) * 18, 53, 15, 0);
    g_text(8, 138, F_SMALL, C_TXT, "Step", ALIGN_L);
    static const char *const ST1[4] = {"clock", "instr.", "instr.", "run to"}, *const ST2[4] = {"1", "1", "10", "cursor"};
    for (int i = 0; i < 4; i++) {
        int x = 8 + i * 57;
        g_rect(x, 152, 53, 26, 2, C_BRD);
        g_rect(x + 1, 153, 51, 24, 2, i == r_step ? C_LBLUE : C_WHITE);
        g_text(x + 26, 153, F_SMALL, C_DIM, ST1[i], ALIGN_C);
        g_text(x + 26, 165, F_SMALL, C_TXT, ST2[i], ALIGN_C);
    }
    w_ring(8 + r_step * 57, 152, 53, 26, 1);
    g_text(8, 182, F_SMALL, C_TXT, "Halt on", ALIGN_L);
    static const char *const HN[6] = {"breakpoint", "watch 0", "watch 1", "trigger", "trap", "ebreak"};
    for (int i = 0; i < 6; i++) {
        int x = 8 + (i % 3) * 76, y = 198 + (i / 3) * 14;
        w_check(x, y, (T.halt_en >> i) & 1);
        g_text(x + 12, y - 2, F_SMALL, C_TXT, HN[i], ALIGN_L);
    }
    w_ring(6 + (r_hsel % 3) * 76, 196 + (r_hsel / 3) * 14, 72, 12, 2);
    w_button(8, 232, 70, 17, "RESET", 0, 3);
    w_button(84, 232, 96, 17, "reset + halt", 0, 4);
    w_button(186, 232, 46, 17, dbg_running() ? "HALT" : "RUN", 0, 6);
    /* right: breakpoints, watchpoints, history */
    g_box(242, 18, 1, 240, C_BRD);
    g_text(250, 20, F_SMALL, C_TXT, "Breakpoints (bitmap, any number)", ALIGN_L);
    for (uint32_t i = 0; i < T.nbp && i < 6; i++) {
        int y = 36 + (int)i * 14;
        g_icon(250, y, IC_DOT, C_RED);
        xsprintf(b, sizeof b, "0x%08X  hit %u", T.bp[i], T.bp_hits[i]);
        g_text(266, y + 1, F_MONO, C_TXT, b, ALIGN_L);
    }
    if (!T.nbp) g_text(250, 36, F_SMALL, C_DIM, "none (Regs page)", ALIGN_L);
    if (T.nbp) w_ring(248, 34 + r_bpsel * 14, 224, 14, 5);
    g_text(250, 124, F_SMALL, C_TXT, "Watchpoints", ALIGN_L);
    for (int w = 0; w < 2; w++) {
        int y = 140 + w * 14;
        if (T.wp_ctl[w] & 1) xsprintf(b, sizeof b, "WP%d %04X..%04X %s%s", w, T.wp_lo[w], T.wp_hi[w], (T.wp_ctl[w] & 2) ? "R" : "", (T.wp_ctl[w] & 4) ? "W" : "");
        else xsprintf(b, sizeof b, "WP%d off", w);
        g_text(250, y, F_MONO, C_TXT, b, ALIGN_L);
    }
    ui_status("S2+S3 select   S1+S3 run/halt   S1+S2 step");
    xsprintf(b, sizeof b, "div %u", T.div);
    ui_status_r("%s", b);
}

/* ======================================================================== Memory */
static uint32_t m_addr = 0x0F00, m_cur;
static int m_follow;
static uint8_t m_snap[240];
static uint32_t m_snap_halts = ~0u, m_snap_addr;

static void mem_key(int ev)
{
    int d = (ev == EV_S3) ? 1 : (ev == EV_S2) ? -1 : 0;
    if (focus == 0 && d) { m_addr = (m_addr + (uint32_t)(16 * d * ui_rep)) & 0x0FF0; m_follow = 0; }
    else if (focus == 1 && (d || ev == EV_SEL)) m_follow = (m_follow + 3 + (d ? d : 1)) % 3;
    else if (focus == 2) {
        if (!edit) {
            if (d) m_cur = (m_cur + 240 + (uint32_t)(d * ui_rep)) % 240;
            else if (ev == EV_SEL) {
                if (dbg_running()) toast("halt the DUT to edit memory");
                else edit = 1;
            }
        } else {
            uint32_t a = m_addr + m_cur;
            if (d) dut_wr8(a, (uint8_t)(dut_rd8(a) + d * (ui_rep > 1 ? 16 : 1)));
            else if (ev == EV_SEL || ev == EV_S1) edit = 0;
        }
    }
}

static void mem_draw(void)
{
    ui_nfocus = 3;
    char b[96];
    if (m_follow == 1) m_addr = (T.regs[2] - 64) & 0x0FF0;
    if (m_follow == 2) m_addr = (T.regs[10] - 32) & 0x0FF0;
    if (m_addr > 0x0F10) m_addr = 0x0F10;
    if (T.halts != m_snap_halts || m_addr != m_snap_addr) {           /* snapshot at every halt */
        if (T.halts != m_snap_halts) for (int i = 0; i < 240; i++) m_snap[i] = dut_rd8(m_addr + (uint32_t)i);
        m_snap_halts = T.halts;
        m_snap_addr = m_addr;
    }
    g_box(0, 16, 480, 20, C_CH);
    g_box(0, 36, 480, 1, C_BRD);
    g_text(5, 19, F_SMALL, C_TXT, "DUT RAM", ALIGN_L);
    xsprintf(b, sizeof b, "0x%08X", m_addr);
    w_field(54, 19, 72, b, 0, 1);
    static const char *const FL[3] = {"follow: off", "follow: sp", "follow: a0"};
    w_field(134, 19, 80, FL[m_follow], 1, 0);
    g_text(222, 20, F_SMALL, C_DIM, "red: changed since the last halt", ALIGN_L);
    g_box(0, 37, 480, 222, C_WHITE);
    int nchg = 0;
    for (int r = 0; r < 15; r++) {
        int y = 40 + r * 14;
        uint32_t a = m_addr + (uint32_t)r * 16;
        g_printf(4, y, F_MONO, C_BLUE, ALIGN_L, "%08X", a);
        char hx[52], asc[17];
        int p = 0;
        for (int c = 0; c < 16; c++) {
            uint8_t v = dut_rd8(a + (uint32_t)c);
            p += xsprintf(hx + p, 6, c == 7 ? "%02X  " : "%02X ", v);
            asc[c] = (v >= 32 && v < 127) ? (char)v : '.';
            if (v != m_snap[r * 16 + c] && nchg < 32) {     /* changed since the last halt */
                nchg++;
                g_box(59 + c * 18 + (c >= 8 ? 6 : 0), y - 1, 14, 12, RGB(255, 200, 190));
            }
        }
        asc[16] = 0;
        g_text(60, y, F_MONO, C_TXT, hx, ALIGN_L);
        g_text(370, y, F_MONO, C_DIM, asc, ALIGN_L);
    }
    {
        int r = (int)(m_cur / 16), c = (int)(m_cur % 16);
        w_ring(59 + c * 18 + (c >= 8 ? 6 : 0), 39 + r * 14, 13, 11, 2);
    }
    xsprintf(b, sizeof b, "[0x%04X] = 0x%02X", m_addr + m_cur, dut_rd8(m_addr + m_cur));
    ui_status(edit ? "%s  S2/S3 change, S2+S3 done" : "%s  S2+S3 edit", b);
    ui_status_r(dbg_running() ? "port B, live" : "port B");
}

/* ======================================================================== Regs */
static uint32_t g_view, g_line, g_halts = ~0u;

static uint32_t lines_addr[13];

static void regs_key(int ev)
{
    int d = (ev == EV_S3) ? 1 : (ev == EV_S2) ? -1 : 0;
    if (focus == 0) {
        if (d > 0) { if (g_line < 12) g_line++; else g_view = lines_addr[1]; }
        else if (d < 0) { if (g_line > 0) g_line--; else if (g_view >= 2) g_view -= 2; }
        else if (ev == EV_SEL) {
            int on = dbg_bp_toggle(lines_addr[g_line]);
            toast(on > 0 ? "breakpoint at 0x%04X" : "breakpoint removed at 0x%04X", lines_addr[g_line]);
        }
    } else if (focus == 1 && ev == EV_SEL) dbg_runto_addr(lines_addr[g_line]);
    else if (focus == 2 && ev == EV_SEL) dbg_step(1, 1);
    else if (focus == 3 && ev == EV_SEL) { g_view = T.halt_pc >= 8 ? T.halt_pc - 8 : 0; g_line = 4; }
}

static void regs_draw(void)
{
    ui_nfocus = 4;
    char b[48];
    if (T.halts != g_halts) { g_halts = T.halts; g_view = T.halt_pc >= 8 ? T.halt_pc - 8 : 0; g_line = 4; }
    g_box(0, 16, 480, 243, C_WHITE);
    for (int i = 0; i < 32; i++) {
        int x = 4 + (i / 16) * 118, y = 19 + (i % 16) * 14;
        xsprintf(b, sizeof b, "x%d", i);
        g_text(x, y + 1, F_MONO, C_DIM, b, ALIGN_L);
        g_text(x + 24, y, F_SMALL, C_TXT, ABI[i], ALIGN_L);
        g_printf(x + 112, y + 1, F_MONO, T.regs[i] != T.prev[i] ? C_RED : C_TXT, ALIGN_R, "%08X", T.regs[i]);
    }
    g_box(240, 17, 1, 240, C_BRD);
    g_printf(248, 18, F_SMALL, C_TXT, ALIGN_L, "pc 0x%08X  %s", T.halt_pc, T.state == ST_HALTED ? "(next)" : "(running)");
    uint32_t a = g_view & 0x0FFE;
    for (int l = 0; l < 13; l++) {
        int y = 34 + l * 15;
        uint32_t w = dut_rd32(a & ~3u);
        if (a & 2) w = (w >> 16) | (dut_rd32((a & ~3u) + 4) << 16);
        char d[40];
        int sz = disasm(a, w, d);
        lines_addr[l] = a;
        if (a == T.halt_pc && T.state == ST_HALTED) { g_box(242, y - 2, 238, 14, C_PALE); g_icon(243, y - 1, IC_PC, C_EDIT); }
        if (dbg_bp_find(a) >= 0) g_icon(253, y - 1, IC_DOT, C_RED);
        g_printf(265, y, F_MONO, C_BLUE, ALIGN_L, "%04X", a);
        if (sz == 4) xsprintf(b, sizeof b, "%08x", w); else xsprintf(b, sizeof b, "%04x", w & 0xFFFF);
        g_text(292, y, F_MONO, C_DIM, b, ALIGN_L);
        g_textn(344, y, 478, F_MONO, C_TXT, d, xstrlen(d));
        a += (uint32_t)sz;
    }
    w_ring(243, 32 + (int)g_line * 15, 234, 14, 0);
    w_button(248, 232, 64, 17, "run to", 0, 1);
    w_button(318, 232, 64, 17, "step", 0, 2);
    w_button(388, 232, 84, 17, "show pc", 0, 3);
    ui_status("S2+S3 on a line: breakpoint   S1 to the buttons");
    ui_status_r("regs at retirement");
}

/* ======================================================================== UART */
static void uart_key(int ev) { if (ev == EV_SEL) con_pause = !con_pause; }

static void uart_draw(void)
{
    ui_nfocus = 1;
    g_box(0, 16, 480, 18, C_CH);
    g_text(5, 18, F_SMALL, C_TXT, "DUT console (UART DATA writes)", ALIGN_L);
    w_button(300, 18, 110, 14, con_pause ? "pause on line: on" : "pause on line: off", con_pause, 0);
    g_printf(476, 18, F_SMALL, C_DIM, ALIGN_R, "%u bytes", con_bytes);
    g_box(0, 34, 480, 225, RGB(16, 20, 24));
    int n = con_lines();
    for (int i = 0; i < n; i++) {
        uint32_t mt;
        const char *s = con_line(i, &mt);
        int y = 37 + i * 13;
        g_printf(32, y, F_MONO, RGB(90, 122, 154), ALIGN_R, "%uM", mt);
        g_textn(38, y, 479, F_MONO, RGB(216, 240, 216), s, xstrlen(s));
    }
    ui_status("S2+S3 pause on newline   stamps: DUT time in millions of ticks");
}

/* ======================================================================== page table */
const page_t PAGES[NPAGES] = {
    {"Wave", wave_draw, wave_key, 6},
    {"Signals", sig_draw, sig_key, 0},
    {"Trigger", trig_draw, trig_key, 0},
    {"Run", run_draw, run_key, 6},
    {"Memory", mem_draw, mem_key, 2},
    {"Regs", regs_draw, regs_key, 0},
    {"UART", uart_draw, uart_key, 0},
};
