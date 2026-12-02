/*
 * dbg.c - run control of the DUT through the DBG registers (rtl/dbg/dbg_ctrl.v)   SPDX-License-Identifier: MIT
 */
#include "model.h"
#include "hw.h"
#include "fmt.h"

target_t T;
const uint32_t SPEED_HZ[NSPEED] = {54000000, 27000000, 1000000, 100000, 1000, 10, 1, 0};
const char *const CAUSE_NAMES[10] = {"user", "step", "bp", "wp0", "wp1", "trig", "trap", "ebreak", "runto", "reset"};
static uint32_t ctrl_keep;              /* DUT_RESET and HALT_ON_RESET bits */

static uint64_t rd64(int off) { uint32_t lo = DBG(off), hi = DBG(off + 4); return ((uint64_t)hi << 32) | lo; }

uint32_t dut_rd32(uint32_t a) { return DUTRAM[(a & 0x0FFF) >> 2]; }
uint8_t  dut_rd8(uint32_t a) { return (uint8_t)(DUTRAM[(a & 0x0FFF) >> 2] >> (8 * (a & 3))); }
void dut_wr32(uint32_t a, uint32_t v) { DUTRAM[(a & 0x0FFF) >> 2] = v; }
void dut_wr8(uint32_t a, uint8_t v) { ((volatile uint8_t *)DUTRAM)[a & 0x0FFF] = v; }

int dbg_running(void) { return T.state == ST_RUN || T.state == ST_STEP; }

static void ctrl(uint32_t v) { DBG(D_CTRL) = ctrl_keep | v; }

void dbg_init(void)
{
    memset(&T, 0, sizeof T);
    T.hor = (IO(IO_DIP) & 1) != 0;
    ctrl_keep = T.hor ? CTRL_HOR : 0;
    T.halt_en = 0x3F;
    T.step_n = 1;
    T.speed = 0;
    DBG(D_HALTEN) = T.halt_en;
    DBG(D_DIV) = 0;
    for (int i = 0; i < 32; i++) BITMAP[i] = 0;
}

/* rewrite the bitmap word that holds address a from the breakpoint list and the pending run-to */
static void bm_sync(uint32_t a)
{
    uint32_t w = 0, h0 = a >> 7;                        /* one bit per word: 32 instructions per bitmap word */
    for (uint32_t i = 0; i < T.nbp; i++) if ((T.bp[i] >> 7) == h0) w |= 1u << ((T.bp[i] >> 2) & 31);
    if (T.runto_addr && ((T.runto_addr & 0x0FFC) >> 7) == h0) w |= 1u << ((T.runto_addr >> 2) & 31);
    BITMAP[h0] = w;
}

void dbg_poll(void)
{
    uint32_t st = DBG(D_STATUS);       /* reading clears the new-halt flag */
    T.state = st & 3;
    T.throttled = (st >> 16) & 1;
    T.tick = rd64(D_TICK);
    T.ret = rd64(D_RET);
    T.last_pc = DBG(D_LASTPC);
    if (st & 0x100) {                   /* a new halt */
        T.cause = (st >> 4) & 15;
        T.idx = (st >> 9) & 15;
        T.halt_pc = DBG(D_HALTPC);
        T.halt_tick = rd64(D_HTICK);
        for (int r = 0; r < 32; r++) { T.prev[r] = T.regs[r]; T.regs[r] = DBG(D_X(r)); }
        if (T.cause == HC_BP) {
            int i = dbg_bp_find(T.halt_pc);
            if (i >= 0) T.bp_hits[i]++;
        }
        if (T.runto_addr) {
            uint32_t ra = T.runto_addr & 0x0FFC;
            T.runto_addr = 0;
            bm_sync(ra);
            if (T.cause == HC_BP && T.halt_pc == ra && dbg_bp_find(ra) < 0) T.cause = HC_RUNTO;
        }
        T.halts++;
        host_event("halt %s pc=0x%08x tick=%q", CAUSE_NAMES[T.cause < 10 ? T.cause : 0], T.halt_pc, T.halt_tick);
        DBG(D_RUNTO) = 0;
        DBG(D_RUNTO + 4) = 0;
    }
}

void dbg_run(void)
{
    if (T.state == ST_HALTED) ctrl(CTRL_RUN);
}

void dbg_halt(void)
{
    if (dbg_running()) ctrl(CTRL_HALT);
}

void dbg_step(int insn, int n)
{
    if (T.state != ST_HALTED) return;
    DBG(D_STEPN) = n < 1 ? 1 : (uint32_t)n;
    ctrl(CTRL_STEP | (insn ? CTRL_SINSN : 0));
}

void dbg_reset(int halt)
{
    uint32_t keep = halt ? CTRL_HOR : 0;
    DBG(D_CTRL) = keep | CTRL_RESET;
    for (volatile int i = 0; i < 20; i++) { }
    ctrl_keep = (T.hor ? CTRL_HOR : 0);
    DBG(D_CTRL) = keep;                 /* release: the hardware goes to HALTED or RUN */
    DBG(D_CTRL) = ctrl_keep;
}

void dbg_set_div(uint32_t div)
{
    T.div = div;
    DBG(D_DIV) = div;
}

void dbg_set_speed(int idx)
{
    if (idx < 0 || idx >= NSPEED) return;
    T.speed = idx;
    if (SPEED_HZ[idx] == 0) {           /* manual: no ticks except steps */
        dbg_halt();
        return;
    }
    dbg_set_div(CLK_HZ / SPEED_HZ[idx] - 1);
}

void dbg_runto_tick(uint64_t t)
{
    DBG(D_RUNTO) = (uint32_t)t;
    DBG(D_RUNTO + 4) = (uint32_t)(t >> 32);
    dbg_run();
}

void dbg_runto_addr(uint32_t a)
{
    a &= 0x0FFC;
    T.runto_addr = a | 0x10000;         /* bit 16: a run-to is pending */
    bm_sync(a);
    dbg_run();
}

int dbg_bp_find(uint32_t a)
{
    for (uint32_t i = 0; i < T.nbp; i++) if (T.bp[i] == a) return (int)i;
    return -1;
}

int dbg_bp_set(uint32_t a, int on)
{
    if (a >= 0x1000 || (a & 3)) return -1;            /* the DUT is RV32I: instructions are words */
    int i = dbg_bp_find(a);
    if (on && i < 0) {
        if (T.nbp >= MAXBP) return -1;
        T.bp[T.nbp] = a;
        T.bp_hits[T.nbp] = 0;
        T.nbp++;
    } else if (!on && i >= 0) {
        for (uint32_t j = (uint32_t)i; j + 1 < T.nbp; j++) { T.bp[j] = T.bp[j + 1]; T.bp_hits[j] = T.bp_hits[j + 1]; }
        T.nbp--;
    }
    bm_sync(a);
    return on;
}

int dbg_bp_toggle(uint32_t a) { return dbg_bp_set(a, dbg_bp_find(a) < 0); }

void dbg_bp_clear(void)
{
    T.nbp = 0;
    for (int i = 0; i < 32; i++) BITMAP[i] = 0;
}

void dbg_wp_set(int w, uint32_t lo, uint32_t hi, uint32_t ctl, uint32_t val)
{
    T.wp_lo[w] = lo; T.wp_hi[w] = hi; T.wp_ctl[w] = ctl; T.wp_val[w] = val;
    DBG(D_WP(w)) = lo;
    DBG(D_WP(w) + 4) = hi;
    DBG(D_WP(w) + 12) = val;
    DBG(D_WP(w) + 8) = ctl;
}

void dbg_halt_en(uint32_t m)
{
    T.halt_en = m & 0x3F;
    DBG(D_HALTEN) = T.halt_en;
}

void dbg_regsel(int a, int b) { DBG(D_REGSEL) = (uint32_t)(a & 31) | ((uint32_t)(b & 31) << 8); }
