/* statky.slib layout — one system dynamic library, fixed load address.
 * 0x05000000..0x050FFFFF  header + .skapi export table + code + rodata (RO)
 * 0x05100000..0x051FFFFF  writable data + bss (RW)
 * The first 64 bytes are SkLibHeader; SK_API table is at 0x05000100. */
SECTIONS {
 . = 0x05000000;
 .header : {
   LONG(0x494c4b53) LONG(0x00003142) LONG(1) LONG(0x100)
   LONG(0x100) LONG(0x400) LONG(0x100000) LONG(0x100000)
   LONG(0x200000) LONG(0)
   LONG(0) LONG(0) LONG(0) LONG(0) LONG(0) LONG(0)
 }
 . = 0x05000100;
 .skapi : { skapi_start = .; *(.skapi) skapi_end = .; }
 .text : { *(.text*) *(.rodata*) }
 /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
 . = 0x05100000;
 .data : { *(.data*) *(.sdata*) }
 .bss : { *(.bss*) *(COMMON) }
 ASSERT(. <= 0x05200000, "statky.slib exceeds 2 MiB window")
}
