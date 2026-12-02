// tb_gpu: renders random display lists (every command, WAVE rows well-formed and garbage) with the RTL
// renderer and compares every LCD pixel with host/raster.c.   usage: tb_gpu <lists> [seed] [opmask]
#include "Vgpu_wrap.h"
#include "Vgpu_wrap___024root.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <cstdint>
#include "../host/raster.h"
#include "../fw_la/gpu.h"
#define R(n) (t->rootp->gpu_wrap__DOT__##n)
static uint32_t rs = 1;
static int opmask = 0xBE;
static uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
static int rr(int a, int b) { return a + (int)(rnd() % (unsigned)(b - a + 1)); }
static void make_random(uint32_t *dl, uint32_t *gd, uint32_t *bg) {
  for (int i = 0; i < 1024; i++) { uint32_t v = 0; for (int b = 0; b < 4; b++) v |= (uint32_t)rr(0, 100) << (8 * b); gd[i] = v; }
  *bg = rnd() & 0xFFFF;
  int n = rr(10, 200), wl = 512;                     // wave entry lists live in gdata words 512..1023
  for (int i = 0; i < n; i++) {
    int op; do op = rr(1, 7); while (!((opmask >> op) & 1));
    int x0 = rr(0, 470), x1 = rr(x0, x0 + rr(0, 300)); if (x1 > 479) x1 = 479;
    int y0 = rr(0, 260), y1 = rr(y0, y0 + rr(0, 60)); if (y1 > 271) y1 = 271;
    uint32_t w2 = rnd(), w3 = rnd();
    if (op == 1) {
      int r = rr(1, 60), tt = rr(0, 1) ? 0 : rr(1, r - 1 > 0 ? r - 1 : 1); if (tt >= r) tt = 0;
      int cx = rr(0, 2000), cy = rr(0, 600), ex = rr(0, 300), ey = rr(0, 300);
      w2 = (uint32_t)cx | ((uint32_t)cy << 11) | ((uint32_t)ex << 21) | ((uint32_t)(ey & 1) << 31);
      w3 = ((uint32_t)ey >> 1) | ((uint32_t)r << 9) | ((uint32_t)tt << 17);
    } else if (op == 2) {
      int r = rr(2, 127), tt = rr(1, r - 1), cx = rr(0, 2000), cy = rr(0, 600);
      w2 = (uint32_t)cx | ((uint32_t)cy << 11) | ((uint32_t)r << 21) | ((uint32_t)(tt & 15) << 28);
      w3 = ((uint32_t)tt >> 4) | ((uint32_t)rr(0, 1) << 3) | ((rnd() & 0x0FFFFFFFu) << 4);
    } else if (op == 3) {
      int len = rr(1, 60), font = rr(0, 1) ? 2 : 0;
      w2 = (uint32_t)rr(0, 1900) | ((uint32_t)len << 12) | ((uint32_t)font << 19); w3 = 0;
    } else if (op == 4) { w2 = (uint32_t)rr(0, 22); w3 = 0; if (y1 > y0 + 16) y1 = y0 + 16; }
    else if (op == 5) { w2 = (uint32_t)rr(0, 400) | ((uint32_t)rr(0, 1) << 10); w3 = 0; }
    else if (op == 6) { op = 5; w2 = 0; w3 = 0; }
    else if (op == 7) {
      int ne = rr(1, 60), garbage = rr(0, 9) == 0;
      if (wl + (ne + 1) / 2 > 1023) wl = 512;
      int x = x0;
      for (int e = 0; e < ne; e++) {
        int kind = rr(0, 3), dense = rr(0, 6) == 0;
        if (garbage) x = rr(0, 511);
        uint16_t ent = WE(x, kind, dense);
        uint32_t &w = gd[wl + e / 2];
        if (e & 1) w = (w & 0xFFFF) | ((uint32_t)ent << 16); else w = (w & 0xFFFF0000u) | ent;
        x += rr(1, 25);
      }
      if (!garbage) { y1 = y0 + rr(4, 16); if (y1 > 271) y1 = 271; }
      w2 = (uint32_t)wl | ((uint32_t)ne << 10) | ((uint32_t)rr(0, 1) << 19) | ((uint32_t)(rr(0, 3) ? 0 : rr(1, 31)) << 20) |
           ((uint32_t)rr(0, 1) << 25);
      w3 = rnd() & 0xFFFF;
      wl += (ne + 1) / 2;
    }
    dl[4 * i] = W0(op, x0, y0, y1); dl[4 * i + 1] = W1(x1, rr(0, 16), rnd() & 0xFFFF); dl[4 * i + 2] = w2; dl[4 * i + 3] = w3;
  }
  for (int w = 0; w < 4; w++) dl[4 * n + w] = 0;
}
int main(int argc, char **argv) {
  int nrand = argc > 1 ? atoi(argv[1]) : 20;
  if (argc > 2) rs = (uint32_t)atoi(argv[2]);
  if (argc > 3) opmask = strtol(argv[3], 0, 0);
  static uint32_t dl[1024], gd[1024];
  static uint16_t ref[272 * 480], got[272 * 480];
  uint32_t bg;
  Vgpu_wrap *t = new Vgpu_wrap;
  int bad_total = 0;
  for (int snap = 0; snap < nrand; snap++) {
    make_random(dl, gd, &bg);
    raster_frame(dl, gd, (uint16_t)bg, ref);
    for (int i = 0; i < 256; i++) for (int w = 0; w < 4; w++) R(dl)[i][w] = dl[4 * i + w];
    for (int i = 0; i < 1024; i++) R(gd)[i] = gd[i];
    t->bank_sel = 0; t->bg = bg; t->clk = 0; t->rst_n = 0; t->eval();
    for (int i = 0; i < 20; i++) { t->clk ^= 1; t->eval(); }
    t->rst_n = 1;
    int k = 0, prev_clk = 0, prev_vs = 1, frames = 0, done = 0; long cyc = 0;
    while (!done && cyc < 30000000) {
      t->clk = 1; t->eval(); t->clk = 0; t->eval(); cyc++;
      if (prev_clk && !t->lcd_clk) {
        if (t->lcd_de && frames >= 1 && k < 272 * 480) got[k++] = t->lcd_rgb;
        if (prev_vs && !t->lcd_vs) { frames++; if (frames == 2) done = 1; k = 0; }
        prev_vs = t->lcd_vs;
      }
      prev_clk = t->lcd_clk;
    }
    int bad = 0, first = -1;
    for (int i = 0; i < 272 * 480; i++) if (got[i] != ref[i]) { if (first < 0) first = i; bad++; }
    printf("list %d: %d pixels differ (max line %u clocks, overruns %u)", snap, bad, t->stat_max, t->stat_over);
    if (first >= 0) printf("  first at (%d,%d) rtl %04x ref %04x", first % 480, first / 480, got[first], ref[first]);
    printf("\n");
    bad_total += bad;
    if (bad && getenv("DUMP")) { FILE *o = fopen(getenv("DUMP"), "wb"); fwrite(got, 2, 272 * 480, o); fwrite(ref, 2, 272 * 480, o); fclose(o); }
  }
  printf("%d lists, %d differing pixels in all\n", nrand, bad_total);
  delete t;
  return bad_total != 0;
}
