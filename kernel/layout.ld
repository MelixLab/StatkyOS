ENTRY(_start)
SECTIONS {
 . = 0x10000;
 .text : { *(.entry) *(.text*) }
 .rodata : { *(.rodata*) }
 .data : { *(.data*) }
 ASSERT(. <= 0x50000, "boot payload exceeds 256 KiB")
 . = 0x100000;
 .bss (NOLOAD) : { bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); bss_end = .; }
 ASSERT(. <= 0x200000, "kernel memory overflow")
}

