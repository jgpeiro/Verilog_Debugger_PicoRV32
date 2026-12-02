#!/bin/sh
# builds tb_soc (whole chip) into build/soc; run from anywhere
set -e
R=$(cd "$(dirname "$0")/.." && pwd)
verilator --cc --exe --build -O3 -j 4 --x-assign fast --x-initial fast -Wno-fatal -Wno-lint -Wno-style -Wno-MULTIDRIVEN \
  --top-module vdbg_core -Mdir "$R/build/soc" \
  -I"$R/rtl" -I"$R/rtl/la" -I"$R/rtl/dut" -I"$R/rtl/dbg" -DRISCV_FORMAL -DVDBG_TB_FW \
  -CFLAGS "-O2" \
  "$R/rtl/lib/gmux.v" "$R/rtl/third_party/picorv32.v" "$R/rtl/dut/picorv32_dbg.v" "$R/rtl/dut/dut_top.v" \
  "$R/rtl/dbg/dbg_ctrl.v" "$R/rtl/dbg/cap.v" "$R/rtl/la/gpu.v" "$R/rtl/la/host_uart.v" "$R/rtl/la/keys.v" \
  "$R/rtl/la/ws2812.v" "$R/rtl/la/la_soc.v" "$R/rtl/vdbg_core.v" "$R/tb/tb_soc.cpp" -o tb_soc
