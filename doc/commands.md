# Verilog_Debugger host commands

The analyzer listens on the Tang Primer 20K's USB serial port (BL702 bridge), 115200 baud 8N1 at power-on.
Any terminal works: type a command and Enter. `vdbg_gui` and `vdbg.link` use the same commands inside
binary frames (see *Binary link* below).

Numbers are decimal or `0x` hex. Replies start with `ok` or `err`; events start with `!` in text mode.

## Run control

| Command | Effect |
|---|---|
| `run [div N \| hz F]` | Runs the DUT (it must be halted). `div N`: one DUT tick every N + 1 clocks of 27 MHz; `hz F`: about F ticks per second |
| `halt` | Halts after the current tick |
| `step clk [n]` | n DUT clock ticks, then halts |
| `step insn [n]` | Runs until n instructions have retired, then halts |
| `runto cycle N` | Runs until tick N (N must lie ahead of the current tick) |
| `runto addr A` | Runs until the instruction at A retires (a temporary breakpoint) |
| `reset [halt]` | Resets the DUT; with `halt` it stays halted at address 0 |
| `halton bp wp0 wp1 trig trap ebreak` | Halt causes to enable (`wp` = both watchpoints); the others are disabled |
| `status` | State, halt cause, pc, tick, retired instructions, clock divider, capture state, analyzer frame time |

Halt causes: `user step bp wp0 wp1 trig trap ebreak runto reset`. Every rule halts *after* the tick in
which the condition was seen, at every clock speed.

## Breakpoints and watchpoints

| Command | Effect |
|---|---|
| `bp add A` / `bp del A` | Breakpoint at a word address of the 4 KB DUT RAM (bitmap: any number, 32 listed) |
| `bp list` / `bp clear` | |
| `wp N lo hi [r\|w\|rw] [val V]` | Watchpoint N (0, 1) on bus transfers to lo..hi (inclusive); `val V`: only when the data equals V |
| `wp off N` | |

## Registers and memory

| Command | Effect |
|---|---|
| `reg` | All 32 registers (shadow written at instruction retirement) and pc; the DUT must be halted |
| `reg NAME` | One register (`a0`, `x10`, `fp`, `pc`) |
| `regsel A B` | Registers shown by the REGA / REGB probe groups |
| `mem rd A [n]` | n bytes from DUT RAM (block RAM port B: works while the DUT runs). Text mode: hex lines; binary mode: more than 64 bytes come as MEM frames |
| `mem wr A b0 b1 ...` | Writes bytes (refused while the DUT runs) |
| `mem wr! A b0 ...` | Writes while it runs |

## Signals and capture

| Command | Effect |
|---|---|
| `sig list` | Every probe signal: number, name, group, bits, radix, enabled |
| `sig en NAME\|Gn\|* ...` / `sig dis ...` | Capture set (whole group with `Gn`) |
| `sig radix NAME bin\|hex\|dec\|sdec\|ascii\|mnem\|state\|reg\|clock` | Display radix on the LCD |
| `cap mode single\|roll\|stream` | single: stop after the trigger and the post-trigger samples; roll: ring buffer that follows the DUT; stream: samples go to the host while the DUT runs (the DUT is throttled when the host falls behind) |
| `cap store every\|change\|qual\|xfer` | Store every tick, only when a captured group changes, when match unit 3 matches, or on bus transfers |
| `cap pos P` | Pre-trigger part in percent |
| `cap arm` / `cap stop` | |
| `cap status` | Same as `status` |
| `cap read [from n]` | Binary mode only: the shown capture as TRACE frames |

The trace has 8 lanes of 512 x 36 bits. With n groups (1 to 8) captured the depth is
512 x floor(8 / n): 4096 samples for one group, 2048 for two, 1024 for three or four, 512 for five to eight.

## Trigger

| Command | Effect |
|---|---|
| `trig mu I SIGNAL OP VALUE [mask M]` | Match unit I (0..3). OP: `=` `!=` `<` `>` `rise` `fall` `chg` `off`. VALUE may be an instruction name for `insn` |
| `trig level L EXPR [count N] [last]` | Sequencer level L (0..3): EXPR of `m0`..`m3` with `!` `&` `^` `\|` `()`, `1`, `0`; must hold N times; `last` ends the sequence |
| `trig action stop\|halt\|done\|both` | Also halt the DUT at the trigger, at the end of the capture, or both |

A match unit compares a captured group: the groups of the enabled match units are added to the capture
set when the capture is armed.

## LCD, keys and link

| Command | Effect |
|---|---|
| `page NAME` | Shows a page: Wave, Signals, Trigger, Run, Memory, Regs, UART |
| `key s1\|s2\|s3\|s1+s2\|s1+s3\|s2+s3 [hold]` | Presses keys (hold: about 0.7 s) |
| `lcd` | Binary mode only: the next LCD frame as display-list records (LCD frames) |
| `console on\|off` | Text mode: DUT UART output appears in the terminal, lines prefixed with `~` |
| `baud R` | Changes the link baud rate (115200 to 1500000; refused with `err baud` when 27 MHz / R is more than 2 % from a whole number, e.g. 2000000); DIP SW1 forces 115200 |
| `ping` / `ver` / `help` | |

## Binary link

Frame: `00` COBS(channel, seq, payload, crc16 lo, crc16 hi) `00`; CRC-16/CCITT (polynomial 0x1021,
initial 0xFFFF) over channel, seq and payload. The analyzer switches to frames at the first `00` byte and
back to text after 2 s without a valid frame. Host frames carry at most 256 bytes of payload.

| Channel | Direction | Content |
|---|---|---|
| 0 CMD | both | command text; the final part of its reply (same seq) |
| 1 EVENT | to host | `armed ...`, `trig sample K tick T`, `done samples N`, `halt CAUSE pc=... tick=...` |
| 2 CONSOLE | to host | DUT UART bytes |
| 3 TRACE | to host | header `VDT1`, ng, groups[16], n u32, store u8, tick0 u64, trigger u32, trigger tick u64, div u32, probe hash u32; then [first sample u32, n x ng x 5 bytes]; then `END` |
| 4 MEM | both | to host: [address u32, bytes]; to the analyzer: [address u32, bytes] writes DUT RAM |
| 5 LCD | to host | records `C` index u8 + 4 x u32 (display-list command), `G` address u16 + u32 (gdata word), `E` background u16 (end of frame) |
| 6 STREAM | to host | stream mode: [sample index u32, samples x ng x 5 bytes] |
| 7 MORE | to host | earlier parts of a long reply (before the CMD frame with the same seq) |
