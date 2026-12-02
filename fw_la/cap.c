/*
 * cap.c - capture driver: signal set, lane routing, arming, trigger compilation, sample readout
 * (rtl/dbg/cap.v)   SPDX-License-Identifier: MIT
 */
#include "model.h"
#include "hw.h"
#include "fmt.h"

cap_t C;

int sig_find(const char *name)
{
    for (int i = 0; i < NSIG; i++) if (!xstrcmp(SIGS[i].name, name)) return i;
    return -1;
}

void cap_init(void)
{
    memset(&C, 0, sizeof C);
    for (int i = 0; i < NSIG; i++) {
        C.on[i] = SIGS[i].flags & SF_DEFAULT;
        C.radix[i] = SIGS[i].radix;
    }
    C.mode = CM_ROLL;
    C.store = CS_EVERY;
    C.pos = 25;
    for (int i = 0; i < 4; i++) { C.mu[i].sig = 0; C.mu[i].op = MO_OFF; C.lv[i].cnt = 1; }
    C.lv[0].tt = 0xAAAA;                /* m0 */
    xstrcpy(C.lv[0].expr, "m0", sizeof C.lv[0].expr);
    C.lv[0].last = 1;
    C.nlv = 1;
    for (int g = 0; g < 16; g++) C.slot[g] = -1;
    C.trig_s = -1;
}

static int groups_needed(uint8_t *gl)
{
    uint32_t gm = 0;
    for (int i = 0; i < NSIG; i++) if (C.on[i]) gm |= 1u << SIGS[i].grp;
    for (int i = 0; i < 4; i++) if (C.mu[i].op != MO_OFF) gm |= 1u << SIGS[C.mu[i].sig].grp;   /* match units compare lanes */
    if (C.store != CS_EVERY) gm |= 1u << 15;
    int n = 0;
    for (int g = 0; g < 16; g++) if (gm & (1u << g)) { if (gl) gl[n] = (uint8_t)g; n++; }
    return n;
}

int cap_groups_for_set(void) { return groups_needed(0); }
int cap_depth_for(int ng) { return ng <= 0 ? 512 * NLANES : ng > NLANES ? 0 : 512 * (NLANES / ng); }

void cap_set_mu(int i, int sig, int op, uint64_t val, uint64_t mask)
{
    mu_t *m = &C.mu[i];
    m->sig = sig; m->op = op; m->val = val; m->mask = mask;
    const sig_t *s = &SIGS[sig];
    uint64_t fm = (mask & sig_mask(sig)) << s->lsb, fv = (val & sig_mask(sig)) << s->lsb;
    int lane = C.slot[s->grp];                          /* the unit compares the lane of the signal's group */
    if (lane < 0) op = MO_OFF;                          /* not captured: applied at the next arm */
    CAP(C_MU(i)) = (uint32_t)(lane & 7) | ((uint32_t)op << 4);
    CAP(C_MU(i) + 4) = (uint32_t)fm;
    CAP(C_MU(i) + 8) = (uint32_t)fv;
    CAP(C_MU(i) + 12) = (uint32_t)((fm >> 32) & 15) | ((uint32_t)((fv >> 32) & 15) << 8);
}

int cap_arm(void)
{
    uint8_t gl[16];
    int ng = groups_needed(gl);
    if (ng > NLANES) ng = NLANES;
    if (ng == 0) { gl[0] = 0; ng = 1; }
    int m = NLANES / ng;
    C.ng = ng;
    C.m = m;
    C.depth = 512 * m;
    for (int g = 0; g < 16; g++) C.slot[g] = -1;
    for (int i = 0; i < ng; i++) { C.gl[i] = gl[i]; C.slot[gl[i]] = (int8_t)i; }
    for (int l = 0; l < NLANES; l++)
        CAP(C_LANE(l)) = (l < m * ng) ? ((uint32_t)gl[l % ng] | ((uint32_t)(l / ng) << 4) | 0x100u) : 0;
    CAP(C_BANKS) = (uint32_t)m;
    uint32_t pre = (uint32_t)(C.depth * C.pos / 100);
    if (pre >= (uint32_t)C.depth) pre = C.depth - 1;
    CAP(C_PRE) = pre;
    CAP(C_POST) = (uint32_t)C.depth - pre - 1;
    CAP(C_THRESH) = (uint32_t)C.depth - 64;
    uint32_t gm = 0;                                    /* change mode compares lanes 0..ng-1, not TIME */
    for (int i = 0; i < ng; i++) if (gl[i] != 15) gm |= 1u << i;
    CAP(C_GMASK) = gm;
    for (int i = 0; i < 4; i++) cap_set_mu(i, C.mu[i].sig, C.mu[i].op, C.mu[i].val, C.mu[i].mask);
    for (int l = 0; l < 4; l++) {
        CAP(C_SEQ(l)) = (uint32_t)C.lv[l].tt | ((uint32_t)(C.lv[l].last || l == C.nlv - 1) << 16);
        CAP(C_SEQ(l) + 4) = C.lv[l].cnt;
    }
    CAP(C_CTRL) = 1u | ((uint32_t)C.mode << 2) | ((uint32_t)C.store << 4) | ((uint32_t)C.halt_on_trig << 6) |
                  ((uint32_t)C.halt_on_done << 7);
    C.armed = 1;
    C.trig = 0;
    C.done = 0;
    C.live = 1;
    C.ntot = 0; C.n = 0; C.k0 = 0;
    C.trig_s = -1;
    C.sent = 0;
    C.gen++;
    host_event("armed depth %d groups %d", C.depth, ng);
    return C.depth;
}

void cap_stop(void)
{
    CAP(C_CTRL) = 2u | ((uint32_t)C.mode << 2) | ((uint32_t)C.store << 4);
    C.armed = 0;
    cap_snapshot();
}

void cap_snapshot(void)
{
    uint32_t k = CAP(C_WPTR);
    C.ntot = k;
    C.n = k < (uint32_t)C.depth ? k : (uint32_t)C.depth;
    C.k0 = k - C.n;
    uint32_t st = CAP(C_STATUS);
    if (st & 4) {
        uint32_t tk = CAP(C_TRIGK);
        C.trig_s = (tk >= C.k0 && tk < C.k0 + C.n) ? (int32_t)(tk - C.k0) : -1;
        uint64_t tt = CAP(C_TTICK) | ((uint64_t)(CAP(C_TTICK + 4) & 15) << 32);
        C.tick0 = tt - (tk - C.k0);
    } else {
        C.trig_s = -1;
        uint64_t now = T.tick;
        C.tick0 = now >= C.n ? now - C.n : 0;
    }
    C.gen++;
}

void cap_poll(void)
{
    if (!C.armed) return;
    uint32_t st = CAP(C_STATUS);
    C.level = (st >> 8) & 3;
    if ((st & 4) && !C.trig) {
        C.trig = 1;
        host_event("trig sample %u tick %q", CAP(C_TRIGK), (uint64_t)CAP(C_TTICK) | ((uint64_t)(CAP(C_TTICK + 4) & 15) << 32));
    }
    if ((st & 8) && !C.done) {
        C.done = 1;
        C.armed = 0;
        cap_snapshot();
        host_event("done samples %u", C.n);
    }
    if (C.mode == CM_ROLL && C.armed) {
        /* roll: the view follows the ring while the DUT runs, freezes when it halts */
        if (dbg_running() || CAP(C_WPTR) != C.ntot) cap_snapshot();
    }
}

uint64_t cap_group(uint32_t s, int g)
{
    int sl = C.slot[g];
    if (sl < 0 || s >= C.n) return 0;
    uint32_t k = C.k0 + s;
    uint32_t bank = k % (uint32_t)C.m, a = (k / (uint32_t)C.m) & 511;
    int lane = (int)bank * C.ng + sl;
    uint32_t lo = TRACE(lane, a, 0), hi = TRACE(lane, a, 1);
    return ((uint64_t)(hi & 15) << 32) | lo;
}

int cap_has(int sig) { return C.slot[SIGS[sig].grp] >= 0; }

uint64_t cap_field(uint32_t s, int sig)
{
    const sig_t *d = &SIGS[sig];
    uint64_t g = cap_group(s, d->grp);
    if (d->lsb + d->width <= 32) return ((uint32_t)g >> d->lsb) & (uint32_t)sig_mask(sig);
    return (g >> d->lsb) & sig_mask(sig);
}

uint64_t cap_tick(uint32_t s)
{
    if (C.slot[15] >= 0) return cap_group(s, 15);
    return C.tick0 + s;
}

/* ---------------- trigger expressions: m0..m3 with ! & | ^ and parentheses ---------------- */
static const char *ep;
static int ebad;
static uint16_t expr_or(void);
static void sp(void) { while (*ep == ' ') ep++; }
static uint16_t expr_atom(void)
{
    sp();
    if (*ep == '!' || *ep == '~') { ep++; return (uint16_t)~expr_atom(); }
    if (*ep == '(') { ep++; uint16_t v = expr_or(); sp(); if (*ep == ')') ep++; else ebad = 1; return v; }
    if ((*ep == 'm' || *ep == 'M') && ep[1] >= '0' && ep[1] <= '3') {
        static const uint16_t tab[4] = {0xAAAA, 0xCCCC, 0xF0F0, 0xFF00};
        uint16_t v = tab[ep[1] - '0'];
        ep += 2;
        return v;
    }
    if (*ep == '1') { ep++; return 0xFFFF; }
    if (*ep == '0') { ep++; return 0; }
    ebad = 1;
    return 0;
}
static uint16_t expr_and(void) { uint16_t v = expr_atom(); for (;;) { sp(); if (*ep == '&') { ep++; v &= expr_atom(); } else return v; } }
static uint16_t expr_xor(void) { uint16_t v = expr_and(); for (;;) { sp(); if (*ep == '^') { ep++; v ^= expr_and(); } else return v; } }
static uint16_t expr_or(void) { uint16_t v = expr_xor(); for (;;) { sp(); if (*ep == '|') { ep++; v |= expr_xor(); } else return v; } }

int trig_compile(const char *expr, uint16_t *tt)
{
    ep = expr;
    ebad = 0;
    uint16_t v = expr_or();
    sp();
    if (*ep || ebad) return 0;
    *tt = v;
    return 1;
}
