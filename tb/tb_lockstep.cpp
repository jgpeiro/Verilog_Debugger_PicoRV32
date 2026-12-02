// tb_lockstep: patched PicoRV32 (random clock enable) vs upstream PicoRV32 (gated clock), compared after
// every enabled edge: bus outputs, RVFI, trap.   usage: tb_lockstep <ticks> [seed] [p_ce_percent]
#include "Vtb_lockstep.h"
#include "verilated.h"
#include <cstdio>
#include <cstdlib>
static uint32_t rs = 1;
static uint32_t rnd() { rs ^= rs << 13; rs ^= rs >> 17; rs ^= rs << 5; return rs; }
int main(int argc, char **argv) {
  long ticks = argc > 1 ? atol(argv[1]) : 1000000;
  if (argc > 2) rs = (uint32_t)atol(argv[2]);
  int pce = argc > 3 ? atoi(argv[3]) : 50;
  Vtb_lockstep *t = new Vtb_lockstep;
  t->clk = 0; t->clk_ref = 0; t->ce = 1; t->resetn = 0; t->eval();
  long n = 0, cyc = 0, retired = 0, bad = 0; int ce = 1;
  char line[256]; int ll = 0;
  while (n < ticks) {
    if (n > 20) t->resetn = 1;
    ce = (int)(rnd() % 100) < pce;
    t->ce = ce;
    t->eval();
    if (ce && t->uart_we) { char c = (char)t->uart_byte; if (c == '\n' || ll > 200) { line[ll] = 0; if (ll) printf("uart: %s\n", line); ll = 0; } else if (c != '\r') line[ll++] = c; }
    t->clk = 1; t->clk_ref = ce; t->eval();
    t->clk = 0; t->clk_ref = 0; t->eval();
    cyc++;
    if (!ce) continue;
    n++;
#define CMP(a, b) if (t->a != t->b) { if (bad < 10) printf("tick %ld: %s %08x != %s %08x\n", n, #a, (unsigned)t->a, #b, (unsigned)t->b); bad++; }
    CMP(a_valid, b_valid) CMP(a_addr, b_addr) CMP(a_wstrb, b_wstrb) CMP(a_trap, b_trap) CMP(a_rvfi_valid, b_rvfi_valid)
    if (t->a_valid && t->a_wstrb) CMP(a_wdata, b_wdata)
    if (t->a_rvfi_valid) { retired++; CMP(a_rvfi_insn, b_rvfi_insn) CMP(a_rvfi_pc, b_rvfi_pc) CMP(a_rvfi_rd, b_rvfi_rd) CMP(a_rvfi_rd_wdata, b_rvfi_rd_wdata) }
    if (bad > 10) break;
  }
  printf("%ld ticks in %ld clocks (ce %d %%), %ld instructions retired, %ld mismatches, trap %d\n", n, cyc, pce, retired, bad, t->a_trap);
  delete t;
  return bad ? 1 : 0;
}
