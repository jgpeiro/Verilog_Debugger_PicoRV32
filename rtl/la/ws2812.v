/*
 * ws2812 - one WS2812B LED: a write sends 24 bits {G, R, B}, MSB first, 1.26 us per bit at 27 MHz
 * (T0H 0.41 us, T1H 0.80 us), then holds the line low for the reset time.   SPDX-License-Identifier: MIT
 */
`default_nettype none
module ws2812 (
    input  wire        clk,
    input  wire        rst_n,
    input  wire        we,
    input  wire [23:0] grb,
    output reg         dout
);
  localparam T = 34, T0 = 11, T1 = 22, RESET = 2000;
  reg [23:0] sh;
  reg [4:0]  n;
  reg [11:0] c;
  reg        busy, pend;
  reg [23:0] next;
  always @(posedge clk) begin
    if (we) begin next <= grb; pend <= 1'b1; end
    if (!busy) begin
      dout <= 1'b0;
      if (c != 12'd0) c <= c - 12'd1;
      else if (pend) begin busy <= 1'b1; pend <= 1'b0; sh <= next; n <= 5'd23; c <= 12'd0; end
    end else begin
      dout <= (c < (sh[23] ? T1 : T0));
      if (c == T - 1) begin
        c <= 12'd0;
        sh <= {sh[22:0], 1'b0};
        if (n == 5'd0) begin busy <= 1'b0; c <= RESET; end
        else n <= n - 5'd1;
      end else c <= c + 12'd1;
    end
    if (!rst_n) begin busy <= 1'b0; pend <= 1'b0; dout <= 1'b0; c <= 12'd0; end
  end
endmodule
