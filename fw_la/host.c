/*
 * host.c - host link over the BL702 USB-UART: text commands (any terminal) and COBS frames with CRC-16
 * (vdbg_gui), events, the DUT console, bulk transfers (trace, memory, display list, stream).
 * SPDX-License-Identifier: MIT
 *
 * frame = COBS( ch, seq, payload[0..1024], crc16_lo, crc16_hi ) 0x00      crc16: CCITT, poly 0x1021, init 0xFFFF
 * channels: 0 CMD  1 EVENT  2 CONSOLE  3 TRACE  4 MEM  5 LCD  6 STREAM  7 MORE (first parts of a long reply)
 * The receiver starts in TEXT mode and switches to BINARY at the first 0x00; back to TEXT after 2 s
 * without a valid frame.
 */
#include <stdarg.h>
#include "model.h"
#include "hw.h"
#include "fmt.h"
#include "ui.h"

#define MAXP 1024
enum { CH_CMD, CH_EVENT, CH_CONS, CH_TRACE, CH_MEM, CH_LCD, CH_STREAM, CH_MORE };

#define MAXRX 272                       /* commands and memory writes of up to 256 bytes */
static uint8_t rx[MAXRX];
static int rxn, binmode, rx_ovf;
static uint32_t last_frame;
uint8_t host_buf[MAXP] __attribute__((aligned(4)));   /* shared: command reply, bulk job packet, LCD records
                                                         (first half), waveform entries (pg_wave.c, second half) */
#define buf host_buf
#define rb ((char *)buf)
static int rbn;
static uint8_t cons_buf[64];
static int cons_n, cons_text;
static int cur_seq;
void wave_rows(void);

/* bulk job */
enum { J_NONE, J_TRACE, J_MEM };
static int job, job_seq;
static uint32_t job_pos, job_end, job_addr;

static uint16_t crc16(const uint8_t *p, int n)
{
    uint16_t c = 0xFFFF;
    while (n--) {
        c ^= (uint16_t)(*p++) << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    return c;
}

static int tx_free(void) { return (int)((HU(HU_STATUS) >> 16) & 0xFFF); }
/* the transmit FIFO holds 255 bytes: wait for room (the UART always drains, there is no flow control) */
static void tx_byte(uint8_t b) { while (!tx_free()) { } HU(HU_DATA) = b; }

static void tx_text(const char *s, int n) { while (n-- > 0) tx_byte((uint8_t)*s++); }

/* frame bytes: ch, seq, payload, crc (no copy: the COBS encoder reads them through fb()) */
static const uint8_t *f_pay;
static int f_n;
static uint8_t f_hdr[2], f_crc[2];
static uint8_t fb(int i) { return i < 2 ? f_hdr[i] : i < f_n + 2 ? f_pay[i - 2] : f_crc[i - 2 - f_n]; }

static void tx_frame(int ch, int seq, const uint8_t *pay, int n)
{
    if (n > MAXP) n = MAXP;
    f_hdr[0] = (uint8_t)ch;
    f_hdr[1] = (uint8_t)seq;
    f_pay = pay;
    f_n = n;
    uint16_t c = crc16(f_hdr, 2);
    while (n--) {                                       /* continue the CRC over the payload */
        c ^= (uint16_t)(*pay++) << 8;
        for (int i = 0; i < 8; i++) c = (c & 0x8000) ? (uint16_t)((c << 1) ^ 0x1021) : (uint16_t)(c << 1);
    }
    f_crc[0] = (uint8_t)c;
    f_crc[1] = (uint8_t)(c >> 8);
    int len = f_n + 4, i = 0;
    tx_byte(0);
    for (;;) {                                          /* COBS */
        int j = i;
        while (j < len && fb(j) != 0 && j - i < 254) j++;
        tx_byte((uint8_t)(j - i + 1));
        for (int k = i; k < j; k++) tx_byte(fb(k));
        if (j - i == 254 && j < len) { i = j; continue; }
        if (j >= len) break;
        i = j + 1;
    }
    tx_byte(0);
}

/* a reply longer than the buffer goes out in pieces: text as it is, frames on channel 7 (CH_MORE) before the
   final CH_CMD frame of the same sequence number */
static void out(const char *fmt, ...)
{
    if (rbn > MAXP - 160) {
        if (binmode) tx_frame(CH_MORE, cur_seq, buf, rbn); else tx_text(rb, rbn);
        rbn = 0;
    }
    va_list ap;
    va_start(ap, fmt);
    rbn += xvsprintf(rb + rbn, MAXP - rbn - 2, fmt, ap);
    va_end(ap);
    if (rbn < MAXP - 1) rb[rbn++] = '\n';
}

void host_event(const char *fmt, ...)
{
    char b[96];
    va_list ap;
    va_start(ap, fmt);
    int n = xvsprintf(b, sizeof b, fmt, ap);
    va_end(ap);
    if (binmode) tx_frame(CH_EVENT, 0, (const uint8_t *)b, n);
    else { tx_text("!", 1); tx_text(b, n); tx_text("\r\n", 2); }
}

void host_console_byte(uint8_t b)
{
    if (binmode) {
        cons_buf[cons_n++] = b;
        if (cons_n == sizeof cons_buf) { tx_frame(CH_CONS, 0, cons_buf, cons_n); cons_n = 0; }
    } else if (cons_text) {
        if (b == '\n') tx_text("\r\n~", 3);
        else if (b != '\r') tx_text((const char *)&b, 1);
    }
}

uint32_t host_baud = 115200;
extern uint32_t frame_clocks, frame_max;

void host_set_baud(uint32_t b)
{
    if (IO(IO_DIP) & 2) b = 115200;
    host_baud = b;
    while (tx_free() < 63) { }                      /* transmit FIFO (64 bytes) empty */
    for (volatile int i = 0; i < 20000; i++) { }    /* let the last byte leave */
    HU(HU_BAUD) = (CLK_HZ + b / 2) / b;
}

void host_init(void)
{
    HU(HU_BAUD) = (CLK_HZ + 115200 / 2) / 115200;
    host_baud = 115200;
}

/* ---------------- command parsing ---------------- */
static char *tok[16];
static int ntok;

static int split(char *s)
{
    ntok = 0;
    while (*s && ntok < 16) {
        while (*s == ' ' || *s == '\t' || *s == ';') s++;
        if (!*s) break;
        tok[ntok++] = s;
        while (*s && *s != ' ' && *s != '\t' && *s != ';') s++;
        if (*s) *s++ = 0;
    }
    return ntok;
}

int lcd_req;
static int lcd_seq;
static int num(int i, uint32_t *v) { return i < ntok && parse_num(tok[i], v); }
static int reg_idx(const char *s)
{
    for (int r = 0; r < 32; r++) if (!xstrcmp(ABI[r], s)) return r;
    if (s[0] == 'x') { uint32_t v; if (parse_num(s + 1, &v) && v < 32) return (int)v; }
    if (!xstrcmp(s, "fp")) return 8;
    return -1;
}

static void cmd_status(void)
{
    static const char *const SN[4] = {"reset", "halted", "running", "stepping"};
    out("state %s cause %s pc 0x%08x tick %q ret %q div %u", SN[T.state & 3], CAUSE_NAMES[T.cause < 10 ? T.cause : 0],
        T.state == ST_HALTED ? T.halt_pc : T.last_pc, T.tick, T.ret, T.div);
    out("capture %s mode %d store %d groups %d depth %d samples %u trig %d level %u", C.armed ? "armed" : C.done ? "done" : "idle",
        C.mode, C.store, C.ng, C.depth, C.n, (int)C.trig_s, C.level);
    out("frame %u us max %u us", frame_clocks / (CLK_HZ / 1000000), frame_max / (CLK_HZ / 1000000));
}

static int parse_value(int sig, const char *s, uint64_t *v)
{
    if (C.radix[sig] == RX_MNEM || SIGS[sig].radix == RX_MNEM)
        for (int i = 0; i < NINSN; i++) if (!xstrcmp(INSN_NAMES[i], s)) { *v = (uint64_t)i; return 1; }
    uint32_t x;
    if (!parse_num(s, &x)) return 0;
    *v = x;
    return 1;
}

static void start_trace(uint32_t from, uint32_t n)
{
    if (!binmode) { out("err binary mode only"); return; }
    if (C.armed && C.mode != CM_ROLL) { out("err capture still running"); return; }
    if (C.mode == CM_ROLL) cap_snapshot();
    if (from > C.n) from = C.n;
    if (n == 0 || from + n > C.n) n = C.n - from;
    uint8_t h[64];
    int p = 0;
    h[p++] = 'V'; h[p++] = 'D'; h[p++] = 'T'; h[p++] = '1';
    h[p++] = (uint8_t)C.ng;
    for (int i = 0; i < 16; i++) h[p++] = i < C.ng ? C.gl[i] : 0xFF;
#define P32(v) do { uint32_t _v = (v); for (int _i = 0; _i < 4; _i++) h[p++] = (uint8_t)(_v >> (8 * _i)); } while (0)
    P32(n);
    h[p++] = (uint8_t)C.store;
    P32((uint32_t)cap_tick(from)); P32((uint32_t)(cap_tick(from) >> 32));
    P32(C.trig_s >= 0 ? (uint32_t)(C.trig_s - (int32_t)from) : 0xFFFFFFFFu);
    uint64_t tt = C.trig_s >= 0 ? cap_tick((uint32_t)C.trig_s) : 0;
    P32((uint32_t)tt); P32((uint32_t)(tt >> 32));
    P32(T.div);
    P32(SIGTAB_HASH);
#undef P32
    out("ok trace %u samples %d groups", n, C.ng);
    tx_frame(CH_TRACE, cur_seq, h, p);
    job = J_TRACE; job_seq = cur_seq; job_pos = from; job_end = from + n;
}

/* index of tok[i] in a space-separated word list, -1 if absent or not there */
static int kw(int i, const char *list)
{
    if (i >= ntok) return -1;
    for (int k = 0; *list; k++) {
        const char *p = tok[i];
        while (*list && *list != ' ' && *list == *p) { list++; p++; }
        if ((*list == ' ' || !*list) && !*p) return k;
        while (*list && *list != ' ') list++;
        if (*list) list++;
    }
    return -1;
}

enum { K_VER, K_PING, K_HELP, K_STATUS, K_RUN, K_HALT, K_STEP, K_RUNTO, K_RESET, K_HALTON, K_BP, K_WP, K_REG, K_MEM,
       K_REGSEL, K_SIG, K_CAP, K_TRIG, K_BAUD, K_KEY, K_PAGE, K_LCD, K_CONSOLE };
static const char CMDS[] = "ver ping help status run halt step runto reset halton bp wp reg mem regsel sig cap trig "
                           "baud key page lcd console";

static void do_cmd(char *line)
{
    rbn = 0;
    if (!split(line)) return;
    dbg_poll();                                         /* the state as it is now, not at the last frame */
    uint32_t a = 0, b = 0, c = 0, n;
    int s;
    switch (kw(0, CMDS)) {
    case K_VER: out("Verilog_Debugger 1.0 probes %08X lanes %d", SIGTAB_HASH, NLANES); return;
    case K_PING: out("pong"); return;
    case K_HELP:
        out("run [div N|hz F] halt step clk|insn [n] runto cycle|addr X reset [halt] halton .. status\n"
            "bp add|del|list|clear wp N lo hi r|w|rw [val V] wp off N reg [r] mem rd|wr regsel\n"
            "sig list|en|dis|radix cap mode|store|pos|arm|stop|status|read trig mu|level|action\n"
            "baud key page lcd console ping ver   (manual: doc/commands.md)");
        return;
    case K_STATUS: cmd_status(); return;
    case K_RUN:
        s = kw(1, "div hz");
        if (s >= 0 && num(2, &b)) { dbg_set_div(s == 0 ? b : b ? CLK_HZ / b - 1 : 0); T.speed = -1; }
        if (T.state != ST_HALTED) { out("err not halted"); return; }
        dbg_run();
        out("ok running div %u", T.div);
        return;
    case K_HALT: dbg_halt(); break;
    case K_STEP:
        n = 1;
        num(2, &n);
        if (T.state != ST_HALTED) { out("err not halted"); return; }
        dbg_step(kw(1, "clk") != 0, (int)n);
        break;
    case K_RUNTO:
        s = kw(1, "cycle addr");
        if (s < 0 || !num(2, &a)) goto syntax;
        if (s) dbg_runto_addr(a); else dbg_runto_tick(a);
        break;
    case K_RESET: dbg_reset(kw(1, "halt") == 0); break;
    case K_HALTON:
        for (int i = 1; i < ntok; i++) { int k = kw(i, "bp wp0 wp1 trig trap ebreak wp"); a |= k == 6 ? 6u : k >= 0 ? 1u << k : 0; }
        dbg_halt_en(a);
        out("ok halt_en %02x", a);
        return;
    case K_BP:
        s = kw(1, "add del clear");
        if (s >= 0 && s < 2 && num(2, &a)) { if (dbg_bp_set(a, s == 0) < 0) { out("err word address below 0x1000, 32 at most"); return; } }
        else if (s == 2) dbg_bp_clear();
        else {
            for (uint32_t i = 0; i < T.nbp; i++) out("bp 0x%08x hits %u", T.bp[i], T.bp_hits[i]);
            if (!T.nbp) out("none");
            return;
        }
        break;
    case K_WP:
        if (kw(1, "off") == 0 && num(2, &a) && a < 2) dbg_wp_set((int)a, 0, 0, 0, 0);
        else if (num(1, &a) && a < 2 && num(2, &b) && num(3, &c)) {
            s = ntok > 4 ? kw(4, "r w rw") : 1;
            uint32_t v = 0, ctl = 0xF1 | (s == 0 || s == 2 ? 2 : 0) | (s >= 1 ? 4 : 0);
            if (kw(5, "val") == 0 && num(6, &v)) ctl |= 8;
            dbg_wp_set((int)a, b, c, ctl, v);
        } else goto syntax;
        break;
    case K_REG:
        if (dbg_running()) { out("err halt first"); return; }
        if (ntok > 1) {
            int r = reg_idx(tok[1]);
            if (kw(1, "pc") == 0) out("pc = 0x%08x", T.state == ST_HALTED ? T.halt_pc : T.last_pc);
            else if (r < 0) out("err no register %s", tok[1]);
            else out("%s = 0x%08x", ABI[r], DBG(D_X(r)));
        } else {
            for (int r = 0; r < 32; r++) out("x%-2d %-4s %08x", r, ABI[r], DBG(D_X(r)));
            out("pc       %08x", T.state == ST_HALTED ? T.halt_pc : T.last_pc);
        }
        return;
    case K_MEM:
        s = kw(1, "rd wr wr!");
        if (s == 0 && num(2, &a)) {
            n = 64;
            num(3, &n);
            if (n > 4096) n = 4096;
            if (binmode && n > 64) { job = J_MEM; job_seq = cur_seq; job_addr = a; job_pos = 0; job_end = n; out("ok mem %u bytes", n); }
            else for (uint32_t i = 0; i < n; i += 16) {
                char l[60];
                int q = xsprintf(l, sizeof l, "%08x:", a + i);
                for (uint32_t j = 0; j < 16 && i + j < n; j++) q += xsprintf(l + q, sizeof l - q, " %02x", dut_rd8(a + i + j));
                out("%s", l);
            }
            return;
        }
        if (s > 0 && num(2, &a)) {
            if (dbg_running() && s == 1) { out("err running (mem wr!)"); return; }
            for (int i = 3; i < ntok; i++) if (num(i, &b)) dut_wr8(a + (uint32_t)(i - 3), (uint8_t)b);
            out("ok %d bytes", ntok - 3);
            return;
        }
        goto syntax;
    case K_REGSEL:
        if (num(1, &a) && num(2, &b)) dbg_regsel((int)a, (int)b);
        break;
    case K_SIG:
        s = kw(1, "list en dis radix");
        if (s == 0) {
            for (int i = 0; i < NSIG; i++)
                out("%2d %-20s G%-2d %2d:%-2d %-6s %s", i, SIGS[i].name, SIGS[i].grp, SIGS[i].lsb + SIGS[i].width - 1, SIGS[i].lsb,
                    RADIX_NAMES[C.radix[i]], C.on[i] ? "on" : "off");
            return;
        }
        if (s == 1 || s == 2) {
            int on = s == 1, cnt = 0;
            for (int t = 2; t < ntok; t++)
                for (int i = 0; i < NSIG; i++) {
                    int hit = tok[t][0] == '*' || !xstrcmp(tok[t], SIGS[i].name) ||
                              (tok[t][0] == 'G' && parse_num(tok[t] + 1, &a) && SIGS[i].grp == (int)a && !(SIGS[i].flags & SF_VIEW));
                    if (hit) { C.on[i] = (uint8_t)on; cnt++; }
                }
            out("ok %d signals, %d groups, depth %d", cnt, cap_groups_for_set(), cap_depth_for(cap_groups_for_set()));
            return;
        }
        if (s == 3) {
            int g = sig_find(ntok > 2 ? tok[2] : ""), r = -1;
            for (int k = 0; k < 9; k++) if (ntok > 3 && !xstrcmp(tok[3], RADIX_NAMES[k])) r = k;
            if (g >= 0 && r >= 0) { C.radix[g] = (uint8_t)r; break; }
        }
        goto syntax;
    case K_CAP:
        s = kw(1, "mode store pos arm stop status read");
        if (s == 0 && (c = (uint32_t)kw(2, "single roll stream")) < 3) C.mode = (int)c;
        else if (s == 1 && (c = (uint32_t)kw(2, "every change qual xfer")) < 4) C.store = (int)c;
        else if (s == 2 && num(2, &a)) C.pos = a > 100 ? 100 : (int)a;
        else if (s == 3) { out("ok armed, depth %d (%d groups), pre %d", cap_arm(), C.ng, C.depth * C.pos / 100); return; }
        else if (s == 4) { cap_stop(); out("ok %u samples", C.n); return; }
        else if (s == 5) { cmd_status(); return; }
        else if (s == 6) { num(2, &a); num(3, &b); start_trace(a, b); return; }
        else { goto syntax; }
        break;
    case K_TRIG:
        s = kw(1, "mu level action");
        if (s == 0 && num(2, &a) && a < 4 && ntok >= 5) {
            int g = sig_find(tok[3]), op = kw(4, "= != < > rise fall chg off ==");
            uint64_t v = 0, m;
            if (op == 8) op = 0;
            if (g < 0 || op < 0) goto syntax;
            m = sig_mask(g);
            if (ntok > 5 && !parse_value(g, tok[5], &v)) { out("err value %s", tok[5]); return; }
            if (kw(6, "mask") == 0 && num(7, &b)) m = b;
            cap_set_mu((int)a, g, op, v, m);
            out("ok M%u = %s G%d %s 0x%x", a, SIGS[g].name, SIGS[g].grp, OP_NAMES[op], (uint32_t)v);
            return;
        }
        if (s == 1 && num(2, &a) && a < 4 && ntok >= 4) {
            lvl_t *l = &C.lv[a];
            uint16_t tt;
            if (!trig_compile(tok[3], &tt)) { out("err expression %s", tok[3]); return; }
            l->tt = tt;
            xstrcpy(l->expr, tok[3], sizeof l->expr);
            l->cnt = 1;
            l->last = 0;
            for (int i = 4; i < ntok; i++) {
                if (kw(i, "count") == 0 && num(i + 1, &b)) l->cnt = (uint16_t)(b ? b : 1);
                if (kw(i, "last") == 0) l->last = 1;
            }
            if (l->last || C.nlv <= (int)a) C.nlv = (int)a + 1;
            out("ok L%u tt %04x count %u", a, tt, l->cnt);
            return;
        }
        if (s == 2) {
            c = (uint32_t)kw(2, "stop halt done both");
            C.halt_on_trig = c == 1 || c == 3;
            C.halt_on_done = c == 2 || c == 3;
            break;
        }
        goto syntax;
    case K_BAUD:
        if (!num(1, &a)) break;
        {   /* the bit time is a whole number of clocks: refuse rates more than 2 % off (2000000 at 27 MHz) */
            uint32_t d = (CLK_HZ + a / 2) / a, e = CLK_HZ / d - a;
            if (a < 9600 || d < 8 || (int32_t)e * 50 > (int32_t)a || (int32_t)e * -50 > (int32_t)a) { out("err baud"); return; }
        }
        out("ok %u", a);
        if (binmode) tx_frame(CH_CMD, cur_seq, buf, rbn - 1); else tx_text(rb, rbn);
        rbn = 0;
        host_set_baud(a);
        return;
    case K_KEY:
        ui_inject((uint32_t)(kw(1, "s1 s2 s1+s2 s3 s1+s3 s2+s3") + 1), kw(2, "hold") == 0);
        break;
    case K_PAGE:
        for (int i = 0; i < NPAGES; i++) if (ntok > 1 && !xstrcmp(PAGES[i].name, tok[1])) ui_goto(i);
        out("ok page %s", PAGES[page].name);
        return;
    case K_LCD:
        if (!binmode) { out("err binary mode only"); return; }
        lcd_req = 1;
        lcd_seq = cur_seq;
        break;
    case K_CONSOLE: cons_text = kw(1, "on") == 0; break;
    default: out("err unknown command %s (help)", tok[0]); return;
    }
    out("ok");
    return;
syntax:
    out("err syntax: %s (help)", tok[0]);
}

/* ---------------- bulk jobs ---------------- */
static int put32(uint8_t *p, uint32_t v) { for (int i = 0; i < 4; i++) p[i] = (uint8_t)(v >> (8 * i)); return 4; }

static void run_job(void)
{
    if (job == J_NONE) return;
    uint8_t *p = buf;
    int n = put32(p, job_pos);
    if (job == J_TRACE) {
        while (job_pos < job_end && n + 5 * C.ng <= MAXP) {
            for (int g = 0; g < C.ng; g++) {
                uint64_t w = cap_group(job_pos, C.gl[g]);
                n += put32(p + n, (uint32_t)w);
                p[n++] = (uint8_t)(w >> 32);
            }
            job_pos++;
        }
        tx_frame(CH_TRACE, job_seq, p, n);
        if (job_pos >= job_end) { tx_frame(CH_TRACE, job_seq, (const uint8_t *)"END", 3); job = J_NONE; }
    } else if (job == J_MEM) {
        n = put32(p, job_addr + job_pos);
        while (job_pos < job_end && n < 4 + 512) { p[n++] = dut_rd8(job_addr + job_pos); job_pos++; }
        tx_frame(CH_MEM, job_seq, p, n);
        if (job_pos >= job_end) job = J_NONE;
    }
}

/* ---------------- LCD mirror: the next frame is also sent as records (ui.c sets the sink) ---------------- */
#define lp buf
static int lpn;
static void lcd_flush(void) { if (lpn) { tx_frame(CH_LCD, lcd_seq, lp, lpn); lpn = 0; } }
#define MAXL (MAXP / 2)
void sink_cmd(int i, uint32_t w0, uint32_t w1, uint32_t w2, uint32_t w3)
{
    if (lpn + 18 > MAXL) lcd_flush();
    lp[lpn++] = 'C';
    lp[lpn++] = (uint8_t)i;
    lpn += put32(lp + lpn, w0);
    lpn += put32(lp + lpn, w1);
    lpn += put32(lp + lpn, w2);
    lpn += put32(lp + lpn, w3);
}
void sink_gd(int addr, uint32_t v)
{
    if (lpn + 7 > MAXL) lcd_flush();
    lp[lpn++] = 'G';
    lp[lpn++] = (uint8_t)addr;
    lp[lpn++] = (uint8_t)(addr >> 8);
    lpn += put32(lp + lpn, v);
}
void sink_end(uint16_t bg)
{
    if (lpn + 3 > MAXL) lcd_flush();
    lp[lpn++] = 'E';
    lp[lpn++] = (uint8_t)bg;
    lp[lpn++] = (uint8_t)(bg >> 8);
    lcd_flush();
}

/* ---------------- stream mode: samples to channel 6 while the capture runs ---------------- */
static void run_stream(void)
{
    if (!binmode || !C.armed || C.mode != CM_STREAM) return;
    for (int f = 0; f < 4; f++) {
        uint32_t w = CAP(C_WPTR), r = C.sent;
        if (w == r) return;
        uint8_t *p = buf;
        int n = put32(p, r);
        while (r != w && n + 5 * C.ng <= MAXP) {
            uint32_t bank = r % (uint32_t)C.m, a = (r / (uint32_t)C.m) & 511;
            for (int g = 0; g < C.ng; g++) {
                int lane = (int)bank * C.ng + g;
                n += put32(p + n, TRACE(lane, a, 0));
                p[n++] = (uint8_t)(TRACE(lane, a, 1) & 15);
            }
            r++;
        }
        C.sent = r;
        CAP(C_RPTR) = r;
        tx_frame(CH_STREAM, 0, p, n);
    }
}

/* ---------------- receive ---------------- */
static void got_frame(void)
{
    /* COBS decode rx[0..rxn) in place */
    uint8_t *d = rx;
    int i = 0, o = 0;
    while (i < rxn) {
        int code = rx[i++];
        if (code == 0) return;
        for (int k = 1; k < code && i < rxn; k++) d[o++] = rx[i++];
        if (code < 255 && i < rxn) d[o++] = 0;
    }
    if (o < 4) return;
    uint16_t c = (uint16_t)(d[o - 2] | (d[o - 1] << 8));
    if (crc16(d, o - 2) != c) return;
    last_frame = frame;
    int ch = d[0];
    cur_seq = d[1];
    int n = o - 4;
    if (ch == CH_CMD) {
        if (n > MAXRX - 4) n = MAXRX - 4;
        d[2 + n] = 0;                                       /* the CRC bytes are no longer needed */
        do_cmd((char *)d + 2);
        tx_frame(CH_CMD, cur_seq, buf, rbn > 0 && rb[rbn - 1] == '\n' ? rbn - 1 : rbn);
    } else if (ch == CH_MEM && n >= 4) {                    /* bulk memory write: address + bytes */
        uint32_t a = (uint32_t)d[2] | ((uint32_t)d[3] << 8) | ((uint32_t)d[4] << 16) | ((uint32_t)d[5] << 24);
        for (int k = 4; k < n; k++) dut_wr8(a + (uint32_t)(k - 4), d[2 + k]);
    }
}

void host_poll(void)
{
    for (int budget = 0; budget < 2048; budget++) {
        uint32_t v = HU(HU_DATA);
        if (!(v & 0x100)) break;
        uint8_t ch = (uint8_t)v;
        if (ch == 0) {
            if (binmode && rxn > 0 && !rx_ovf) got_frame();
            binmode = 1;
            rxn = 0;
            rx_ovf = 0;
            last_frame = frame;
            continue;
        }
        if (binmode) {
            if (rxn < MAXRX) rx[rxn++] = ch; else rx_ovf = 1;
            continue;
        }
        if (ch == '\r' || ch == '\n') {
            if (rxn) {
                rx[rxn] = 0;
                tx_text("\r\n", 2);
                do_cmd((char *)rx);
                tx_text(rb, rbn);
                tx_text("> ", 2);
            }
            rxn = 0;
        } else if (ch == 8 || ch == 127) {
            if (rxn) { rxn--; tx_text("\b \b", 3); }
        } else if (rxn < 158) {
            rx[rxn++] = ch;
            tx_text((const char *)&ch, 1);                  /* echo */
        }
    }
    if (binmode && frame - last_frame > 115 && rxn == 0 && job == J_NONE) binmode = 0;   /* 2 s idle */
    if (binmode && cons_n) { tx_frame(CH_CONS, 0, cons_buf, cons_n); cons_n = 0; }
    run_job();
    run_stream();
}
