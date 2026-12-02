/*
 * gmux.v - wide multiplexers built from Gowin LUT4 + MUX2_LUT5..7 primitives for synthesis (8 LUTs per bit
 * for 16:1, 4 per bit for 8:1). Yosys maps the same multiplexers described in plain Verilog to about twice
 * as many LUTs. Simulation uses the behavioural description.   SPDX-License-Identifier: MIT
 *
 * d holds the inputs side by side: input k is d[k*W +: W].
 */
`default_nettype none

module gmux16 #(parameter W = 36) (
    input  wire [16*W-1:0] d,
    input  wire [3:0]      s,
    output wire [W-1:0]    q
);
`ifdef SYNTHESIS
  genvar b, k;
  generate for (b = 0; b < W; b = b + 1) begin : g_bit
    wire [7:0] l;
    wire [3:0] m5;
    wire [1:0] m6;
    for (k = 0; k < 8; k = k + 1) begin : g_lut
      LUT4 #(.INIT(16'hCACA)) u (.F(l[k]), .I0(d[(2*k)*W+b]), .I1(d[(2*k+1)*W+b]), .I2(s[0]), .I3(1'b0));
    end
    for (k = 0; k < 4; k = k + 1) begin : g_m5
      MUX2_LUT5 u (.O(m5[k]), .I0(l[2*k]), .I1(l[2*k+1]), .S0(s[1]));
    end
    for (k = 0; k < 2; k = k + 1) begin : g_m6
      MUX2_LUT6 u (.O(m6[k]), .I0(m5[2*k]), .I1(m5[2*k+1]), .S0(s[2]));
    end
    MUX2_LUT7 u7 (.O(q[b]), .I0(m6[0]), .I1(m6[1]), .S0(s[3]));
  end endgenerate
`else
  assign q = d[W*s +: W];
`endif
endmodule

module gmux8 #(parameter W = 36) (
    input  wire [8*W-1:0] d,
    input  wire [2:0]     s,
    output wire [W-1:0]   q
);
`ifdef SYNTHESIS
  genvar b, k;
  generate for (b = 0; b < W; b = b + 1) begin : g_bit
    wire [3:0] l;
    wire [1:0] m5;
    for (k = 0; k < 4; k = k + 1) begin : g_lut
      LUT4 #(.INIT(16'hCACA)) u (.F(l[k]), .I0(d[(2*k)*W+b]), .I1(d[(2*k+1)*W+b]), .I2(s[0]), .I3(1'b0));
    end
    for (k = 0; k < 2; k = k + 1) begin : g_m5
      MUX2_LUT5 u (.O(m5[k]), .I0(l[2*k]), .I1(l[2*k+1]), .S0(s[1]));
    end
    MUX2_LUT6 u6 (.O(q[b]), .I0(m5[0]), .I1(m5[1]), .S0(s[2]));
  end endgenerate
`else
  assign q = d[W*s +: W];
`endif
endmodule
