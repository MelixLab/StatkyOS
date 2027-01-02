ENTRY(_start)
SECTIONS {
 . = 0x10000;
 .text : { *(.entry) *(.text*) }
 .rodata : { *(.rodata*) }
 .data : { *(.data*) }
 ASSERT(. <= 0x60000, "boot payload exceeds 320 KiB")
 .lnbss 0x60000 (NOLOAD) : { *(.lnbss*) }
 ASSERT(SIZEOF(.lnbss) <= 0x3f000, "Linux net buffers overlap low memory")
 . = 0x100000;
 .bss (NOLOAD) : { bss_start = .; *(.bss*) *(COMMON) . = ALIGN(4); bss_end = .; }
 ASSERT(. <= 0x400000, "kernel memory overflow")
 .tasks 0x1000000 (NOLOAD) : { *(.tasks) }
 .linuxvm 0x1300000 (NOLOAD) : { *(.linuxvm) }
 ASSERT(SIZEOF(.linuxvm) <= 0x900000, "Linux VM tables overflow")
 .bigmem 0x800000 (NOLOAD) : { *(.bigmem) }
 ASSERT(SIZEOF(.bigmem) <= 0x800000, "large kernel tables overflow")
 ASSERT(SIZEOF(.tasks) <= 0x400000, "task tables exceed supervisor mapping")
}

