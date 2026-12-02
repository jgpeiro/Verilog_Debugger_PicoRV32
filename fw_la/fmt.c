/*
 * fmt.c - formatting helpers   SPDX-License-Identifier: MIT
 */
#include "fmt.h"
#include "sigtab.h"

const char *const ABI[32] = {"zero", "ra", "sp", "gp", "tp", "t0", "t1", "t2", "s0", "s1", "a0", "a1", "a2", "a3",
                             "a4", "a5", "a6", "a7", "s2", "s3", "s4", "s5", "s6", "s7", "s8", "s9", "s10", "s11",
                             "t3", "t4", "t5", "t6"};
const char *const STATE_NAMES[8] = {"ldmem", "stmem", "shift", "exec", "ld_rs2", "ld_rs1", "fetch", "trap"};

void *memset(void *d, int c, unsigned n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
int xstrlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
int xstrcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
int xstrncmp(const char *a, const char *b, int n) { while (n && *a && *a == *b) { a++; b++; n--; } return n ? (unsigned char)*a - (unsigned char)*b : 0; }
void xstrcpy(char *d, const char *s, int max) { while (max > 1 && *s) { *d++ = *s++; max--; } *d = 0; }

static int udiv10(uint64_t *v)          /* *v /= 10, returns the remainder: three 32-bit divisions */
{
    uint32_t hi = (uint32_t)(*v >> 32), lo = (uint32_t)*v;
    uint32_t qh = hi / 10, r = hi % 10;
    uint32_t a = (r << 16) | (lo >> 16), q1 = a / 10;
    uint32_t b = ((a % 10) << 16) | (lo & 0xFFFF), q0 = b / 10;
    *v = ((uint64_t)qh << 32) | (q1 << 16) | q0;
    return (int)(b % 10);
}

int xvsprintf(char *buf, int max, const char *f, va_list ap)
{
    int n = 0;
#define PUT(c) do { if (n < max - 1) buf[n] = (c); n++; } while (0)
    for (; *f; f++) {
        if (*f != '%') { PUT(*f); continue; }
        f++;
        int left = 0, zero = 0, w = 0;
        if (*f == '-') { left = 1; f++; }
        if (*f == '0') { zero = 1; f++; }
        while (*f >= '0' && *f <= '9') w = w * 10 + (*f++ - '0');
        char t[32];
        int k = 0, neg = 0;
        const char *s = t;
        switch (*f) {
        case 'c': t[k++] = (char)va_arg(ap, int); break;
        case 's': s = va_arg(ap, const char *); if (!s) s = "(null)"; k = xstrlen(s); break;
        case 'd': case 'u': {
            int iv = va_arg(ap, int);
            uint32_t v = (*f == 'd' && iv < 0) ? (uint32_t)(-iv) : (uint32_t)iv;
            neg = (*f == 'd' && iv < 0);
            do { t[k++] = (char)('0' + v % 10); v /= 10; } while (v);
            if (neg) t[k++] = '-';
            for (int i = 0; i < k / 2; i++) { char c = t[i]; t[i] = t[k - 1 - i]; t[k - 1 - i] = c; }
            break;
        }
        case 'q': case 'Q': {
            uint64_t v = va_arg(ap, uint64_t);
            int digits = 0;
            do {
                if (*f == 'Q' && digits && digits % 3 == 0) t[k++] = ' ';
                t[k++] = (char)('0' + udiv10(&v));
                digits++;
            } while (v);
            for (int i = 0; i < k / 2; i++) { char c = t[i]; t[i] = t[k - 1 - i]; t[k - 1 - i] = c; }
            break;
        }
        case 'x': case 'X': {
            uint32_t v = va_arg(ap, uint32_t);
            const char *hx = (*f == 'x') ? "0123456789abcdef" : "0123456789ABCDEF";
            do { t[k++] = hx[v & 15]; v >>= 4; } while (v);
            for (int i = 0; i < k / 2; i++) { char c = t[i]; t[i] = t[k - 1 - i]; t[k - 1 - i] = c; }
            break;
        }
        case '%': t[k++] = '%'; break;
        default: t[k++] = '?'; break;
        }
        int pad = w > k ? w - k : 0;
        if (!left) while (pad-- > 0) PUT(zero ? '0' : ' ');
        for (int i = 0; i < k; i++) PUT(s[i]);
        if (left) while (pad-- > 0) PUT(' ');
    }
    if (max > 0) buf[n < max ? n : max - 1] = 0;
    return n < max ? n : max - 1;
#undef PUT
}

int xsprintf(char *buf, int max, const char *f, ...)
{
    va_list ap;
    va_start(ap, f);
    int n = xvsprintf(buf, max, f, ap);
    va_end(ap);
    return n;
}

int parse_num(const char *s, uint32_t *v)
{
    uint32_t r = 0;
    int neg = 0;
    if (*s == '-') { neg = 1; s++; }
    if (!*s) return 0;
    if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        s += 2;
        if (!*s) return 0;
        for (; *s; s++) {
            int c = *s;
            if (c == '_') continue;
            int d = (c >= '0' && c <= '9') ? c - '0' : (c >= 'a' && c <= 'f') ? c - 'a' + 10 : (c >= 'A' && c <= 'F') ? c - 'A' + 10 : -1;
            if (d < 0) return 0;
            r = (r << 4) | (uint32_t)d;
        }
    } else {
        for (; *s; s++) {
            if (*s == '_') continue;
            if (*s < '0' || *s > '9') return 0;
            r = r * 10 + (uint32_t)(*s - '0');
        }
    }
    *v = neg ? (uint32_t)(-(int32_t)r) : r;
    return 1;
}

char *fmt_val(char *p, uint64_t v, int width, int radix)
{
    switch (radix) {
    case RX_BIN: case RX_CLOCK:
        if (width <= 16) {
            for (int i = width - 1; i >= 0; i--) *p++ = (char)('0' + ((v >> i) & 1));
            *p = 0;
            return p;
        }
        /* fall through: wide values in hex */
    case RX_HEX: default: {
        int d = (width + 3) / 4;
        for (int i = d - 1; i >= 0; i--) *p++ = "0123456789ABCDEF"[(v >> (4 * i)) & 15];
        *p = 0;
        return p;
    }
    case RX_DEC: return p + xsprintf(p, 24, "%q", v);
    case RX_SDEC: {
        int64_t s = (int64_t)(v << (64 - width)) >> (64 - width);
        if (s < 0) { *p++ = '-'; s = -s; }
        return p + xsprintf(p, 24, "%q", (uint64_t)s);
    }
    case RX_ASCII: {
        int c = (int)(v & 0x7F);
        if (c >= 32 && c < 127) { *p++ = '\''; *p++ = (char)c; *p++ = '\''; }
        else p += xsprintf(p, 8, "\\x%02X", (unsigned)(v & 0xFF));
        *p = 0;
        return p;
    }
    case RX_MNEM: {
        unsigned i = (unsigned)v;
        const char *s = i < NINSN ? INSN_NAMES[i] : "?";
        while (*s) *p++ = *s++;
        *p = 0;
        return p;
    }
    case RX_STATE: {
        const char *s = "-";
        for (int i = 0; i < 8; i++) if (v == (1u << i)) s = STATE_NAMES[i];
        while (*s) *p++ = *s++;
        *p = 0;
        return p;
    }
    case RX_REG: {
        const char *s = ABI[v & 31];
        while (*s) *p++ = *s++;
        *p = 0;
        return p;
    }
    }
}

const char *const RADIX_NAMES[9] = {"bin", "hex", "dec", "sdec", "ascii", "mnem", "state", "reg", "clock"};
const char *const OP_NAMES[8] = {"=", "!=", "<", ">", "rise", "fall", "chg", "off"};
