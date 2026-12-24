.code16
.section .text
.global _start
_start:
    cli
    cld
    mov $0xf000,%ax
    mov %ax,%ds
    lgdt (ptr-_start)
    mov %cr0,%eax
    or $1,%al
    mov %eax,%cr0
    ljmpl $8,$pm
.balign 8
gdt: .quad 0,0xcf9a000000ffff,0xcf92000000ffff
ptr: .word 23
    .long gdt
.code32
pm:
    mov $16,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    mov %ax,%fs
    mov %ax,%gs
    mov $0x90000,%esp
    mov $0xfff80000,%esi
    mov $0x10000,%edi
    mov $65536,%ecx
    rep movsl
    mov $0xcf8,%dx
    mov $0x80001010,%eax
    outl %eax,%dx
    mov $0xcfc,%dx
    mov $0xfd000000,%eax
    outl %eax,%dx
    mov $0xcf8,%dx
    mov $0x80001004,%eax
    outl %eax,%dx
    mov $0xcfc,%dx
    mov $7,%eax
    outw %ax,%dx
    mov $0x10000,%eax
    jmp *%eax
.org 65520
.code16
    ljmp $0xf000,$0
.org 65536
