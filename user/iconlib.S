.section .rodata,"a"
.global icons
.balign 4
icons: .incbin "build/icons.bin"
.balign 4
.global iconlib
.global _iconlib
iconlib:
_iconlib: .incbin "build/iconlib.bin"
.balign 4