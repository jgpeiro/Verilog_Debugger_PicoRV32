/* lib64.c - the 64-bit helpers clang calls on RV32 (no libgcc); small rather than fast
 * SPDX-License-Identifier: MIT */
#include <stdint.h>
typedef union { uint64_t u; int64_t s; struct { uint32_t lo, hi; } w; } dw;
uint64_t __lshrdi3(uint64_t a, int b)
{
    dw x = {.u = a};
    if (b >= 32) { x.w.lo = x.w.hi >> (b - 32); x.w.hi = 0; }
    else if (b) { x.w.lo = (x.w.lo >> b) | (x.w.hi << (32 - b)); x.w.hi >>= b; }
    return x.u;
}
uint64_t __ashldi3(uint64_t a, int b)
{
    dw x = {.u = a};
    if (b >= 32) { x.w.hi = x.w.lo << (b - 32); x.w.lo = 0; }
    else if (b) { x.w.hi = (x.w.hi << b) | (x.w.lo >> (32 - b)); x.w.lo <<= b; }
    return x.u;
}
int64_t __ashrdi3(int64_t a, int b)
{
    dw x = {.s = a};
    if (b >= 32) { x.w.lo = (uint32_t)((int32_t)x.w.hi >> (b - 32)); x.w.hi = (uint32_t)((int32_t)x.w.hi >> 31); }
    else if (b) { x.w.lo = (x.w.lo >> b) | (x.w.hi << (32 - b)); x.w.hi = (uint32_t)((int32_t)x.w.hi >> b); }
    return x.s;
}
/* restoring division, one quotient bit per step (64 steps) */
static uint64_t udivmod(uint64_t n, uint64_t d, uint64_t *rem)
{
    uint64_t q = 0, r = 0;
    if (!(n >> 32) && !(d >> 32)) { if (rem) *rem = (uint32_t)n % (uint32_t)d; return (uint32_t)n / (uint32_t)d; }
    for (int i = 63; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        q <<= 1;
        if (r >= d) { r -= d; q |= 1; }
    }
    if (rem) *rem = r;
    return q;
}
uint64_t __udivdi3(uint64_t a, uint64_t b) { return udivmod(a, b, 0); }
uint64_t __umoddi3(uint64_t a, uint64_t b) { uint64_t r; udivmod(a, b, &r); return r; }

/* 32-bit division: the analyzer's PicoRV32 has no divider (RV32IC + Zmmul) */
static uint32_t udivmod32(uint32_t n, uint32_t d, uint32_t *rem)
{
    uint32_t q = 0, r = 0;
    for (int i = 31; i >= 0; i--) {
        r = (r << 1) | ((n >> i) & 1);
        q <<= 1;
        if (r >= d) { r -= d; q |= 1; }
    }
    if (rem) *rem = r;
    return q;
}
uint32_t __udivsi3(uint32_t a, uint32_t b) { return udivmod32(a, b, 0); }
uint32_t __umodsi3(uint32_t a, uint32_t b) { uint32_t r; udivmod32(a, b, &r); return r; }
int32_t __divsi3(int32_t a, int32_t b)
{
    uint32_t q = udivmod32(a < 0 ? -(uint32_t)a : (uint32_t)a, b < 0 ? -(uint32_t)b : (uint32_t)b, 0);
    return (a < 0) != (b < 0) ? -(int32_t)q : (int32_t)q;
}
int32_t __modsi3(int32_t a, int32_t b)
{
    uint32_t r;
    udivmod32(a < 0 ? -(uint32_t)a : (uint32_t)a, b < 0 ? -(uint32_t)b : (uint32_t)b, &r);
    return a < 0 ? -(int32_t)r : (int32_t)r;
}
