/*
 * dut_top - the design under test: PicoRV32 (RV32IMC, IRQ) + 8 KB RAM + UART + timer + GPIO
 * SPDX-License-Identifier: MIT
 *
 * Every flip-flop and every memory write of the DUT is enabled by `ce` (dut_ce from the debug control
 * unit): one clk_sys edge with ce = 1 is one DUT clock, a "tick". Between ticks the DUT holds its state.
 *
 *   0x0000_0000  RAM 8 KB (2048 x 32 in four byte lanes; port B belongs to the debugger)
 *   0x1000_0000  UART  +0 DATA (w: send, the bus waits while busy; r: [0] BUSY)  +4 DIV (bit time in ticks)
 *   0x2000_0000  timer +0 COUNT  +4 PERIOD  +8 CTRL [0] EN [1] IRQ_EN  +C STATUS [0] PENDING (W1C) -> irq[4]
 *   0x3000_0000  GPIO  +0 OUT [3:0]  +4 IN [2:0]
 * Every access takes one wait state (mem_ready one tick after mem_valid).
 */
`default_nettype none

module dut_top (
    input  wire         clk,
    input  wire         ce,
    input  wire         resetn,
    // RAM port B (debugger), independent of ce
    input  wire         pb_en,
    input  wire [10:0]  pb_addr,
    input  wire [3:0]   pb_we,
    input  wire [31:0]  pb_wdata,
    output wire [31:0]  pb_rdata,
    // pins
    input  wire [2:0]   gpio_in,
    output wire [3:0]   gpio_out,
    output wire         uart_tx,
    // console snoop: one clk_sys pulse per byte written to UART DATA
    output wire         cons_we,
    output wire [7:0]   cons_data,
    // to the debug control unit
    output wire         rvfi_valid,
    output wire [31:0]  rvfi_pc_wdata,
    output wire [31:0]  rvfi_insn,
    output wire [4:0]   rvfi_rd_addr,
    output wire [31:0]  rvfi_rd_wdata,
    output wire         rvfi_trap,
    output wire         trap,
    output wire         mem_valid,
    output reg          mem_ready,
    output wire [31:0]  mem_addr,
    output wire [31:0]  mem_wdata,
    output wire [3:0]   mem_wstrb,
    output wire [31:0]  mem_rdata,
    // probe groups G0..G12 (the bits sourced inside the DUT; tools/probes.yaml)
    output wire [575:0] probes
);

  // ---------------- CPU ----------------
  wire        mem_instr, mem_la_read, mem_la_write;
  wire        rvfi_intr;
  wire [31:0] dbg_pc, dbg_op1, dbg_op2, dbg_alu;
  wire [7:0]  dbg_state;
  wire [4:0]  dbg_rd, dbg_rs1, dbg_rs2;
  wire        dbg_irq_active, dbg_decoder_trigger;
  wire [1:0]  dbg_wordsize;
  wire [6:0]  dbg_insn_id;
  wire        tmr_irq;
  wire [4:0]  rvfi_rd_addr_w;

  picorv32_dbg #(
      .ENABLE_COUNTERS(0), .ENABLE_COUNTERS64(0), .BARREL_SHIFTER(0), .COMPRESSED_ISA(0), .ENABLE_REGS_DUALPORT(0),
      .ENABLE_FAST_MUL(1), .ENABLE_DIV(0), .ENABLE_IRQ(1), .ENABLE_IRQ_QREGS(1), .ENABLE_IRQ_TIMER(0),
      .CATCH_MISALIGN(0), .CATCH_ILLINSN(1), .PROGADDR_RESET(32'h0), .PROGADDR_IRQ(32'h10), .STACKADDR(32'h1000)
  ) u_cpu (
      .ce(ce), .clk(clk), .resetn(resetn), .trap(trap),
      .mem_valid(mem_valid), .mem_instr(mem_instr), .mem_ready(mem_ready), .mem_addr(mem_addr),
      .mem_wdata(mem_wdata), .mem_wstrb(mem_wstrb), .mem_rdata(mem_rdata),
      .mem_la_read(mem_la_read), .mem_la_write(mem_la_write), .mem_la_addr(), .mem_la_wdata(), .mem_la_wstrb(),
      .pcpi_valid(), .pcpi_insn(), .pcpi_rs1(), .pcpi_rs2(), .pcpi_wr(1'b0), .pcpi_rd(32'd0),
      .pcpi_wait(1'b0), .pcpi_ready(1'b0), .irq({27'd0, tmr_irq, 4'd0}), .eoi(),
      .rvfi_valid(rvfi_valid), .rvfi_order(), .rvfi_insn(rvfi_insn), .rvfi_trap(rvfi_trap), .rvfi_halt(),
      .rvfi_intr(rvfi_intr), .rvfi_mode(), .rvfi_ixl(), .rvfi_rs1_addr(), .rvfi_rs2_addr(), .rvfi_rs1_rdata(),
      .rvfi_rs2_rdata(), .rvfi_rd_addr(rvfi_rd_addr_w), .rvfi_rd_wdata(rvfi_rd_wdata), .rvfi_pc_rdata(),
      .rvfi_pc_wdata(rvfi_pc_wdata), .rvfi_mem_addr(), .rvfi_mem_rmask(), .rvfi_mem_wmask(), .rvfi_mem_rdata(),
      .rvfi_mem_wdata(), .rvfi_csr_mcycle_rmask(), .rvfi_csr_mcycle_wmask(), .rvfi_csr_mcycle_rdata(),
      .rvfi_csr_mcycle_wdata(), .rvfi_csr_minstret_rmask(), .rvfi_csr_minstret_wmask(),
      .rvfi_csr_minstret_rdata(), .rvfi_csr_minstret_wdata(),
      .trace_valid(), .trace_data(),
      .dbg_pc(dbg_pc), .dbg_state(dbg_state), .dbg_op1(dbg_op1), .dbg_op2(dbg_op2), .dbg_alu(dbg_alu),
      .dbg_rd(dbg_rd), .dbg_rs1(dbg_rs1), .dbg_rs2(dbg_rs2), .dbg_irq_active(dbg_irq_active),
      .dbg_decoder_trigger(dbg_decoder_trigger), .dbg_wordsize(dbg_wordsize), .dbg_insn_id(dbg_insn_id));
  assign rvfi_rd_addr = rvfi_rd_addr_w;

  // ---------------- bus ----------------
  wire [3:0] region = mem_addr[31:28];
  wire       wr = |mem_wstrb;
  wire       acc = mem_valid && !mem_ready;
  wire       sel_ram  = mem_valid && region == 4'd0;
  wire       sel_uart = mem_valid && region == 4'd1;
  wire       sel_tmr  = mem_valid && region == 4'd2;
  wire       sel_gpio = mem_valid && region == 4'd3;
  wire       uart_busy;
  wire       uart_hold = sel_uart && wr && !mem_addr[2] && uart_busy;    // UART DATA write waits
  wire       uart_we = acc && sel_uart && wr && !mem_addr[2] && !uart_busy;
  reg  [1:0] rsel;
  reg [31:0] io_q;

  // ---------------- RAM: 1024 x 32 (4 KB) with byte enables, true dual port (2 BSRAM) ----------------
  // Written in the write-first form with free-running address registers (no clock enables on the block
  // RAM): this is the form Yosys maps to DPX9B. Writes are qualified by ce, so the DUT state still only
  // changes on ticks; the read data follows mem_addr, which only changes on ticks.
  reg [31:0] ram [0:1023];
`ifdef VDBG_TB_FW
  initial $readmemh("../rtl/dut/init_dut_ram.hex", ram);   // testbench: the current firmware, no rebuild
`else
  initial begin
`include "init_dut_ram.vh"
  end
`endif
  wire [9:0]  ra = mem_addr[11:2];
  wire [9:0]  pa = pb_addr[9:0];
  wire        ram_w = ce && acc && sel_ram;
  reg  [9:0]  ra_q, pa_q;
  integer     bi;
  always @(posedge clk) begin
    for (bi = 0; bi < 4; bi = bi + 1) if (ram_w && mem_wstrb[bi]) ram[ra][8*bi +: 8] <= mem_wdata[8*bi +: 8];
    ra_q <= ra;
  end
  always @(posedge clk) begin
    for (bi = 0; bi < 4; bi = bi + 1) if (pb_en && pb_we[bi]) ram[pa][8*bi +: 8] <= pb_wdata[8*bi +: 8];
    pa_q <= pa;
  end
  wire [31:0] ram_q = ram[ra_q];
  assign      pb_rdata = ram[pa_q];

  // ---------------- peripherals ----------------
  wire [9:0]  uart_shift;
  wire [3:0]  uart_bitcnt;
  wire [7:0]  uart_data;
  wire [13:0] uart_baudcnt;
  wire [15:0] uart_div;
  dut_uart u_uart (
      .clk(clk), .ce(ce), .resetn(resetn), .we(uart_we), .wdata(mem_wdata[7:0]),
      .div_we(acc && sel_uart && wr && mem_addr[2]), .div_wdata(mem_wdata[15:0]),
      .tx(uart_tx), .busy(uart_busy), .shift(uart_shift), .bitcnt(uart_bitcnt), .data(uart_data),
      .baudcnt(uart_baudcnt), .div(uart_div));

  wire [31:0] tmr_count, tmr_period;
  wire        tmr_en, tmr_irq_en, tmr_pending, tmr_wrap;
  dut_timer u_tmr (
      .clk(clk), .ce(ce), .resetn(resetn), .we(acc && sel_tmr && wr), .addr(mem_addr[3:2]), .wdata(mem_wdata),
      .count(tmr_count), .period(tmr_period), .en(tmr_en), .irq_en(tmr_irq_en), .pending(tmr_pending),
      .wrap(tmr_wrap), .irq(tmr_irq));

  dut_gpio u_gpio (
      .clk(clk), .ce(ce), .resetn(resetn), .we(acc && sel_gpio && wr && !mem_addr[2]), .wdata(mem_wdata[3:0]),
      .out(gpio_out));

  always @(posedge clk) if (ce) begin
    mem_ready <= 1'b0;
    if (acc && !uart_hold) begin
      mem_ready <= 1'b1;
      rsel <= (region == 4'd0) ? 2'd0 : 2'd1;
      case (region[1:0])
        2'd1: io_q <= mem_addr[2] ? {16'd0, uart_div} : {31'd0, uart_busy};
        2'd2: case (mem_addr[3:2])
                2'd0: io_q <= tmr_count;
                2'd1: io_q <= tmr_period;
                2'd2: io_q <= {30'd0, tmr_irq_en, tmr_en};
                default: io_q <= {31'd0, tmr_pending};
              endcase
        2'd3: io_q <= mem_addr[2] ? {29'd0, gpio_in} : {28'd0, gpio_out};
        default: io_q <= 32'd0;
      endcase
      if (region[3:2] != 2'd0) io_q <= 32'd0;
    end
    if (!resetn) mem_ready <= 1'b0;
  end
  assign mem_rdata = (rsel == 2'd0) ? ram_q : io_q;

  assign cons_we = ce && uart_we;
  assign cons_data = mem_wdata[7:0];

  // ---------------- probes ----------------
  wire [575:0] pg;
`include "probe_dut.vh"
  assign probes = pg;

endmodule


// UART transmitter, 8N1; bit time DIV ticks
module dut_uart (
    input  wire        clk,
    input  wire        ce,
    input  wire        resetn,
    input  wire        we,
    input  wire [7:0]  wdata,
    input  wire        div_we,
    input  wire [15:0] div_wdata,
    output wire        tx,
    output wire        busy,
    output reg  [9:0]  shift,
    output reg  [3:0]  bitcnt,
    output reg  [7:0]  data,
    output reg  [13:0] baudcnt,
    output reg  [15:0] div
);
  assign busy = bitcnt != 4'd0;
  assign tx = busy ? shift[0] : 1'b1;
  always @(posedge clk) if (ce) begin
    if (busy) begin
      if (baudcnt == 14'd0) begin
        shift <= {1'b1, shift[9:1]};
        bitcnt <= bitcnt - 4'd1;
        baudcnt <= div[13:0] - 14'd1;
      end else begin
        baudcnt <= baudcnt - 14'd1;
      end
    end
    if (we) begin
      shift <= {1'b1, wdata, 1'b0};
      data <= wdata;
      bitcnt <= 4'd10;
      baudcnt <= div[13:0] - 14'd1;
    end
    if (div_we) div <= div_wdata;
    if (!resetn) begin
      bitcnt <= 4'd0;
      shift <= 10'h3FF;
      baudcnt <= 14'd0;
      data <= 8'd0;
      div <= 16'd234;
    end
  end
endmodule


// 32-bit timer with period and interrupt
module dut_timer (
    input  wire        clk,
    input  wire        ce,
    input  wire        resetn,
    input  wire        we,
    input  wire [1:0]  addr,
    input  wire [31:0] wdata,
    output reg  [31:0] count,
    output reg  [31:0] period,
    output reg         en,
    output reg         irq_en,
    output reg         pending,
    output reg         wrap,
    output wire        irq
);
  assign irq = pending && irq_en;
  always @(posedge clk) if (ce) begin
    wrap <= 1'b0;
    if (en) begin
      if (count >= period) begin
        count <= 32'd0;
        pending <= 1'b1;
        wrap <= 1'b1;
      end else begin
        count <= count + 32'd1;
      end
    end
    if (we) case (addr)
      2'd0: count <= wdata;
      2'd1: period <= wdata;
      2'd2: begin en <= wdata[0]; irq_en <= wdata[1]; end
      default: if (wdata[0]) pending <= 1'b0;
    endcase
    if (!resetn) begin
      count <= 32'd0;
      period <= 32'd53999999;
      en <= 1'b0;
      irq_en <= 1'b0;
      pending <= 1'b0;
      wrap <= 1'b0;
    end
  end
endmodule


// 4 outputs
module dut_gpio (
    input  wire       clk,
    input  wire       ce,
    input  wire       resetn,
    input  wire       we,
    input  wire [3:0] wdata,
    output reg  [3:0] out
);
  always @(posedge clk) if (ce) begin
    if (we) out <= wdata;
    if (!resetn) out <= 4'd0;
  end
endmodule
