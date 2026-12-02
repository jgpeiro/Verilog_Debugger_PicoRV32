/* ui.h - user-interface framework: keys, focus ring, pages, chrome   SPDX-License-Identifier: MIT */
#pragma once
#include <stdint.h>
#include "gfx.h"
#include "gpu.h"

/* colours (GTKWave-like light chrome, black wave pane) */
#define C_CH    RGB(228, 228, 228)
#define C_CH2   RGB(208, 208, 208)
#define C_BRD   RGB(142, 142, 142)
#define C_TXT   RGB(30, 30, 30)
#define C_DIM   RGB(110, 110, 110)
#define C_TOP   RGB(58, 67, 80)
#define C_TOPT  RGB(232, 236, 242)
#define C_WHITE RGB(255, 255, 255)
#define C_BLACK RGB(0, 0, 0)
#define C_WAVE  RGB(60, 224, 90)
#define C_XRED  RGB(255, 74, 61)
#define C_MARK  RGB(255, 80, 80)
#define C_CUR   RGB(255, 224, 74)
#define C_SEL   RGB(47, 95, 168)
#define C_SELBG RGB(24, 48, 90)
#define C_FOC   RGB(32, 176, 80)
#define C_EDIT  RGB(240, 138, 32)
#define C_TRG   RGB(255, 154, 46)
#define C_BLUE  RGB(48, 96, 160)
#define C_RED   RGB(208, 48, 40)
#define C_GREEN RGB(39, 160, 64)
#define C_LBLUE RGB(207, 227, 250)
#define C_PALE  RGB(255, 241, 194)

enum { EV_NONE, EV_S1, EV_S2, EV_S3, EV_SEL, EV_LONG3 };
extern int ui_rep;              /* 1 for a click, larger while a key is held (acceleration) */
extern int focus, edit, ui_nfocus;
extern uint32_t frame;

typedef struct { const char *name; void (*draw)(void); void (*key)(int ev); int focus0; } page_t;
#define NPAGES 7
enum { PG_WAVE, PG_SIG, PG_TRIG, PG_RUN, PG_MEM, PG_REGS, PG_UART };
extern const page_t PAGES[NPAGES];
extern int page;

void ui_init(void);
void ui_frame(int bank, uint32_t keys);
void ui_goto(int p);
void ui_key(int ev);                    /* inject a key event (host "key" command) */
void ui_inject(uint32_t mask, int hold);
void ui_status(const char *fmt, ...);
void ui_status_r(const char *fmt, ...);
void toast(const char *fmt, ...);

/* widgets */
void w_ring(int x, int y, int w, int h, int idx);          /* green focus ring (orange in edit mode) */
void w_button(int x, int y, int w, int h, const char *s, int on, int idx);
void w_field(int x, int y, int w, const char *s, int idx, int mono);
void w_check(int x, int y, int on);
void w_toolbtn(int x, int y, int icon, uint16_t col);
void w_panel(int x, int y, int w, int h);
