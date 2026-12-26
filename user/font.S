.section .rdata,"dr"
.global font
.global _font
.balign 4
font:
_font: .incbin "build/font.bin"
.balign 4
.global icons
.global _icons
icons:
_icons: .incbin "build/icons.bin"
.balign 4
.global iconlib
.global _iconlib
iconlib:
_iconlib: .incbin "build/iconlib.bin"
.balign 4
.global fontmono
.global _fontmono
fontmono:
_fontmono: .incbin "build/fontmono.bin"
