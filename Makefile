# Verilog_Debugger - top-level convenience targets (each step can also be run by hand, see README.md)
PY = python3

.PHONY: all gen fw sim test test-hw bitstream gui clean
all: fw sim

gen:                          ## regenerate probes, fonts / icons, DUT core patch, ROM init files
	$(PY) tools/gen_probes.py
	$(PY) tools/gen_assets.py
	$(PY) tools/dut_patch.py
	$(PY) tools/gen_init.py roms

fw:                           ## both firmwares (and their RAM init files)
	$(MAKE) -C fw_dut
	$(MAKE) -C fw_la

sim: fw                       ## whole-chip Verilator model build/soc/tb_soc
	tb/build_soc.sh

test: fw                      ## lockstep, renderer and system tests
	cd tb && verilator --cc --exe --build -O2 -Wno-fatal -Wno-lint -Wno-style --top-module tb_lockstep -DRISCV_FORMAL \
	  -Mdir ../build/lockstep $$PWD/tb_lockstep.v $$PWD/../rtl/dut/picorv32_dbg.v $$PWD/../rtl/third_party/picorv32.v \
	  $$PWD/tb_lockstep.cpp -o tb_lockstep > /dev/null && ../build/lockstep/tb_lockstep 2000000 7 50 | tail -1
	cd tb && verilator --cc --exe --build -O2 -Wno-fatal -Wno-lint -Wno-style --top-module gpu_wrap -Mdir ../build/gpu \
	  -I$$PWD/../rtl/la -CFLAGS "-O2 -I$$PWD/../host -I$$PWD/../fw_la" $$PWD/gpu_wrap.v $$PWD/../rtl/la/gpu.v \
	  $$PWD/tb_gpu.cpp $$PWD/../host/raster.c -o tb_gpu > /dev/null && ../build/gpu/tb_gpu 12 7 0xBE | tail -1
	tb/build_soc.sh
	cd tests && QT_QPA_PLATFORM=offscreen $(PY) -m pytest -q

bitstream: fw                 ## yosys + nextpnr + gowin_pack -> build/pnr/vdbg.fs
	scripts/run_pnr.sh build/pnr

gui:                          ## the Qt5 controller (PORT=/dev/ttyUSB1 or socket://localhost:5555)
	cd gui && $(PY) -m vdbg $(PORT)

clean:
	rm -rf build fw_la/firmware.elf fw_la/firmware.bin fw_dut/firmware.elf fw_dut/firmware.bin
