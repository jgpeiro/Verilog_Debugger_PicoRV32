/*
 * keys - three active-low keys: two-flop synchroniser and a debouncer (a level is taken when it has been
 * stable for DEB clocks). pressed[i] = 1 while key i is down. S1 shares its ball with the SOM's reset
 * supervisor, so s1_ok is set only after S1 has been seen released once.   SPDX-License-Identifier: MIT
 */
`default_nettype none
module keys #(parameter DEB = 135000) (
    input  wire       clk,
    input  wire       rst_n,
    input  wire [2:0] pin_n,
    output reg  [2:0] pressed,
    output reg        s1_ok
);
  reg [2:0] s0, s1;
  always @(posedge clk) begin s0 <= ~pin_n; s1 <= s0; end
  genvar i;
  generate for (i = 0; i < 3; i = i + 1) begin : g_k
    reg [18:0] cnt;
    always @(posedge clk) begin
      if (s1[i] == pressed[i]) cnt <= 19'd0;
      else if (cnt == DEB - 1) begin cnt <= 19'd0; pressed[i] <= s1[i]; end
      else cnt <= cnt + 19'd1;
      if (!rst_n) begin cnt <= 19'd0; pressed[i] <= 1'b0; end
    end
  end endgenerate
  always @(posedge clk) begin
    if (!pressed[0]) s1_ok <= 1'b1;
    if (!rst_n) s1_ok <= 1'b0;
  end
endmodule
