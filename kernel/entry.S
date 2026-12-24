.section .entry,"ax"
.global _start
_start:
    mov $bss_start,%edi
    mov $bss_end,%ecx
    sub %edi,%ecx
    xor %eax,%eax
    rep stosb
    call kmain
1:  cli
    hlt
    jmp 1b
.text
.altmacro
.macro gate i
isr\i:
    .if (\i!=8 && \i!=10 && \i!=11 && \i!=12 && \i!=13 && \i!=14 && \i!=17 && \i!=21 && \i!=29 && \i!=30)
    push $0
    .endif
    push $\i
    jmp common
.pushsection .rodata
    .long isr\i
.popsection
.endm
.section .rodata
.global vectors
vectors:
.text
.set n,0
.rept 49
    gate %n
    .set n,n+1
.endr
common:
    cld
    pushal
    mov $16,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%fs
    mov %ax,%gs
    push %esp
    call dispatch
    jmp restore
.global launch
launch:
    mov 4(%esp),%eax
restore:
    mov %eax,%esp
    mov $16,%ax
    testb $3,44(%esp)
    jz 2f
    mov $35,%ax
2:
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%fs
    mov %ax,%gs
    popal
    add $8,%esp
    iret
.section .rodata


.section .rodata
.global emergency
emergency: .incbin "build/emergency.bin"
