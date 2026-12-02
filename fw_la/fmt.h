/* fmt.h - small formatting library (no libc)   SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include <stdarg.h>
/* %d %u %x %X %s %c %%, flags '-' '0', width; %Q = uint64_t decimal with thin spaces every 3 digits
   (as "1 234 567"), %q = uint64_t decimal */
int  xvsprintf(char *buf, int max, const char *fmt, va_list ap);
int  xsprintf(char *buf, int max, const char *fmt, ...);
int  xstrlen(const char *s);
int  xstrcmp(const char *a, const char *b);
int  xstrncmp(const char *a, const char *b, int n);
void xstrcpy(char *d, const char *s, int max);
int  parse_num(const char *s, uint32_t *v);        /* decimal or 0x hex; 1 if ok */
char *fmt_val(char *p, uint64_t v, int width, int radix);   /* value of a signal in its radix (sigtab RX_*) */
extern const char *const ABI[32];
extern const char *const RADIX_NAMES[9], *const OP_NAMES[8];
extern const char *const STATE_NAMES[8];
void *memset(void *d, int c, unsigned n);
int disasm(uint32_t pc, uint32_t word, char *out);
void *memcpy(void *d, const void *s, unsigned n);
