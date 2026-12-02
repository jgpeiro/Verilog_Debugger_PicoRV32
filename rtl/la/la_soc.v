/*
 * la_soc - the analyzer: PicoRV32 (RV32IMC) + 48 KB RAM + display-list renderer + I/O + host UART + windows
 * into the debug hardware. Never stopped. Memory map (fw_la/hw.h):
 *   0x0000_0000 RAM 48 KB       0x1000_0000 display list (w)  0x2000_0000 gdata (w)    0x3000_0000 I/O
 *   0x4000_0000 trace lanes (r) 0x5000_0000 CAP               0x6000_0000 DBG
 *   0x7000_0000 DUT RAM port B  0x7100_0000 breakpoint bitmap (w)                      0x8000_0000 host UART
 * I/O: +0x00 FRAME (r) +0x04 KEYS (r) [2:0] S1..S3 [8] S1 valid  +0x08 BANK (w)  +0x0C BG (w)
 *      +0x10 GSTAT (r)  +0x14 CYCLES (r)  +0x18 RGB (w, {G,R,B})  +0x1C DIP (r)  +0x20 LCDCTL [0] backlight
 * Every slave answers in one clock; read data come from registers selected by rsel.
 * Clocks: clk (27 MHz) for everything here except the renderer, which runs on clk_gpu (54 MHz). The display
 * list and gdata block RAMs are written on clk and read on clk_gpu; BANK, BG, FRAME and GSTAT cross the
 * two domains through synchronisers.
 * SPDX-License-Identifier: MIT
 */
`default_nettype none

module la_soc #(
    parameter RAM_WORDS = 12288
) (
    input  wire         clk,
    input  wire         rst_n,
    input  wire         clk_gpu,
    input  wire         gpu_ok,
    output wire         lcd_clk,
    output wire         lcd_de,
    output wire         lcd_hs,
    output wire         lcd_vs,
    output wire [15:0]  lcd_rgb,
    output reg          lcd_bl,
    input  wire [2:0]   keys_n,
    input  wire [4:0]   dip,
    input  wire         uart_rx,
    output wire         uart_tx,
    output wire         ws_dout,
    input  wire         cons_we,
    input  wire [7:0]   cons_data,
    // windows into the debug hardware
    output wire [31:0]  wdata,
    output wire         cap_sel,
    output wire         cap_wr,
    output wire [7:2]   cap_addr,
    input  wire [31:0]  cap_rdata,
    output wire [15:0]  tr_addr,
    input  wire [31:0]  tr_rdata,
    output wire         dbg_sel,
    output wire         dbg_wr,
    output wire [9:2]   dbg_addr,
    input  wire [31:0]  dbg_rdata,
    output wire         bm_we,
    output wire [5:0]   bm_addr,
    output wire         pb_en,
    output wire [10:0]  pb_addr,
    output wire [3:0]   pb_we,
    input  wire [31:0]  pb_rdata,
    output wire         trap,
    output wire         link_act,
    output wire [31:0]  dbg_bus_addr,       // analyzer bus, for gate-level debugging (unused on the board)
    output wire         dbg_bus_xfer,
    output wire         dbg_bus_instr
);
  // ---------------- CPU ----------------
  wire        mem_valid, mem_instr;
  reg         mem_ready;
  wire [31:0] mem_addr, mem_wdata;
  wire [3:0]  mem_wstrb;
  wire [31:0] mem_rdata;
  picorv32 #(
      .ENABLE_COUNTERS(0), .ENABLE_COUNTERS64(0), .BARREL_SHIFTER(0), .COMPRESSED_ISA(1), .ENABLE_REGS_DUALPORT(0),
      .ENABLE_FAST_MUL(1), .ENABLE_DIV(1), .CATCH_MISALIGN(0), .CATCH_ILLINSN(0),
      .PROGADDR_RESET(32'h0), .STACKADDR(RAM_WORDS * 4)
  ) u_cpu (
      .clk(clk), .resetn(rst_n), .trap(trap),
      .mem_valid(mem_valid), .mem_instr(mem_instr), .mem_ready(mem_ready), .mem_addr(mem_addr),
      .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb), .mem_rdata(mem_rdata),
      .mem_la_read(), .mem_la_write(), .mem_la_addr(), .mem_la_wdata(), .mem_la_wstrb(),
      .pcpi_valid(), .pcpi_insn(), .pcpi_rs1(), .pcpi_rs2(), .pcpi_wr(1'b0), .pcpi_rd(32'd0),
      .pcpi_wait(1'b0), .pcpi_ready(1'b0), .irq(32'd0), .eoi(), .trace_valid(), .trace_data());

  wire       acc = mem_valid && !mem_ready;
  wire [3:0] region = mem_addr[31:28];
  wire       wr = |mem_wstrb;
  assign wdata = mem_wdata;

  // ---------------- RAM: RAM_WORDS x 32 with byte enables (512 x 36 blocks) ----------------
  reg [31:0] ram [0:RAM_WORDS-1];
`ifdef VDBG_TB_FW
  initial $readmemh("../rtl/la/init_la_ram.hex", ram);   // testbench: the current firmware, no rebuild
`else
  initial begin
`include "init_la_ram.vh"
  end
`endif
  wire [13:0] ra = mem_addr[15:2];
  wire        ram_sel = acc && region == 4'd0;
  reg  [31:0] ram_q;
  always @(posedge clk) begin
    ram_q <= ram[ra];
    if (ram_sel && mem_wstrb[0]) ram[ra][7:0]   <= mem_wdata[7:0];
    if (ram_sel && mem_wstrb[1]) ram[ra][15:8]  <= mem_wdata[15:8];
    if (ram_sel && mem_wstrb[2]) ram[ra][23:16] <= mem_wdata[23:16];
    if (ram_sel && mem_wstrb[3]) ram[ra][31:24] <= mem_wdata[31:24];
  end

  // ---------------- display list: 4 word lanes of 512 x 32 ----------------
  wire [8:0]  dl_addr;
  (* no_rw_check *) reg [31:0] dl0 [0:511];
  (* no_rw_check *) reg [31:0] dl1 [0:511];
  (* no_rw_check *) reg [31:0] dl2 [0:511];
  (* no_rw_check *) reg [31:0] dl3 [0:511];
  reg  [127:0] dl_q;
  wire [8:0]  dl_wa = mem_addr[12:4];
  wire        dl_we = acc && region == 4'd1 && wr;
  always @(posedge clk_gpu) dl_q <= {dl3[dl_addr], dl2[dl_addr], dl1[dl_addr], dl0[dl_addr]};
  always @(posedge clk) begin
    if (dl_we && mem_addr[3:2] == 2'd0) dl0[dl_wa] <= mem_wdata;
    if (dl_we && mem_addr[3:2] == 2'd1) dl1[dl_wa] <= mem_wdata;
    if (dl_we && mem_addr[3:2] == 2'd2) dl2[dl_wa] <= mem_wdata;
    if (dl_we && mem_addr[3:2] == 2'd3) dl3[dl_wa] <= mem_wdata;
  end

  // ---------------- gdata: 2048 x 32 ----------------
  wire [10:0] gd_addr;
  (* no_rw_check *) reg [31:0] gd [0:2047];
  reg  [31:0] gd_q;
  wire        gd_we = acc && region == 4'd2 && wr;
  always @(posedge clk_gpu) gd_q <= gd[gd_addr];
  always @(posedge clk) if (gd_we) gd[mem_addr[12:2]] <= mem_wdata;

`ifdef VERILATOR
  // instruction fetches, for the testbench's profiler (tb_soc, PROFILE=file)
  wire        prof_fetch /*verilator public_flat_rd*/ = mem_valid && mem_instr && mem_ready;
  wire [31:0] prof_pc    /*verilator public_flat_rd*/ = mem_addr;
  wire        prof_wr    /*verilator public_flat_rd*/ = mem_valid && |mem_wstrb && mem_ready && region == 4'd0;
`endif

  assign dbg_bus_addr = mem_addr;
  assign dbg_bus_xfer = mem_valid && mem_ready;
  assign dbg_bus_instr = mem_instr;

  // ---------------- windows ----------------
  assign cap_sel = acc && region == 4'd5;
  assign cap_wr = wr;
  assign cap_addr = mem_addr[7:2];
  assign tr_addr = mem_addr[15:0];
  assign dbg_sel = acc && region == 4'd6;
  assign dbg_wr = wr;
  assign dbg_addr = mem_addr[9:2];
  assign bm_we = acc && region == 4'd7 && mem_addr[24] && wr;
  assign bm_addr = mem_addr[7:2];
  assign pb_en = acc && region == 4'd7 && !mem_addr[24];
  assign pb_addr = {1'b0, mem_addr[11:2]};      // DUT RAM is 4 KB
  assign pb_we = (acc && region == 4'd7 && !mem_addr[24]) ? mem_wstrb : 4'd0;

  // ---------------- host UART ----------------
  wire [31:0] hu_rdata;
  host_uart u_uart (
      .clk(clk), .rst_n(rst_n), .rx(uart_rx), .tx(uart_tx), .sel(acc && region == 4'd8), .wr(wr),
      .addr(mem_addr[3:2]), .wdata(mem_wdata), .rdata(hu_rdata), .cons_we(cons_we), .cons_data(cons_data),
      .activity(link_act));

  // ---------------- keys, WS2812 ----------------
  wire [2:0] kp;
  wire       s1_ok;
  keys u_keys (.clk(clk), .rst_n(rst_n), .pin_n(keys_n), .pressed(kp), .s1_ok(s1_ok));
  ws2812 u_ws (.clk(clk), .rst_n(rst_n), .we(acc && region == 4'd3 && wr && mem_addr[7:2] == 6'd6),
               .grb(mem_wdata[23:0]), .dout(ws_dout));

  // ---------------- I/O ----------------
  reg         bank_sel;
  reg  [15:0] bg;
  reg  [31:0] cycles;
  reg  [31:0] io_q;
  reg  [3:0]  rsel;
  reg  [31:0] frame_cnt;              // frames shown with the bank the firmware selected (clk domain)
  wire [15:0] stat_max, stat_over;
  reg  [31:0] gstat_s0, gstat_s1;
  always @(posedge clk) begin
    cycles <= cycles + 32'd1;
    mem_ready <= 1'b0;
    if (acc) begin
      mem_ready <= 1'b1;
      rsel <= region;
      if (region == 4'd7 && mem_addr[24]) rsel <= 4'd15;
      case (mem_addr[7:2])
        6'd0: io_q <= frame_cnt;
        6'd1: io_q <= {23'd0, s1_ok, 5'd0, kp[2:1], kp[0] & s1_ok};
        6'd4: io_q <= gstat_s1;
        6'd5: io_q <= cycles;
        6'd7: io_q <= {27'd0, dip};
        6'd8: io_q <= {31'd0, lcd_bl};
        default: io_q <= 32'd0;
      endcase
      if (region == 4'd3 && wr) begin
        if (mem_addr[7:2] == 6'd2) bank_sel <= mem_wdata[0];
        if (mem_addr[7:2] == 6'd3) bg <= mem_wdata[15:0];
        if (mem_addr[7:2] == 6'd8) lcd_bl <= mem_wdata[0];
      end
    end
    if (!rst_n) begin
      mem_ready <= 1'b0;
      bank_sel <= 1'b0;
      bg <= 16'd0;
      cycles <= 32'd0;
      lcd_bl <= 1'b1;
    end
  end
  assign mem_rdata = (rsel == 4'd0) ? ram_q : (rsel == 4'd3) ? io_q : (rsel == 4'd4) ? tr_rdata :
                     (rsel == 4'd5) ? cap_rdata : (rsel == 4'd6) ? dbg_rdata : (rsel == 4'd7) ? pb_rdata :
                     (rsel == 4'd8) ? hu_rdata : 32'd0;

  // ---------------- renderer (clk_gpu) and the clock-domain crossings ----------------
  reg  [2:0]  g_rst;                     // renderer reset: released after rst_n and PLL lock
  reg  [1:0]  g_bank;
  reg  [15:0] g_bg0, g_bg1;              // BG changes rarely; a torn value lasts one clock at most
  always @(posedge clk_gpu) begin
    g_rst  <= {g_rst[1:0], rst_n & gpu_ok};
    g_bank <= {g_bank[0], bank_sel};
    g_bg0  <= bg;
    g_bg1  <= g_bg0;
  end
  wire [31:0] g_frame;
  wire        g_bank_l;
  gpu u_gpu (
      .clk(clk_gpu), .rst_n(g_rst[2]),
      .dl_addr(dl_addr), .dl_data(dl_q), .gd_addr(gd_addr), .gd_data(gd_q),
      .bank_sel(g_bank[1]), .bg(g_bg1), .frame_cnt(g_frame), .bank_cur(g_bank_l),
      .stat_max(stat_max), .stat_over(stat_over),
      .lcd_clk(lcd_clk), .lcd_de(lcd_de), .lcd_hs(lcd_hs), .lcd_vs(lcd_vs), .lcd_rgb(lcd_rgb));

  // FRAME counts frame starts (bit 0 of the renderer's counter toggles once per frame). A frame only counts
  // when the renderer latched the bank the firmware selected, so the firmware never draws into the bank on
  // screen even if BANK changed in the few nanoseconds around a frame start.
  reg [2:0] f_sync;
  reg [1:0] b_sync;
  reg [1:0] f_pend;
  always @(posedge clk) begin
    f_sync <= {f_sync[1:0], g_frame[0]};
    b_sync <= {b_sync[0], g_bank_l};
    f_pend <= {f_pend[0], f_sync[2] != f_sync[1]};
    if (f_pend[1] && b_sync[1] == bank_sel) frame_cnt <= frame_cnt + 32'd1;
    gstat_s0 <= {stat_over, stat_max};
    gstat_s1 <= gstat_s0;
    if (!rst_n) begin frame_cnt <= 32'd0; f_pend <= 2'd0; end
  end

endmodule
