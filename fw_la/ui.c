/*
 * ui.c - user-interface framework: three keys (clicks, holds, chords), focus ring, page menu, top bar,
 * status line, toasts.  SPDX-License-Identifier: MIT
 *
 *   S1 click: next control (focus ring)   S1 hold: page menu      S2 / S3: minus / plus (hold repeats)
 *   S2 + S3: select / edit / toggle       S1 + S3: run / halt     S1 + S2: step (as set on the Run page)
 */
#include <stdarg.h>
#include "ui.h"
#include "hw.h"
#include "fmt.h"
#include "model.h"
#include "assets.h"

int page, focus, edit, ui_nfocus = 1, ui_rep = 1;
uint32_t frame;
static char st_l[96], st_r[48], toast_s[64];
static int toast_t;
static int menu_open, menu_sel;
static uint32_t kprev, kdown, kstart;
static int chord_done, held, hold_fired;
static uint32_t inj_mask;
static int inj_t;
extern int run_step_insn, run_step_n;  /* pg_run.c */

void ui_status(const char *fmt, ...) { va_list ap; va_start(ap, fmt); xvsprintf(st_l, sizeof st_l, fmt, ap); va_end(ap); }
void ui_status_r(const char *fmt, ...) { va_list ap; va_start(ap, fmt); xvsprintf(st_r, sizeof st_r, fmt, ap); va_end(ap); }
void toast(const char *fmt, ...) { va_list ap; va_start(ap, fmt); xvsprintf(toast_s, sizeof toast_s, fmt, ap); va_end(ap); toast_t = 120; }

void ui_init(void) { page = PG_WAVE; focus = PAGES[0].focus0; }

void ui_goto(int p)
{
    if (p < 0 || p >= NPAGES) return;
    page = p;
    focus = PAGES[p].focus0;
    edit = 0;
}

/* ---------------- widgets ---------------- */
void w_ring(int x, int y, int w, int h, int idx)
{
    if (idx != focus || menu_open) return;
    g_frame(x - 2, y - 2, w + 4, h + 4, 3, 1, edit ? C_EDIT : C_FOC);
    g_frame(x - 3, y - 3, w + 6, h + 6, 4, 1, edit ? C_EDIT : C_FOC);
}

void w_panel(int x, int y, int w, int h)
{
    g_box(x, y, w, h, C_BRD);
    g_box(x + 1, y + 1, w - 2, h - 2, C_WHITE);
}

void w_button(int x, int y, int w, int h, const char *s, int on, int idx)
{
    g_rect(x, y, w, h, 2, C_BRD);
    g_rect(x + 1, y + 1, w - 2, h - 2, 2, on ? C_SEL : RGB(246, 246, 246));
    g_text(x + w / 2, y + (h - FONT_S_H) / 2, F_SMALL, on ? C_WHITE : C_TXT, s, ALIGN_C);
    w_ring(x, y, w, h, idx);
}

void w_field(int x, int y, int w, const char *s, int idx, int mono)
{
    g_box(x, y, w, 14, C_BRD);
    g_box(x + 1, y + 1, w - 2, 12, C_WHITE);
    if (mono) g_text(x + 3, y + 2, F_MONO, C_TXT, s, ALIGN_L);
    else g_text(x + 3, y + 1, F_SMALL, C_TXT, s, ALIGN_L);
    w_ring(x, y, w, 14, idx);
}

void w_check(int x, int y, int on)
{
    g_box(x, y, 9, 9, RGB(100, 100, 100));
    g_box(x + 1, y + 1, 7, 7, C_WHITE);
    if (on) g_icon(x - 1, y - 2, IC_CHECK, RGB(30, 122, 52));
}

void w_toolbtn(int x, int y, int icon, uint16_t col)
{
    g_rect(x, y, 17, 16, 2, C_BRD);
    g_rect(x + 1, y + 1, 15, 14, 2, RGB(246, 246, 246));
    g_icon(x + 3, y + 2, icon, col);
}

/* ---------------- chrome ---------------- */
static void topbar(void)
{
    g_box(0, 0, 480, 16, C_TOP);
    int x = 3;
    for (int i = 0; i < NPAGES; i++) {
        int w = g_text_w(F_SMALL, PAGES[i].name) + 10;
        if (i == page) {
            g_rect(x, 2, w, 15, 2, C_CH);
            g_text(x + 5, 3, F_SMALL, C_TXT, PAGES[i].name, ALIGN_L);
        } else g_text(x + 5, 2, F_SMALL, C_TOPT, PAGES[i].name, ALIGN_L);
        x += w + 1;
    }
    char b[40];
    uint16_t col;
    if (T.state == ST_HALTED) { xsprintf(b, sizeof b, "HALT %s", CAUSE_NAMES[T.cause < 10 ? T.cause : 0]); col = RGB(224, 71, 58); }
    else if (T.state == ST_RUN) {
        uint32_t hz = CLK_HZ / (T.div + 1);
        if (T.throttled) xsprintf(b, sizeof b, "RUN stream");
        else if (hz >= 1000000) xsprintf(b, sizeof b, "RUN %uMHz", hz / 1000000);
        else if (hz >= 1000) xsprintf(b, sizeof b, "RUN %ukHz", hz / 1000);
        else xsprintf(b, sizeof b, "RUN %uHz", hz);
        col = RGB(39, 176, 74);
    } else if (T.state == ST_STEP) { xsprintf(b, sizeof b, "STEP"); col = RGB(224, 160, 32); }
    else { xsprintf(b, sizeof b, "RESET"); col = RGB(120, 120, 120); }
    g_rect(338, 3, 62, 11, 5, col);
    g_text(369, 2, F_SMALL, C_WHITE, b, ALIGN_C);
    g_printf(477, 3, F_MONO, C_TOPT, ALIGN_R, "t %Q", T.tick);
}

static void statusbar(void)
{
    g_box(0, 259, 480, 1, C_BRD);
    g_box(0, 260, 480, 12, C_CH2);
    if (toast_t > 0) {
        g_box(0, 260, 480, 12, RGB(255, 236, 180));
        g_text(4, 261, F_MONO, C_TXT, toast_s, ALIGN_L);
        return;
    }
    g_text(4, 261, F_MONO, C_TXT, st_l, ALIGN_L);
    g_text(477, 261, F_MONO, C_DIM, st_r, ALIGN_R);
}

extern uint32_t frame_clocks, frame_max;
static void menu(void)                  /* page menu, with the firmware version and load at the bottom */
{
    g_rect(130, 34, 220, 214, 4, C_BRD);
    g_rect(131, 35, 218, 212, 4, C_WHITE);
    g_text(240, 40, F_SMALL, C_DIM, "Go to page  (S2 / S3, S1)", ALIGN_C);
    for (int i = 0; i < NPAGES; i++) {
        int y = 58 + i * 20;
        if (i == menu_sel) g_rect(150, y - 2, 180, 18, 3, C_LBLUE);
        g_text(162, y + 1, F_SMALL, i == page ? C_SEL : C_TXT, PAGES[i].name, ALIGN_L);
    }
    g_printf(240, 202, F_MONO, C_DIM, ALIGN_C, "Verilog_Debugger 1.0  %08X", SIGTAB_HASH);
    g_printf(240, 215, F_MONO, C_DIM, ALIGN_C, "frame %u us (max %u)  dl %d", frame_clocks / (CLK_HZ / 1000000), frame_max / (CLK_HZ / 1000000), g_count());
    g_printf(240, 228, F_MONO, C_DIM, ALIGN_C, "host %u baud  DIP %02X", host_baud, IO(IO_DIP));
}

/* ---------------- keys ---------------- */
static int popcount3(uint32_t m) { return (m & 1) + ((m >> 1) & 1) + ((m >> 2) & 1); }

static void global_step(void)
{
    if (T.state == ST_HALTED) dbg_step(run_step_insn, run_step_n);
}

void ui_key(int ev)
{
    if (menu_open) {
        if (ev == EV_S2) menu_sel = (menu_sel + NPAGES - 1) % NPAGES;
        else if (ev == EV_S3) menu_sel = (menu_sel + 1) % NPAGES;
        else if (ev == EV_S1 || ev == EV_SEL) { menu_open = 0; ui_goto(menu_sel); }
        return;
    }
    if (ev == EV_S1 && !edit) {
        focus = (focus + 1) % (ui_nfocus > 0 ? ui_nfocus : 1);
        return;
    }
    PAGES[page].key(ev);
}

static void chord(uint32_t m)
{
    if (m == 6) ui_key(EV_SEL);
    else if (m == 5) { if (dbg_running()) dbg_halt(); else dbg_run(); }
    else if (m == 3) global_step();
}

static void keys(uint32_t k)
{
    if (inj_t > 0) { k |= inj_mask; inj_t--; }
    if (k && !kprev) { kstart = frame; kdown = 0; chord_done = 0; held = 0; hold_fired = 0; }
    if (k) {
        kdown |= k;
        uint32_t age = frame - kstart;
        if (popcount3(kdown) >= 2) {
            if (!chord_done) { chord(kdown); chord_done = 1; }
        } else if (!chord_done && age >= 29) {
            held = 1;
            if (kdown == 1) {
                if (!hold_fired) { hold_fired = 1; menu_open = !menu_open; menu_sel = page; }
            } else {
                uint32_t a = age - 29;
                int period = age >= 90 ? 1 : 4;
                if (a % period == 0) {
                    ui_rep = age >= 150 ? 16 : age >= 90 ? 4 : 1;
                    ui_key(kdown == 2 ? EV_S2 : EV_S3);
                    ui_rep = 1;
                }
            }
        }
    } else if (kprev) {
        if (!chord_done && !held) {
            if (kdown == 1) ui_key(EV_S1);
            else if (kdown == 2) ui_key(EV_S2);
            else if (kdown == 4) ui_key(EV_S3);
        }
    }
    kprev = k;
}

void ui_inject(uint32_t mask, int hold) { inj_mask = mask; inj_t = hold ? 40 : 3; }

void ui_frame(int bank, uint32_t k)
{
    frame = IO(IO_FRAME);                       /* LCD frames (57.7 Hz): key timing in real time even when
                                                   building a screen takes longer than one frame */
    if (frame > 30) keys(k & 7);
    if (toast_t > 0) toast_t--;
    extern int lcd_req;
    void sink_end(uint16_t bg);
    g_sink = lcd_req;
    lcd_req = 0;
    g_begin(bank);
    st_l[0] = 0;
    st_r[0] = 0;
    PAGES[page].draw();
    topbar();
    statusbar();
    if (menu_open) menu();
    g_end();
    if (g_sink) { g_sink = 0; sink_end(0); }
}
