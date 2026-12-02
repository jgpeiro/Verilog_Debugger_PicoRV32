/*
 * main.c - the DUT demo program: three small workloads in a loop, a line on the UART and the seconds on
 * the LEDs every second (timer interrupt on irq[4]).   SPDX-License-Identifier: MIT
 */
#include "dut.h"

static volatile unsigned ticks;         /* seconds, counted by the timer interrupt */
unsigned arr[16], buf[16];              /* global: easy to find in the memory view */
volatile unsigned loops;

void irq(unsigned pending)
{
    if (pending & (1u << 4)) {
        TMR_STATUS = 1;                 /* W1C: clear PENDING */
        ticks++;
    }
}

static void putc_(int c) { UART_DATA = (unsigned)c; }      /* the bus waits while the UART is busy */
static void puts_(const char *s) { while (*s) putc_(*s++); }

/* the DUT core has a multiplier but no divider (RV32I + Zmmul): divide by 10 with a multiply */
static unsigned div10(unsigned v) { return (unsigned)(((unsigned long long)v * 0xCCCCCCCDu) >> 35); }

static void put_dec(unsigned v, int w, char pad)     /* right-aligned in w columns */
{
    char t[12];
    int n = 0;
    do { unsigned q = div10(v); t[n++] = (char)('0' + v - 10 * q); v = q; } while (v);
    for (int i = n; i < w; i++) putc_(pad);
    while (n) putc_(t[--n]);
}

static void put_hex(unsigned v)
{
    for (int i = 28; i >= 0; i -= 4) putc_("0123456789ABCDEF"[(v >> i) & 15]);
}

static unsigned crc32(const unsigned char *p, int n)
{
    unsigned c = ~0u;
    while (n--) {
        c ^= *p++;
        for (int k = 0; k < 8; k++) c = (c >> 1) ^ (0xEDB88320u & -(c & 1));
    }
    return ~c;
}

static int sort16(unsigned *a)          /* insertion sort; 1 if sorted afterwards */
{
    for (int i = 1; i < 16; i++) {
        unsigned v = a[i];
        int j = i - 1;
        while (j >= 0 && a[j] > v) { a[j + 1] = a[j]; j--; }
        a[j + 1] = v;
    }
    for (int i = 1; i < 16; i++)
        if (a[i - 1] > a[i]) return 0;
    return 1;
}

int main(void)
{
    unsigned seen = 0, seed = 1, crc = 0;
    int ok = 1;
    puts_("Verilog_Debugger DUT, PicoRV32 RV32I+mul @ 27 MHz\r\nRAM 4 KB, timer 1 s, UART 115200\r\n\r\n");
    TMR_PERIOD = 27000000 - 1;          /* one wrap per second at 27 MHz */
    TMR_CTRL = 3;                       /* EN, IRQ_EN */
    irq_setmask(~(1u << 4));            /* unmask irq 4 only */
    for (;;) {
        for (int i = 0; i < 16; i++) {
            seed = seed * 1103515245u + 12345u;
            arr[i] = seed >> 16;
            buf[i] = seed;
        }
        ok &= sort16(arr);
        crc = crc32((const unsigned char *)buf, sizeof buf);
        loops++;
        if (ticks != seen) {            /* once per second */
            seen = ticks;
            GPIO_OUT = seen & 15;
            puts_("[");
            put_dec(seen, 4, '0');
            puts_("] uptime ");
            put_dec(seen, 0, ' ');
            puts_(" s  loops ");
            put_dec(loops, 7, ' ');
            puts_("  crc 0x");
            put_hex(crc);
            puts_(ok ? "  sorted ok\r\n" : "  SORT FAILED\r\n");
        }
    }
}

void *memset(void *d, int c, unsigned n) { unsigned char *p = d; while (n--) *p++ = (unsigned char)c; return d; }
void *memcpy(void *d, const void *s, unsigned n) { unsigned char *p = d; const unsigned char *q = s; while (n--) *p++ = *q++; return d; }
