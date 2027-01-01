.section .rodata,"a"
.global iconlib
.global _iconlib
iconlib:
_iconlib: .incbin "build/iconlib.bin"
.balign 4