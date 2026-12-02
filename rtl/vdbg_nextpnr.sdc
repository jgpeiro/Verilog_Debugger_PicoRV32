# nextpnr (scripts/run_pnr.sh): 27 MHz system clock from the crystal pin, 54 MHz renderer clock from the rPLL.
# The domains are asynchronous to each other (run_pnr.sh passes --ignore-rel-clk).
create_clock -period 37.037 [get_ports clk]
create_clock -period 18.518 [get_nets clk_gpu]
