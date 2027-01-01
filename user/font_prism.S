.section .rodata,"a"
.global font
.global _font
.balign 4
font:
_font: .incbin "build/font_prism.bin"
.balign 4
.global icons
.balign 4
icons: .incbin "build/icons.bin"
.balign 4
.global iconlib
.global _iconlib
iconlib:
_iconlib: .incbin "build/iconlib.bin"
.balign 4