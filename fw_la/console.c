/*
 * console.c - the DUT's UART output (console FIFO in the host UART): 24 lines of 80 columns with the DUT
 * time at which each line began. "Pause on newline" halts the DUT after every line.  SPDX-License-Identifier: MIT
 */
#include "model.h"
#include "hw.h"

static char lines[CON_LINES][CON_COLS + 1];
static uint32_t stamp[CON_LINES];
static int head, count, col;
uint32_t con_bytes, con_gen;
int con_pause;

static void newline(void)
{
    head = (head + 1) % CON_LINES;
    if (count < CON_LINES) count++;
    lines[head][0] = 0;
    col = 0;
    stamp[head] = (uint32_t)(T.tick / 1000000u);
}

void con_poll(void)
{
    for (int i = 0; i < 64; i++) {
        uint32_t v = HU(HU_CONS);
        if (!(v & 0x100)) break;
        uint8_t c = (uint8_t)v;
        con_bytes++;
        con_gen++;
        host_console_byte(c);
        if (count == 0) { count = 1; head = 0; col = 0; lines[0][0] = 0; stamp[0] = (uint32_t)(T.tick / 1000000u); }
        if (c == '\n') {
            newline();
            if (con_pause) dbg_halt();
        } else if (c == '\r') {
        } else if (col < CON_COLS) {
            lines[head][col++] = (c >= 32 && c < 127) ? (char)c : '.';
            lines[head][col] = 0;
        }
    }
}

int con_lines(void) { return count; }

const char *con_line(int i, uint32_t *mticks)
{
    int idx = (head - (count - 1) + i + CON_LINES) % CON_LINES;
    if (mticks) *mticks = stamp[idx];
    return lines[idx];
}
