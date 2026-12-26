.section .rodata,"a"
.global font
font: .incbin "build/font.bin"
.balign 4
.global icons
icons: .incbin "build/icons.bin"
.balign 4
.global iconlib
iconlib: .incbin "build/iconlib.bin"
