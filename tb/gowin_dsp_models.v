// Combinational models of the Gowin multipliers as yosys instantiates them (no input/output registers:
// CE, CLK, RESET tied low, default parameters), for gate-level simulation; yosys' cells_xtra declares them empty.
`default_nettype none
module MULT9X9 (input [8:0] A, input [8:0] SIA, input [8:0] B, input [8:0] SIB, input ASIGN, input BSIGN,
                input ASEL, input BSEL, input CE, input CLK, input RESET, output [17:0] DOUT, output [8:0] SOA, output [8:0] SOB);
  parameter AREG = 1'b0, BREG = 1'b0, OUT_REG = 1'b0, PIPE_REG = 1'b0, ASIGN_REG = 1'b0, BSIGN_REG = 1'b0, SOA_REG = 1'b0, MULT_RESET_MODE = "SYNC";
  wire signed [9:0] a = {ASIGN & A[8], A}, b = {BSIGN & B[8], B};
  wire signed [19:0] p = a * b;
  assign DOUT = p[17:0]; assign SOA = A; assign SOB = B;
endmodule
module MULT18X18 (input [17:0] A, input [17:0] SIA, input [17:0] B, input [17:0] SIB, input ASIGN, input BSIGN,
                  input ASEL, input BSEL, input CE, input CLK, input RESET, output [35:0] DOUT, output [17:0] SOA, output [17:0] SOB);
  parameter AREG = 1'b0, BREG = 1'b0, OUT_REG = 1'b0, PIPE_REG = 1'b0, ASIGN_REG = 1'b0, BSIGN_REG = 1'b0, SOA_REG = 1'b0, MULT_RESET_MODE = "SYNC";
  wire signed [18:0] a = {ASIGN & A[17], A}, b = {BSIGN & B[17], B};
  wire signed [37:0] p = a * b;
  assign DOUT = p[35:0]; assign SOA = A; assign SOB = B;
endmodule
module MULT36X36 (input [35:0] A, input [35:0] B, input ASIGN, input BSIGN, input CE, input CLK, input RESET, output [71:0] DOUT);
  parameter AREG = 1'b0, BREG = 1'b0, OUT0_REG = 1'b0, OUT1_REG = 1'b0, PIPE_REG = 1'b0, ASIGN_REG = 1'b0, BSIGN_REG = 1'b0, MULT_RESET_MODE = "SYNC";
  wire signed [36:0] a = {ASIGN & A[35], A}, b = {BSIGN & B[35], B};
  wire signed [73:0] p = a * b;
  assign DOUT = p[71:0];
endmodule
