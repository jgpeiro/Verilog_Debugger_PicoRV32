// 27 MHz crystal, 54 MHz system clock from the PLL (Gowin flow; nextpnr uses --freq 54)
create_clock -name clk27 -period 37.037 -waveform {0 18.518} [get_ports {clk}]
create_generated_clock -name clk_sys -source [get_ports {clk}] -master_clock clk27 -multiply_by 2 [get_pins {u_pll/CLKOUT}]
