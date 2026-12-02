#!/bin/bash
# Firmware-only update of the bitstream: new RAM contents, same placement and routing.
# Needs the routed netlist of a full build (scripts/run_pnr.sh) of the same RTL.
# usage: scripts/update_fw.sh [out_dir]       (default build/pnr)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
OUT=${1:-build/pnr}
YOSYS=${YOSYS:-$(command -v yowasp-yosys || command -v yosys)}
make -C fw_dut
make -C fw_la
RTL="rtl/lib/gmux.v rtl/third_party/picorv32.v rtl/dut/picorv32_dbg.v rtl/dut/dut_top.v rtl/dbg/dbg_ctrl.v rtl/dbg/cap.v \
     rtl/la/gpu.v rtl/la/host_uart.v rtl/la/keys.v rtl/la/ws2812.v rtl/la/la_soc.v rtl/vdbg_core.v rtl/vdbg_top.v"
$YOSYS -q -l "$OUT/synth_fw.log" -p "read_verilog -DSYNTHESIS -Irtl -Irtl/la -Irtl/dut -Irtl/dbg $RTL; \
  synth_gowin -family gw2a -nowidelut -top vdbg_top -json $OUT/vdbg_fw.json"
python3 tools/patch_init.py "$OUT/vdbg_fw.json" "$OUT/vdbg_pnr.json" "$OUT/vdbg_pnr_fw.json"
gowin_pack -d GW2A-18C -o "$OUT/vdbg.fs" "$OUT/vdbg_pnr_fw.json"
python3 tools/fs_header.py "$OUT/vdbg.fs" Verilog_Debugger
echo "bitstream: $OUT/vdbg.fs"
