ENTRY(main)
SECTIONS {
 . = 0x4000000;
 .text : { *(.entry) *(.text*) *(.rodata*) }
 ASSERT(. <= 0x4020000, "read-only region overflow")
 . = 0x4020000;
 .data : { *(.data*) }
 .bss (NOLOAD) : { *(.bss*) *(COMMON) }
 ASSERT(. <= 0x43e0000, "user stack collision")
}
