// Lockstep bench for the generated DUT core: picorv32_dbg with a random clock enable next to the upstream
// picorv32 whose clock only toggles on enabled edges. Each core has its own copy of a memory model with
// deterministic wait states and a periodic interrupt; the C++ side compares the cores after every tick.
`default_nettype none
module tb_lockstep (
    input  wire        clk,
    input  wire        clk_ref,          // = clk gated by ce (driven by the C++ bench)
    input  wire        ce,
    input  wire        resetn,
    output wire        a_valid, b_valid,
    output wire [31:0] a_addr, b_addr, a_wdata, b_wdata,
    output wire [3:0]  a_wstrb, b_wstrb,
    output wire        a_rvfi_valid, b_rvfi_valid,
    output wire [31:0] a_rvfi_insn, b_rvfi_insn, a_rvfi_pc, b_rvfi_pc, a_rvfi_rd_wdata, b_rvfi_rd_wdata,
    output wire [4:0]  a_rvfi_rd, b_rvfi_rd,
    output wire        a_trap, b_trap,
    output wire        uart_we,
    output wire [7:0]  uart_byte
);
  wire a_ready, b_ready, a_instr, b_instr;
  wire [31:0] a_rdata, b_rdata, a_irq, b_irq;
  picorv32_dbg #(.ENABLE_COUNTERS(0), .BARREL_SHIFTER(0), .COMPRESSED_ISA(0), .ENABLE_REGS_DUALPORT(0), .ENABLE_FAST_MUL(1), .ENABLE_DIV(0),
                 .ENABLE_IRQ(1), .ENABLE_IRQ_TIMER(0), .CATCH_MISALIGN(1), .CATCH_ILLINSN(1),
                 .PROGADDR_RESET(0), .PROGADDR_IRQ(32'h10), .STACKADDR(32'h2000)) u_a (
      .ce(ce), .clk(clk), .resetn(resetn), .trap(a_trap), .mem_valid(a_valid), .mem_instr(a_instr), .mem_ready(a_ready),
      .mem_addr(a_addr), .mem_wdata(a_wdata), .mem_wstrb(a_wstrb), .mem_rdata(a_rdata),
      .pcpi_wr(1'b0), .pcpi_rd(32'd0), .pcpi_wait(1'b0), .pcpi_ready(1'b0), .irq(a_irq),
      .rvfi_valid(a_rvfi_valid), .rvfi_insn(a_rvfi_insn), .rvfi_pc_wdata(a_rvfi_pc), .rvfi_rd_addr(a_rvfi_rd),
      .rvfi_rd_wdata(a_rvfi_rd_wdata));
  picorv32 #(.ENABLE_COUNTERS(0), .BARREL_SHIFTER(0), .COMPRESSED_ISA(0), .ENABLE_REGS_DUALPORT(0), .ENABLE_FAST_MUL(1), .ENABLE_DIV(0),
             .ENABLE_IRQ(1), .ENABLE_IRQ_TIMER(0), .CATCH_MISALIGN(1), .CATCH_ILLINSN(1),
             .PROGADDR_RESET(0), .PROGADDR_IRQ(32'h10), .STACKADDR(32'h2000)) u_b (
      .clk(clk_ref), .resetn(resetn), .trap(b_trap), .mem_valid(b_valid), .mem_instr(b_instr), .mem_ready(b_ready),
      .mem_addr(b_addr), .mem_wdata(b_wdata), .mem_wstrb(b_wstrb), .mem_rdata(b_rdata),
      .pcpi_wr(1'b0), .pcpi_rd(32'd0), .pcpi_wait(1'b0), .pcpi_ready(1'b0), .irq(b_irq),
      .rvfi_valid(b_rvfi_valid), .rvfi_insn(b_rvfi_insn), .rvfi_pc_wdata(b_rvfi_pc), .rvfi_rd_addr(b_rvfi_rd),
      .rvfi_rd_wdata(b_rvfi_rd_wdata));
  tb_mem m_a (.clk(clk), .en(ce), .valid(a_valid), .addr(a_addr), .wdata(a_wdata), .wstrb(a_wstrb), .ready(a_ready),
              .rdata(a_rdata), .irq(a_irq), .uart_we(uart_we), .uart_byte(uart_byte));
  tb_mem m_b (.clk(clk_ref), .en(1'b1), .valid(b_valid), .addr(b_addr), .wdata(b_wdata), .wstrb(b_wstrb), .ready(b_ready),
              .rdata(b_rdata), .irq(b_irq), .uart_we(), .uart_byte());
endmodule

// 8 KB RAM with 0..3 wait states from an LFSR, a fake UART (never busy) and an interrupt every 4000 clocks
module tb_mem (input wire clk, input wire en, input wire valid, input wire [31:0] addr, input wire [31:0] wdata,
               input wire [3:0] wstrb, output reg ready, output reg [31:0] rdata, output wire [31:0] irq,
               output wire uart_we, output wire [7:0] uart_byte);
  reg [31:0] mem [0:2047];
  reg [15:0] lfsr = 16'hACE1;
  reg [1:0]  wait_n = 0;
  reg [11:0] icnt = 0;
  reg        ipend = 0;
  initial $readmemh("../rtl/dut/init_dut_ram.hex", mem, 0, 1023);
  assign irq = {27'd0, ipend, 4'd0};
  wire acc = valid && !ready;
  assign uart_we = en && acc && wait_n == 0 && addr[31:28] == 4'd1 && !addr[2] && |wstrb;
  assign uart_byte = wdata[7:0];
  always @(posedge clk) if (en) begin
    lfsr <= {lfsr[14:0], lfsr[15] ^ lfsr[13] ^ lfsr[12] ^ lfsr[10]};
    icnt <= icnt + 12'd1;
    if (icnt == 12'd3999) ipend <= 1'b1;
    ready <= 1'b0;
    if (acc) begin
      if (wait_n != 0) wait_n <= wait_n - 2'd1;
      else begin
        ready <= 1'b1;
        wait_n <= lfsr[1:0];
        rdata <= (addr[31:28] == 4'd0) ? mem[addr[12:2]] : 32'd0;
        if (addr[31:28] == 4'd0) begin
          if (wstrb[0]) mem[addr[12:2]][7:0] <= wdata[7:0];
          if (wstrb[1]) mem[addr[12:2]][15:8] <= wdata[15:8];
          if (wstrb[2]) mem[addr[12:2]][23:16] <= wdata[23:16];
          if (wstrb[3]) mem[addr[12:2]][31:24] <= wdata[31:24];
        end
        if (addr == 32'h2000000C && |wstrb) ipend <= 1'b0;
      end
    end
  end
endmodule
