// Gowin flow. clk (27 MHz crystal) clocks everything except the LCD renderer; the rPLL makes 54 MHz for the
// renderer. The two domains meet only in dual-clock block RAM and synchronisers (rtl/la/la_soc.v).
create_clock -name clk27 -period 37.037 -waveform {0 18.518} [get_ports {clk}]
create_generated_clock -name clk_gpu -source [get_ports {clk}] -master_clock clk27 -multiply_by 2 [get_pins {u_pll/CLKOUT}]
set_clock_groups -asynchronous -group [get_clocks {clk27}] -group [get_clocks {clk_gpu}]
