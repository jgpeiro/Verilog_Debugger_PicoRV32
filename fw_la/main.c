/*
 * main.c - analyzer firmware main loop: once per LCD frame read the debug hardware, react to keys and to
 * the host, build the next screen into the back display-list bank, swap banks at the next frame start.
 * While waiting for the frame, the host link and the DUT console are serviced.  SPDX-License-Identifier: MIT
 */
#include "hw.h"
#include "model.h"
#include "ui.h"

uint32_t frame_clocks, frame_max;
int front_bank;

static void colour_led(void)
{
    static uint32_t last = ~0u;
    uint32_t c;                                     /* {G, R, B} */
    if (C.armed && !C.trig) c = 0x202800;           /* amber: armed */
    else if (T.state == ST_RUN) c = T.throttled ? 0x000018 : 0x180000;   /* green, or blue when throttled */
    else if (T.state == ST_STEP) c = 0x000020;
    else if (T.state == ST_HALTED) c = 0x002000;    /* red */
    else c = 0x080808;
    if (c != last) { IO(IO_RGB) = c; last = c; }
}

int main(void)
{
    host_init();
    dbg_init();
    cap_init();
    ui_init();
    cap_arm();                                      /* roll mode with the default signals from the start */
    IO(IO_BG) = 0;
    int bank = 0;
    for (;;) {
        uint32_t t0 = IO(IO_CYCLES);
        dbg_poll();
        cap_poll();
        con_poll();
        host_poll();
        ui_frame(bank, IO(IO_KEYS));
        colour_led();
        frame_clocks = IO(IO_CYCLES) - t0;
        if (frame_clocks > frame_max) frame_max = frame_clocks;
        IO(IO_BANK) = (uint32_t)bank;               /* used from the next frame start on */
        uint32_t f0 = IO(IO_FRAME);
        while (IO(IO_FRAME) == f0) { host_poll(); con_poll(); }
        front_bank = bank;
        bank ^= 1;
    }
}
