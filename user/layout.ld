/* Statky module v1. The first page is a file header, never mapped as code. */
SECTIONS {
 . = image_base;
 .header : {
   LONG(module_magic) LONG(1) LONG(image_base) LONG(entry_point - image_base)
   LONG(text_end - image_base) LONG(data_start - image_base)
   LONG(file_end - image_base) LONG(memory_end - image_base)
 }
 . = image_base + 4096;
 .text : { *(.text*) }
 text_end = .;
 .rodata : { *(.rodata*) }
 . = ALIGN(4096);
 data_start = .;
 .data : { *(.data*) BYTE(0) }
 file_end = .;
 .bss (NOLOAD) : { *(.bss*) *(COMMON) }
 memory_end = .;
 /DISCARD/ : { *(.comment) *(.eh_frame*) *(.note*) }
 ASSERT(memory_end - image_base <= image_limit, "Statky module overflow")
}
