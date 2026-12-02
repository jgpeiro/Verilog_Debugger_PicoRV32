/* analyzer: 48 KB RAM at 0 (code, read-only data, data, bss, stack); gp points at the hot data */
MEMORY { RAM (rwx) : ORIGIN = 0x00000000, LENGTH = 48K }
SECTIONS {
    .text : { *(.text.start) *(.text*) *(.rodata*) *(.srodata*) } > RAM
    .data : {
        __global_pointer$ = . + 0x800;
        *(.sdata*) *(.sbss*) *(.bss.T) *(.bss.C) *(.data*)
    } > RAM
    .bss (NOLOAD) : { _bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); _bss_end = .; } > RAM
    _stack_top = ORIGIN(RAM) + LENGTH(RAM);
}
