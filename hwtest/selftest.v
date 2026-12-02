/*
 * selftest - board bring-up test for the Verilog_Debugger on the Tang Primer 20K + Dock + 4.3" RGB LCD.
 * It uses only the pins, clocks and memory styles of the real design, so it tells which layer fails.
 *   LED2 (N16): blinks 1 Hz from the raw 27 MHz oscillator            -> bitstream loaded, clock present
 *   LED3 (N14): blinks 2 Hz from the 54 MHz PLL clock (off: no clock)  -> rPLL works
 *   LED4 (L14): on = initialised block RAM (32-bit, byte writes) reads back the INIT pattern and write/read works
 *   LED5 (L16): on = narrow (2-bit) initialised block ROM, like the glyph ROM, reads back its INIT pattern
 *   UART (BL702, 115200 8N1): one status line per second, and every received byte is echoed back
 *   LCD: colour bars on top; the bottom half shows four status boxes (green pass, red fail)
 * SPDX-License-Identifier: MIT
 */
`default_nettype none

module selftest (
    input  wire       clk,         // 27 MHz
    input  wire       uart_rx,
    output wire       uart_tx,
    output reg        lcd_clk,
    output reg        lcd_de,
    output reg        lcd_hs,
    output reg        lcd_vs,
    output wire       lcd_bl,
    output reg  [4:0] lcd_r,
    output reg  [5:0] lcd_g,
    output reg  [4:0] lcd_b,
    output wire [3:0] led_n
);
  assign lcd_bl = 1'b1;

  // ---------------- 27 MHz domain: heartbeat, UART, LCD ----------------
  reg [24:0] c27 = 25'd0;
  always @(posedge clk) c27 <= (c27 == 25'd26_999_999) ? 25'd0 : c27 + 25'd1;
  reg hb27 = 1'b0, sec = 1'b0;
  always @(posedge clk) begin sec <= (c27 == 25'd0); if (c27 == 25'd0 || c27 == 25'd13_500_000) hb27 <= ~hb27; end

  // ---------------- PLL 27 -> 54 MHz, the same settings as vdbg_top ----------------
  wire clk54, lock;
  rPLL #(
      .FCLKIN("27"), .DYN_IDIV_SEL("false"), .IDIV_SEL(0), .DYN_FBDIV_SEL("false"), .FBDIV_SEL(1),
      .DYN_ODIV_SEL("false"), .ODIV_SEL(16), .PSDA_SEL("0000"), .DYN_DA_EN("false"), .DUTYDA_SEL("1000"),
      .CLKOUT_FT_DIR(1'b1), .CLKOUTP_FT_DIR(1'b1), .CLKOUT_DLY_STEP(0), .CLKOUTP_DLY_STEP(0),
      .CLKFB_SEL("internal"), .CLKOUT_BYPASS("false"), .CLKOUTP_BYPASS("false"), .CLKOUTD_BYPASS("false"),
      .DYN_SDIV_SEL(2), .CLKOUTD_SRC("CLKOUT"), .CLKOUTD3_SRC("CLKOUT"), .DEVICE("GW2A-18C")
  ) u_pll (
      .CLKOUT(clk54), .LOCK(lock), .CLKOUTP(), .CLKOUTD(), .CLKOUTD3(), .RESET(1'b0), .RESET_P(1'b0),
      .CLKIN(clk), .CLKFB(1'b0), .FBDSEL(6'b0), .IDSEL(6'b0), .ODSEL(6'b0), .PSDA(4'b0),
      .DUTYDA(4'b0), .FDLY(4'b0));

  reg [24:0] c54 = 25'd0;
  reg [15:0] f54 = 16'd0;
  reg hb54 = 1'b0;
  always @(posedge clk54) begin
    f54 <= f54 + 16'd1;
    c54 <= (c54 == 25'd13_499_999) ? 25'd0 : c54 + 25'd1;
    if (c54 == 25'd0) hb54 <= ~hb54;
  end
  // a 54 MHz counter bit (824 Hz) seen from the 27 MHz side: it must move
  reg [2:0] hb54_s = 3'd0;
  reg [7:0] pll_edges = 8'd0;
  reg       pll_alive = 1'b0;
  always @(posedge clk) begin
    hb54_s <= {hb54_s[1:0], f54[15]};
    if (hb54_s[2] != hb54_s[1] && pll_edges != 8'hFF) pll_edges <= pll_edges + 8'd1;
    if (sec) begin pll_alive <= (pll_edges != 8'd0); pll_edges <= 8'd0; end
  end

  // ---------------- block RAM test, 54 MHz, written like the analyzer RAM in la_soc ----------------
  // 4096 x 32, INIT word i = pat(i); phase 0 reads all words and checks INIT, phase 1 writes ~pat(i)
  // byte by byte, phase 2 reads back, then it loops (phase 1 alternates the pattern)
  function [31:0] pat(input [11:0] i);
    pat = {i[3:0] ^ 4'hA, i[11:4], ~i[7:0], i[11:0] ^ 12'h5C3};
  endfunction
  reg [31:0] ram [0:4095];
  integer k;
  initial for (k = 0; k < 4096; k = k + 1) ram[k] = pat(k[11:0]);
  reg [11:0] ra = 12'd0, ra_q = 12'd0;
  reg [1:0]  ph = 2'd0;
  reg [1:0]  bsel = 2'd0;
  reg        inv = 1'b1;           // pattern written in phase 1: ~pat when 1
  reg        chk = 1'b0, chk_inv = 1'b0;
  reg [31:0] ram_q;
  reg        ram_ok = 1'b1, ram_done = 1'b0;
  reg [15:0] ram_err = 16'd0;
  wire [31:0] exp_q = chk_inv ? ~pat(ra_q) : pat(ra_q);
  reg  [3:0] boot = 4'd0;
  wire        wr_now = (boot == 4'hF) && (ph == 2'd1);
  wire [3:0]  ws = wr_now ? (4'b0001 << bsel) : 4'b0000;   // same address for read and write, as in la_soc
  wire [31:0] wd = inv ? ~pat(ra) : pat(ra);
  always @(posedge clk54) begin
    ram_q <= ram[ra];
    if (ws[0]) ram[ra][7:0]   <= wd[7:0];
    if (ws[1]) ram[ra][15:8]  <= wd[15:8];
    if (ws[2]) ram[ra][23:16] <= wd[23:16];
    if (ws[3]) ram[ra][31:24] <= wd[31:24];
  end
  always @(posedge clk54) begin
    if (boot != 4'hF) boot <= boot + 4'd1;
    chk <= 1'b0;
    ra_q <= ra;
    if (chk && ram_q != exp_q) begin ram_ok <= 1'b0; if (ram_err != 16'hFFFF) ram_err <= ram_err + 16'd1; end
    if (boot == 4'hF) case (ph)
      2'd0, 2'd2: begin                                   // read pass
        chk <= 1'b1;
        ra <= ra + 12'd1;
        if (ra == 12'd4095) begin ph <= (ph == 2'd0) ? 2'd1 : 2'd3; end
      end
      2'd1: begin                                         // write pass, one byte lane per clock
        bsel <= bsel + 2'd1;
        if (bsel == 2'd3) begin ra <= ra + 12'd1; if (ra == 12'd4095) begin ph <= 2'd2; chk_inv <= inv; end end
      end
      default: begin ram_done <= 1'b1; ph <= 2'd1; inv <= ~inv; end   // loop
    endcase
  end

  // ---------------- narrow initialised ROM, 16384 x 2 like the glyph ROM ----------------
  reg [1:0] rom [0:16383];
  initial for (k = 0; k < 16384; k = k + 1) rom[k] = k[1:0] ^ k[9:8] ^ {k[13], k[5]};
  reg [13:0] qa = 14'd0, qa_q = 14'd0;
  reg [1:0]  rom_q;
  reg        rom_chk = 1'b0, rom_ok = 1'b1, rom_done = 1'b0;
  always @(posedge clk54) begin
    rom_q <= rom[qa];
    qa <= qa + 14'd1; qa_q <= qa; rom_chk <= (boot == 4'hF);
    if (rom_chk && rom_q != (qa_q[1:0] ^ qa_q[9:8] ^ {qa_q[13], qa_q[5]})) rom_ok <= 1'b0;
    if (qa_q == 14'h3FFF && rom_chk) rom_done <= 1'b1;
  end

  // results into the 27 MHz domain (slow, quasi-static flags)
  reg [5:0] st0, st1;
  always @(posedge clk) begin st0 <= {lock, ram_ok, ram_done, rom_ok, rom_done, pll_alive}; st1 <= st0; end
  wire s_lock = st1[5], s_ram_ok = st1[4], s_ram_done = st1[3], s_rom_ok = st1[2], s_rom_done = st1[1];
  wire s_pll = st1[0];
  wire ram_pass = s_ram_ok && s_ram_done, rom_pass = s_rom_ok && s_rom_done;

  assign led_n[0] = ~hb27;
  assign led_n[1] = ~(hb54 & s_lock);
  assign led_n[2] = ~(ram_pass | (!s_ram_ok & c27[21]));   // fast blink on a failure
  assign led_n[3] = ~(rom_pass | (!s_rom_ok & c27[21]));

  // ---------------- UART 115200 at 27 MHz: status line every second + echo ----------------
  localparam [7:0] BAUD = 8'd234;                          // 27e6 / 115200
  // receiver
  reg [2:0] rxs = 3'b111;
  always @(posedge clk) rxs <= {rxs[1:0], uart_rx};
  reg [7:0] rcnt = 0, rsh = 0, rbyte = 0;
  reg [3:0] rbit = 0;
  reg       rbusy = 0, rvalid = 0;
  always @(posedge clk) begin
    rvalid <= 1'b0;
    if (!rbusy) begin
      if (!rxs[2]) begin rbusy <= 1'b1; rcnt <= BAUD / 2; rbit <= 4'd0; end
    end else if (rcnt != 0) rcnt <= rcnt - 8'd1;
    else begin
      rcnt <= BAUD - 8'd1;
      if (rbit == 4'd0) begin if (rxs[2]) rbusy <= 1'b0; end
      else if (rbit <= 4'd8) rsh <= {rxs[2], rsh[7:1]};
      else begin rbusy <= 1'b0; if (rxs[2]) begin rbyte <= rsh; rvalid <= 1'b1; end end
      rbit <= rbit + 4'd1;
    end
  end
  // message text: "VDBG selftest  clk27 OK  pll X  lock X  ram XXXX  rom XXXX\r\n"
  function [7:0] msg(input [5:0] i);
    case (i)
      0: msg = "V"; 1: msg = "D"; 2: msg = "B"; 3: msg = "G"; 4: msg = " "; 5: msg = "s"; 6: msg = "e"; 7: msg = "l";
      8: msg = "f"; 9: msg = "t"; 10: msg = "e"; 11: msg = "s"; 12: msg = "t"; 13: msg = " "; 14: msg = "c"; 15: msg = "l";
      16: msg = "k"; 17: msg = "2"; 18: msg = "7"; 19: msg = ":"; 20: msg = "O"; 21: msg = "K"; 22: msg = " "; 23: msg = "p";
      24: msg = "l"; 25: msg = "l"; 26: msg = ":"; 27: msg = s_pll ? "O" : "-"; 28: msg = s_pll ? "K" : "-";
      29: msg = " "; 30: msg = "l"; 31: msg = "o"; 32: msg = "c"; 33: msg = "k"; 34: msg = ":"; 35: msg = s_lock ? "1" : "0";
      36: msg = " "; 37: msg = "r"; 38: msg = "a"; 39: msg = "m"; 40: msg = ":";
      41: msg = !s_ram_ok ? "F" : s_ram_done ? "P" : "."; 42: msg = !s_ram_ok ? "A" : s_ram_done ? "A" : ".";
      43: msg = !s_ram_ok ? "I" : s_ram_done ? "S" : "."; 44: msg = !s_ram_ok ? "L" : s_ram_done ? "S" : ".";
      45: msg = " "; 46: msg = "r"; 47: msg = "o"; 48: msg = "m"; 49: msg = ":";
      50: msg = !s_rom_ok ? "F" : s_rom_done ? "P" : "."; 51: msg = !s_rom_ok ? "A" : s_rom_done ? "A" : ".";
      52: msg = !s_rom_ok ? "I" : s_rom_done ? "S" : "."; 53: msg = !s_rom_ok ? "L" : s_rom_done ? "S" : ".";
      54: msg = 8'h0d; default: msg = 8'h0a;
    endcase
  endfunction
  reg [5:0] mi = 6'd0;
  reg       msend = 1'b0, echo_pend = 1'b0;
  reg [7:0] echo_b = 8'd0;
  reg [9:0] tsh = 10'h3FF;
  reg [3:0] tbit = 4'd0;
  reg [7:0] tcnt = 8'd0;
  assign uart_tx = tsh[0];
  always @(posedge clk) begin
    if (rvalid) begin echo_pend <= 1'b1; echo_b <= rbyte; end
    if (sec) begin msend <= 1'b1; mi <= 6'd0; end
    if (tbit != 4'd0) begin
      if (tcnt != 0) tcnt <= tcnt - 8'd1;
      else begin tcnt <= BAUD - 8'd1; tsh <= {1'b1, tsh[9:1]}; tbit <= tbit - 4'd1; end
    end else if (echo_pend) begin
      echo_pend <= 1'b0; tsh <= {1'b1, echo_b, 1'b0}; tbit <= 4'd10; tcnt <= BAUD - 8'd1;
    end else if (msend) begin
      tsh <= {1'b1, msg(mi), 1'b0}; tbit <= 4'd10; tcnt <= BAUD - 8'd1;
      mi <= mi + 6'd1; if (mi == 6'd55) msend <= 1'b0;
    end
  end

  // ---------------- LCD 480 x 272, 9 MHz pixel clock (27 / 3), the timing of the real design ----------------
  reg [1:0] pd = 2'd0;
  reg [9:0] h = 10'd0, v = 10'd0;
  always @(posedge clk) begin
    pd <= (pd == 2'd2) ? 2'd0 : pd + 2'd1;
    lcd_clk <= (pd == 2'd0);
    if (pd == 2'd2) begin
      h <= (h == 10'd519) ? 10'd0 : h + 10'd1;
      if (h == 10'd519) v <= (v == 10'd299) ? 10'd0 : v + 10'd1;
    end
  end
  wire de = (h < 10'd480) && (v < 10'd272);
  wire [2:0] bar = h / 10'd60;
  // status boxes: x 40..140 clk27, 140..240 pll, 240..340 ram, 340..440 rom; y 170..250
  wire inbox = (v >= 10'd170) && (v < 10'd250) && (h >= 10'd40) && (h < 10'd440) && ((h - 10'd40) % 10'd100 >= 10'd8);
  wire [1:0] box = (h - 10'd40) / 10'd100;
  wire box_ok = (box == 2'd0) ? 1'b1 : (box == 2'd1) ? (s_lock & s_pll) : (box == 2'd2) ? ram_pass : rom_pass;
  wire box_bad = (box == 2'd1) ? !(s_lock & s_pll) : (box == 2'd2) ? !s_ram_ok : (box == 2'd3) ? !s_rom_ok : 1'b0;
  // a small square that moves one pixel per frame: the display is live
  reg [8:0] mv = 9'd0;
  always @(posedge clk) if (pd == 2'd2 && h == 10'd519 && v == 10'd299) mv <= (mv >= 9'd459) ? 9'd0 : mv + 9'd1;
  wire mover = (v >= 10'd130) && (v < 10'd150) && (h >= {1'b0, mv}) && (h < {1'b0, mv} + 10'd20);
  always @(posedge clk) if (pd == 2'd2) begin
    lcd_de <= de;
    lcd_hs <= !((h >= 10'd493) && (h <= 10'd496));
    lcd_vs <= !((v >= 10'd281) && (v <= 10'd284));
    if (!de) {lcd_r, lcd_g, lcd_b} <= 16'd0;
    else if (v < 10'd110) {lcd_r, lcd_g, lcd_b} <= {{5{bar[2] ^ 1'b1}}, {6{bar[1] ^ 1'b1}}, {5{bar[0] ^ 1'b1}}};
    else if (mover) {lcd_r, lcd_g, lcd_b} <= 16'hFFFF;
    else if (inbox) {lcd_r, lcd_g, lcd_b} <= box_ok ? 16'h07E0 : box_bad ? 16'hF800 : 16'h8410;
    else {lcd_r, lcd_g, lcd_b} <= 16'h0010;
  end
endmodule
