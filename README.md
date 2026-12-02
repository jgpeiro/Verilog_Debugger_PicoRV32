# Verilog_Debugger_PicoRV32, by Opus 5.5

An integrated logic analyzer and run-control debugger for the **Tang Primer 20K** (SOM + Dock) with a
480 x 272 RGB LCD. A PicoRV32 *device under test* (DUT) runs a small program that prints a status line
every second. A second PicoRV32 with a display-list GPU runs a GTKWave-style viewer on the LCD, driven by
the three keys S1, S2, S3. The same analyzer is controlled from a PC over the Dock's USB serial port, with
text commands or with the Qt5 controller in `gui/`.

![Wave page on the LCD](doc/images/lcd_wave.png)

The full architecture is in `doc/Verilog_Debugger_Design_and_Architecture.pdf`. This README explains the
implementation with the design document's diagrams, redrawn where the implementation changed (memory
sizes, eight trace lanes, the GW2A-18C chip; see [Differences from the design document](#differences-from-the-design-document)).
It also covers how to build, simulate, test, program and use it.

**Contents:** [What it does](#what-it-does) ·
[Architecture](#architecture) · [LCD user interface](#lcd-user-interface) ·
[PC link and Qt5 controller](#pc-link-and-qt5-controller) · [Repository layout](#repository-layout) ·
[Building](#building) · [Board bring-up test](#board-bring-up-test) · [Using it](#using-it) · [Tests](#tests) ·
[Resources](#resources-gw2a-lv18pg256c8i7) · [Differences](#differences-from-the-design-document)

## What it does

* **576 probe bits** in 16 groups of 36 (DUT bus, pc, decoded instruction, core state, register writes,
  ALU operands, timer, UART, two selectable registers, the tick counter), all preloaded; 61 named signals,
  each can be enabled or disabled (`tools/probes.yaml`).
* **Capture** into 8 trace lanes of 512 x 36 bits: 4096 samples with one group, down to 512 with five to
  eight groups. Modes single / roll / stream (to the PC, the DUT is throttled when the link falls
  behind); storage every tick, on change, when match unit 3 matches, or on bus transfers.
* **Trigger**: 4 match units (`= != < > rise fall chg`, mask), a 4-level sequencer with any boolean
  expression of the match outputs and repeat counts, optional halt at the trigger or at the end.
* **Run control**: run at 27 MHz down to 1 Hz or manual, halt, step by clock tick or by instruction, run to
  tick or address, reset, unlimited breakpoints (one bit per instruction word), 2 watchpoints with value
  match, halt on trap / ebreak / trigger. Every halt happens exactly one tick after its condition, at every
  speed.
* **On the LCD**: Wave (GTKWave-style: zoom, page, edge search, value search, marker and delta, trigger,
  bus values in any radix), Signals, Trigger, Run, Memory (live, edit, changed bytes), Regs (registers and
  disassembly with breakpoints), UART (DUT console with time stamps).
* **On the PC**: `gui/vdbg` (PyQt5) with the waveform viewer, signal tree, trigger editor, registers and
  code, memory, breakpoints, DUT console, LCD mirror, terminal, VCD export; `python3 -m vdbg.cli` for
  scripts.

## Architecture

### System overview

![System overview](doc/images/arch/overview.png)

Everything except the LCD renderer runs from the board's 27 MHz crystal (the renderer has its own 54 MHz
clock from the PLL):

* The **DUT** (pink) is an ordinary small SoC: PicoRV32 (RV32I + multiplier), 4 KB RAM, UART, timer, GPIO
  to the four orange LEDs. Its program sorts and checksums an array in a loop and prints an uptime line
  every second. The DUT is not
  aware of the debugger: every flip-flop in it has a clock enable `dut_ce`, and the debugger decides when
  the DUT advances. One DUT clock edge is one *tick*.
* **Debug control** owns `dut_ce`. It runs, halts and steps the DUT, compares breakpoints and watchpoints,
  and keeps a copy of the register file.
* **Capture + trigger** watches 576 probe bits (16 groups of 36) and stores the selected groups in the
  trace RAM after every tick. Match units and a sequencer decide when to trigger.
* The **analyzer** (lavender) is a second PicoRV32 (RV32IMC, 48 KB RAM). Its firmware is the user
  interface: it reads the trace, builds each LCD screen as a display list for the **GPU**, handles the
  keys and speaks the host protocol on the **host UART**.
* The **PC** connects through the Dock's BL702 USB bridge, which also programs the FPGA. The same
  protocol works against the Verilator model of the whole chip (`tb_soc`), so the GUI and the tests run
  without a board.

### Board

![Board](doc/images/arch/board.png)

The design uses the SOM's 27 MHz oscillator and the Dock's 40-pin RGB LCD connector, the BL702 USB-JTAG/UART
bridge, the three silicone keys S1 to S3, the DIP switch, the four orange LEDs and the WS2812 RGB LED.
Pins come from the SOM and Dock pinout tables (`rtl/tangprimer20k.cst`). S2, S3 and the DIP switch are on
the 1.5 V bank shared with the DDR3; S1 is on 3.3 V.

### Top level, clocks and reset

![Top level](doc/images/arch/toplevel.png)

`rtl/vdbg_top.v` holds the PLL, the reset and the input synchronisers. `rtl/vdbg_core.v` holds everything
else. The analyzer side (left) is always clocked. The DUT side (right) only advances when `dut_ce = 1`.
Both share **one clock domain** (27 MHz), so no signal crosses between them: the debugger can read the DUT's
state at any time, and a halt is exact to the tick. Only the GPU runs on the 54 MHz PLL clock: it reads the
display list and GPU data through dual-clock block RAM, and the bank select, background colour, frame
counter and statistics cross between the two clocks through synchronisers.

![Clocks and reset](doc/images/arch/clocks.png)

The 27 MHz crystal is the system clock. The rPLL turns it into 54 MHz (VCO 864 MHz) for the GPU only: the
LCD pixel clock is one in six GPU clocks (9 MHz), 520 x 300 pixels per frame, so 57.7 frames per second, and
the renderer needs up to 2 364 clocks for one LCD line (Wave page), more than the 1 560 a line has at 27 MHz.
Reset is a power-on count of 1.2 ms on the crystal clock; the GPU leaves reset when the PLL also reports lock.
The debugger holds the DUT in reset separately (`dut_rst_n`).

### The DUT

![DUT](doc/images/arch/dut.png)

`rtl/dut/picorv32_dbg.v` is generated from upstream PicoRV32 by `tools/dut_patch.py`. The patch adds the
`ce` input to every register and brings out internal state as probe taps; `tb_lockstep` proves the patched
core is identical to the original. Address map of the DUT:

| Address | Device |
|---|---|
| `0x0000_0000` | RAM 4 KB (1024 x 32, true dual port: port A for the DUT, port B for the debugger at any time) |
| `0x1000_0000` | UART TX, 115200 8N1 (every byte also goes to the console FIFO of the analyzer) |
| `0x2000_0000` | timer: 32-bit counter, interrupt every second (27 M ticks) |
| `0x3000_0000` | GPIO: `out[3:0]` to LED2..LED5, `in[2:0]` from DIP SW2..SW4 |

### Run control

![Run-control states](doc/images/arch/runfsm.png)

The DUT is in reset, halted, running or stepping. Every halt cause goes through *halt pending*: the
condition is seen on the tick after it happened, the DUT takes exactly one more tick, then `dut_ce` stays 0.
Because of that, the DUT stops in the same state at 27 MHz, at 1 Hz and when stepping by hand.

![Breakpoints, watchpoints and register shadow](doc/images/arch/bpwp.png)

* **Breakpoints** are a 1024-bit bitmap in LUT RAM (one bit per instruction word of the 4 KB RAM), so
  there is no limit on their number. The bit for the next pc is read on every instruction retirement.
* **Watchpoints** (two) compare the DUT bus against an address range, read and/or write, and optionally a
  data value.
* The **register shadow** is written at every instruction retirement from the RVFI port, so the analyzer
  can show all 32 registers without stopping the core to read them.

A breakpoint halt at full speed, as recorded by the simulator: the instruction before `0x0128` retires, the
bitmap bit for `0x0128` is set, the DUT takes one more tick and stops with the fetch of `0x0128` on the bus.

![Breakpoint halt](doc/images/arch/bp_halt.png)

An instruction step with a clock divider of 3 (one tick every four clocks):

![Instruction step](doc/images/arch/step_insn.png)

### Capture and trigger

![From probe groups to trace lanes](doc/images/arch/probepath.png)

The 16 probe groups are wired from `tools/probes.yaml`. When a capture is armed, the firmware assigns
the enabled groups to the 8 lanes (512 x 36 bits each). With *n* groups, every group gets *m = floor(8 / n)*
lanes and writes them in turn, so the depth is 512 x *m* samples: 4096 with one group, 2048 with two, 1024
with three or four, 512 with five to eight. The lane multiplexers are built from Gowin LUT4 and MUX2
primitives (`rtl/lib/gmux.v`), half the size of the inferred ones.

![Trigger unit](doc/images/arch/trigger.png)

Four match units compare a captured group against a value under a mask (`= != < > rise fall chg`). Each of the
four sequencer levels takes any boolean function of the four match outputs (a 16-bit truth table that the
firmware compiles from an expression like `m0 & !m1`) and a repeat count. When the last level is
satisfied, the capture triggers: it keeps the pre-trigger part, stores the post-trigger samples and can
halt the DUT.

![Stream mode](doc/images/arch/stream.png)

In **stream** mode the trace RAM is a FIFO: the analyzer reads samples and sends them to the PC while the
DUT runs. When the FIFO fills up, the DUT is throttled (`dut_ce = 0`), so no sample is ever lost; the PC
receives every tick for as long as it likes, slower than real time.

### Analyzer SoC and GPU

![Analyzer SoC](doc/images/arch/la_sub.png)

| Address | Device |
|---|---|
| `0x0000_0000` | RAM 48 KB: firmware, data, stack (24 block RAMs) |
| `0x1000_0000` | display list, two banks of 256 commands x 128 bits (write only) |
| `0x2000_0000` | GPU data (gdata), two banks of 1024 words: transition lists, text (write only) |
| `0x3000_0000` | I/O: frame counter, keys, display bank, background, frame statistics, cycle counter, RGB LED, DIP, backlight |
| `0x4000_0000` | trace lanes (read) |
| `0x5000_0000` | capture and trigger registers |
| `0x6000_0000` | debug control registers and register shadow |
| `0x7000_0000` | DUT RAM port B (read and write, also while the DUT runs) |
| `0x7100_0000` | breakpoint bitmap (write only) |
| `0x8000_0000` | host UART: data, status, baud rate, DUT console FIFO |

![GPU pipeline](doc/images/arch/gpu_pipe.png)

The GPU (`rtl/la/gpu.v`, from Sat Signal Lab) draws the screen line by line. While the LCD shows line *v*
from one line buffer, the renderer walks the display list and draws line *v + 1* into the other, one
pixel per clock, with alpha blending. The commands are rounded rectangles (SHAPE), text in a proportional
and a mono font, 12 x 12 icons, and **WAVE**, which draws a whole waveform row from a list of transitions:

![How WAVE draws a bit row and a bus row](doc/images/arch/wave_render.png)

A WAVE command covers one signal row: bit signals as high/low lines with vertical edges, buses as two lines
with 45-degree crossings, unknown values hatched in red. So a full screen of waves costs the CPU only the
transition lists, not the pixels. `host/raster.c` is a bit-exact C model of the GPU; `tb_gpu` compares
every pixel, and the PC uses it for the LCD mirror.

![One analyzer frame](doc/images/arch/frame_tl.png)

The display list has two banks. While the GPU shows one, the firmware builds the next screen into the
other and swaps at the next frame start, so the screen never tears.

### Firmware

![Firmware modules](doc/images/arch/fw_struct.png)

`fw_la/` (RV32IMC, clang, about 47 KB) runs one loop per LCD frame: read the debug hardware, react to keys
and host commands, draw the current page, swap banks. The pages only draw and react to keys. Everything
they change goes through `dbg.c` (run control) and `cap.c` (capture), the same functions the host commands
use, so the LCD and the PC always agree.

![Single source for probes](doc/images/arch/single_source.png)

`tools/probes.yaml` is the one description of the probes. `tools/gen_probes.py` generates the RTL wiring,
the firmware's signal table and the GUI's `signals.json` from it.

## LCD user interface

### Keys

![Keys](doc/images/arch/buttons.png)

| Keys | Action |
|---|---|
| S1 click | focus ring to the next control |
| S1 hold (0.5 s) | page menu |
| S2 / S3 | minus / plus, previous / next, left / right (hold to repeat, faster the longer you hold) |
| S2 + S3 | select: toggle, edit, open, enter |
| S1 + S3 | run / halt the DUT (on any page) |
| S1 + S2 | step the DUT (clock tick or instruction, as set on the Run page) |

### Pages

![Pages](doc/images/arch/pagemap.png)

Every page has the same menu bar (page tabs, DUT state, DUT tick) and status line (key help, context). One
control at a time has the green focus ring; in edit mode the ring turns orange and S2 / S3 change the value.
The screenshots below come from the simulator running the real firmware on the RTL (`tb_soc --ppm`).

**Wave**: the GTKWave view.

![Wave page, annotated](doc/images/lcd_wave_annotated.png)

| # | Element |
|---|---|
| 1 | Page tabs (S1 hold: page menu) |
| 2 | DUT state (`RUN 27MHz`, `HALT bp`, ...) and DUT tick |
| 3 | Zoom out / fit / in, page to start / back / forward / end |
| 4 | Edge search left / right on the selected signal; Run (S2 + S3 run / halt, S2 one clock tick, S3 one instruction); Trig (S3 arm, S2 stop, S2 + S3 opens the Trigger page) |
| 5 | Marker, cursor tick and marker-to-cursor delta |
| 6 | Signal names; the selected row is highlighted |
| 7 | Values at the cursor, in each signal's radix (hex, decimal, ASCII, instruction mnemonic, ...) |
| 8 | Time ruler in DUT ticks |
| 9 | Waves: bit signals, buses with values, X in red hatching |
| 10 | Cursor (yellow) |
| 11 | Selected signal and its value at the cursor |
| 12 | Capture: samples, groups, mode (`single`, `roll`, `stream`) |

| | |
|---|---|
| ![Signals](doc/images/lcd_signals.png) | ![Trigger](doc/images/lcd_trigger.png) |
| **Signals**: GTKWave's signal tree as check boxes, grouped by probe group. The header shows how many groups the set needs and the resulting depth; *defaults* restores the preloaded set, *ARM* starts a capture. | **Trigger**: capture mode, storage, pre-trigger part and action; the four match units (signal, operator, value, mask); the four sequence levels with their count; the state of the trace buffer. |
| ![Run](doc/images/lcd_run.png) | ![Memory](doc/images/lcd_memory.png) |
| **Run**: DUT state, pc, tick and retired instructions; clock speed from 27 MHz to 1 Hz or manual; step by clock, by instruction (1 or 10) or run to the cursor; halt causes; reset; breakpoints and watchpoints. | **Memory**: the DUT RAM through port B, live while the DUT runs. Bytes changed since the last halt are red; S2 + S3 edits a byte. |
| ![Regs](doc/images/lcd_regs.png) | ![UART](doc/images/lcd_uart.png) |
| **Regs**: the 32 registers with ABI names from the register shadow (changed ones in red) and a disassembly around the pc; S2 + S3 on a line toggles a breakpoint (red dot); the orange arrow marks the pc. | **UART**: the DUT's console output with the DUT time of each line; *pause on line* halts the DUT after every line it prints. |

![Page menu](doc/images/lcd_menu.png)

**Page menu** (hold S1): choose a page with S2 / S3 and open it with S1 or S2 + S3. It also shows the
firmware version, the probe-table hash, the frame time, the host link speed and the DIP switches.

**LEDs.** Orange LEDs 2..5 are the DUT's GPIO outputs. The RGB LED shows the debugger state: green running,
red halted, blue stepping or throttled by the stream, amber armed and waiting for the trigger.

## PC link and Qt5 controller

### Protocol

![Frames and text lines](doc/images/arch/framing.png)

The analyzer starts in **text mode**: any terminal at 115200 baud can type commands (`help`). The first
`0x00` byte switches it to **binary frames**: COBS-encoded, with a channel, a sequence number and a
CRC-16. Commands are the same text in both modes. Channels carry command replies, events (halts,
triggers), the DUT console, trace data, memory, LCD mirror frames and the stream. After 2 s without a valid
frame the analyzer falls back to text. Every command and the frame format are in `doc/commands.md`.

![A triggered capture](doc/images/arch/sequence.png)

A triggered capture as the GUI sees it: it sets up the capture and the trigger with commands, arms and runs,
gets an event when the trigger fires, then reads the trace. Each sample is a 5-byte word per group, and the
GUI decodes these into waves.

### vdbg_gui

![GUI architecture](doc/images/arch/gui_arch.png)

`gui/vdbg` is a PyQt5 application. `link.py` owns the serial port (or `socket://` for the simulator) on a
reader thread and matches replies to commands by sequence number. A worker thread in `app.py` runs the
command queue and hands results to the GUI thread as Qt signals, so the window never blocks on the
link. `model.py` holds the signal table (from the same `signals.json` the firmware uses) and an RV32IMC
disassembler. `lcd.py` renders the LCD mirror with the GPU's C model through ctypes, pixel for pixel what
the board shows.

![Qt5 controller: waves and trigger](doc/images/gui_wave.png)

The main window looks like GTKWave: the capture set on the left (signal tree with check boxes), names,
values at the cursor and waves in the middle, run control and capture settings in the toolbar. The **DUT**
dock below has tabs for the trigger editor (match units, sequence levels, action), the DUT console,
registers and code, memory, breakpoints, the LCD mirror and a terminal.

| | |
|---|---|
| ![Registers and code](doc/images/gui_regs.png) | ![LCD mirror](doc/images/gui_lcd.png) |
| **Registers / code**: register shadow and a disassembly of the DUT RAM around the pc; run to line and step. | **LCD**: mirror of the board's screen, with buttons that press S1, S2, S3, S2 + S3 and hold S1 on the board. |

`File` exports the capture as VCD for GTKWave. For scripts, `python3 -m vdbg.cli PORT cmd ...`,
`trace file.vcd` and `lcd screen.png` do the same without a window.

## Repository layout

| Path | Content |
|---|---|
| `rtl/vdbg_top.v` | Board top: 27 MHz system clock, PLL (54 MHz for the renderer), reset, DIP synchronisers |
| `rtl/vdbg_core.v` | Everything else, one clock: DUT, debug control, capture, analyzer SoC |
| `rtl/dut/` | `dut_top.v` (DUT PicoRV32, 4 KB RAM, UART, timer, GPIO), `picorv32_dbg.v` (generated: clock enable, RVFI, debug taps) |
| `rtl/dbg/` | `dbg_ctrl.v` (ticks, halts, breakpoints, watchpoints, register shadow), `cap.v` (probe pipeline, lanes, trigger) |
| `rtl/la/` | `la_soc.v` (analyzer PicoRV32, 48 KB RAM, memory map), `gpu.v` (scan-line renderer + WAVE op), `host_uart.v`, `keys.v`, `ws2812.v` |
| `rtl/lib/gmux.v` | Wide multiplexers built from Gowin LUT4 + MUX2_LUT primitives (half the LUTs of the inferred ones) |
| `rtl/tangprimer20k.cst`, `rtl/vdbg.sdc` | Pins (from the SOM / Dock pinout tables) and timing |
| `fw_dut/` | DUT program (RV32I + Zmmul) |
| `fw_la/` | Analyzer firmware (RV32IMC): UI, pages, capture and debug drivers, host protocol, disassembler |
| `host/raster.c` | Bit-exact C model of the GPU (testbench reference and the PC's LCD mirror) |
| `gui/vdbg/` | Python package: `link.py` (protocol), `model.py`, `waveview.py`, `app.py` (Qt5), `lcd.py`, `cli.py` |
| `tools/` | Generators: probes (`probes.yaml` -> Verilog, C table, `signals.json`), fonts / icons, DUT core patch, RAM init files |
| `tb/` | Verilator testbenches: `tb_lockstep` (patched vs original PicoRV32), `tb_gpu` (RTL vs C renderer), `tb_soc` (whole chip); `gowin_bsram_models.v` (block RAM models for gate-level simulation) |
| `tests/` | pytest: protocol and run control against `tb_soc`, the Qt5 controller headless |
| `scripts/` | `run_pnr.sh` (bitstream), `update_fw.sh` (new firmware, same routing), `program.sh` (openFPGALoader) |
| `hwtest/` | `selftest.v` / `selftest.fs`: board bring-up test (clock, PLL, block RAM init, UART, LCD), see below |
| `Verilog_Debugger.gprj`, `impl/` | Gowin EDA project, if you prefer Gowin's own synthesis and place and route |
| `doc/` | Design document, command reference, screenshots (`images/`), architecture figures (`images/arch/`) |
| `bitstream/` | `vdbg.fs`, built from this tree |

## Building

![Build flow](doc/images/arch/buildflow.png)

Tools (same as Sat Signal Lab): Python 3 with `yowasp-yosys`, `yowasp-nextpnr-himbaechel-gowin`, `apycula`,
`numpy`, `pillow`, `pyserial`, `PyQt5`, `pytest`; clang / lld 18 for RISC-V; Verilator 5; openFPGALoader.

```sh
make fw                 # both firmwares and their RAM init files
scripts/program.sh bitstream/vdbg.fs            # the included bitstream: SRAM; add --flash to keep it
make bitstream          # yosys -> nextpnr -> gowin_pack: build/pnr/vdbg.fs (about two hours)
scripts/update_fw.sh    # after a firmware-only change: same routing, new RAM contents
make sim                # Verilator model of the whole chip: build/soc/tb_soc
make test               # lockstep, renderer, system and GUI tests
make gen                # only after editing tools/probes.yaml, the fonts or the icons
```

The firmware is part of the bitstream (block RAM contents), so every firmware change needs a new
bitstream. The simulator loads the current firmware at start-up, no rebuild needed.

**Chip family.** The Tang Primer 20K carries the C revision of the GW2A-18 (Gowin EDA: device GW2A-18C,
as in Sipeed's own example projects). The open flow must use apicula's `GW2A-18C` database
(`--vopt family=GW2A-18C`, `gowin_pack -d GW2A-18C`, as `scripts/run_pnr.sh` does): with `GW2A-18` the
bitstream loads but the block RAMs get the workarounds of the other die revision, so the firmware of both
processors reads wrong data and nothing runs (black LCD, LEDs off, no UART).

## Board bring-up test

`hwtest/selftest.fs` (rebuild with `hwtest/build.sh`, two minutes) uses the same pins, PLL settings and
block RAM styles as the debugger, without any processor. Load it first if the debugger shows nothing:

```sh
openFPGALoader -b tangprimer20k hwtest/selftest.fs
```

| Output | Meaning |
|---|---|
| LED2 blinks 1 Hz | bitstream loaded, 27 MHz oscillator present |
| LED3 blinks 2 Hz | rPLL 27 -> 54 MHz running and locked |
| LED4 on | 32-bit block RAM (byte writes, like the analyzer RAM) holds its INIT contents and reads back what is written (fast blink: failure) |
| LED5 on | narrow 2-bit block ROM (like the glyph ROM) holds its INIT contents (fast blink: failure) |
| UART 115200 | `VDBG selftest clk27:OK pll:OK lock:1 ram:PASS rom:PASS` every second; typed characters are echoed |
| LCD | colour bars, a white square moving along, four status boxes (green pass, red fail, grey pending) |

## Using it

**Keys and pages**: see [LCD user interface](#lcd-user-interface).

**DIP switch** (positions 1 to 5 = signals SW0 to SW4, ON = up): SW0 keeps the DUT halted after reset;
SW1 keeps the host link at 115200 baud; SW2 to SW4 are the DUT's GPIO inputs.

**PC.** The Dock's USB port shows two serial ports (BL702); the analyzer is on the second one
(`/dev/ttyUSB1`, or the higher COM number):

```sh
cd gui && python3 -m vdbg /dev/ttyUSB1                  # Qt5 controller
python3 -m vdbg.cli /dev/ttyUSB1 cmd status "bp add 0x100" run
python3 -m vdbg.cli /dev/ttyUSB1 trace capture.vcd      # open with GTKWave
python3 -m vdbg.cli /dev/ttyUSB1 lcd screen.png
```

The GUI and the CLI connect at 115200 and then switch the link to 1 Mbaud (GUI toolbar: 1000000, 1500000 or
115200; CLI `--baud`). 2 Mbaud is not possible with the 27 MHz clock. Any terminal at 115200 baud also works
(`help`); `doc/commands.md` lists every command and the binary frame format. `gui/link_probe.py COM5`
prints every byte the board sends for a few text and binary commands, to check the link.

**Without a board.** `build/soc/tb_soc --port 5555` runs the whole chip with the real firmware (about one
LCD frame per second of PC time) and puts the host UART on a TCP port: `python3 -m vdbg
socket://localhost:5555`. `--ppm frame --every 10` writes LCD frames, `--keys 60:4:5` presses S3 at frame
60 for 5 frames, `--cmd 40:"page Regs"` sends a command.

## Tests

![Test benches](doc/images/arch/verif.png)

| Test | What it checks |
|---|---|
| `tb_lockstep` | The DUT core with its clock enable against the unmodified PicoRV32 with a gated clock, after every enabled edge (bus, RVFI, trap), random enables, 2 million ticks |
| `tb_gpu` | Every LCD pixel of the RTL renderer against `host/raster.c` on random display lists (all commands, fonts, icons, waveform rows) |
| `tests/test_protocol.py` | On `tb_soc`: version, long replies, halt / step (clocks and instructions), registers, memory read / write, breakpoint, run to tick, watchpoint, triggered capture, change storage, VCD export, LCD mirror, pages |
| `tests/test_gui.py` | The Qt5 controller headless against its own `tb_soc`: capture view, registers and code, memory, LCD mirror; screenshots in `build/gui_*.png` |

The synthesized netlist was also simulated at gate level with behavioural models of the Gowin block RAMs
(`tb/gowin_bsram_models.v`; yosys' own models of these cells are empty): the analyzer boots from its block
RAM and talks on the UART.

## Resources (GW2A-LV18PG256C8/I7)

| Resource | Used | Available | |
|---|---|---|---|
| LUT4 (logic, ALU and LUT-RAM sites) | 16 363 | 20 736 | 78 % |
| ALU | 2 924 | 15 552 | 18 % |
| DFF | 6 888 | 15 552 | 44 % |
| LUT RAM (RAM16SDP4) | 144 | 648 | 22 % |
| Block RAM | 46 | 46 | 100 % |
| DSP (MULT36X36 / 18X18 / 9X9) | 2 / 5 / 10 | 12 / 48 / 96 | |
| rPLL | 1 | 2 | (two usable in the GW2A-18C database) |

nextpnr after routing: system clock 116 MHz for a 27 MHz constraint, renderer clock 141 MHz for 54 MHz
(nextpnr 0.11.1 has no timing data for some LUT and LUT-RAM paths, so the real margin is smaller). The placer
needs `--placer-heap-beta 0.7` (in `scripts/run_pnr.sh`): with the default spreading its legaliser gives
up at this utilisation. A full build takes about two hours with the WebAssembly tools (place and route
is most of it); `scripts/update_fw.sh` rebuilds the bitstream after a firmware-only change in a few
minutes by copying the new block RAM contents into the routed netlist.

The block RAM is fully used: 24 blocks analyzer RAM (48 KB), 8 trace lanes, 4 display list, 4 GPU data,
2 line buffers, 2 glyph ROM (small font, icons and mono font in one), 2 DUT RAM. Host FIFOs, the register
shadow, the breakpoint bitmap and both register files are LUT RAM.

## Differences from the design document

The design was made before the implementation met the GW2A-18's 46 block RAMs and 20 736 LUTs. The
figures in this README already show the implementation. Changes:

* **Clocks.** The system clock (both CPUs, debug, capture, UARTs) is the 27 MHz crystal instead of 54 MHz
  from the PLL; only the GPU keeps 54 MHz. With everything at 54 MHz the analyzer worked in text mode but
  sent zeros instead of the data bytes of its first binary frame and then stopped, on the board only (the
  RTL and the synthesized netlist both simulate correctly), most likely a timing failure that the nextpnr 0.11.1
  timing model does not see (it has no timing data for LUT1..LUT3 and the LUT-RAM inputs). The DUT runs at
  up to 27 MHz, the fastest host link is 1.5 Mbaud.

* **Memories.** Analyzer RAM 48 KB (firmware about 47 KB with 1.3 KB of stack); DUT RAM 4 KB (the DUT
  program is 1.5 KB); 8 trace lanes instead of 11 (depth 512 x floor(8 / n)); host FIFOs 256 / 64 / 128
  bytes in LUT RAM (host frames carry at most 256 bytes; the GUI waits for each reply); the mono font and
  the icons share the small font's block RAMs (20 icons).
* **DUT core.** RV32I with the fast multiplier (Zmmul), interrupts and q-registers, no divider, compressed
  instructions, cycle counters or barrel shifter, single-ported register file: each costs LUTs that the
  analyzer needs. The DUT program divides by multiplying. The analyzer core keeps RV32IMC (without the
  barrel shifter, single-ported register file).
* **Breakpoints** are per word (the DUT has no compressed instructions): a 1024-bit bitmap in LUT RAM.
* **Register shadow** has two read ports (REGA / REGB probes); the CPU reads it through the second one
  outside sample cycles, so `reg` answers only while the DUT is halted.
* **Capture pipeline**: the lane multiplexers take the probes directly in the sample cycle (no 576-bit
  copy register), which saves 576 flip-flops and the placer trouble they caused.
* **GPU**: the ARC and SPAN commands (not used by this firmware) were removed; the block RAMs that hold
  trace lanes and display list are declared without read/write collision logic (`no_rw_check`).
* **Match units** compare a captured group (one of the 8 lane inputs instead of any of the 16 groups);
  the firmware adds the groups of the active match units to the capture set. *Change* storage compares
  the captured lanes.
* **Run to tick** stops when the tick counter *equals* the target (the target must lie ahead).
* The configuration registers of the debug and capture units are write-only (the firmware keeps a copy);
  the live probe read-back (`probe` command) was dropped.
* **Firmware.** The Setup page became part of the page menu; `dis`, `probe` and `sig set` were dropped
  (the PC disassembles itself); the trace text dump is binary-only; long replies arrive in several frames
  (channel 7).
* **Chip.** The bitstream is built for the GW2A-18C (see [Building](#building)); reset no longer waits only
  for the PLL lock.

## Licence

MIT for everything in this repository except `rtl/third_party/picorv32.v` (ISC, Claire Xenia Wolf;
one `ram_style` attribute added) and the Inter font used to render the bitmaps (OFL).
