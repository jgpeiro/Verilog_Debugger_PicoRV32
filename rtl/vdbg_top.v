/*
 * vdbg_top - Verilog_Debugger on the Sipeed Tang Primer 20K (GW2A-LV18PG256C8/I7) with the Dock and the
 * 4.3" 480 x 272 RGB LCD.   SPDX-License-Identifier: MIT
 *   27 MHz oscillator (H11) = clk_sys for everything (both CPUs, debug, capture, UARTs, keys).
 *   rPLL -> 54 MHz clk_gpu for the LCD renderer only (a line needs up to 2400 clocks; 9 MHz pixel clock).
 *   S1 (T10, 3.3 V), S2 (T3, 1.5 V), S3 (T2, 1.5 V): active low      DIP SW0..SW4: 1.5 V, ON = high
 *   BL702 UART: FPGA TX M11, RX T13      LEDs: Orange_LED2..5 = DUT GPIO (active low)   WS2812: T9
 */
`default_nettype none

module vdbg_top (
    input  wire       clk,           // 27 MHz
    input  wire       key_s1,
    input  wire       key_s2,
    input  wire       key_s3,
    input  wire [4:0] dip,
    input  wire       uart_rx,
    output wire       uart_tx,
    output wire       lcd_clk,
    output wire       lcd_de,
    output wire       lcd_hs,
    output wire       lcd_vs,
    output wire       lcd_bl,
    output wire [4:0] lcd_r,
    output wire [5:0] lcd_g,
    output wire [4:0] lcd_b,
    output wire [3:0] led_n,
    output wire       ws2812,
    output wire       dut_uart_tx
);
  // clk_gpu = 27 * (FBDIV_SEL + 1) / (IDIV_SEL + 1) = 54 MHz, VCO = 54 * ODIV_SEL = 864 MHz
  wire clk_sys = clk;
  wire clk_gpu, pll_lock;
  rPLL #(
      .FCLKIN("27"), .DYN_IDIV_SEL("false"), .IDIV_SEL(0), .DYN_FBDIV_SEL("false"), .FBDIV_SEL(1),
      .DYN_ODIV_SEL("false"), .ODIV_SEL(16), .PSDA_SEL("0000"), .DYN_DA_EN("false"), .DUTYDA_SEL("1000"),
      .CLKOUT_FT_DIR(1'b1), .CLKOUTP_FT_DIR(1'b1), .CLKOUT_DLY_STEP(0), .CLKOUTP_DLY_STEP(0),
      .CLKFB_SEL("internal"), .CLKOUT_BYPASS("false"), .CLKOUTP_BYPASS("false"), .CLKOUTD_BYPASS("false"),
      .DYN_SDIV_SEL(2), .CLKOUTD_SRC("CLKOUT"), .CLKOUTD3_SRC("CLKOUT"), .DEVICE("GW2A-18C")
  ) u_pll (
      .CLKOUT(clk_gpu), .LOCK(pll_lock), .CLKOUTP(), .CLKOUTD(), .CLKOUTD3(), .RESET(1'b0), .RESET_P(1'b0),
      .CLKIN(clk), .CLKFB(1'b0), .FBDSEL(6'b000000), .IDSEL(6'b000000), .ODSEL(6'b000000), .PSDA(4'b0000),
      .DUTYDA(4'b0000), .FDLY(4'b0000));

  // Reset of the 27 MHz side: 32768 clocks (1.2 ms) after the clock starts; it does not depend on the PLL.
  // The renderer leaves reset (in la_soc) when this reset is released and the PLL reports lock.
  reg [15:0] por = 16'd0;
  always @(posedge clk_sys) if (!por[15]) por <= por + 16'd1;
  reg [3:0] rst_sync = 4'd0;
  always @(posedge clk_sys) rst_sync <= {rst_sync[2:0], por[15]};
  wire rst_n = rst_sync[3];

  reg [4:0] dip0, dip1;
  always @(posedge clk_sys) begin dip0 <= dip; dip1 <= dip0; end

  wire [15:0] rgb;
  wire [3:0]  leds;
  vdbg_core u_core (
      .clk(clk_sys), .rst_n(rst_n), .clk_gpu(clk_gpu), .gpu_ok(pll_lock), .lcd_clk(lcd_clk), .lcd_de(lcd_de), .lcd_hs(lcd_hs), .lcd_vs(lcd_vs),
      .lcd_rgb(rgb), .lcd_bl(lcd_bl), .keys_n({key_s3, key_s2, key_s1}), .dip(dip1), .uart_rx(uart_rx),
      .uart_tx(uart_tx), .ws_dout(ws2812), .leds(leds), .dut_uart_tx(dut_uart_tx), .dut_state());
  assign lcd_r = rgb[15:11];
  assign lcd_g = rgb[10:5];
  assign lcd_b = rgb[4:0];
  assign led_n = ~leds;
endmodule
