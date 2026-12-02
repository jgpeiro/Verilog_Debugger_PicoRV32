/*
 * cap - logic-analyzer capture: probe pipeline, lane router, storage qualifier, trigger (4 match units,
 * 4-level sequencer), ring / stream pointers.  Registers: CAP window 0x5000_0000 (see doc ch. 6).
 * SPDX-License-Identifier: MIT
 *
 * Pipeline (one sample per DUT tick, fully pipelined at the 27 MHz system clock):
 *   c0  sample = 1: the probes (576 bits) show the DUT state after the tick
 *   c1  lane data, match-unit operands and per-group change flags are selected and registered
 *   c2  match outputs, storage decision, sequencer, lane writes, pointers
 * With n enabled groups the CPU sets m = floor(NL / n) banks: sample k goes to bank k mod m at lane address
 * k div m; lane l stores group SEL[l] when PHASE[l] = k mod m.
 *
 *   0x00 CTRL    [0] ARM (W1) [1] STOP (W1) [3:2] MODE 0 single 1 roll 2 stream [5:4] STORE 0 every 1 change
 *                2 qualified (M3) 3 transfers [6] HALT_ON_TRIG [7] HALT_ON_DONE
 *   0x04 STATUS  [0] armed [1] pre full [2] triggered [3] done [4] overflow [9:8] level [31:16] fifo fill
 *   0x08 BANKS   [3:0] m      0x0C POST     0x10 WPTR (k)     0x14 TRIG_K     0x18/1C TRIG_TICK lo / hi
 *   0x20 RPTR    0x24 THRESH  0x28 PRE      0x2C GMASK [7:0] lanes compared in change mode
 *   0x40+4l LANE[l] [3:0] SEL [7:4] PHASE [8] EN
 *   0x80+0x10i M[i]: +0 CFG [2:0] lane (whose group it compares) [6:4] op (= != < > rise fall chg), +4 MASK, +8 VALUE, +C [3:0] mask hi [11:8] value hi
 *   0xC0+8L SEQ[L]: +0 [15:0] truth table [16] LAST, +4 [15:0] count
 * Trace read window 0x4000_0000: lane l at +0x1000 l, sample word a at +8 a: +0 bits 31:0, +4 bits 35:32.
 */
`default_nettype none

module cap #(
    parameter NL = 8                    // trace lanes (BSRAMs of 512 x 36)
) (
    input  wire         clk,
    input  wire         rst_n,
    input  wire         sample,
    input  wire [575:0] probes,
    // registers
    input  wire         sel,
    input  wire         wr,
    input  wire [7:2]   addr,
    input  wire [31:0]  wdata,
    output reg  [31:0]  rdata,
    // trace read window
    input  wire [15:0]  tr_addr,
    output wire [31:0]  tr_rdata,
    // to the debug control unit
    output wire         throttle,
    output reg          trig_halt,
    output wire         armed_o,
    output wire         trig_o,
    // for the testbench: the stored sample
    output reg          st_we,
    output reg  [31:0]  st_k
);
  // ---------------- configuration ----------------
  reg        armed, pre_full, trig, done, ovf;
  reg  [1:0] mode, store;
  reg        halt_on_trig, halt_on_done;
  reg  [3:0] m;
  reg [31:0] rptr, trig_k;
  reg [12:0] post, pre, thresh;                  // depths are at most 4096
  reg [35:0] trig_tick;
  reg [15:0] gmask;
  reg  [3:0] l_sel [0:NL-1];
  reg  [3:0] l_ph  [0:NL-1];
  reg        l_en  [0:NL-1];
  reg  [3:0] mu_g [0:3];
  reg  [2:0] mu_op [0:3];
  reg [35:0] mu_mask [0:3], mu_val [0:3];
  reg [15:0] tt [0:3], cnt_req [0:3];
  reg  [3:0] last;

  // ---------------- c0: the probes themselves (sample = 1: the DUT state after the tick, stable for this clock;
  // no copy of the 576 bits is kept, the lane multiplexers take them directly) ----------------
  wire        v1 = sample && rst_n;
  reg         v2;
  wire [575:0] p_q = probes;

  // ---------------- c1 ----------------
  // lane inputs: lane l takes group SEL[l] (a 16:1 multiplexer per bit, rtl/lib/gmux.v); a match unit
  // compares one of the lane inputs (8:1), so it looks at a captured group; the change flags compare each
  // lane with its previous sample (the groups of lanes 0..n-1 are the captured groups)
  reg  [35:0] ld [0:NL-1];
  reg  [35:0] mu_cur [0:3], mu_prev [0:3];
  reg  [NL-1:0] chg;
  reg         xfer1;
  reg  [35:0] tick1;
  wire [36*NL-1:0] lin;
  wire [36*4-1:0]  min;
  genvar gi;
  generate for (gi = 0; gi < NL; gi = gi + 1) begin : g_lin
    gmux16 #(36) u_lane (.d(p_q), .s(l_sel[gi]), .q(lin[36*gi +: 36]));
  end
  for (gi = 0; gi < 4; gi = gi + 1) begin : g_min
    gmux8 #(36) u_mu (.d(lin), .s(mu_g[gi][2:0]), .q(min[36*gi +: 36]));
  end endgenerate
  integer i;
  always @(posedge clk) begin
    v2 <= v1;
    if (v1) begin
      for (i = 0; i < NL; i = i + 1) begin
        ld[i] <= lin[36*i +: 36];
        chg[i] <= lin[36*i +: 36] != ld[i];
      end
      for (i = 0; i < 4; i = i + 1) mu_cur[i] <= min[36*i +: 36];
      xfer1 <= p_q[2] && p_q[4];                  // G0 mem_valid, mem_ready
      tick1 <= p_q[36 * 15 +: 36];
    end
    if (!rst_n) v2 <= 1'b0;
  end

  // ---------------- c2: match units ----------------
  // one subtractor per unit gives < and > (= and != from the equality)
  reg  [3:0] mo;
  integer j;
  reg [35:0] ma, mb;
  reg [36:0] md;
  reg        meq;
  always @* begin
    for (j = 0; j < 4; j = j + 1) begin
      ma = mu_cur[j] & mu_mask[j];
      mb = mu_val[j] & mu_mask[j];
      md = {1'b0, ma} - {1'b0, mb};
      meq = (ma == mb);
      case (mu_op[j])
        3'd0: mo[j] = meq;
        3'd1: mo[j] = !meq;
        3'd2: mo[j] = md[36];
        3'd3: mo[j] = !md[36] && !meq;
        3'd4: mo[j] = ((mu_cur[j] & ~mu_prev[j]) & mu_mask[j]) == mu_mask[j];
        3'd5: mo[j] = ((mu_prev[j] & ~mu_cur[j]) & mu_mask[j]) == mu_mask[j];
        3'd6: mo[j] = ((mu_prev[j] ^ mu_cur[j]) & mu_mask[j]) != 36'd0;
        default: mo[j] = 1'b0;
      endcase
    end
  end

  // ---------------- c2: storage, sequencer, pointers ----------------
  reg  [31:0] k;
  reg  [3:0]  bank;
  reg  [8:0]  a;
  reg  [1:0]  level;
  reg  [15:0] lcnt;
  reg  [12:0] post_cnt;
  reg         first;
  wire        active = armed && !done;
  reg         qual;
  always @* begin
    case (store)
      2'd0: qual = 1'b1;
      2'd1: qual = first || |(chg & gmask[NL-1:0]);
      2'd2: qual = mo[3];
      default: qual = xfer1;
    endcase
  end
  wire        st = active && v2 && qual;
  wire        seq_c = tt[level][mo];
  wire [15:0] fill = k[15:0] - rptr[15:0];       // the reader is never 64 K samples behind
  assign throttle = armed && mode == 2'd2 && (fill >= {3'd0, thresh});
  wire        k_hi = |k[31:13];
  wire        k_ge_pre = k_hi || (k[12:0] >= pre);
  wire        k1_ge_pre = k_hi || ({1'b0, k[12:0]} + 14'd1 >= {1'b0, pre});
  assign armed_o = armed;
  assign trig_o = trig;

  // lane memories
  wire [35:0] lq [0:NL-1];
  genvar g;
  generate for (g = 0; g < NL; g = g + 1) begin : g_lane
    (* no_rw_check *) reg [35:0] mem [0:511];
    reg [35:0] q;
    always @(posedge clk) begin
      if (st && l_en[g] && l_ph[g] == bank) mem[a] <= ld[g];
      q <= mem[tr_addr[11:3]];
    end
    assign lq[g] = q;
  end endgenerate
  reg [3:0] rl;
  reg       rhi;
  always @(posedge clk) begin rl <= tr_addr[15:12]; rhi <= tr_addr[2]; end
  wire [35:0] lsel = (rl < NL) ? lq[rl] : 36'd0;
  assign tr_rdata = rhi ? {28'd0, lsel[35:32]} : lsel[31:0];

  wire bw = sel && wr;
  integer jp;
  always @(posedge clk) begin
    trig_halt <= 1'b0;
    st_we <= st;
    st_k <= k;
    if (v2) for (jp = 0; jp < 4; jp = jp + 1) mu_prev[jp] <= mu_cur[jp];
    if (st) begin
      first <= 1'b0;
      k <= k + 32'd1;
      if (bank + 4'd1 >= m) begin bank <= 4'd0; a <= a + 9'd1; end
      else bank <= bank + 4'd1;
      if (k1_ge_pre) pre_full <= 1'b1;
      if (mode == 2'd2 && fill >= {3'd0, m, 9'd0}) ovf <= 1'b1;
      if (mode == 2'd0) begin
        if (!trig && k_ge_pre) begin
          if (seq_c) begin
            if (lcnt + 16'd1 >= cnt_req[level]) begin
              lcnt <= 16'd0;
              if (last[level] || level == 2'd3) begin
                trig <= 1'b1;
                trig_k <= k;
                trig_tick <= tick1;
                if (halt_on_trig) trig_halt <= 1'b1;
                if (post == 13'd0) begin done <= 1'b1; if (halt_on_done) trig_halt <= 1'b1; end
              end else level <= level + 2'd1;
            end else lcnt <= lcnt + 16'd1;
          end
        end else if (trig) begin
          post_cnt <= post_cnt + 13'd1;
          if (post_cnt + 13'd1 >= post) begin done <= 1'b1; if (halt_on_done) trig_halt <= 1'b1; end
        end
      end
    end

    if (bw) case (addr)
      6'h00: begin
        if (wdata[0]) begin
          armed <= 1'b1; done <= 1'b0; trig <= 1'b0; pre_full <= 1'b0; ovf <= 1'b0; first <= 1'b1;
          k <= 32'd0; bank <= 4'd0; a <= 9'd0; level <= 2'd0; lcnt <= 16'd0; post_cnt <= 13'd0; rptr <= 32'd0;
        end
        if (wdata[1]) armed <= 1'b0;
        mode <= wdata[3:2];
        store <= wdata[5:4];
        halt_on_trig <= wdata[6];
        halt_on_done <= wdata[7];
      end
      6'h02: m <= wdata[3:0];
      6'h03: post <= wdata[12:0];
      6'h08: rptr <= wdata;
      6'h09: thresh <= wdata[12:0];
      6'h0A: pre <= wdata[12:0];
      6'h0B: gmask <= wdata[15:0];
      default: begin
        if (addr[7:6] == 2'b01) begin                        // 0x40..0x7F lanes
          for (j = 0; j < NL; j = j + 1)
            if (addr[5:2] == j) begin l_sel[j] <= wdata[3:0]; l_ph[j] <= wdata[7:4]; l_en[j] <= wdata[8]; end
        end else if (addr[7:6] == 2'b10) begin               // 0x80..0xBF match units
          case (addr[3:2])
            2'd0: begin mu_g[addr[5:4]] <= wdata[3:0]; mu_op[addr[5:4]] <= wdata[6:4]; end
            2'd1: mu_mask[addr[5:4]][31:0] <= wdata;
            2'd2: mu_val[addr[5:4]][31:0] <= wdata;
            default: begin mu_mask[addr[5:4]][35:32] <= wdata[3:0]; mu_val[addr[5:4]][35:32] <= wdata[11:8]; end
          endcase
        end else if (addr[7:5] == 3'b110) begin              // 0xC0..0xDF sequencer
          if (!addr[2]) begin tt[addr[4:3]] <= wdata[15:0]; last[addr[4:3]] <= wdata[16]; end
          else cnt_req[addr[4:3]] <= wdata[15:0];
        end
      end
    endcase

    if (!rst_n) begin
      armed <= 1'b0; done <= 1'b0; trig <= 1'b0; pre_full <= 1'b0; ovf <= 1'b0; first <= 1'b1;
      mode <= 2'd0; store <= 2'd0; halt_on_trig <= 1'b0; halt_on_done <= 1'b0;
      m <= 4'd1; post <= 13'd0; pre <= 13'd0; rptr <= 32'd0; thresh <= 13'd448; gmask <= 16'hFFFF;
      k <= 32'd0; bank <= 4'd0; a <= 9'd0; level <= 2'd0; lcnt <= 16'd0; post_cnt <= 13'd0;
      trig_k <= 32'd0; trig_tick <= 36'd0; last <= 4'd0;
      for (j = 0; j < NL; j = j + 1) begin l_sel[j] <= 4'd0; l_ph[j] <= 4'd0; l_en[j] <= 1'b0; end
      for (j = 0; j < 4; j = j + 1) begin
        mu_g[j] <= 4'd0; mu_op[j] <= 3'd7; mu_mask[j] <= 36'd0; mu_val[j] <= 36'd0; tt[j] <= 16'd0; cnt_req[j] <= 16'd1;
      end
    end
  end

  // ---------------- reads (the configuration registers are write-only: the firmware keeps a copy) ----------------
  always @(posedge clk) begin
    case (addr)
      6'h01: rdata <= {fill, 6'd0, level, 3'd0, ovf, done, trig, pre_full, armed};
      6'h04: rdata <= k;
      6'h05: rdata <= trig_k;
      6'h06: rdata <= trig_tick[31:0];
      6'h07: rdata <= {28'd0, trig_tick[35:32]};
      default: rdata <= 32'd0;
    endcase
  end

endmodule
