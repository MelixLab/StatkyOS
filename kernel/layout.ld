ENTRY(_start)
SECTIONS {
 . = 0x10000;
 .text : { *(.entry) *(.text*) }
 .rodata : { *(.rodata*) }
 .data : { *(.data*) }
 ASSERT(. <= 0x50000, "boot payload exceeds 256 KiB")
 . = 0x100000;
 .bss (NOLOAD) : { bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); bss_end = .; }
 ASSERT(. <= 0x300000, "kernel memory overflow")
 .tasks 0x1000000 (NOLOAD) : { *(.tasks) }
 .linuxvm 0x1200000 (NOLOAD) : { *(.linuxvm) }
 ASSERT(SIZEOF(.linuxvm) <= 0x800000, "Linux VM tables overflow")
 ASSERT(SIZEOF(.tasks) <= 0x200000, "task tables exceed supervisor mapping")
}

