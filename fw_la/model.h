/* model.h - state shared by the pages and the host protocol   SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include "sigtab.h"
#include "hw.h"

/* ---------------- target (dbg.c) ---------------- */
enum { ST_RESET, ST_HALTED, ST_RUN, ST_STEP };
enum { HC_USER, HC_STEP, HC_BP, HC_WP0, HC_WP1, HC_TRIG, HC_TRAP, HC_EBREAK, HC_RUNTO, HC_RESET };
#define NSPEED 8
#define MAXBP 32
typedef struct {
    int state, cause, idx, throttled;
    uint32_t halt_pc, last_pc;
    uint64_t tick, ret, halt_tick;
    int speed;                          /* index into SPEED_HZ */
    uint32_t div;
    int hor;                            /* halt on reset */
    uint32_t halt_en;
    int step_insn, step_n;
    uint32_t regs[32], prev[32];        /* register shadow at the last halt, and at the one before */
    uint32_t nbp, bp[MAXBP], bp_hits[MAXBP];
    uint32_t wp_lo[2], wp_hi[2], wp_ctl[2], wp_val[2];
    uint32_t halts;                     /* counts halts (pages watch it) */
    uint32_t runto_addr;                /* temporary breakpoint of RUN_TO address, 0 = none */
} target_t;
extern target_t T;
extern const uint32_t SPEED_HZ[NSPEED];
extern const char *const CAUSE_NAMES[10];
void dbg_init(void);
void dbg_poll(void);                    /* once per frame and while waiting */
void dbg_run(void);
void dbg_halt(void);
void dbg_step(int insn, int n);
void dbg_reset(int halt);
void dbg_set_speed(int idx);
void dbg_set_div(uint32_t div);
void dbg_runto_tick(uint64_t t);
void dbg_runto_addr(uint32_t a);
int  dbg_bp_find(uint32_t a);
int  dbg_bp_toggle(uint32_t a);         /* 1 = now set */
int  dbg_bp_set(uint32_t a, int on);
void dbg_bp_clear(void);
void dbg_wp_set(int w, uint32_t lo, uint32_t hi, uint32_t ctl, uint32_t val);
void dbg_halt_en(uint32_t m);
void dbg_regsel(int a, int b);
uint32_t dut_rd32(uint32_t a);
uint8_t  dut_rd8(uint32_t a);
void dut_wr8(uint32_t a, uint8_t v);
void dut_wr32(uint32_t a, uint32_t v);
int  dbg_running(void);

/* ---------------- capture (cap.c) ---------------- */
enum { CM_SINGLE, CM_ROLL, CM_STREAM };
enum { CS_EVERY, CS_CHANGE, CS_QUAL, CS_XFER };
enum { MO_EQ, MO_NE, MO_LT, MO_GT, MO_RISE, MO_FALL, MO_CHG, MO_OFF };
typedef struct { int sig; int op; uint64_t val, mask; } mu_t;
typedef struct { uint16_t tt, cnt; uint8_t last; char expr[24]; } lvl_t;
typedef struct {
    /* signal set */
    uint8_t on[NSIG];                   /* enabled for the next capture */
    uint8_t radix[NSIG];
    /* configuration */
    int mode, store, pos, halt_on_trig, halt_on_done;
    mu_t mu[4];
    lvl_t lv[4];
    int nlv;
    /* the capture being shown */
    int armed, trig, done, live;
    int ng, m, depth;
    uint8_t gl[NLANES_MAX];             /* group of slot i */
    int8_t  slot[16];                   /* slot of group g, -1 = not captured */
    uint32_t ntot, k0, n;               /* samples written, first shown, shown */
    int32_t trig_s;                     /* sample index of the trigger in [0, n), -1 none */
    uint64_t tick0;                     /* tick of sample 0 (every-tick storage) */
    uint32_t gen;                       /* changes whenever the shown samples change */
    uint32_t level;
    /* stream */
    uint32_t sent;
} cap_t;
extern cap_t C;
void cap_init(void);
void cap_poll(void);
int  cap_arm(void);                     /* returns the depth, or -1 */
void cap_stop(void);
void cap_snapshot(void);                /* take the current ring contents as the shown capture */
uint64_t cap_group(uint32_t s, int g);  /* 36-bit group word of sample s (0 = oldest shown) */
int  cap_has(int sig);                  /* the shown capture contains the signal's group */
uint64_t cap_field(uint32_t s, int sig);
uint64_t cap_tick(uint32_t s);
int  cap_groups_for_set(void);          /* number of groups the enabled set needs */
int  cap_depth_for(int ng);
int  trig_compile(const char *expr, uint16_t *tt);   /* m0..m3, ! & | ^ ( ); 1 if ok */
void cap_set_mu(int i, int sig, int op, uint64_t val, uint64_t mask);
int  sig_find(const char *name);
static inline uint64_t sig_mask(int sig) { return (SIGS[sig].width >= 64) ? ~0ull : ((1ull << SIGS[sig].width) - 1); }

/* ---------------- console (console.c) ---------------- */
#define CON_LINES 17
#define CON_COLS 72
void con_poll(void);
int  con_lines(void);                   /* lines stored (<= CON_LINES) */
const char *con_line(int i, uint32_t *mticks);   /* i = 0 oldest */
extern uint32_t con_bytes, con_gen;
extern int con_pause;

/* ---------------- events for the host (host.c) ---------------- */
void host_event(const char *fmt, ...);
void host_poll(void);
void host_init(void);
void host_console_byte(uint8_t b);
extern uint32_t host_baud;
