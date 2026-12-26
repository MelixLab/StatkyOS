.code16
.section .text
.global _start
_start:
    ljmp $0,$real
real:
    cli
    xor %ax,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    mov $0x7c00,%sp
    sti
    mov %dl,disk
    call e820
read:
    mov disk,%dl
    mov $packet,%si
    movw $64,packet+2
    mov $0x42,%ah
    int $0x13
    jc fail
    addw $0x800,packet+6
    addl $64,packet+8
    cmpw $0x5000,packet+6
    jb read
    lcall $0x1000,$8    # real-mode disk inventory in the loaded kernel
    cli
    call video
    cli
    in $0x92,%al
    and $0xfe,%al
    or $2,%al
    out %al,$0x92
    lgdt descriptor
    mov %cr0,%eax
    or $1,%al
    mov %eax,%cr0
    ljmpl $8,$protected

# Collect the BIOS E820 memory map at 0x600 (count) / 0x610 (24-byte entries).
e820:
    movl $0,0x600
    xor %ebx,%ebx
    mov $0x610,%di
    xor %ax,%ax
    mov %ax,%es
eloop:
    xor %ax,%ax
    mov %ax,%es
    mov $0xe820,%eax
    mov $0x534d4150,%edx
    mov $24,%ecx
    movl $1,0x610+20(%di)
    int $0x15
    jc edone
    cmp $0x534d4150,%eax
    jne edone
    incl 0x600
    add $24,%di
    test %ebx,%ebx
    jz edone
    cmp $0x610+64*24,%di
    jb eloop
edone:
    ret

# Try a BIOS linear framebuffer before falling back to the PCI driver.
video:
    sti
    movw $0,0x5400
    mov $0x5000,%di
    movl $0x32454256,(%di)
    mov $0x4f00,%ax
    int $0x10
    cmp $0x4f,%ax
    jne done
    lfs 0x500e,%si
    mov $256,%bp
next:
    mov %fs:(%si),%cx
    add $2,%si
    cmp $0xffff,%cx
    je done
    push %fs
    push %si
    push %cx
    push %bp
    mov $0x5200,%di
    mov $0x4f01,%ax
    int $0x10
    pop %bp
    pop %cx
    pop %si
    pop %fs
    cmp $0x4f,%ax
    jne skip
    mov 0x5200,%ax
    and $0x91,%ax
    cmp $0x91,%ax
    jne skip
    cmpl $0x02580320,0x5212
    jne skip
    cmpb $32,0x5219
    jne skip
    cmpw $3200,0x5210
    jne skip
    mov 0x5228,%eax
    test $0x3fffff,%eax
    jnz skip
    cmp $0x10000000,%eax
    jb skip
    mov %cx,%bx
    or $0x4000,%bx
    mov $0x4f02,%ax
    int $0x10
    cmp $0x4f,%ax
    jne done
    movw $0x5642,0x5400
    ret
skip:
    dec %bp
    jnz next
done:
    ret
fail:
    mov $0x0e45,%ax
    xor %bx,%bx
    int $0x10
    cli
1:  hlt
    jmp 1b
disk: .byte 0
.balign 4
packet: .word 16,64,0,0x1000
    .quad 1
.balign 8
gdt:
    .quad 0,0x00cf9a000000ffff,0x00cf92000000ffff
descriptor: .word 23
    .long gdt
.code32
protected:
    mov $16,%ax
    mov %ax,%ds
    mov %ax,%es
    mov %ax,%ss
    mov %ax,%fs
    mov %ax,%gs
    mov $0x90000,%esp
    cld
    mov $0x10000,%eax
    jmp *%eax
.org 446   # MBR partition table must not overwrite the loader
.org 506
.ascii "STAT"
.word 0xaa55

