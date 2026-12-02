// Behavioural models of the Gowin BSRAM primitives used by the yosys netlist (SP, SDPX9B, DPX9B),
// for gate-level simulation: yosys' own cells_sim.v declares them as empty boxes.
// Semantics from UG285 (Gowin BSRAM & SSRAM user guide), INIT_RAM layout as yosys' brams_map.v writes it:
//   the block is a linear bit array (16384 bits, 18432 for the X9 types), INIT_RAM_nn = bits [nn*R +: R]
//   (R = 256, 288 for X9); a word of width W at index k = bits [k*W +: W]; index = AD[13:log2(W)];
//   for 16/18 and 32/36 bit writes AD[1:0] / AD[3:0] are the byte enables.
// `define BSRAM_NOHOLD: a read port with CE = 0 does not hold its output (it becomes random), the
// behaviour the apicula hardware tests report for the narrow modes on GW1N/GW2A (apicula #649).
`default_nettype none


`define BS_INIT_ROWS \
parameter [287:0] INIT_RAM_00 = 0, INIT_RAM_01 = 0, INIT_RAM_02 = 0, INIT_RAM_03 = 0, INIT_RAM_04 = 0, INIT_RAM_05 = 0, INIT_RAM_06 = 0, INIT_RAM_07 = 0, \
 INIT_RAM_08 = 0, INIT_RAM_09 = 0, INIT_RAM_0A = 0, INIT_RAM_0B = 0, INIT_RAM_0C = 0, INIT_RAM_0D = 0, INIT_RAM_0E = 0, INIT_RAM_0F = 0, \
 INIT_RAM_10 = 0, INIT_RAM_11 = 0, INIT_RAM_12 = 0, INIT_RAM_13 = 0, INIT_RAM_14 = 0, INIT_RAM_15 = 0, INIT_RAM_16 = 0, INIT_RAM_17 = 0, \
 INIT_RAM_18 = 0, INIT_RAM_19 = 0, INIT_RAM_1A = 0, INIT_RAM_1B = 0, INIT_RAM_1C = 0, INIT_RAM_1D = 0, INIT_RAM_1E = 0, INIT_RAM_1F = 0, \
 INIT_RAM_20 = 0, INIT_RAM_21 = 0, INIT_RAM_22 = 0, INIT_RAM_23 = 0, INIT_RAM_24 = 0, INIT_RAM_25 = 0, INIT_RAM_26 = 0, INIT_RAM_27 = 0, \
 INIT_RAM_28 = 0, INIT_RAM_29 = 0, INIT_RAM_2A = 0, INIT_RAM_2B = 0, INIT_RAM_2C = 0, INIT_RAM_2D = 0, INIT_RAM_2E = 0, INIT_RAM_2F = 0, \
 INIT_RAM_30 = 0, INIT_RAM_31 = 0, INIT_RAM_32 = 0, INIT_RAM_33 = 0, INIT_RAM_34 = 0, INIT_RAM_35 = 0, INIT_RAM_36 = 0, INIT_RAM_37 = 0, \
 INIT_RAM_38 = 0, INIT_RAM_39 = 0, INIT_RAM_3A = 0, INIT_RAM_3B = 0, INIT_RAM_3C = 0, INIT_RAM_3D = 0, INIT_RAM_3E = 0, INIT_RAM_3F = 0;

`define BS_INIT_LOAD(R) \
  initial begin : init_load \
    integer i; \
    reg [287:0] rows [0:63]; \
    rows[ 0]=INIT_RAM_00; rows[ 1]=INIT_RAM_01; rows[ 2]=INIT_RAM_02; rows[ 3]=INIT_RAM_03; rows[ 4]=INIT_RAM_04; rows[ 5]=INIT_RAM_05; rows[ 6]=INIT_RAM_06; rows[ 7]=INIT_RAM_07; \
    rows[ 8]=INIT_RAM_08; rows[ 9]=INIT_RAM_09; rows[10]=INIT_RAM_0A; rows[11]=INIT_RAM_0B; rows[12]=INIT_RAM_0C; rows[13]=INIT_RAM_0D; rows[14]=INIT_RAM_0E; rows[15]=INIT_RAM_0F; \
    rows[16]=INIT_RAM_10; rows[17]=INIT_RAM_11; rows[18]=INIT_RAM_12; rows[19]=INIT_RAM_13; rows[20]=INIT_RAM_14; rows[21]=INIT_RAM_15; rows[22]=INIT_RAM_16; rows[23]=INIT_RAM_17; \
    rows[24]=INIT_RAM_18; rows[25]=INIT_RAM_19; rows[26]=INIT_RAM_1A; rows[27]=INIT_RAM_1B; rows[28]=INIT_RAM_1C; rows[29]=INIT_RAM_1D; rows[30]=INIT_RAM_1E; rows[31]=INIT_RAM_1F; \
    rows[32]=INIT_RAM_20; rows[33]=INIT_RAM_21; rows[34]=INIT_RAM_22; rows[35]=INIT_RAM_23; rows[36]=INIT_RAM_24; rows[37]=INIT_RAM_25; rows[38]=INIT_RAM_26; rows[39]=INIT_RAM_27; \
    rows[40]=INIT_RAM_28; rows[41]=INIT_RAM_29; rows[42]=INIT_RAM_2A; rows[43]=INIT_RAM_2B; rows[44]=INIT_RAM_2C; rows[45]=INIT_RAM_2D; rows[46]=INIT_RAM_2E; rows[47]=INIT_RAM_2F; \
    rows[48]=INIT_RAM_30; rows[49]=INIT_RAM_31; rows[50]=INIT_RAM_32; rows[51]=INIT_RAM_33; rows[52]=INIT_RAM_34; rows[53]=INIT_RAM_35; rows[54]=INIT_RAM_36; rows[55]=INIT_RAM_37; \
    rows[56]=INIT_RAM_38; rows[57]=INIT_RAM_39; rows[58]=INIT_RAM_3A; rows[59]=INIT_RAM_3B; rows[60]=INIT_RAM_3C; rows[61]=INIT_RAM_3D; rows[62]=INIT_RAM_3E; rows[63]=INIT_RAM_3F; \
    for (i = 0; i < 64 * (R); i = i + 1) mem[i] = rows[i / (R)][i % (R)]; \
  end

`define BS_LG(w) (((w) >= 32) ? 5 : ((w) >= 16) ? 4 : ((w) >= 8) ? 3 : ((w) >= 4) ? 2 : ((w) >= 2) ? 1 : 0)

// one port: read (with WRITE_MODE behaviour) and optional write on the shared bit array
`define BS_PORT(CLK_, CE_, WRE_, AD_, DI_, DO_, OCE_, RST_, BLKSEL_, W_, WM_, RM_, BSEL_, DOREG_, DOPIPE_) \
  always @(posedge CLK_) begin : port_``DOREG_ \
    integer b, base, n; \
    reg [35:0] old; \
    if (RST_) begin DOREG_ <= 0; DOPIPE_ <= 0; end \
    else begin \
      if (OCE_) DOPIPE_ <= DOREG_; \
      if (CE_ && BLKSEL_ == BSEL_) begin \
        n = AD_ >> `BS_LG(W_); base = n * (W_); \
        for (b = 0; b < 36; b = b + 1) old[b] = (b < (W_)) ? mem[base + b] : 1'b0; \
        if (WRE_) begin \
          for (b = 0; b < (W_); b = b + 1) \
            if ((W_) < 16 || AD_[(b / ((W_) >= 32 ? ((W_) / 4) : ((W_) / 2)))]) mem[base + b] = DI_[b]; \
          if ((WM_) == 1) DOREG_ <= DI_; else if ((WM_) == 2) DOREG_ <= old; \
        end else DOREG_ <= old; \
      end else if (NOHOLD) DOREG_ <= {$random, $random}; \
    end \
  end

module SP (DO, DI, BLKSEL, AD, WRE, CLK, CE, OCE, RESET);
  parameter READ_MODE = 1'b0;
  parameter WRITE_MODE = 2'b00;
  parameter BIT_WIDTH = 32;
  parameter BLK_SEL = 3'b000;
  parameter RESET_MODE = "SYNC";
  `BS_INIT_ROWS
  output [31:0] DO; input [31:0] DI; input [2:0] BLKSEL; input [13:0] AD; input WRE, CLK, CE, OCE, RESET;
`ifdef BSRAM_NOHOLD
  localparam NOHOLD = 1;
`else
  localparam NOHOLD = 0;
`endif
  reg mem [0:16383];
  `BS_INIT_LOAD(256)
  reg [35:0] q, qp;
  `BS_PORT(CLK, CE, WRE, AD, DI, q, OCE, RESET, BLKSEL, BIT_WIDTH, WRITE_MODE, READ_MODE, BLK_SEL, q, qp)
  assign DO = READ_MODE ? qp[31:0] : q[31:0];
endmodule

module SDPX9B (DO, DI, BLKSELA, BLKSELB, ADA, ADB, CLKA, CLKB, CEA, CEB, OCE, RESETA, RESETB);
  parameter READ_MODE = 1'b0;
  parameter BIT_WIDTH_0 = 36;
  parameter BIT_WIDTH_1 = 36;
  parameter BLK_SEL_0 = 3'b000;
  parameter BLK_SEL_1 = 3'b000;
  parameter RESET_MODE = "SYNC";
  `BS_INIT_ROWS
  output [35:0] DO; input [35:0] DI; input [2:0] BLKSELA, BLKSELB; input [13:0] ADA, ADB;
  input CLKA, CLKB, CEA, CEB, OCE, RESETA, RESETB;
`ifdef BSRAM_NOHOLD
  localparam NOHOLD = 1;
`else
  localparam NOHOLD = 0;
`endif
  reg mem [0:18431];
  `BS_INIT_LOAD(288)
  reg [35:0] qa, qap, qb, qbp;
  wire [35:0] zero36 = 36'd0;
  // port A writes only (CEA is the write enable), port B reads
  `BS_PORT(CLKA, CEA, 1'b1, ADA, DI, qa, 1'b0, RESETA, BLKSELA, BIT_WIDTH_0, 0, 0, BLK_SEL_0, qa, qap)
  `BS_PORT(CLKB, CEB, 1'b0, ADB, zero36, qb, OCE, RESETB, BLKSELB, BIT_WIDTH_1, 0, READ_MODE, BLK_SEL_1, qb, qbp)
  assign DO = READ_MODE ? qbp : qb;
endmodule

module DPX9B (DOA, DOB, DIA, DIB, BLKSELA, BLKSELB, ADA, ADB, WREA, WREB, CLKA, CLKB, CEA, CEB, OCEA, OCEB, RESETA, RESETB);
  parameter READ_MODE0 = 1'b0;
  parameter READ_MODE1 = 1'b0;
  parameter WRITE_MODE0 = 2'b00;
  parameter WRITE_MODE1 = 2'b00;
  parameter BIT_WIDTH_0 = 18;
  parameter BIT_WIDTH_1 = 18;
  parameter BLK_SEL_0 = 3'b000;
  parameter BLK_SEL_1 = 3'b000;
  parameter RESET_MODE = "SYNC";
  `BS_INIT_ROWS
  output [17:0] DOA, DOB; input [17:0] DIA, DIB; input [2:0] BLKSELA, BLKSELB; input [13:0] ADA, ADB;
  input WREA, WREB, CLKA, CLKB, CEA, CEB, OCEA, OCEB, RESETA, RESETB;
`ifdef BSRAM_NOHOLD
  localparam NOHOLD = 1;
`else
  localparam NOHOLD = 0;
`endif
  reg mem [0:18431];
  `BS_INIT_LOAD(288)
  reg [35:0] qa, qap, qb, qbp;
  wire [35:0] dia = {18'd0, DIA}, dib = {18'd0, DIB};
  `BS_PORT(CLKA, CEA, WREA, ADA, dia, qa, OCEA, RESETA, BLKSELA, BIT_WIDTH_0, WRITE_MODE0, READ_MODE0, BLK_SEL_0, qa, qap)
  `BS_PORT(CLKB, CEB, WREB, ADB, dib, qb, OCEB, RESETB, BLKSELB, BIT_WIDTH_1, WRITE_MODE1, READ_MODE1, BLK_SEL_1, qb, qbp)
  assign DOA = READ_MODE0 ? qap[17:0] : qa[17:0];
  assign DOB = READ_MODE1 ? qbp[17:0] : qb[17:0];
endmodule
