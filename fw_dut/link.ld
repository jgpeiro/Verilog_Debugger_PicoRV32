/* DUT: 4 KB RAM at 0 (code, data, stack) */
MEMORY { RAM (rwx) : ORIGIN = 0x00000000, LENGTH = 4K }
SECTIONS {
    .text : { *(.text.start) *(.text*) *(.rodata*) *(.srodata*) } > RAM
    .data : { *(.data*) *(.sdata*) } > RAM
    .bss (NOLOAD) : { _bss_start = .; *(.bss*) *(.sbss*) *(COMMON) . = ALIGN(4); _bss_end = .; } > RAM
    _stack_top = ORIGIN(RAM) + LENGTH(RAM);
    ASSERT(_bss_end <= _stack_top - 1024, "DUT RAM: less than 1 KB left for the stack")
}
