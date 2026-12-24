.section .rdata,"dr"
.global _font
_font: .incbin "build/font.bin"
.balign 4
.global _icons
_icons: .incbin "build/icons.bin"
