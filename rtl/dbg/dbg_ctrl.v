/*
 * dbg_ctrl - run control of the DUT: clock enable, reset, steps, breakpoints, watchpoints, counters,
 * register shadow.  Registers: DBG window 0x6000_0000 of the analyzer (see doc ch. 5).
 * SPDX-License-Identifier: MIT
 *
 * dut_ce is a register: when it is 1 during a clock, the DUT advances at the end of that clock (a "tick").
 * `sample` is 1 in the first clock after a tick, when the new DUT state is visible. Halt conditions are
 * evaluated on samples, and the DUT then takes exactly one more tick before it stops: at full speed that
 * tick is already under way (dut_ce = 1 in the same clock); at lower speeds the next scheduled tick is
 * allowed, then dut_ce stays 0. So the halted state is the same at every speed.
 *
 *   0x00 CTRL    [0] RUN (W1)  [1] HALT (W1)  [2] STEP (W1)  [3] DUT_RESET  [4] HALT_ON_RESET  [5] STEP_INSN
 *   0x04 STATUS  [1:0] state 0 reset 1 halted 2 running 3 stepping  [7:4] cause  [8] new halt (clear on read)
 *                [12:9] index  [16] throttled
 *        causes: 0 user 1 step 2 bp 3 wp0 4 wp1 5 trigger 6 trap 7 ebreak 8 run-to 9 reset
 *   0x08 DIV     tick period - 1          0x0C STEP_N
 *   0x10/14 TICK 64-bit                   0x18/1C RET 64-bit
 *   0x20/24 RUNTO 64-bit (0 = off)         0x28 HALT_EN [0] bp [1] wp0 [2] wp1 [3] trig [4] trap [5] ebreak
 *   0x2C HALT_PC   0x30/34 HALT_TICK
 *   0x40+0x10w WPw_LO, +4 WPw_HI, +8 WPw_CTRL [0] EN [1] READ [2] WRITE [3] VALUE [7:4] lanes, +C WPw_VALUE
 *   0x60 REGSEL [4:0] G13 register, [12:8] G14 register
 *   0x100+4r X[r] (register shadow)
 * Breakpoint bitmap: window 0x7100_0000, 32 words, bit i of word w = instruction word 32 w + i of the DUT RAM
 * (byte address 128 w + 4 i).
 */
`default_nettype none

module dbg_ctrl (
    input  wire         clk,
    input  wire         rst_n,
    input  wire         halt_on_reset_in,   // DIP SW0 at power-up
    // analyzer bus: DBG registers (read data valid in the next clock)
    input  wire         sel,
    input  wire         wr,
    input  wire [9:2]   addr,
    input  wire [31:0]  wdata,
    output reg  [31:0]  rdata,
    // analyzer bus: breakpoint bitmap (write only)
    input  wire         bm_we,
    input  wire [5:0]   bm_addr,
    // DUT
    output reg          dut_ce,
    output wire         dut_resetn,
    output reg          sample,
    input  wire         rvfi_valid,
    input  wire [31:0]  rvfi_pc_wdata,
    input  wire [31:0]  rvfi_insn,
    input  wire [4:0]   rvfi_rd_addr,
    input  wire [31:0]  rvfi_rd_wdata,
    input  wire         rvfi_trap,
    input  wire         trap,
    input  wire         mem_valid,
    input  wire         mem_ready,
    input  wire [31:0]  mem_addr,
    input  wire [31:0]  mem_wdata,
    input  wire [31:0]  mem_rdata,
    input  wire [3:0]   mem_wstrb,
    // capture
    input  wire         trig_halt,
    input  wire         throttle,
    input  wire [575:0] probes,
    // outputs to the probes and indicators
    output reg  [63:0]  tick_cnt,
    output wire         bp_hit,
    output wire         wp_hit,
    output wire [31:0]  shadow_a,
    output wire [31:0]  shadow_b,
    output wire [1:0]   state_o
);
  localparam S_RESET = 2'd0, S_HALTED = 2'd1, S_RUN = 2'd2, S_STEP = 2'd3;
  reg  [1:0]  state;
  assign state_o = state;
  reg  [31:0] div, divcnt, step_n, steps_left;
  reg         step_insn;
  reg  [63:0] ret_cnt, runto, halt_tick;
  reg  [31:0] halt_pc, last_pc;
  reg  [5:0]  halt_en;
  reg  [3:0]  cause;
  reg  [3:0]  cause_idx;
  reg         new_halt;
  reg         ctl_reset, halt_on_reset;
  reg  [4:0]  rst_cnt;
  reg         pend;
  reg  [3:0]  pend_cause, pend_idx;
  reg  [4:0]  regsel_a, regsel_b;
  reg  [31:0] wp_lo [0:1], wp_hi [0:1], wp_val [0:1];
  reg  [7:0]  wp_ctl [0:1];

  wire in_reset = ctl_reset || (rst_cnt != 5'd0);
  assign dut_resetn = !in_reset;

  // ---------------- breakpoint bitmap: 32 x 32 (one bit per word of the 4 KB RAM: RV32I), asynchronous read ----
  reg [31:0] bm [0:31];
  integer bi;
  initial for (bi = 0; bi < 32; bi = bi + 1) bm[bi] = 32'd0;
  always @(posedge clk) if (bm_we) bm[bm_addr[4:0]] <= wdata;
  wire [31:0] bm_word = bm[rvfi_pc_wdata[11:7]];
  wire        bm_bit = bm_word[rvfi_pc_wdata[6:2]] && (rvfi_pc_wdata[31:12] == 20'd0);
  assign bp_hit = rvfi_valid && bm_bit;

  // ---------------- watchpoints ----------------
  wire        xfer = mem_valid && mem_ready;
  wire        is_wr = |mem_wstrb;
  wire [31:0] lane_mask_w = {{8{mem_wstrb[3]}}, {8{mem_wstrb[2]}}, {8{mem_wstrb[1]}}, {8{mem_wstrb[0]}}};
  wire [1:0]  wph;
  genvar w;
  generate for (w = 0; w < 2; w = w + 1) begin : g_wp
    wire [31:0] lm = {{8{wp_ctl[w][7]}}, {8{wp_ctl[w][6]}}, {8{wp_ctl[w][5]}}, {8{wp_ctl[w][4]}}};
    wire [31:0] m = lm & (is_wr ? lane_mask_w : 32'hFFFFFFFF);
    wire [31:0] d = is_wr ? mem_wdata : mem_rdata;
    wire in_rng = (mem_addr >= wp_lo[w]) && (mem_addr <= wp_hi[w]);
    wire dir_ok = is_wr ? wp_ctl[w][2] : wp_ctl[w][1];
    wire val_ok = !wp_ctl[w][3] || ((d & m) == (wp_val[w] & m));
    assign wph[w] = wp_ctl[w][0] && xfer && in_rng && dir_ok && val_ok;
  end endgenerate
  assign wp_hit = |wph;

  // ---------------- register shadow: 32 x 32 LUT RAM, three read ports ----------------
  reg [31:0] regs [0:31];
  integer ri;
  initial for (ri = 0; ri < 32; ri = ri + 1) regs[ri] = 32'd0;
  always @(posedge clk)
    if (sample && rvfi_valid && rvfi_rd_addr != 5'd0) regs[rvfi_rd_addr] <= rvfi_rd_wdata;
  // two read ports: the CPU's register reads borrow port B outside sample cycles (they are only valid while
  // the DUT is halted; the REGB probe group never sees them)
  wire        cpu_x = sel && !wr && addr[9:8] == 2'b01 && !sample;
  assign shadow_a = regs[regsel_a];
  assign shadow_b = regs[cpu_x ? addr[6:2] : regsel_b];
  wire [31:0] shadow_r = shadow_b;

  // ---------------- halt conditions on a sample ----------------
  wire ebreak = rvfi_valid && (rvfi_insn == 32'h00100073 || rvfi_insn[15:0] == 16'h9002);
  wire step_insn_done = (state == S_STEP) && step_insn && rvfi_valid && (steps_left <= 32'd1);
  reg  [3:0] c_cause, c_idx;
  reg        cond;
  always @* begin
    cond = 1'b0; c_cause = 4'd0; c_idx = 4'd0;
    if (sample) begin
      if (step_insn_done)                      begin cond = 1'b1; c_cause = 4'd1; end
      if (halt_en[5] && ebreak)                begin cond = 1'b1; c_cause = 4'd7; end
      if (halt_en[4] && (trap || rvfi_trap))   begin cond = 1'b1; c_cause = 4'd6; end
      if (halt_en[2] && wph[1])                begin cond = 1'b1; c_cause = 4'd4; c_idx = 4'd1; end
      if (halt_en[1] && wph[0])                begin cond = 1'b1; c_cause = 4'd3; c_idx = 4'd0; end
      if (halt_en[0] && bp_hit)                begin cond = 1'b1; c_cause = 4'd2; end
    end
    if (halt_en[3] && trig_halt)               begin cond = 1'b1; c_cause = 4'd5; end
  end

  wire        running = (state == S_RUN) || (state == S_STEP);
  wire        halt_now = running && dut_ce && (pend || cond);
  wire [63:0] tick_after = tick_cnt + {63'd0, dut_ce};
  wire        runto_stop = (runto != 64'd0) && (tick_after == runto);   // RUN_TO must lie ahead
  wire        clk_steps_done = (state == S_STEP) && !step_insn && (steps_left == 32'd0);
  wire        tick_due = (divcnt == 32'd0);

  // ---------------- bus writes ----------------
  wire        bw = sel && wr;
  wire        w_ctrl = bw && addr == 8'h00;

  always @(posedge clk) begin
    sample <= dut_ce;
    if (dut_ce && !in_reset) tick_cnt <= tick_cnt + 64'd1;
    if (sample && rvfi_valid && !in_reset) begin
      ret_cnt <= ret_cnt + 64'd1;
      last_pc <= rvfi_pc_wdata;
      if (state == S_STEP && step_insn && steps_left != 32'd0) steps_left <= steps_left - 32'd1;
    end
    if (rst_cnt != 5'd0) rst_cnt <= rst_cnt - 5'd1;

    // ---- tick generation ----
    dut_ce <= 1'b0;
    if (in_reset) begin
      dut_ce <= 1'b1;                                // ticks while in reset, so the reset reaches the DUT
      state <= S_RESET;
      tick_cnt <= 64'd0;
      ret_cnt <= 64'd0;
      pend <= 1'b0;
      divcnt <= 32'd0;
    end else if (state == S_RESET) begin
      state <= halt_on_reset ? S_HALTED : S_RUN;
      if (halt_on_reset) begin cause <= 4'd9; new_halt <= 1'b1; halt_pc <= 32'd0; halt_tick <= 64'd0; end
    end else if (running) begin
      if (cond && !dut_ce && !pend) begin pend <= 1'b1; pend_cause <= c_cause; pend_idx <= c_idx; end
      if (halt_now) begin
        state <= S_HALTED;
        pend <= 1'b0;
        cause <= pend ? pend_cause : c_cause;
        cause_idx <= pend ? pend_idx : c_idx;
        new_halt <= 1'b1;
        halt_pc <= (sample && rvfi_valid) ? rvfi_pc_wdata : last_pc;
        halt_tick <= tick_after;
      end else if ((clk_steps_done || (runto != 64'd0 && tick_cnt == runto)) && !dut_ce) begin
        state <= S_HALTED;
        cause <= clk_steps_done ? 4'd1 : 4'd8;
        cause_idx <= 4'd0;
        new_halt <= 1'b1;
        halt_pc <= last_pc;
        halt_tick <= tick_cnt;
      end else begin
        if (divcnt != 32'd0) divcnt <= divcnt - 32'd1;
        if (tick_due && !throttle && !runto_stop && !clk_steps_done && !(pend && dut_ce)) begin
          dut_ce <= 1'b1;
          divcnt <= div;
          if (state == S_STEP && !step_insn) steps_left <= steps_left - 32'd1;
        end
      end
    end

    // ---- register writes ----
    if (bw) case (addr)
      8'h00: begin
        ctl_reset <= wdata[3];
        halt_on_reset <= wdata[4];
        if (wdata[1] && running) begin               // HALT
          state <= S_HALTED; dut_ce <= 1'b0; cause <= 4'd0; cause_idx <= 4'd0; new_halt <= 1'b1;
          pend <= 1'b0; halt_pc <= last_pc; halt_tick <= tick_after;
        end else if (wdata[0] && state == S_HALTED) begin   // RUN
          state <= S_RUN; divcnt <= 32'd0; pend <= 1'b0;
        end else if (wdata[2] && state == S_HALTED) begin   // STEP
          state <= S_STEP; divcnt <= 32'd0; pend <= 1'b0;
          step_insn <= wdata[5];
          steps_left <= (step_n == 32'd0) ? 32'd1 : step_n;
        end
      end
      8'h02: div <= wdata;
      8'h03: step_n <= wdata;
      8'h08: runto[31:0] <= wdata;
      8'h09: runto[63:32] <= wdata;
      8'h0A: halt_en <= wdata[5:0];
      8'h10: wp_lo[0] <= wdata;
      8'h11: wp_hi[0] <= wdata;
      8'h12: wp_ctl[0] <= wdata[7:0];
      8'h13: wp_val[0] <= wdata;
      8'h14: wp_lo[1] <= wdata;
      8'h15: wp_hi[1] <= wdata;
      8'h16: wp_ctl[1] <= wdata[7:0];
      8'h17: wp_val[1] <= wdata;
      8'h18: begin regsel_a <= wdata[4:0]; regsel_b <= wdata[12:8]; end
      default: ;
    endcase
    if (sel && !wr && addr == 8'h01) new_halt <= 1'b0;

    if (!rst_n) begin
      state <= S_RESET;
      rst_cnt <= 5'd31;
      ctl_reset <= 1'b0;
      halt_on_reset <= halt_on_reset_in;
      dut_ce <= 1'b0;
      sample <= 1'b0;
      div <= 32'd0;
      divcnt <= 32'd0;
      step_n <= 32'd1;
      steps_left <= 32'd0;
      step_insn <= 1'b0;
      runto <= 64'd0;
      halt_en <= 6'b111111;
      cause <= 4'd9;
      cause_idx <= 4'd0;
      new_halt <= 1'b0;
      pend <= 1'b0;
      regsel_a <= 5'd10;
      regsel_b <= 5'd2;
      wp_ctl[0] <= 8'd0;
      wp_ctl[1] <= 8'd0;
      tick_cnt <= 64'd0;
      ret_cnt <= 64'd0;
      last_pc <= 32'd0;
      halt_pc <= 32'd0;
      halt_tick <= 64'd0;
    end
  end

  // ---------------- reads ----------------
  always @(posedge clk) begin
    if (addr[9:8] == 2'b01)          rdata <= shadow_r;
    else case (addr)                         // the firmware keeps a copy of everything it writes
      8'h01: rdata <= {15'd0, throttle, 3'd0, cause_idx, new_halt, cause, 2'd0, state};
      8'h04: rdata <= tick_cnt[31:0];
      8'h05: rdata <= tick_cnt[63:32];
      8'h06: rdata <= ret_cnt[31:0];
      8'h07: rdata <= ret_cnt[63:32];
      8'h0B: rdata <= halt_pc;
      8'h0C: rdata <= halt_tick[31:0];
      8'h0D: rdata <= halt_tick[63:32];
      8'h0F: rdata <= last_pc;
      default: rdata <= 32'd0;
    endcase
  end

endmodule
