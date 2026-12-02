# Analyzer firmware for the PicoRV32 (RV32IMC), clang + lld (linker relaxation, gp-relative data, save/restore)
CC = clang --target=riscv32 -march=rv32imc -mabi=ilp32
CFLAGS = -Oz -msave-restore -ffunction-sections -fdata-sections -ffreestanding -fno-builtin -nostdlib -Wall -Wno-unused-function -fno-pic -fno-jump-tables
SRC = start.S save_restore.S main.c ui.c pg_wave.c pages.c dbg.c cap.c console.c host.c gfx.c fmt.c disasm.c sigtab.c lib64.c
ROOT = ..

all: firmware.bin

firmware.elf: $(SRC) *.h link.ld
	$(CC) $(CFLAGS) -T link.ld -fuse-ld=lld -Wl,--gc-sections -o $@ $(SRC)

# the stack check is done here: lld evaluates ASSERT() before linker relaxation has shrunk the code
STACK_MIN = 1280
firmware.bin: firmware.elf
	@python3 -c "import subprocess,sys; s={l.split()[2]:int(l.split()[0],16) for l in subprocess.check_output(['llvm-nm','firmware.elf'],text=True).splitlines() if len(l.split())==3}; f=s['_stack_top']-s['_bss_end']; print('stack space', f, 'bytes'); sys.exit(f < $(STACK_MIN))"
	llvm-objcopy -O binary $< $@
	python3 $(ROOT)/tools/gen_init.py la firmware.bin
	@llvm-size firmware.elf

clean:
	rm -f firmware.elf firmware.bin
