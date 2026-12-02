# DUT program: clang + lld, RV32I + Zmmul (the DUT PicoRV32 has COMPRESSED_ISA = 0, ENABLE_DIV = 0)
CC = clang --target=riscv32 -march=rv32i_zmmul -mabi=ilp32
CFLAGS = -Os -ffreestanding -fno-builtin -nostdlib -Wall -mno-relax -fno-pic -g
ROOT = ..

all: firmware.bin

firmware.elf: start.S main.c dut.h link.ld
	$(CC) $(CFLAGS) -T link.ld -fuse-ld=lld -Wl,--gc-sections -o $@ start.S main.c

firmware.bin: firmware.elf
	llvm-objcopy -O binary $< $@
	python3 $(ROOT)/tools/gen_init.py dut firmware.bin
	@llvm-size firmware.elf

clean:
	rm -f firmware.elf firmware.bin
