#!/bin/bash
# Open-source build of the Verilog_Debugger bitstream for the Tang Primer 20K (GW2A-LV18PG256C8/I7):
#   firmware (clang) -> yosys (synth_gowin) -> nextpnr-himbaechel -> gowin_pack -> fs_header.py
# usage: scripts/run_pnr.sh [out_dir]          (default build/pnr)
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
cd "$ROOT"
OUT=${1:-build/pnr}
mkdir -p "$OUT"
YOSYS=${YOSYS:-$(command -v yowasp-yosys || command -v yosys)}
NEXTPNR=${NEXTPNR:-$(command -v yowasp-nextpnr-himbaechel-gowin || command -v nextpnr-himbaechel)}
make -C fw_dut
make -C fw_la
RTL="rtl/lib/gmux.v rtl/third_party/picorv32.v rtl/dut/picorv32_dbg.v rtl/dut/dut_top.v rtl/dbg/dbg_ctrl.v rtl/dbg/cap.v \
     rtl/la/gpu.v rtl/la/host_uart.v rtl/la/keys.v rtl/la/ws2812.v rtl/la/la_soc.v rtl/vdbg_core.v rtl/vdbg_top.v"
echo "synthesis ($YOSYS)"
$YOSYS -q -l "$OUT/synth.log" -p "read_verilog -DSYNTHESIS -Irtl -Irtl/la -Irtl/dut -Irtl/dbg $RTL; \
  synth_gowin -family gw2a -nowidelut -top vdbg_top -json $OUT/vdbg.json; tee -o $OUT/synth_stat.txt stat"
echo "place and route ($NEXTPNR)"
# --placer-heap-beta 0.7 spreads the cells more: with the default the legaliser fails at this utilisation
$NEXTPNR --json "$OUT/vdbg.json" --write "$OUT/vdbg_pnr.json" --device GW2A-LV18PG256C8/I7 \
  --vopt family=GW2A-18C --vopt cst=rtl/tangprimer20k.cst --freq 27 --sdc rtl/vdbg_nextpnr.sdc --ignore-rel-clk \
  --placer-heap-beta 0.7 -l "$OUT/pnr.log"
gowin_pack -d GW2A-18C -o "$OUT/vdbg.fs" "$OUT/vdbg_pnr.json"
python3 tools/fs_header.py "$OUT/vdbg.fs" Verilog_Debugger
grep -A16 "Device utilisation" "$OUT/pnr.log" | grep -E "LUT4|DFF|ALU|BSRAM|RAM16"
grep "Max frequency" "$OUT/pnr.log" | tail -4
echo "bitstream: $OUT/vdbg.fs   (program: scripts/program.sh $OUT/vdbg.fs [--flash])"
