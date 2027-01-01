.section .rodata,"a"
.global fontcjk
.global _fontcjk
.balign 4
fontcjk:
_fontcjk: .incbin "build/fontcjk.bin"
.balign 4