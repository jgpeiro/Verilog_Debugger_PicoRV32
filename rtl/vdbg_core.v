/*
 * vdbg_core - Verilog_Debugger without the PLL: analyzer SoC, DUT, debug control, capture. One clock.
 * SPDX-License-Identifier: MIT
 */
`default_nettype none

module vdbg_core (
    input  wire        clk,             // 27 MHz: everything but the renderer
    input  wire        rst_n,
    input  wire        clk_gpu,         // 54 MHz: LCD renderer
    input  wire        gpu_ok,          // PLL lock (asynchronous)
    output wire        lcd_clk,
    output wire        lcd_de,
    output wire        lcd_hs,
    output wire        lcd_vs,
    output wire [15:0] lcd_rgb,
    output wire        lcd_bl,
    input  wire [2:0]  keys_n,          // S1, S2, S3, active low
    input  wire [4:0]  dip,             // SW0..SW4, synchronised, 1 = ON
    input  wire        uart_rx,
    output wire        uart_tx,
    output wire        ws_dout,
    output wire [3:0]  leds,            // DUT GPIO, 1 = on
    output wire        dut_uart_tx,
    output wire [1:0]  dut_state,
    output wire        la_trap,            // analyzer CPU trap and bus (gate-level debugging; unused on the board)
    output wire [31:0] la_bus_addr,
    output wire        la_bus_xfer,
    output wire        la_bus_instr
);
  // ---------------- DUT ----------------
  wire        dut_ce, dut_resetn, sample;
  wire        pb_en;
  wire [10:0] pb_addr;
  wire [3:0]  pb_we;
  wire [31:0] pb_rdata, la_wdata;
  wire        cons_we;
  wire [7:0]  cons_data;
  wire        rvfi_valid, rvfi_trap, dut_trap, mem_valid, mem_ready;
  wire [31:0] rvfi_pc_wdata, rvfi_insn, rvfi_rd_wdata, mem_addr, mem_wdata, mem_rdata;
  wire [4:0]  rvfi_rd_addr;
  wire [3:0]  mem_wstrb;
  wire [575:0] dut_probes;
  dut_top u_dut (
      .clk(clk), .ce(dut_ce), .resetn(dut_resetn),
      .pb_en(pb_en), .pb_addr(pb_addr), .pb_we(pb_we), .pb_wdata(la_wdata), .pb_rdata(pb_rdata),
      .gpio_in(dip[4:2]), .gpio_out(leds), .uart_tx(dut_uart_tx), .cons_we(cons_we), .cons_data(cons_data),
      .rvfi_valid(rvfi_valid), .rvfi_pc_wdata(rvfi_pc_wdata), .rvfi_insn(rvfi_insn), .rvfi_rd_addr(rvfi_rd_addr),
      .rvfi_rd_wdata(rvfi_rd_wdata), .rvfi_trap(rvfi_trap), .trap(dut_trap), .mem_valid(mem_valid),
      .mem_ready(mem_ready), .mem_addr(mem_addr), .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb),
      .mem_rdata(mem_rdata), .probes(dut_probes));

  // ---------------- probes: DUT bits | debug bits (tools/probes.yaml) ----------------
  wire [63:0] tick_cnt;
  wire        bp_hit, wp_hit;
  wire [31:0] shadow_a, shadow_b;
  wire [575:0] pg;
`include "probe_core.vh"
  wire [575:0] probes = dut_probes | pg;

  // ---------------- debug control and capture ----------------
  wire        cap_sel, cap_wr, dbg_sel, dbg_wr, bm_we;
  wire [7:2]  cap_addr;
  wire [9:2]  dbg_addr;
  wire [5:0]  bm_addr;
  wire [15:0] tr_addr;
  wire [31:0] cap_rdata, dbg_rdata, tr_rdata;
  wire        trig_halt, throttle, cap_armed, cap_trig;
  dbg_ctrl u_dbg (
      .clk(clk), .rst_n(rst_n), .halt_on_reset_in(dip[0]),
      .sel(dbg_sel), .wr(dbg_wr), .addr(dbg_addr), .wdata(la_wdata), .rdata(dbg_rdata),
      .bm_we(bm_we), .bm_addr(bm_addr),
      .dut_ce(dut_ce), .dut_resetn(dut_resetn), .sample(sample),
      .rvfi_valid(rvfi_valid), .rvfi_pc_wdata(rvfi_pc_wdata), .rvfi_insn(rvfi_insn), .rvfi_rd_addr(rvfi_rd_addr),
      .rvfi_rd_wdata(rvfi_rd_wdata), .rvfi_trap(rvfi_trap), .trap(dut_trap), .mem_valid(mem_valid),
      .mem_ready(mem_ready), .mem_addr(mem_addr), .mem_wdata(mem_wdata), .mem_rdata(mem_rdata),
      .mem_wstrb(mem_wstrb), .trig_halt(trig_halt), .throttle(throttle), .probes(probes),
      .tick_cnt(tick_cnt), .bp_hit(bp_hit), .wp_hit(wp_hit), .shadow_a(shadow_a), .shadow_b(shadow_b),
      .state_o(dut_state));
  cap #(.NL(8)) u_cap (
      .clk(clk), .rst_n(rst_n), .sample(sample), .probes(probes),
      .sel(cap_sel), .wr(cap_wr), .addr(cap_addr), .wdata(la_wdata), .rdata(cap_rdata),
      .tr_addr(tr_addr), .tr_rdata(tr_rdata), .throttle(throttle), .trig_halt(trig_halt),
      .armed_o(cap_armed), .trig_o(cap_trig), .st_we(), .st_k());

  // ---------------- analyzer ----------------
  la_soc #(.RAM_WORDS(12288)) u_la (
      .clk(clk), .rst_n(rst_n), .clk_gpu(clk_gpu), .gpu_ok(gpu_ok), .lcd_clk(lcd_clk), .lcd_de(lcd_de), .lcd_hs(lcd_hs), .lcd_vs(lcd_vs),
      .lcd_rgb(lcd_rgb), .lcd_bl(lcd_bl), .keys_n(keys_n), .dip(dip), .uart_rx(uart_rx), .uart_tx(uart_tx),
      .ws_dout(ws_dout), .cons_we(cons_we), .cons_data(cons_data), .wdata(la_wdata),
      .cap_sel(cap_sel), .cap_wr(cap_wr), .cap_addr(cap_addr), .cap_rdata(cap_rdata),
      .tr_addr(tr_addr), .tr_rdata(tr_rdata), .dbg_sel(dbg_sel), .dbg_wr(dbg_wr), .dbg_addr(dbg_addr),
      .dbg_rdata(dbg_rdata), .bm_we(bm_we), .bm_addr(bm_addr), .pb_en(pb_en), .pb_addr(pb_addr), .pb_we(pb_we),
      .pb_rdata(pb_rdata), .trap(la_trap), .link_act(),
      .dbg_bus_addr(la_bus_addr), .dbg_bus_xfer(la_bus_xfer), .dbg_bus_instr(la_bus_instr));
endmodule
