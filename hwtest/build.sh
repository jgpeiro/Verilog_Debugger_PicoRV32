#!/bin/bash
# Builds the board bring-up test: hwtest/selftest.fs     usage: hwtest/build.sh
set -e
cd "$(dirname "$0")"
YOSYS=${YOSYS:-$(command -v yowasp-yosys || command -v yosys)}
NEXTPNR=${NEXTPNR:-$(command -v yowasp-nextpnr-himbaechel-gowin || command -v nextpnr-himbaechel)}
mkdir -p build
$YOSYS -q -l build/synth.log -p "read_verilog selftest.v; synth_gowin -family gw2a -top selftest -json build/selftest.json"
$NEXTPNR --json build/selftest.json --write build/selftest_pnr.json --device GW2A-LV18PG256C8/I7 \
  --vopt family=GW2A-18C --vopt cst=tangprimer20k_selftest.cst -l build/pnr.log
gowin_pack -d GW2A-18C -o selftest.fs build/selftest_pnr.json
python3 ../tools/fs_header.py selftest.fs Verilog_Debugger_selftest
echo "hwtest/selftest.fs ready   (openFPGALoader -b tangprimer20k hwtest/selftest.fs)"
