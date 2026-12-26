.section .entry,"ax"
.code32
.global _start
_start:
    jmp .Lgo32
    .org 8
    .code16
    # Read EDD parameters while BIOS services are available. Reserve one
    # 64-byte record per firmware drive below the boot stack.
    mov $0x6000,%si
    mov $0x80,%dl
1:  movw $0x1e,(%si)
    mov $0x48,%ah
    push %ds
    push %es
    push %dx
    push %si
    int $0x13
    pop %si
    pop %dx
    pop %es
    pop %ds
    jnc 2f
    movw $0,(%si)
2:  add $64,%si
    inc %dl
    cmp $0x8c,%dl
    jb 1b
    movl $0x44444553,0x5ff0
    lret
    .code32
.Lgo32:
    # 32-bit entry from the boot sector. Build boot page tables at 0x8000:
    # PML4 -> PDPT -> four PDs, identity-mapping the first 4 GiB with 2 MiB
    # pages, then enable PAE, LME and PG and far-jump into the 64-bit entry.
    mov $0x8000,%edi
    xor %eax,%eax
    mov $6144,%ecx
    rep stosl
    movl $0x9003,0x8000        # PML4[0] = PDPT | P|RW
    movl $0xa003,0x9000        # PDPT[0] = PD0 | P|RW
    movl $0xb003,0x9008        # PDPT[1] = PD1 | P|RW
    movl $0xc003,0x9010        # PDPT[2] = PD2 | P|RW
    movl $0xd003,0x9018        # PDPT[3] = PD3 | P|RW
    mov $0xa000,%edi
    mov $0x83,%eax             # P|RW|PS
    mov $2048,%ecx
.Lboot:
    mov %eax,(%edi)            # PAE entries are 8 bytes: low dword, high dword 0
    movl $0,4(%edi)
    add $0x200000,%eax
    add $8,%edi
    dec %ecx
    jnz .Lboot
    # El Torito boot: the loader puts the disk image in high memory and leaves
    # its 2 MiB aligned physical base at 0x504. Map the 0x10000000..0x14000000
    # (64 MiB) window onto it so kernel code can use one address in every
    # page table.
    cmpl $0x314f5349,0x500
    jne .Lnoiso
    mov 0x504,%eax
    or $0x83,%eax
    lea 0xa000+1024,%edi      # PD0[128] -> VA 0x10000000
    mov $32,%ecx
.Liso:
    mov %eax,(%edi)
    movl $0,4(%edi)
    add $0x200000,%eax
    add $8,%edi
    dec %ecx
    jnz .Liso
.Lnoiso:
    mov $0x8000,%eax
    mov %eax,%cr3
    mov %cr4,%eax
    or $0x20,%eax              # PAE
    mov %eax,%cr4
    mov $0xc0000080,%ecx
    rdmsr
    or $0x100,%eax             # EFER.LME
    wrmsr
    mov %cr0,%eax
    or $0x80000000,%eax        # CR0.PG
    mov %eax,%cr0
    mov $gdt32,%eax
    lgdt (%eax)
    ljmp $0x08,$_start64

.section .rodata
gdt32: .word 55
       .long kgdt
