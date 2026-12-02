/*
 * disasm.c - RV32IMC disassembler (plus the PicoRV32 IRQ instructions). Compressed instructions are
 * expanded to the 32-bit instruction they stand for, then printed like it.   SPDX-License-Identifier: MIT
 */
#include "fmt.h"
#include <stdint.h>

#define B(v, hi, lo) (((v) >> (lo)) & ((1u << ((hi) - (lo) + 1)) - 1))
static int32_t sx(uint32_t v, int bits) { return (int32_t)(v << (32 - bits)) >> (32 - bits); }

/* 32-bit encodings */
static uint32_t I(uint32_t op, uint32_t f3, uint32_t rd, uint32_t rs1, int32_t imm)
{ return ((uint32_t)imm << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | op; }
static uint32_t S(uint32_t f3, uint32_t rs1, uint32_t rs2, uint32_t imm)
{ return ((imm >> 5) << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | ((imm & 31) << 7) | 0x23; }
static uint32_t Bt(uint32_t f3, uint32_t rs1, int32_t imm)
{
    uint32_t u = (uint32_t)imm;
    return (B(u, 12, 12) << 31) | (B(u, 10, 5) << 25) | (rs1 << 15) | (f3 << 12) | (B(u, 4, 1) << 8) | (B(u, 11, 11) << 7) | 0x63;
}
static uint32_t J(uint32_t rd, int32_t imm)
{
    uint32_t u = (uint32_t)imm;
    return (B(u, 20, 20) << 31) | (B(u, 10, 1) << 21) | (B(u, 11, 11) << 20) | (B(u, 19, 12) << 12) | (rd << 7) | 0x6F;
}
static uint32_t R(uint32_t f7, uint32_t f3, uint32_t rd, uint32_t rs1, uint32_t rs2)
{ return (f7 << 25) | (rs2 << 20) | (rs1 << 15) | (f3 << 12) | (rd << 7) | 0x33; }

/* RVC -> RV32 (0 for an illegal or unknown encoding) */
static uint32_t expand(uint32_t i)
{
    uint32_t f3 = B(i, 15, 13), rd = B(i, 11, 7), rs2 = B(i, 6, 2), rdp = 8 + B(i, 4, 2), rsp = 8 + B(i, 9, 7);
    int32_t imm6 = sx((B(i, 12, 12) << 5) | rs2, 6);
    int32_t jimm = sx((B(i, 12, 12) << 11) | (B(i, 8, 8) << 10) | (B(i, 10, 9) << 8) | (B(i, 6, 6) << 7) |
                      (B(i, 7, 7) << 6) | (B(i, 2, 2) << 5) | (B(i, 11, 11) << 4) | (B(i, 5, 3) << 1), 12);
    uint32_t lwo = (B(i, 5, 5) << 6) | (B(i, 12, 10) << 3) | (B(i, 6, 6) << 2);
    switch ((i & 3) << 3 | f3) {
    case 000: return (i & 0x1FE0) ? I(0x13, 0, rdp, 2, (int32_t)((B(i, 10, 7) << 6) | (B(i, 12, 11) << 4) | (B(i, 5, 5) << 3) | (B(i, 6, 6) << 2))) : 0;
    case 002: return I(0x03, 2, rdp, rsp, (int32_t)lwo);
    case 006: return S(2, rsp, rdp, lwo);
    case 010: return I(0x13, 0, rd, rd, imm6);
    case 011: return J(1, jimm);
    case 012: return I(0x13, 0, rd, 0, imm6);
    case 013:
        if (rd == 2) return I(0x13, 0, 2, 2, sx((B(i, 12, 12) << 9) | (B(i, 4, 3) << 7) | (B(i, 5, 5) << 6) | (B(i, 2, 2) << 5) | (B(i, 6, 6) << 4), 10));
        return ((uint32_t)imm6 << 12) | (rd << 7) | 0x37;
    case 014: {
        uint32_t f2 = B(i, 11, 10);
        if (f2 == 0) return I(0x13, 5, rsp, rsp, (int32_t)rs2);
        if (f2 == 1) return I(0x13, 5, rsp, rsp, (int32_t)(rs2 | 0x400));
        if (f2 == 2) return I(0x13, 7, rsp, rsp, imm6);
        static const uint8_t F3[4] = {0, 4, 6, 7};
        uint32_t k = B(i, 6, 5);
        return R(k ? 0 : 0x20, F3[k], rsp, rsp, rdp);
    }
    case 015: return J(0, jimm);
    case 016: case 017:
        return Bt(f3 & 1, rsp, sx((B(i, 12, 12) << 8) | (B(i, 6, 5) << 6) | (B(i, 2, 2) << 5) | (B(i, 11, 10) << 3) | (B(i, 4, 3) << 1), 9));
    case 020: return I(0x13, 1, rd, rd, (int32_t)rs2);
    case 022: return I(0x03, 2, rd, 2, (int32_t)((B(i, 3, 2) << 6) | (B(i, 12, 12) << 5) | (B(i, 6, 4) << 2)));
    case 024:
        if (!B(i, 12, 12)) return rs2 ? R(0, 0, rd, 0, rs2) : I(0x67, 0, 0, rd, 0);
        if (!rs2) return rd ? I(0x67, 0, 1, rd, 0) : 0x00100073;
        return R(0, 0, rd, rd, rs2);
    case 026: return S(2, 2, rs2, (B(i, 8, 7) << 6) | (B(i, 12, 9) << 2));
    }
    return 0;
}

static const char NAMES[] =
    "beq bne ? ? blt bge bltu bgeu "                    /* 0  branches by f3 */
    "lb lh lw ? lbu lhu ? ? "                           /* 8  loads */
    "sb sh sw "                                         /* 16 stores */
    "addi slli slti sltiu xori srli ori andi "          /* 19 op-imm */
    "add sll slt sltu xor srl or and "                  /* 27 op */
    "mul mulh mulhsu mulhu div divu rem remu "          /* 35 op, f7 = 1 */
    "sub sra srai lui auipc jal jalr j ret nop li mv "  /* 43 */
    "fence ecall ebreak rdcycle rdcycleh rdinstret rdinstreth csr "   /* 55 */
    "getq setq retirq maskirq waitirq timer jr ";       /* 63 */
enum { N_SUB = 43, N_SRA, N_SRAI, N_LUI, N_AUIPC, N_JAL, N_JALR, N_J, N_RET, N_NOP, N_LI, N_MV, N_FENCE, N_ECALL,
       N_EBREAK, N_RDCYCLE, N_CSR = 62, N_GETQ, N_JR = 69 };

/* operand forms: d rd, s rs1, t rs2, i signed immediate, u unsigned imm (hex), a target address, m imm(rs1),
   q q-register by rs1, Q q-register by rd */
static int put(char *o, int name, const char *form, uint32_t i, int32_t imm, uint32_t pc)
{
    const char *n = NAMES;
    while (name--) { while (*n != ' ') n++; n++; }
    int p = 0;
    while (*n != ' ') o[p++] = *n++;
    if (*form) do o[p++] = ' '; while (p < 7);
    for (const char *f = form; *f; f++) {
        if (f != form) o[p++] = ',';
        uint32_t r = *f == 'd' ? B(i, 11, 7) : *f == 's' ? B(i, 19, 15) : B(i, 24, 20);
        switch (*f) {
        case 'd': case 's': case 't': p += xsprintf(o + p, 12, "%s", ABI[r]); break;
        case 'i': p += xsprintf(o + p, 14, "%d", imm); break;
        case 'u': p += xsprintf(o + p, 14, "0x%x", (uint32_t)imm); break;
        case 'a': p += xsprintf(o + p, 14, "0x%x", pc + (uint32_t)imm); break;
        case 'm': p += xsprintf(o + p, 20, "%d(%s)", imm, ABI[B(i, 19, 15)]); break;
        case 'q': p += xsprintf(o + p, 4, "q%d", B(i, 19, 15) & 3); break;
        case 'Q': p += xsprintf(o + p, 4, "q%d", B(i, 11, 7) & 3); break;
        }
    }
    o[p] = 0;
    return p;
}

static void dis32(uint32_t pc, uint32_t i, char *o)
{
    uint32_t op = i & 0x7F, rd = B(i, 11, 7), f3 = B(i, 14, 12), rs1 = B(i, 19, 15), rs2 = B(i, 24, 20), f7 = i >> 25;
    int32_t ii = sx(i >> 20, 12);
    switch (op) {
    case 0x37: put(o, N_LUI, "du", i, (int32_t)(i >> 12), pc); return;
    case 0x17: put(o, N_AUIPC, "du", i, (int32_t)(i >> 12), pc); return;
    case 0x6F: {
        int32_t ji = sx((B(i, 31, 31) << 20) | (B(i, 19, 12) << 12) | (B(i, 20, 20) << 11) | (B(i, 30, 21) << 1), 21);
        if (rd == 0) put(o, N_J, "a", i, ji, pc); else put(o, N_JAL, "da", i, ji, pc);
        return;
    }
    case 0x67:
        if (rd == 0 && ii == 0) { if (rs1 == 1) put(o, N_RET, "", i, 0, pc); else put(o, N_JR, "s", i, 0, pc); }
        else put(o, N_JALR, rd == 1 && ii == 0 ? "s" : "dm", i, ii, pc);
        return;
    case 0x63:
        if (f3 == 2 || f3 == 3) break;
        put(o, (int)f3, "sta", i, sx((B(i, 31, 31) << 12) | (B(i, 7, 7) << 11) | (B(i, 30, 25) << 5) | (B(i, 11, 8) << 1), 13), pc);
        return;
    case 0x03:
        if (f3 == 3 || f3 > 5) break;
        put(o, 8 + (int)f3, "dm", i, ii, pc);
        return;
    case 0x23:
        if (f3 > 2) break;
        /* print rs2 first: reuse 'd' with the rs2 field moved into it */
        put(o, 16 + (int)f3, "dm", (i & ~0xF80u) | (rs2 << 7), sx((f7 << 5) | rd, 12), pc);
        return;
    case 0x13:
        if (f3 == 0 && rd == 0) { put(o, N_NOP, "", i, 0, pc); return; }
        if (f3 == 0 && rs1 == 0) { put(o, N_LI, "di", i, ii, pc); return; }
        if (f3 == 0 && ii == 0) { put(o, N_MV, "ds", i, 0, pc); return; }
        if (f3 == 1 || f3 == 5) ii = (int32_t)rs2;
        put(o, (f3 == 5 && (f7 & 0x20)) ? N_SRAI : 19 + (int)f3, "dsi", i, ii, pc);
        return;
    case 0x33:
        if (f7 == 0 && f3 == 0 && rs1 == 0) { put(o, N_MV, "dt", i, 0, pc); return; }
        put(o, f7 == 1 ? 35 + (int)f3 : f7 == 0x20 ? (f3 ? N_SRA : N_SUB) : 27 + (int)f3, "dst", i, 0, pc);
        return;
    case 0x0F: put(o, N_FENCE, "", i, 0, pc); return;
    case 0x73:
        if (i == 0x73 || i == 0x00100073) { put(o, i == 0x73 ? N_ECALL : N_EBREAK, "", i, 0, pc); return; }
        if (f3 == 2 && rs1 == 0) {
            static const uint16_t CSR[4] = {0xC00, 0xC80, 0xC02, 0xC82};
            for (int k = 0; k < 4; k++) if ((i >> 20) == CSR[k]) { put(o, N_RDCYCLE + k, "d", i, 0, pc); return; }
        }
        put(o, N_CSR, "u", i, (int32_t)i, pc);
        return;
    case 0x0B: {
        static const char *const F[6] = {"dq", "Qs", "", "ds", "d", "ds"};
        if (f7 < 6) { put(o, N_GETQ + (int)f7, F[f7], i, 0, pc); return; }
        break;
    }
    }
    xsprintf(o, 40, ".word  0x%08x", i);
}

/* disassembles the instruction at pc (word = the 32 bits starting there); returns its size in bytes */
int disasm(uint32_t pc, uint32_t word, char *out)
{
    if ((word & 3) == 3) { dis32(pc, word, out); return 4; }
    uint32_t x = expand(word & 0xFFFF);
    if (x) dis32(pc, x, out); else xsprintf(out, 40, ".half  0x%04x", word & 0xFFFF);
    return 2;
}
