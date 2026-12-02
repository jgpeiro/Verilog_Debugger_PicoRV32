/*
 * host_uart - UART to the BL702 bridge with LUT-RAM FIFOs: 256-byte receive, 64-byte transmit, 128-byte DUT console and the 256-byte
 * console FIFO that receives every byte the DUT writes to its UART.   SPDX-License-Identifier: MIT
 *   +0x00 DATA    read: [7:0] received byte, [8] valid (the read pops it); write: [7:0] into the TX FIFO
 *   +0x04 STATUS  [11:0] bytes in the RX FIFO, [27:16] free bytes in the TX FIFO (255 max), [28] RX overflow (W1C)
 *   +0x08 BAUD    [15:0] bit time in clk_sys clocks (reset 234: 115 200 baud at 27 MHz)
 *   +0x0C CONS    [7:0] DUT byte, [8] valid (the read pops it), [9] overflow (cleared by the read)
 * Read data is valid in the clock after the access.
 */
`default_nettype none

module host_uart (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        rx,
    output reg         tx,
    input  wire        sel,
    input  wire        wr,
    input  wire [3:2]  addr,
    input  wire [31:0] wdata,
    output reg  [31:0] rdata,
    input  wire        cons_we,
    input  wire [7:0]  cons_data,
    output wire        activity
);
  reg [15:0] baud /*verilator public_flat_rd*/;

  // ---------------- receiver ----------------
  reg [2:0]  rxs;
  always @(posedge clk) rxs <= {rxs[1:0], rx};
  wire       rxd = rxs[2];
  reg [15:0] rcnt;
  reg [3:0]  rbit;
  reg [7:0]  rsh;
  reg        rbusy;
  reg        rx_push;
  reg [7:0]  rx_byte;
  always @(posedge clk) begin
    rx_push <= 1'b0;
    if (!rbusy) begin
      if (!rxd) begin rbusy <= 1'b1; rcnt <= {1'b0, baud[15:1]}; rbit <= 4'd0; end   // half a bit to the middle
    end else if (rcnt != 16'd0) rcnt <= rcnt - 16'd1;
    else begin
      rcnt <= baud - 16'd1;
      rbit <= rbit + 4'd1;
      if (rbit == 4'd0) begin if (rxd) rbusy <= 1'b0; end                         // false start
      else if (rbit <= 4'd8) rsh <= {rxd, rsh[7:1]};
      else begin rbusy <= 1'b0; if (rxd) begin rx_push <= 1'b1; rx_byte <= rsh; end end
    end
    if (!rst_n) rbusy <= 1'b0;
  end

  // ---------------- RX FIFO ----------------
  (* ram_style = "distributed" *) reg [7:0] rxm [0:255];
  reg [7:0]  rwp, rrp;
  wire [7:0] rx_q = rxm[rrp];
  reg        rx_ovf;
  wire [7:0]  rx_n = rwp - rrp;
  wire [11:0] rx_cnt = {4'd0, rx_n};
  wire        rx_full = (rwp + 8'd1) == rrp;
  always @(posedge clk) if (rx_push && !rx_full) rxm[rwp] <= rx_byte;

  // ---------------- TX FIFO + transmitter ----------------
  (* ram_style = "distributed" *) reg [7:0] txm [0:63];
  reg [5:0]  twp, trp;
  wire [7:0] tx_q = txm[trp];
  wire [11:0] tx_free = 12'd63 - {6'd0, twp - trp};
  wire        tx_push = sel && wr && addr == 2'd0 && tx_free != 12'd0;
  always @(posedge clk) if (tx_push) txm[twp] <= wdata[7:0];
  reg [15:0] tcnt;
  reg [3:0]  tbit;
  reg [9:0]  tsh;
  reg [1:0]  tst;                                    // 0 idle, 1 fetch, 2 shift
  always @(posedge clk) begin
    case (tst)
      2'd0: if (twp != trp) tst <= 2'd1;
      2'd1: begin tsh <= {1'b1, tx_q, 1'b0}; trp <= trp + 6'd1; tbit <= 4'd10; tcnt <= baud - 16'd1; tst <= 2'd2; end
      default: begin
        if (tcnt != 16'd0) tcnt <= tcnt - 16'd1;
        else begin
          tcnt <= baud - 16'd1;
          tsh <= {1'b1, tsh[9:1]};
          tbit <= tbit - 4'd1;
          if (tbit == 4'd1) tst <= 2'd0;
        end
      end
    endcase
    tx <= (tst == 2'd2) ? tsh[0] : 1'b1;
    if (!rst_n) begin tst <= 2'd0; trp <= 6'd0; tx <= 1'b1; end
  end

  // ---------------- console FIFO (LUT RAM) ----------------
  (* ram_style = "distributed" *) reg [7:0] cm [0:127];
  reg [6:0] cwp, crp;
  reg       c_ovf;
  wire      c_full = (cwp + 7'd1) == crp;
  always @(posedge clk) if (cons_we && !c_full) cm[cwp] <= cons_data;

  // ---------------- registers ----------------
  wire rd = sel && !wr;
  always @(posedge clk) begin
    if (rx_push && !rx_full) rwp <= rwp + 8'd1;
    if (rx_push && rx_full) rx_ovf <= 1'b1;
    if (tx_push) twp <= twp + 6'd1;
    if (cons_we) begin if (!c_full) cwp <= cwp + 7'd1; else c_ovf <= 1'b1; end
    case (addr)
      2'd0: rdata <= {23'd0, rx_cnt != 12'd0, rx_q};
      2'd1: rdata <= {3'd0, rx_ovf, tx_free, 4'd0, rx_cnt};
      2'd2: rdata <= {16'd0, baud};
      default: rdata <= {22'd0, c_ovf, cwp != crp, cm[crp]};
    endcase
    if (rd && addr == 2'd0 && rx_cnt != 12'd0) rrp <= rrp + 8'd1;
    if (rd && addr == 2'd3) begin if (cwp != crp) crp <= crp + 7'd1; c_ovf <= 1'b0; end
    if (sel && wr && addr == 2'd1 && wdata[28]) rx_ovf <= 1'b0;
    if (sel && wr && addr == 2'd2) baud <= wdata[15:0];
    if (!rst_n) begin
      rwp <= 8'd0; rrp <= 8'd0; twp <= 6'd0; cwp <= 7'd0; crp <= 7'd0;
      rx_ovf <= 1'b0; c_ovf <= 1'b0; baud <= 16'd234;
    end
  end
  assign activity = rbusy || tst != 2'd0;
endmodule
