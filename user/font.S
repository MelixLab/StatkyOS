 .section .rodata,"a"
.global font
.global _font
.balign 4
font:
_font: .incbin "build/font.bin"
.balign 4
.global icons
.global iconlib
.global _iconlib
icons: .incbin "build/icons.bin"
.balign 4
iconlib:
_iconlib: .incbin "build/iconlib.bin"
.balign 4
.global fontmono
.global _fontmono
fontmono:
_fontmono: .incbin "build/fontmono.bin"
